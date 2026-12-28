// Easnap integration tests - text fits its control in every language.
//
// Production windows are created on a private desktop once per language. For
// every button that draws a caption and every label, the text is measured
// with the control's own font and compared with the room the control has. A
// translation that is longer than its English original must widen or wrap its
// control; it must never be cut.

#include "native_test_monitor.h"
#include "scrollshot_synthetic.h"

#include "app/external_video.h"
#include "app/recording_workflow.h"
#include "editor/screenshot_editor.h"
#include "platform/bgra_image.h"
#include "platform/graphics_device.h"
#include "platform/screen_geometry.h"
#include "strings/strings.h"
#include "ui/buttons.h"
#include "ui/capture_workspace.h"
#include "ui/control_ids.h"
#include "ui/message_dialog.h"
#include "ui/overlay.h"
#include "ui/recording_controls.h"
#include "ui/scrollshot_controls.h"
#include "ui/settings_dialog.h"
#include "ui/trim_layout.h"
#include "ui/trim_window.h"
#include "ui/ui_theme.h"

#include <commctrl.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace easnap;

int passed{}, failed{};
#define CHECK(...)                                                         \
    do {                                                                   \
        if (__VA_ARGS__) {                                                 \
            ++passed;                                                      \
        } else {                                                           \
            ++failed;                                                      \
            std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #__VA_ARGS__); \
        }                                                                  \
    } while (false)

const char* g_language = "";

std::wstring TextOf(HWND window) {
    wchar_t text[512]{};
    ::GetWindowTextW(window, text, ARRAYSIZE(text));
    return text;
}

/// The text in UTF-8, so that a failure message prints it whole.
std::string Utf8(const std::wstring& text) {
    const int length = static_cast<int>(text.size());
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), length, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>((std::max)(size, 0)), '\0');
    if (size > 0) { ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), length, result.data(), size, nullptr, nullptr); }
    return result;
}

/// Checks every visible button and label below `top`. Returns how many
/// controls with text were examined.
int CheckFits(HWND top, const char* surface) {
    struct Context {
        const char* surface;
        int examined;
    } context{surface, 0};
    ::EnumChildWindows(top, [](HWND child, LPARAM value) -> BOOL {
        auto* context = reinterpret_cast<Context*>(value);
        if (::IsWindowVisible(child) == FALSE) { return TRUE; }
        wchar_t class_name[32]{};
        ::GetClassNameW(child, class_name, ARRAYSIZE(class_name));
        const std::wstring text = TextOf(child);
        if (text.empty()) { return TRUE; }
        RECT client{};
        ::GetClientRect(child, &client);
        if (::lstrcmpiW(class_name, L"BUTTON") == 0) {
            const int needed = ui::ButtonContentWidth(child);
            if (needed == 0) { return TRUE; }  // Icon only: the text is its accessible name.
            ++context->examined;
            if (needed > client.right) {
                ++failed;
                std::fprintf(stderr, "FAIL [%s] %s: button %d \"%s\" needs %d px, has %ld\n", g_language,
                             context->surface, ::GetDlgCtrlID(child), Utf8(text).c_str(), needed, client.right);
            } else {
                ++passed;
            }
        } else if (::lstrcmpiW(class_name, L"STATIC") == 0) {
            ++context->examined;
            HDC dc = ::CreateCompatibleDC(nullptr);
            const HGDIOBJ previous = ::SelectObject(dc, reinterpret_cast<HFONT>(::SendMessageW(child, WM_GETFONT, 0, 0)));
            RECT single{0, 0, 0, 0};
            ::DrawTextW(dc, text.c_str(), -1, &single, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            RECT wrapped{0, 0, client.right, 0};
            ::DrawTextW(dc, text.c_str(), -1, &wrapped, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            ::SelectObject(dc, previous);
            ::DeleteDC(dc);
            // One line that fits, or several lines that fit the height.
            const bool fits = single.right <= client.right ||
                              (client.bottom >= 2 * single.bottom - 2 && wrapped.bottom <= client.bottom &&
                               wrapped.right <= client.right);
            if (!fits) {
                ++failed;
                std::fprintf(stderr, "FAIL [%s] %s: label %d \"%s\" needs %ld px in one line (or %ld px high wrapped), has %ld x %ld\n",
                             g_language, context->surface, ::GetDlgCtrlID(child), Utf8(text).c_str(), single.right,
                             wrapped.bottom, client.right, client.bottom);
            } else {
                ++passed;
            }
        }
        return TRUE; }, reinterpret_cast<LPARAM>(&context));
    return context.examined;
}

std::vector<HWND> ThreadWindows(const wchar_t* class_name) {
    struct Query {
        std::vector<HWND> windows;
        const wchar_t* class_name;
    } query{{}, class_name};
    ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND window, LPARAM value) -> BOOL {
        auto* found = reinterpret_cast<Query*>(value);
        wchar_t name[64]{};
        ::GetClassNameW(window, name, ARRAYSIZE(name));
        if (::lstrcmpW(name, found->class_name) == 0 && ::IsWindowVisible(window)) { found->windows.push_back(window); }
        return TRUE; }, reinterpret_cast<LPARAM>(&query));
    return query.windows;
}

void RecordingIsland(const RECT& region) {
    ui::RecordingControls controls({});
    app::RecordingConfiguration configuration;
    CHECK(controls.ShowConfiguring(region, configuration, true, nullptr));
    CHECK(CheckFits(controls.hwnd(), "recording, MP4") >= 7);
    // The GIF choices replace the audio ones.
    ::SendMessageW(::GetDlgItem(controls.hwnd(), 106), BM_CLICK, 0, 0);
    CHECK(CheckFits(controls.hwnd(), "recording, GIF") >= 7);
    controls.SetError(strings::Format(IDS_RECORD_REGION_TOO_LARGE, {L"7680", L"4320"}));
    CHECK(CheckFits(controls.hwnd(), "recording, region too large") >= 8);
    for (const UINT next : {IDS_RECORD_START_AUDIO, IDS_RECORD_START_ENCODER, IDS_RECORD_START_STORAGE,
                            IDS_RECORD_START_CAPTURE, IDS_RECORD_START_INTERNAL}) {
        controls.SetError(std::wstring(strings::Get(IDS_RECORD_START_FAILED)) + L" " + strings::Get(next));
        CHECK(CheckFits(controls.hwnd(), "recording, start failure") >= 8);
    }
    controls.SetError({});
    controls.RetireWorkspace();
    controls.SetSessionState(app::SessionState::RecordingActive);
    controls.SetElapsed(36'000'000'000ull);
    CHECK(CheckFits(controls.hwnd(), "recording, active") >= 2);
    controls.SetSessionState(app::SessionState::RecordingPaused);
    CHECK(CheckFits(controls.hwnd(), "recording, paused") >= 2);
    controls.SetSessionState(app::SessionState::RecordingFinalizing);
    CHECK(CheckFits(controls.hwnd(), "recording, finishing") >= 1);
    controls.Destroy();
}

void ScrollshotIsland(const RECT& frame) {
    ui::ScrollshotControls controls({});
    CHECK(controls.Show(ui::ScrollshotControls::View::Start, frame, nullptr));
    CHECK(CheckFits(controls.hwnd(), "scrollshot, start") >= 1);
    CHECK(controls.Show(ui::ScrollshotControls::View::Capture, frame, nullptr));
    const std::wstring size = strings::Format(IDS_SCROLLSHOT_SIZE, {L"3840", L"32000"});
    for (const UINT status : {IDS_SCROLLSHOT_STATUS_SCROLL, IDS_SCROLLSHOT_STATUS_LOST, IDS_SCROLLSHOT_STATUS_LIMIT,
                              IDS_SCROLLSHOT_STATUS_CAPTURE_FAILED, IDS_SCROLLSHOT_STATUS_DISPLAY_CHANGED,
                              IDS_SCROLLSHOT_STATUS_WHEEL, IDS_SCROLLSHOT_STATUS_STOPPING,
                              IDS_SCROLLSHOT_STATUS_COPY_FAILED, IDS_SCROLLSHOT_STATUS_SAVE_FAILED,
                              IDS_SCROLLSHOT_STATUS_READY, IDS_SCROLLSHOT_STATUS_COPYING, IDS_SCROLLSHOT_STATUS_SAVING}) {
        controls.SetStatus(size, strings::Get(status), false);
        CHECK(CheckFits(controls.hwnd(), "scrollshot, status") >= 2);
    }
    controls.Destroy();
}

void EditorIslands(const RECT& region) {
    app::AppSettings settings;
    editor::ScreenshotEditor* self = nullptr;
    editor::ScreenshotEditor::Callbacks callbacks;
    callbacks.on_prepare_image = [&] {
        platform::BgraImage image;
        image.Reset(static_cast<int>(platform::RectWidth(region)), static_cast<int>(platform::RectHeight(region)));
        std::fill(image.pixels.begin(), image.pixels.end(), 0xffe0e0e0u);
        return self->SetImage(std::move(image));
    };
    editor::ScreenshotEditor editor(std::move(callbacks));
    self = &editor;
    CHECK(editor.Open(region, &settings, nullptr));
    int examined = 0;
    // Each tool brings its own options with value labels.
    for (const editor::ToolId tool : {editor::ToolId::Rectangle, editor::ToolId::Arrow, editor::ToolId::Pen,
                                      editor::ToolId::Text, editor::ToolId::Tag, editor::ToolId::Mosaic,
                                      editor::ToolId::Spotlight, editor::ToolId::Watermark}) {
        ::SendMessageW(::GetDlgItem(editor.hwnd(), 2000 + static_cast<int>(tool)), BM_CLICK, 0, 0);
        for (HWND island : ThreadWindows(L"EasnapScreenshotEditor")) { examined += CheckFits(island, "editor"); }
        // Value labels at both ends of every slider: the longest values.
        for (HWND island : ThreadWindows(L"EasnapScreenshotEditor")) {
            std::vector<HWND> sliders;
            ::EnumChildWindows(island, [](HWND child, LPARAM value) -> BOOL {
                wchar_t name[32]{};
                ::GetClassNameW(child, name, ARRAYSIZE(name));
                if (::IsWindowVisible(child) && ::lstrcmpiW(name, TRACKBAR_CLASSW) == 0) {
                    reinterpret_cast<std::vector<HWND>*>(value)->push_back(child);
                }
                return TRUE; }, reinterpret_cast<LPARAM>(&sliders));
            for (HWND slider : sliders) {
                for (const UINT limit : {TBM_GETRANGEMIN, TBM_GETRANGEMAX}) {
                    const LRESULT position = ::SendMessageW(slider, limit, 0, 0);
                    ::SendMessageW(slider, TBM_SETPOS, TRUE, position);
                    ::SendMessageW(island, WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, position), reinterpret_cast<LPARAM>(slider));
                    examined += CheckFits(island, "editor, slider at its limit");
                }
            }
        }
    }
    CHECK(examined >= 6);  // The effect and watermark tools have value labels.
    editor.Destroy();
}

HWND g_checked_dialog = nullptr;

/// The Settings dialog with every folder set, so the path labels and both
/// Reset buttons are in play. Checked from inside its own message loop.
void Settings() {
    ui::SettingsDialogModel model;
    model.image_folder = L"D:\\Some\\Rather\\Long\\Folder\\For\\Screenshots";
    model.video_folder = L"D:\\Videos";
    static int examined = 0;
    examined = 0;
    ::SetTimer(nullptr, 0, 20, [](HWND, UINT, UINT_PTR id, DWORD) {
        HWND dialog = nullptr;
        ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND window, LPARAM value) -> BOOL {
            wchar_t name[32]{};
            ::GetClassNameW(window, name, ARRAYSIZE(name));
            if (::lstrcmpW(name, L"#32770") == 0 && ::IsWindowVisible(window)) { *reinterpret_cast<HWND*>(value) = window; return FALSE; }
            return TRUE; }, reinterpret_cast<LPARAM>(&dialog));
        if (dialog == nullptr) { return; }
        ::KillTimer(nullptr, id);
        examined = CheckFits(dialog, "settings");
        // The hint under the shortcut is the longest text the dialog can show.
        ::SendMessageW(::GetDlgItem(dialog, ui::kSettingsShortcut), BM_CLICK, 0, 0);
        examined += CheckFits(dialog, "settings, waiting for a shortcut");
        ::SendMessageW(::GetDlgItem(dialog, ui::kSettingsShortcut), WM_KEYDOWN, VK_ESCAPE, 0);
        ::SendMessageW(dialog, WM_CLOSE, 0, 0);
    });
    CHECK(!ui::ShowSettingsDialog(nullptr, model, {}));
    CHECK(examined >= 30);
}

void ModeBar(const platform::MonitorInfo& monitor) {
    capture::DesktopSnapshot snapshot;
    snapshot.virtual_bounds = platform::VirtualScreenBounds();
    for (const auto& each : platform::EnumerateMonitors()) {
        capture::MonitorFrame frame;
        frame.desktop_rect = each.bounds;
        frame.image.Reset(static_cast<int>(platform::RectWidth(each.bounds)), static_cast<int>(platform::RectHeight(each.bounds)));
        snapshot.monitors.push_back(std::move(frame));
    }
    ui::OverlayController overlay({});
    CHECK(overlay.Show(snapshot, POINT{monitor.bounds.left + 200, monitor.bounds.top + 200}));
    int examined = 0;
    for (HWND bar : ThreadWindows(L"EasnapCaptureModes")) { examined += CheckFits(bar, "mode bar"); }
    CHECK(examined == 3);
    overlay.Destroy();
}

/// The notices draw their own text. The copied, saved and progress notices
/// take one line; a status notice may wrap, but never beyond its window.
void Notices(const RECT& region) {
    enum class Kind { Copied,
                      Saved,
                      Status,
                      Progress };
    struct Notice {
        Kind kind;
        std::wstring text;
        bool one_line;
    };
    const Notice notices[]{
        {Kind::Copied, strings::Get(IDS_NOTICE_COPIED), true},
        {Kind::Saved, strings::Get(IDS_NOTICE_SAVED), true},
        {Kind::Status, strings::Get(IDS_EDITOR_NOTICE_CLIPBOARD_UNAVAILABLE), false},
        {Kind::Status, strings::Get(IDS_EDITOR_NOTICE_SAVE_FAILED), false},
        {Kind::Status, strings::Get(IDS_EDITOR_NOTICE_PIN_FAILED), false},
        // While a copy or save runs (the editor and pins).
        {Kind::Progress, strings::Get(IDS_SCROLLSHOT_STATUS_COPYING), true},
        {Kind::Progress, strings::Get(IDS_SCROLLSHOT_STATUS_SAVING), true},
    };
    for (const Notice& notice : notices) {
        if (notice.kind == Kind::Copied) {
            ui::ShowCaptureCopiedNotice(region);
        } else if (notice.kind == Kind::Saved) {
            ui::ShowCaptureSavedNotice(region);
        } else if (notice.kind == Kind::Status) {
            ui::ShowCaptureStatusNotice(region, notice.text);
        } else {
            // It appears after a moment: wait for it, with a deadline.
            const HWND progress = ui::ShowCaptureProgressNotice(region, notice.text);
            CHECK(progress != nullptr && !::IsWindowVisible(progress));
            const ULONGLONG deadline = ::GetTickCount64() + 5000;
            while (progress != nullptr && !::IsWindowVisible(progress) && ::GetTickCount64() < deadline) {
                ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
                MSG message{};
                while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) { ::DispatchMessageW(&message); }
            }
        }
        const std::vector<HWND> windows = ThreadWindows(L"EasnapCaptureCopiedNotice");
        CHECK(windows.size() == 1);
        for (HWND window : windows) {
            CHECK(TextOf(window) == notice.text);
            RECT client{}, placement{};
            ::GetClientRect(window, &client);
            ::GetWindowRect(window, &placement);
            HDC dc = ::CreateCompatibleDC(nullptr);
            HFONT font = ui::theme::CreateUiFont(15.0f, platform::MonitorForRect(placement).scale(), true);
            const HGDIOBJ previous = ::SelectObject(dc, font);
            RECT single{0, 0, 0, 0};
            ::DrawTextW(dc, notice.text.c_str(), -1, &single, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            RECT wrapped{0, 0, client.right, 0};
            ::DrawTextW(dc, notice.text.c_str(), -1, &wrapped, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            ::SelectObject(dc, previous);
            ::DeleteObject(font);
            ::DeleteDC(dc);
            const bool fits = notice.one_line ? single.right < client.right && single.bottom < client.bottom
                                              : wrapped.right <= client.right && wrapped.bottom < client.bottom;
            if (!fits) {
                ++failed;
                std::fprintf(stderr, "FAIL [%s] notice \"%s\" needs %ld x %ld (wrapped %ld x %ld), has %ld x %ld\n", g_language,
                             Utf8(notice.text).c_str(), single.right, single.bottom, wrapped.right, wrapped.bottom, client.right, client.bottom);
            } else {
                ++passed;
            }
            ::DestroyWindow(window);
        }
    }
}

/// The trim window opened on a file that does not exist: it shows its preview
/// error and starts no preview process. Cancel export takes the place of Save
/// while a trim is exported. Every state is checked at the opening size and at
/// the smallest size the window allows, where its button cells are narrowest,
/// for a recording (Discard) and for an opened video (Close, ADR-040).
void TrimWindow(const RECT& region, const ui::TrimWindow::Source& source, const char* kind) {
    constexpr int kCancelExport = 103;  // The button's identifier in trim_window.cpp.
    struct State {
        bool exporting;
        bool cancelling;
        const char* name;
    };
    ui::TrimWindow trim({});
    const bool opened = trim.Open(L"easnap-text-fit-missing.mp4", region, source);
    CHECK(opened);
    if (!opened) { return; }
    CHECK(trim.preview_failed());
    wchar_t close[64]{};
    ::GetWindowTextW(::GetDlgItem(trim.hwnd(), IDCANCEL), close, ARRAYSIZE(close));
    CHECK(std::wstring(close) == strings::Get(source.kind == app::TrimSourceKind::External
                                                  ? IDS_EXTERNAL_TRIM_CLOSE_BUTTON
                                                  : IDS_TRIM_DISCARD_BUTTON));
    for (const bool smallest : {false, true}) {
        const UINT dpi = ::GetDpiForWindow(trim.hwnd());
        if (smallest) {
            // Asked for less, the window keeps its minimum size.
            ::SetWindowPos(trim.hwnd(), nullptr, 0, 0, 1, 1, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT client{};
            ::GetClientRect(trim.hwnd(), &client);
            CHECK(client.right == ::MulDiv(ui::kTrimMinClientWidthDip, static_cast<int>(dpi), 96));
        }
        for (const State& state : {State{false, false, "editing"}, State{true, false, "exporting"},
                                   State{true, true, "cancelling"}}) {
            trim.SetExporting(state.exporting, state.cancelling);
            const std::string surface =
                std::string(smallest ? "trim at its smallest, " : "trim, ") + kind + ", " + state.name;
            const HWND cancel = ::GetDlgItem(trim.hwnd(), kCancelExport);
            RECT cell{};
            ::GetClientRect(cancel, &cell);
            std::printf("MEASURE [%s] %s, %u dpi: Cancel export needs %d px of its %ld px cell\n", g_language,
                        surface.c_str(), dpi, ui::ButtonContentWidth(cancel), cell.right);
            CHECK(CheckFits(trim.hwnd(), surface.c_str()) >= 8);
        }
        trim.SetExporting(false);
        if (source.kind == app::TrimSourceKind::External && !source.mp4_allowed) {
            // A video too large for MP4 says so in the status line, a read-only
            // EDIT under the timeline that grows with its text: shown whole,
            // without a scroll bar, also at the smallest size.
            trim.SetStatus(strings::Get(IDS_EXTERNAL_GIF_ONLY_NOTICE));
            HWND status = ::FindWindowExW(trim.hwnd(), nullptr, L"EDIT", nullptr);
            CHECK(status != nullptr && ::IsWindowVisible(status) != FALSE);
            const bool whole = status != nullptr && (::GetWindowLongPtrW(status, GWL_STYLE) & WS_VSCROLL) == 0;
            if (!whole) {
                ++failed;
                std::fprintf(stderr, "FAIL [%s] trim%s, %s: the GIF-only notice needs a scroll bar\n", g_language,
                             smallest ? " at its smallest" : "", kind);
            } else {
                ++passed;
            }
            trim.SetStatus(L"");
        }
    }
    trim.Destroy();
}

/// Why an opened video cannot open, in the message dialog that tells it. The
/// dialog grows with its text, so the answer whose text wraps tallest at the
/// dialog's text width, naming a file with a long name, is the one that could
/// need a scroll bar: it is shown and must show whole. Every answer the
/// production mapping can give is measured, the refusal of a file in
/// Easnap's own folder, which Open video gives before the probe, and what a
/// second Easnap.exe says when the running one is busy. (A dialog
/// costs about two seconds on a private desktop, so only the tallest is shown.)
void VideoRefusalDialog() {
    using media::VideoNotSupportedYetCause;
    using media::VideoRefusal;
    std::vector<UINT> ids{IDS_VIDEO_REFUSED_EASNAP_FOLDER};
    const auto add = [&](VideoRefusal reason, VideoNotSupportedYetCause cause) {
        media::VideoProbeResult result;
        result.reason = reason;
        result.not_supported_yet = cause;
        const UINT id = app::VideoRefusalMessageId(result);
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) { ids.push_back(id); }
    };
    for (const VideoRefusal reason :
         {VideoRefusal::None, VideoRefusal::MediaFoundationUnavailable, VideoRefusal::UnsupportedExtension,
          VideoRefusal::FormatNotSupported, VideoRefusal::NeedsCodecExtension, VideoRefusal::Damaged,
          VideoRefusal::Protected, VideoRefusal::NoVideo, VideoRefusal::NetworkOrOffline, VideoRefusal::InUse,
          VideoRefusal::NotFound, VideoRefusal::NoAccess, VideoRefusal::Timeout}) {
        add(reason, VideoNotSupportedYetCause::None);
    }
    for (const VideoNotSupportedYetCause cause :
         {VideoNotSupportedYetCause::None, VideoNotSupportedYetCause::Rotation, VideoNotSupportedYetCause::PixelAspect,
          VideoNotSupportedYetCause::Interlaced, VideoNotSupportedYetCause::HighBitDepth}) {
        add(VideoRefusal::NotSupportedYet, cause);
    }
    CHECK(ids.size() == 18);
    // Only the strings of this feature: none is borrowed from another one.
    for (const UINT id : ids) { CHECK(id >= IDS_VIDEO_OPEN_FAILED && id <= IDS_LAST); }
    // What a second Easnap.exe says, in the same dialog, when the running one
    // does not take the video it was handed.
    ids.push_back(IDS_VIDEO_HANDOVER_BUSY);

    // Measured as the dialog lays it out: its body font, 480 DIPs wide less
    // its 24 DIP margins, on the monitor under the cursor where it opens.
    POINT cursor{};
    ::GetCursorPos(&cursor);
    const float scale = platform::MonitorForPoint(cursor).scale();
    HDC dc = ::CreateCompatibleDC(nullptr);
    HFONT font = ui::theme::CreateUiFont(14, scale, false);
    const HGDIOBJ previous = ::SelectObject(dc, font);
    const int width = ui::theme::Scaled(480, scale) - ui::theme::Scaled(48, scale);
    // A long, ordinary name: words the text can wrap between.
    const std::wstring name = L"Family holiday at the seaside, second week, edited for the grandparents.mp4";
    std::wstring tallest;
    UINT tallest_id = 0;
    LONG tallest_height = 0;
    for (const UINT id : ids) {
        std::wstring text = strings::Format(id, {name});
        RECT measured{0, 0, width, 0};
        ::DrawTextW(dc, text.c_str(), -1, &measured, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        if (measured.bottom > tallest_height) {
            tallest_height = measured.bottom;
            tallest = std::move(text);
            tallest_id = id;
        }
    }
    ::SelectObject(dc, previous);
    ::DeleteObject(font);
    ::DeleteDC(dc);
    std::printf("MEASURE [%s] the tallest video refusal is %u: %ld px high at %d px wide\n", g_language, tallest_id,
                tallest_height, width);

    static int examined = 0;
    static bool scrolled = false;
    examined = 0;
    scrolled = true;
    ::SetTimer(nullptr, 0, 20, [](HWND, UINT, UINT_PTR timer, DWORD) {
        HWND dialog = nullptr;
        ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND window, LPARAM value) -> BOOL {
            wchar_t class_name[32]{};
            ::GetClassNameW(window, class_name, ARRAYSIZE(class_name));
            if (::lstrcmpW(class_name, L"#32770") == 0 && ::IsWindowVisible(window)) {
                *reinterpret_cast<HWND*>(value) = window;
                return FALSE;
            }
            return TRUE; }, reinterpret_cast<LPARAM>(&dialog));
        if (dialog == nullptr) { return; }
        ::KillTimer(nullptr, timer);
        examined = CheckFits(dialog, "video refusal");
        HWND body = ::FindWindowExW(dialog, nullptr, L"EDIT", nullptr);
        scrolled = body == nullptr || (::GetWindowLongPtrW(body, GWL_STYLE) & WS_VSCROLL) != 0;
        ::SendMessageW(dialog, WM_CLOSE, 0, 0);
    });
    ui::ShowErrorMessage(nullptr, tallest.c_str());
    CHECK(examined >= 1);  // The OK button.
    if (scrolled) {
        ++failed;
        std::fprintf(stderr, "FAIL [%s] video refusal %u does not show whole: \"%s\"\n", g_language, tallest_id,
                     Utf8(tallest).c_str());
    } else {
        ++passed;
    }
}

}  // namespace

int main() {
    CHECK(::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto monitors = platform::EnumerateMonitors();
    CHECK(!monitors.empty());
    if (!monitors.empty()) {
        const platform::MonitorInfo monitor = test::SelectedTestMonitor() ? *test::SelectedTestMonitor() : monitors.front();
        const RECT region{monitor.bounds.left + 300, monitor.bounds.top + 160, monitor.bounds.left + 940, monitor.bounds.top + 520};
        struct Language {
            strings::LanguagePreference preference;
            const char* name;
        };
        for (const Language& language : {Language{strings::LanguagePreference::English, "English"},
                                         Language{strings::LanguagePreference::Turkish, "Turkish"}}) {
            strings::SetPreference(language.preference);
            g_language = language.name;
            RecordingIsland(region);
            ScrollshotIsland(region);
            EditorIslands(region);
            ModeBar(monitor);
            Settings();
            Notices(region);
            TrimWindow(region, {}, "recording");
            ui::TrimWindow::Source opened_video;
            opened_video.kind = app::TrimSourceKind::External;
            opened_video.file_name = L"Family holiday at the seaside, second week.mp4";
            opened_video.mp4_allowed = false;
            TrimWindow(region, opened_video, "opened video");
            VideoRefusalDialog();
        }
    }
    platform::GraphicsEnvironment::Get().Shutdown();
    ::CoUninitialize();
    std::printf("text fit: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
