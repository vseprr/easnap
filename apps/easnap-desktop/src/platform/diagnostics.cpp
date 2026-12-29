// Easnap - log file and crash reports.
#include "platform/diagnostics.h"

#include <dbghelp.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <vector>

#include "platform/files.h"
#include "platform/platform_utils.h"

namespace easnap::platform::diagnostics {
namespace {

// --- Log file -----------------------------------------------------------------

struct LogState {
    SRWLOCK lock = SRWLOCK_INIT;
    HANDLE file{INVALID_HANDLE_VALUE};
    std::wstring directory;
    std::wstring name;
    uint64_t size{0};
    LogOptions options;
};

/// Never destroyed: a worker may log while the process is exiting.
LogState& Log() {
    static LogState* const state = new LogState;
    return *state;
}

[[nodiscard]] std::wstring LogPath(const LogState& state, int index) {
    std::wstring path = state.directory + L"\\" + state.name;
    if (index > 0) { path += L"." + std::to_wstring(index); }
    return path + L".log";
}

/// Lock held.
void OpenCurrent(LogState& state, bool truncate) noexcept {
    state.file = ::CreateFileW(LogPath(state, 0).c_str(), FILE_APPEND_DATA,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               truncate ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    state.size = 0;
    LARGE_INTEGER size{};
    if (state.file != INVALID_HANDLE_VALUE && ::GetFileSizeEx(state.file, &size) != FALSE) {
        state.size = static_cast<uint64_t>(size.QuadPart);
    }
}

/// Lock held. The current file becomes `.1`, `.1` becomes `.2`, and the
/// oldest one is dropped.
void Rotate(LogState& state) noexcept {
    if (state.file != INVALID_HANDLE_VALUE) {
        ::CloseHandle(state.file);
        state.file = INVALID_HANDLE_VALUE;
    }
    const int last = std::max(1, state.options.kept_files) - 1;
    if (last == 0) {
        OpenCurrent(state, true);
        return;
    }
    ::DeleteFileW(LogPath(state, last).c_str());
    for (int index = last - 1; index >= 0; --index) {
        ::MoveFileExW(LogPath(state, index).c_str(), LogPath(state, index + 1).c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    OpenCurrent(state, true);
}

/// Appends to a fixed buffer of at least one element and keeps it
/// terminated; what does not fit is dropped. It calls nothing of the C
/// runtime and allocates nothing, so the crash path can use it.
template <typename Char>
struct FixedText {
    Char* text;
    size_t capacity;
    size_t length{0};

    FixedText& Append(const Char* value) noexcept {
        while (*value != 0 && length + 1 < capacity) { text[length++] = *value++; }
        text[length] = 0;
        return *this;
    }

    /// `value` with at least `digits` digits, upper case in base 16.
    FixedText& Digits(unsigned long value, unsigned long base, int digits) noexcept {
        Char reversed[16];
        int count = 0;
        do {
            const unsigned long digit = value % base;
            reversed[count++] = static_cast<Char>(digit < 10 ? '0' + digit : 'A' + (digit - 10));
            value /= base;
        } while ((value != 0 || count < digits) && count < static_cast<int>(ARRAYSIZE(reversed)));
        while (count > 0 && length + 1 < capacity) { text[length++] = reversed[--count]; }
        text[length] = 0;
        return *this;
    }

    FixedText& Decimal(unsigned long value, int digits = 1) noexcept { return Digits(value, 10, digits); }
    FixedText& Hex(unsigned long value) noexcept { return Digits(value, 16, 8); }
};

/// The time and thread that begin a line: "2026-10-13T12:34:56.789Z [1234] ".
void AppendLineStart(FixedText<char>& line) noexcept {
    SYSTEMTIME now{};
    ::GetSystemTime(&now);
    line.Decimal(now.wYear, 4).Append("-").Decimal(now.wMonth, 2).Append("-").Decimal(now.wDay, 2);
    line.Append("T").Decimal(now.wHour, 2).Append(":").Decimal(now.wMinute, 2).Append(":").Decimal(now.wSecond, 2);
    line.Append(".").Decimal(now.wMilliseconds, 3).Append("Z [").Decimal(::GetCurrentThreadId()).Append("] ");
}

/// One line as UTF-8 with its time and thread. Returns the byte count.
[[nodiscard]] int FormatLine(const wchar_t* text, char* out, int capacity) noexcept {
    FixedText<char> start{out, static_cast<size_t>(capacity)};
    AppendLineStart(start);
    int length = static_cast<int>(start.length);
    if (length + 3 > capacity) { return 0; }  // No room for the line break.
    // A UTF-16 unit needs at most three bytes; never cut a surrogate pair.
    int units = static_cast<int>(::wcslen(text));
    while (units > 0 && (text[units - 1] == L'\n' || text[units - 1] == L'\r')) { --units; }
    units = std::min(units, (capacity - length - 2) / 3);
    if (units > 0 && text[units - 1] >= 0xD800 && text[units - 1] <= 0xDBFF) { --units; }
    if (units > 0) {
        length += ::WideCharToMultiByte(CP_UTF8, 0, text, units, out + length, capacity - length - 2, nullptr, nullptr);
    }
    out[length++] = '\r';
    out[length++] = '\n';
    return length;
}

void WriteLine(const wchar_t* text) noexcept {
    char line[3200];
    const int length = FormatLine(text, line, static_cast<int>(sizeof(line)));
    if (length <= 0) { return; }
    LogState& state = Log();
    ::AcquireSRWLockExclusive(&state.lock);
    // A full file is set aside before the next line is written, not after the
    // line that filled it: the newest line is always in the current file.
    if (state.file != INVALID_HANDLE_VALUE && state.size >= state.options.max_bytes) { Rotate(state); }
    if (state.file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        if (::WriteFile(state.file, line, static_cast<DWORD>(length), &written, nullptr) != FALSE) {
            state.size += written;
        }
    }
    ::ReleaseSRWLockExclusive(&state.lock);
}

// --- Crash reports ----------------------------------------------------------------

constexpr DWORD kTerminateCode = 0xE0E50001;         ///< abort / std::terminate
constexpr DWORD kPureCallCode = 0xE0E50002;          ///< pure virtual call
constexpr DWORD kInvalidParameterCode = 0xE0E50003;  ///< invalid CRT parameter
constexpr wchar_t kSeenFile[] = L"last-seen.txt";
constexpr size_t kNameCapacity = 32;
/// `<directory>\<name>-` with a directory shorter than MAX_PATH.
constexpr size_t kPrefixCapacity = MAX_PATH + kNameCapacity + 2;
/// The prefix and "20261013-123456-789-<pid>-9.dmp".
constexpr size_t kReportPathCapacity = kPrefixCapacity + 48;
constexpr unsigned kDumpAttempts = 4;      ///< The last two ask for less, see `WriteReport`.
constexpr ULONGLONG kRetryStartMs = 5000;  ///< No attempt begins later than this after the request.
constexpr DWORD kRetryPauseMs = 100;
/// More than the processor state of any current machine (11.5 KB with AMX).
constexpr size_t kContextCapacity = size_t{32} * 1024;
/// Stack kept back for reporting a stack overflow: Windows puts the whole
/// processor state on it before any handler runs.
constexpr ULONG kStackGuarantee = 64 * 1024;

using WriteDumpFunction = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                        PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

/// The failing thread's registers, followed by zeros up to `kContextCapacity`.
struct PaddedContext {
    CONTEXT context;
    BYTE padding[kContextCapacity - sizeof(CONTEXT)];
};

struct CrashState {
    wchar_t prefix[kPrefixCapacity]{};  ///< Built when the handler is installed.
    WriteDumpFunction write_dump{nullptr};
    HANDLE request{nullptr};
    HANDLE done{nullptr};
    EXCEPTION_POINTERS* pointers{nullptr};
    PaddedContext context{};  ///< Written by the report thread only.
    DWORD thread_id{0};
    CrashHandlerStatus status;
    std::atomic<long> entered{0};
};

CrashState& Crash() {
    static CrashState* const state = new CrashState;
    return *state;
}

/// Creates `<prefix><UTC time to the millisecond>-<pid>.dmp` in `path`, or
/// sets `error`. Windows reuses process IDs quickly, so two reports can share
/// the second and the ID. A report never replaces another: the name carries
/// milliseconds, and a name that exists already gets a counter.
[[nodiscard]] HANDLE CreateReportFile(const CrashState& state, wchar_t* path, size_t capacity, DWORD& error) noexcept {
    SYSTEMTIME now{};
    ::GetSystemTime(&now);
    HANDLE file = INVALID_HANDLE_VALUE;
    for (unsigned long counter = 1; counter <= 9 && file == INVALID_HANDLE_VALUE; ++counter) {
        FixedText<wchar_t> name{path, capacity};
        name.Append(state.prefix).Decimal(now.wYear, 4).Decimal(now.wMonth, 2).Decimal(now.wDay, 2).Append(L"-");
        name.Decimal(now.wHour, 2).Decimal(now.wMinute, 2).Decimal(now.wSecond, 2).Append(L"-");
        name.Decimal(now.wMilliseconds, 3).Append(L"-").Decimal(::GetCurrentProcessId());
        if (counter > 1) { name.Append(L"-").Decimal(counter); }
        name.Append(L".dmp");
        file = ::CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            error = ::GetLastError();
            if (error != ERROR_FILE_EXISTS) { break; }
        }
    }
    return file;
}

/// Writes the report into `file`. When Windows fails, for example to read a
/// thread that is ending at that moment, the file is emptied and the report
/// tried again: the third time as the smallest dump, the last time also
/// without the exception, which still shows every thread. A retry is started
/// only while the request is less than five seconds old (so it begins by about
/// 5.1 s after the pause), and the last one ends long before `Filter` stops
/// waiting at twenty. `first_error` is what the first failed attempt reported.
///
/// The registers are handed over as a padded copy without the extended state
/// (AVX and later). dbghelp of build 20348 reads as many bytes as the
/// processor's whole state has, also from a context that `RaiseException`
/// made and that is shorter; with AMX it then read past the end of the stack
/// and failed with ERROR_INVALID_USER_BUFFER.
[[nodiscard]] bool WriteReport(CrashState& state, HANDLE file, ULONGLONG requested, unsigned& attempts,
                               DWORD& first_error) noexcept {
    EXCEPTION_POINTERS pointers{};
    if (state.pointers != nullptr) { pointers = *state.pointers; }
    if (pointers.ContextRecord != nullptr) {
        state.context.context = *pointers.ContextRecord;
        state.context.context.ContextFlags &= ~(CONTEXT_XSTATE & ~CONTEXT_AMD64);
        pointers.ContextRecord = &state.context.context;
    }
    MINIDUMP_EXCEPTION_INFORMATION exception{};
    exception.ThreadId = state.thread_id;
    exception.ExceptionPointers = &pointers;
    exception.ClientPointers = FALSE;
    const bool has_exception = pointers.ExceptionRecord != nullptr && pointers.ContextRecord != nullptr;
    attempts = 0;
    while (attempts < kDumpAttempts) {
        if (attempts > 0) {
            const LARGE_INTEGER start{};
            if (::GetTickCount64() - requested > kRetryStartMs ||
                ::SetFilePointerEx(file, start, nullptr, FILE_BEGIN) == FALSE || ::SetEndOfFile(file) == FALSE) {
                return false;
            }
            ::Sleep(kRetryPauseMs);
        }
        ++attempts;
        // Stacks, modules and thread states. No heap, no handle data.
        const auto type = static_cast<MINIDUMP_TYPE>(
            attempts < kDumpAttempts - 1 ? MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules
                                         : MiniDumpNormal);
        if (state.write_dump(::GetCurrentProcess(), ::GetCurrentProcessId(), file, type,
                             has_exception && attempts < kDumpAttempts ? &exception : nullptr, nullptr,
                             nullptr) != FALSE) {
            return true;
        }
        if (attempts == 1) { first_error = ::GetLastError(); }
    }
    return false;
}

/// Writes the crash line to the log, or, when the log is not open or the
/// failing thread holds it, to the debugger. The A function: the W one
/// converts on the heap.
void WriteCrashLine(const char* text) noexcept {
    bool logged = false;
    LogState& log = Log();
    if (::TryAcquireSRWLockExclusive(&log.lock) != FALSE) {
        if (log.file != INVALID_HANDLE_VALUE) {
            char buffer[320];
            FixedText<char> line{buffer, sizeof(buffer)};
            AppendLineStart(line);
            line.Append(text).Append("\r\n");
            DWORD bytes = 0;
            logged = ::WriteFile(log.file, buffer, static_cast<DWORD>(line.length), &bytes, nullptr) != FALSE &&
                     bytes == line.length;
            ::FlushFileBuffers(log.file);
        }
        ::ReleaseSRWLockExclusive(&log.lock);
    }
    if (!logged) {
        char buffer[224];
        FixedText<char> line{buffer, sizeof(buffer)};
        line.Append("[easnap] ").Append(text).Append("\n");
        ::OutputDebugStringA(buffer);
    }
}

/// Runs on its own thread, so a stack overflow can still be reported. Once a
/// failure is reported it calls nothing of the C runtime and allocates
/// nothing itself, since the failing thread may hold a lock the runtime
/// needs: its texts are built on its stack, the name prefix and the log state
/// when the handler is installed.
DWORD WINAPI ReportThread(void*) noexcept {
    CrashState& state = Crash();
    if (::WaitForSingleObject(state.request, INFINITE) != WAIT_OBJECT_0) { return 0; }
    const ULONGLONG requested = ::GetTickCount64();
    const char* stage = "writer load";
    DWORD error = state.status.error;
    unsigned attempts = 0;
    bool written = false;
    if (state.write_dump != nullptr) {
        wchar_t path[kReportPathCapacity]{};
        HANDLE file = CreateReportFile(state, path, ARRAYSIZE(path), error);
        stage = "create";
        if (file != INVALID_HANDLE_VALUE) {
            stage = "write";
            written = WriteReport(state, file, requested, attempts, error);
            ::CloseHandle(file);
            if (!written) { ::DeleteFileW(path); }
        }
    }
    const DWORD code = state.pointers != nullptr && state.pointers->ExceptionRecord != nullptr
                           ? state.pointers->ExceptionRecord->ExceptionCode
                           : 0;
    // No path: the line follows the rule of the log.
    char text[192];
    FixedText<char> line{text, sizeof(text)};
    line.Append("Fatal error 0x").Hex(code).Append(" on thread ").Decimal(state.thread_id).Append("; crash report ");
    if (written) {
        line.Append("written");
        if (attempts > 1) { line.Append(", attempt ").Decimal(attempts).Append(" after 0x").Hex(error); }
    } else {
        line.Append("not written: ").Append(stage).Append(" failed with 0x").Hex(error);
        if (attempts > 0) { line.Append(", attempts: ").Decimal(attempts); }
    }
    WriteCrashLine(text);
    ::SetEvent(state.done);
    return 0;
}

LONG WINAPI Filter(EXCEPTION_POINTERS* pointers) noexcept {
    CrashState& state = Crash();
    if (state.entered.exchange(1) != 0) {
        return EXCEPTION_CONTINUE_SEARCH;  // A second failure while the first is being reported.
    }
    state.pointers = pointers;
    state.thread_id = ::GetCurrentThreadId();
    if (state.request != nullptr && state.done != nullptr) {
        ::SetEvent(state.request);
        ::WaitForSingleObject(state.done, 20000);
    }
    const DWORD code = pointers != nullptr && pointers->ExceptionRecord != nullptr
                           ? pointers->ExceptionRecord->ExceptionCode
                           : kTerminateCode;
    ::TerminateProcess(::GetCurrentProcess(), code);
    return EXCEPTION_EXECUTE_HANDLER;
}

/// Turns a failure the runtime detected into an exception with a context, so
/// the report shows where it happened.
[[noreturn]] void FailWith(DWORD code) noexcept {
    __try {
        ::RaiseException(code, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    } __except (Filter(GetExceptionInformation())) {
    }
    ::TerminateProcess(::GetCurrentProcess(), code);
    for (;;) { ::Sleep(INFINITE); }
}

void OnAbort(int) noexcept { FailWith(kTerminateCode); }
void OnTerminate() noexcept { FailWith(kTerminateCode); }
void OnPureCall() noexcept { FailWith(kPureCallCode); }
void OnInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) noexcept {
    FailWith(kInvalidParameterCode);
}

struct ReportFile {
    std::wstring name;
    FILETIME written{};
};

/// Reports in `directory`, newest first.
[[nodiscard]] std::vector<ReportFile> ListReports(const std::wstring& directory) {
    std::vector<ReportFile> reports;
    WIN32_FIND_DATAW data{};
    HANDLE find = ::FindFirstFileW((directory + L"\\*.dmp").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) { return reports; }
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            reports.push_back({data.cFileName, data.ftLastWriteTime});
        }
    } while (::FindNextFileW(find, &data) != FALSE);
    ::FindClose(find);
    std::sort(reports.begin(), reports.end(), [](const ReportFile& a, const ReportFile& b) {
        const LONG order = ::CompareFileTime(&a.written, &b.written);
        return order != 0 ? order > 0 : a.name > b.name;
    });
    return reports;
}

[[nodiscard]] std::wstring ReadSeen(const std::wstring& directory) {
    HANDLE file = ::CreateFileW((directory + L"\\" + kSeenFile).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { return {}; }
    wchar_t buffer[MAX_PATH]{};
    DWORD read = 0;
    ::ReadFile(file, buffer, sizeof(buffer) - sizeof(wchar_t), &read, nullptr);
    ::CloseHandle(file);
    return std::wstring(buffer, read / sizeof(wchar_t));
}

[[nodiscard]] std::wstring Subdirectory(const wchar_t* name) {
    const std::wstring root = AppDataDirectory();
    if (root.empty()) { return {}; }
    const std::wstring directory = root + L"\\" + name;
    return EnsureDirectory(directory) ? directory : std::wstring();
}

}  // namespace

std::wstring LogDirectory() { return Subdirectory(L"logs"); }
std::wstring CrashDirectory() { return Subdirectory(L"crashes"); }

bool StartLog(const std::wstring& directory, const wchar_t* name, const LogOptions& options) {
    if (directory.empty() || name == nullptr || *name == L'\0' || !EnsureDirectory(directory)) { return false; }
    LogState& state = Log();
    ::AcquireSRWLockExclusive(&state.lock);
    if (state.file != INVALID_HANDLE_VALUE) {
        ::CloseHandle(state.file);
        state.file = INVALID_HANDLE_VALUE;
    }
    state.directory = directory;
    state.name = name;
    state.options = options;
    state.options.max_bytes = std::max<uint64_t>(state.options.max_bytes, 1024);
    OpenCurrent(state, false);
    if (state.file != INVALID_HANDLE_VALUE && state.size >= state.options.max_bytes) { Rotate(state); }
    const bool opened = state.file != INVALID_HANDLE_VALUE;
    ::ReleaseSRWLockExclusive(&state.lock);
    SetLogSink(opened ? &WriteLine : nullptr);
    return opened;
}

void StopLog() noexcept {
    SetLogSink(nullptr);
    LogState& state = Log();
    ::AcquireSRWLockExclusive(&state.lock);
    if (state.file != INVALID_HANDLE_VALUE) {
        ::CloseHandle(state.file);
        state.file = INVALID_HANDLE_VALUE;
    }
    ::ReleaseSRWLockExclusive(&state.lock);
}

void InstallCrashHandler(const std::wstring& directory, const wchar_t* name, int kept_reports) noexcept {
    CrashState& state = Crash();
    if (state.request != nullptr) { return; }  // Installed already.
    if (directory.empty() || directory.size() >= MAX_PATH || name == nullptr || ::wcslen(name) >= kNameCapacity) {
        state.status = {CrashHandlerStep::Folder, 0};
        return;
    }
    if (!EnsureDirectory(directory)) {
        state.status = {CrashHandlerStep::Folder, ::GetLastError()};
        return;
    }
    FixedText<wchar_t> prefix{state.prefix, ARRAYSIZE(state.prefix)};
    prefix.Append(directory.c_str()).Append(L"\\").Append(name).Append(L"-");
    // The crash path allocates nothing: the log state exists from now on.
    static_cast<void>(Log());
    // Old reports go now; the newest ones stay for the person to look at.
    const std::vector<ReportFile> reports = ListReports(directory);
    for (size_t index = static_cast<size_t>(std::max(kept_reports, 1)); index < reports.size(); ++index) {
        ::DeleteFileW((directory + L"\\" + reports[index].name).c_str());
    }
    // Loaded now, from the system directory: nothing is resolved while failing.
    state.status = {CrashHandlerStep::None, 0};
    if (HMODULE library = ::LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        state.write_dump = reinterpret_cast<WriteDumpFunction>(
            reinterpret_cast<void*>(::GetProcAddress(library, "MiniDumpWriteDump")));
    }
    if (state.write_dump == nullptr) { state.status = {CrashHandlerStep::Writer, ::GetLastError()}; }
    state.request = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (state.request != nullptr) { state.done = ::CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    if (state.done == nullptr) {
        state.status = {CrashHandlerStep::Events, ::GetLastError()};
        return;  // Windows Error Reporting keeps its default behaviour.
    }
    HANDLE thread = ::CreateThread(nullptr, SIZE_T{256} * 1024, ReportThread, nullptr, 0, nullptr);
    if (thread == nullptr) {
        state.status = {CrashHandlerStep::Thread, ::GetLastError()};
        return;  // Windows Error Reporting keeps its default behaviour.
    }
    ::CloseHandle(thread);
    // For the calling thread only, the one that runs the windows. A processor
    // with a large state (AMX) can need more stack than the default leaves to
    // call `Filter` after a stack overflow (ADR-030).
    ULONG guarantee = kStackGuarantee;
    static_cast<void>(::SetThreadStackGuarantee(&guarantee));
    ::SetUnhandledExceptionFilter(Filter);
    // `std::terminate` installs per thread; its default ends in abort, which
    // raises SIGABRT for the whole process.
    std::set_terminate(OnTerminate);
    std::signal(SIGABRT, OnAbort);
    ::_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    ::_set_purecall_handler(OnPureCall);
    ::_set_invalid_parameter_handler(OnInvalidParameter);
}

CrashHandlerStatus CrashHandlerInstallStatus() noexcept { return Crash().status; }

void LogCrashHandlerStatus() {
    const CrashHandlerStatus status = CrashHandlerInstallStatus();
    switch (status.failed) {
        case CrashHandlerStep::None:
            LogMessage(L"Crash handler installed");
            return;
        case CrashHandlerStep::Folder:
            LogMessage(L"Crash handler not installed: no usable crash folder (error 0x%08lX)", status.error);
            return;
        case CrashHandlerStep::Writer:
            LogMessage(L"Crash handler installed without reports: loading the writer failed with 0x%08lX", status.error);
            return;
        case CrashHandlerStep::Events:
            LogMessage(L"Crash handler not installed: creating its events failed with 0x%08lX", status.error);
            return;
        case CrashHandlerStep::Thread:
            LogMessage(L"Crash handler not installed: creating its thread failed with 0x%08lX", status.error);
            return;
    }
}

std::optional<CrashReport> PendingCrashReport(const std::wstring& directory) {
    if (directory.empty()) { return std::nullopt; }
    const std::vector<ReportFile> reports = ListReports(directory);
    if (reports.empty() || reports.front().name == ReadSeen(directory)) { return std::nullopt; }
    return CrashReport{directory + L"\\" + reports.front().name, reports.front().written};
}

void AcknowledgeCrashReports(const std::wstring& directory) {
    if (directory.empty()) { return; }
    const std::vector<ReportFile> reports = ListReports(directory);
    if (reports.empty()) { return; }
    HANDLE file = ::CreateFileW((directory + L"\\" + kSeenFile).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { return; }
    DWORD written = 0;
    const std::wstring& name = reports.front().name;
    ::WriteFile(file, name.data(), static_cast<DWORD>(name.size() * sizeof(wchar_t)), &written, nullptr);
    ::CloseHandle(file);
}

}  // namespace easnap::platform::diagnostics
