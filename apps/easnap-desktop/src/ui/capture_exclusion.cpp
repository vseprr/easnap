#include "ui/capture_exclusion.h"

#include "platform/platform_utils.h"

namespace easnap::ui {
namespace {
constexpr wchar_t kScreenContentProperty[] = L"Easnap.ScreenContent";
}  // namespace

bool CaptureExclusionSupported() {
    // EXCLUDEFROMCAPTURE was introduced in Windows 10 build 19041. Older
    // systems interpret it as a black rectangle.
    static const bool supported = [] {
        using VersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
        const auto version = reinterpret_cast<VersionFn>(::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
        OSVERSIONINFOW info{};
        info.dwOSVersionInfoSize = sizeof(info);
        return version && version(&info) == 0 && (info.dwMajorVersion > 10 || (info.dwMajorVersion == 10 && info.dwBuildNumber >= 19041));
    }();
    return supported;
}
bool CanCaptureVisibleWindows() {
    // Where exclusion is missing, or one visible window lacks it, the caller
    // retains its hide fallback. Screen content is meant to be captured.
    if (!CaptureExclusionSupported()) { return false; }
    bool excluded = true;
    const bool enumerated = ::EnumWindows([](HWND hwnd, LPARAM param) -> BOOL {
        DWORD process{};
        ::GetWindowThreadProcessId(hwnd, &process);
        if (process == ::GetCurrentProcessId() && ::IsWindowVisible(hwnd) && !IsScreenContent(hwnd)) {
            DWORD affinity{};
            if (!::GetWindowDisplayAffinity(hwnd, &affinity) || affinity != 0x11) {
                *reinterpret_cast<bool*>(param) = false;
                return FALSE;
            }
        }
        return TRUE;
    },
                                          reinterpret_cast<LPARAM>(&excluded));
    return enumerated && excluded;
}
void MarkAsScreenContent(HWND window) {
    if (window && !::SetPropW(window, kScreenContentProperty, reinterpret_cast<HANDLE>(1))) {
        platform::LogMessage(L"A window could not be marked as screen content (error %lu)", ::GetLastError());
    }
}
void RemoveScreenContentMark(HWND window) noexcept {
    if (window) { static_cast<void>(::RemovePropW(window, kScreenContentProperty)); }
}
bool IsScreenContent(HWND window) noexcept { return window && ::GetPropW(window, kScreenContentProperty) != nullptr; }
bool ExcludeFromCapture(HWND window) {
    if (!window) { return false; }
    const LONG_PTR style = ::GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((style & WS_EX_LAYERED) == 0) {
        // Opaque layered: the window looks and paints as before, but Windows
        // composes it through the path that keeps exclusion intact.
        ::SetWindowLongPtrW(window, GWL_EXSTYLE, style | WS_EX_LAYERED);
        if (!::SetLayeredWindowAttributes(window, 0, 255, LWA_ALPHA)) {
            ::SetWindowLongPtrW(window, GWL_EXSTYLE, style);
            platform::LogMessage(L"A window could not be made layered before its capture exclusion (error %lu)", ::GetLastError());
        }
    }
    return ::SetWindowDisplayAffinity(window, 0x11) != FALSE;
}
} // namespace easnap::ui
