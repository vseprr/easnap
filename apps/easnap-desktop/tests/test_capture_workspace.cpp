#include "native_test_monitor.h"
// Production workspace policy + real editor/configuration integration.
// A private window station/desktop gives these tests their own OS clipboard.
#include "platform/bgra_image.h"
#include "platform/graphics_device.h"
#include "platform/screen_geometry.h"
#include "ui/capture_workspace.h"
#include "strings/strings.h"
#include "ui/island_layout.h"
#include "ui/overlay.h"
#include "ui/recording_controls.h"
#include "ui/control_ids.h"
#include "ui/ui_theme.h"
#include "editor/screenshot_editor.h"
#include "temp_folder.h"
#include <string>
#include <algorithm>
#include <commctrl.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <future>
#include <thread>

namespace {
using namespace easnap;
using ui::CaptureMode;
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

class PrivateDesktop {
public:
    bool Open() {
        old_station_ = ::GetProcessWindowStation();
        old_desktop_ = ::GetThreadDesktop(::GetCurrentThreadId());
        station_ = ::CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
        if (!station_ || !::SetProcessWindowStation(station_)) { return false; }
        // CreateWindowStationW(nullptr) opens the logon session's one unnamed
        // station, shared by every test process; a desktop name of this process
        // alone keeps another test's windows out of FindWindowW and the input.
        const std::wstring name = L"EasnapWorkspaceTests-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
                                  std::to_wstring(::GetCurrentThreadId());
        desktop_ = ::CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        return desktop_ && ::SetThreadDesktop(desktop_);
    }
    ~PrivateDesktop() {
        CHECK(::SetThreadDesktop(old_desktop_));
        CHECK(::SetProcessWindowStation(old_station_));
        if (desktop_) { ::CloseDesktop(desktop_); }
        if (station_) { ::CloseWindowStation(station_); }
    }

private:
    HWINSTA old_station_{}, station_{};
    HDESK old_desktop_{}, desktop_{};
};

// Undo keeps the last kUndoLimit steps: the oldest are dropped, the rest
// undo and redo exactly.
void UndoHistoryIsCapped() {
    constexpr size_t limit = editor::AnnotationDocument::kUndoLimit;
    editor::AnnotationDocument document;
    editor::Annotation line;
    line.tool = editor::ToolId::Line;
    line.points = {{0, 0}, {10, 10}};
    const size_t steps = limit + 50;
    for (size_t i = 0; i < steps; ++i) {
        auto step = line;
        step.points[1].x = static_cast<float>(i);
        document.Apply(step);
    }
    size_t undone = 0;
    while (document.Undo()) { ++undone; }
    CHECK(undone == limit && document.annotations().size() == steps - limit);
    size_t redone = 0;
    while (document.Redo()) { ++redone; }
    CHECK(redone == limit && document.annotations().size() == steps);
    CHECK(document.annotations().back().points[1].x == static_cast<float>(steps - 1));
    // A committed transaction is one step under the same limit.
    document.BeginTransaction();
    for (int i = 0; i < 5; ++i) {
        auto moved = document.annotations().front();
        moved.points[0].x += 1.0f;
        document.Replace(0, moved);
    }
    document.CommitTransaction();
    CHECK(document.annotations().front().points[0].x == 5.0f);
    CHECK(document.Undo() && document.annotations().front().points[0].x == 0.0f);
    undone = 1;
    while (document.Undo()) { ++undone; }
    CHECK(undone == limit);
}

void Policy() {
    ui::CaptureWorkspace workspace;
    CHECK(workspace.mode() == CaptureMode::Screenshot && !workspace.editing());
    CHECK(workspace.magnifier_visible() && workspace.accent() == ui::theme::Current().screenshot_border);
    workspace.SetMode(CaptureMode::Record);
    CHECK(!workspace.editing() && workspace.accent() == ui::theme::Current().record_border);
    CHECK(!workspace.quick_return_armed());
    workspace.SetMode(CaptureMode::Screenshot);
    workspace.EnterEditing();
    CHECK(workspace.screenshot_visible() && !workspace.magnifier_visible());
    // Presentation movement makes no editor-feature call.
    workspace.SetMode(CaptureMode::Record);
    CHECK(workspace.quick_return_armed() && workspace.recording_visible());
    CHECK(!workspace.DocumentCommitted()); // Other modes cannot fire it.
    workspace.SetMode(CaptureMode::Screenshot);
    workspace.EditorFeatureUsed();
    CHECK(workspace.quick_return_armed());
    CHECK(workspace.DocumentCommitted());
    CHECK(workspace.automatic_attempt_consumed() && !workspace.quick_return_armed());
    CHECK(!workspace.DocumentCommitted()); // Failure cannot repeat an attempt.
    workspace.SetMode(CaptureMode::Record);
    workspace.SetMode(CaptureMode::Screenshot);
    CHECK(!workspace.DocumentCommitted());
    workspace.Reset();
    workspace.EnterEditing();
    workspace.EditorFeatureUsed();
    workspace.SetMode(CaptureMode::Record);
    workspace.SetMode(CaptureMode::Screenshot);
    CHECK(!workspace.quick_return_armed() && !workspace.DocumentCommitted());
    CHECK(workspace.screenshot_fixed() && !workspace.can_adjust_selection() && !workspace.can_switch_mode());
    CHECK(workspace.mode() == CaptureMode::Screenshot);
    workspace.Reset();
    workspace.EnterEditing();
    CHECK(!workspace.screenshot_fixed() && workspace.can_adjust_selection() && workspace.can_switch_mode());
    workspace.SetMode(CaptureMode::Record);
    CHECK(!workspace.ConsumeQuickReturn());
    workspace.SetMode(CaptureMode::Screenshot);
    CHECK(workspace.ConsumeQuickReturn() && !workspace.ConsumeQuickReturn());
}

void PointerPolicy() {
    using Target = ui::WorkspacePointerTarget;
    const auto metrics = ui::WorkspacePointerMetrics::Native();
    CHECK(metrics.double_time == ::GetDoubleClickTime());
    CHECK(metrics.double_width == ::GetSystemMetrics(SM_CXDOUBLECLK));
    const POINT a{-100, 80}, b{a.x + metrics.drag_width + 1, a.y + metrics.drag_height + 1};
    ui::WorkspacePointerSequence input;
    input.Down(a, 10, false, Target::Content, metrics);
    CHECK(!input.Up(a));
    input.Down(a, 10 + metrics.double_time, true, Target::Content, metrics);
    CHECK(input.Up(a)); // Inclusive system time boundary.
    input.Down(a, 10, false, Target::Content, metrics);
    CHECK(!input.Up(a));
    input.Down(a, 11 + metrics.double_time, true, Target::Content, metrics);
    CHECK(!input.Up(a));
    for (Target target : {Target::Creation, Target::Handle, Target::Excluded}) {
        input.Cancel();
        input.Down(a, 10, false, target, metrics);
        CHECK(!input.Up(a));
        input.Down(a, 11, true, target, metrics);
        CHECK(!input.Up(a));
    }
    input.Cancel();
    input.Down(a, 10, false, Target::Content, metrics);
    CHECK(!input.Up(a));
    input.Down(a, 11, true, Target::Content, metrics);
    input.Move(b);
    CHECK(input.dragged());
    CHECK(!input.Up(a)); // Moving back cannot restore eligibility.
    input.Cancel();
    input.Down(a, 10, false, Target::Content, metrics);
    input.Move(b);
    CHECK(!input.Up(b));
    input.Down(a, 11, true, Target::Content, metrics);
    CHECK(!input.Up(a));
    input.Cancel();
    input.Down(a, 10, false, Target::Content, metrics);
    CHECK(!input.Up(a));
    input.Down({a.x + metrics.double_width, a.y}, 11, true, Target::Content, metrics);
    CHECK(!input.Up({a.x + metrics.double_width, a.y}));
    input.Cancel();
    input.Down(a, MAXDWORD - 10, false, Target::Content, metrics);
    CHECK(!input.Up(a));
    input.Down(a, 5, true, Target::Content, metrics);
    CHECK(input.Up(a)); // Native timestamp wrap.
    input.Cancel();
    input.Down(a, 10, false, Target::Annotation, metrics);
    CHECK(!input.Up(a));
    input.Down(a, 11, true, Target::Annotation, metrics);
    CHECK(input.Up(a));
    input.Cancel();
    input.Down(a, 10, false, Target::Annotation, metrics);
    CHECK(!input.Up(a));
    input.Down(a, 11, true, Target::Annotation, metrics);
    input.Move(b);
    CHECK(!input.Up(a));
    input.Cancel();
    input.Down(a, 10, false, Target::Content, metrics);
    CHECK(!input.Up(a));
    input.Down(a, 11, true, Target::Annotation, metrics);
    CHECK(!input.Up(a));
    CHECK(ui::ModeToolbarOpacity(0) == 255);
    BYTE previous = 255;
    for (uint64_t elapsed = 1; elapsed <= ui::kModeToolbarFadeDurationMs; ++elapsed) {
        const BYTE opacity = ui::ModeToolbarOpacity(elapsed);
        CHECK(opacity <= previous);
        previous = opacity;
    }
    CHECK(previous == 0 && ui::ModeToolbarOpacity(UINT64_MAX) == 0);
}

/// Runs this thread's messages until `done` holds or the deadline passes. A
/// copy or save runs on a worker and reports back with a message.
template <typename Condition>
bool PumpUntil(Condition done, DWORD timeout_ms = 30000) {
    const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
    MSG message{};
    while (!done()) {
        if (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
            continue;
        }
        const ULONGLONG now = ::GetTickCount64();
        if (now >= deadline) { return false; }
        ::MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, 100)),
                                    QS_ALLINPUT);
    }
    return true;
}

void SelectTool(editor::ScreenshotEditor& editor, editor::ToolId tool) {
    HWND button = ::GetDlgItem(editor.hwnd(), 2000 + static_cast<int>(tool));
    CHECK(button && (::GetWindowLongPtrW(button, GWL_STYLE) & WS_VISIBLE));
    ::SendMessageW(button, BM_CLICK, 0, 0);
}

void Draw(editor::ScreenshotEditor& editor, POINT from, POINT to) {
    editor.ImagePointer(WM_LBUTTONDOWN, from);
    editor.ImagePointer(WM_MOUSEMOVE, to);
    editor.ImagePointer(WM_LBUTTONUP, to);
}

void EditorAndCompletion() {
    const RECT source_bounds{-200, -100, 440, 380};
    const RECT region{-120, -40, 200, 180};
    platform::BgraImage source;
    source.Reset(640, 480);
    for (int y = 0; y < source.height; ++y) {
        for (int x = 0; x < source.width; ++x) {
            source.row(y)[x] = 0xff000000u | (static_cast<uint32_t>(x % 255) << 16) |
                               (static_cast<uint32_t>(y % 255) << 8) | static_cast<uint32_t>((x + y) % 255);
        }
    }
    source.row(200)[300] = 0xffff00ffu;
    platform::BgraImage expected;
    CHECK(platform::CropImage(source, RECT{80, 60, 400, 280}, expected));
    app::AppSettings settings;
    ui::CaptureWorkspace workspace;
    int closed{}, attempts{}, acquisitions{};
    bool copied{}, allow_capture = true;
    editor::ScreenshotEditor* active{};
    editor::ScreenshotEditor::Callbacks callbacks;
    callbacks.on_feature_used = [&] { workspace.EditorFeatureUsed(); };
    callbacks.on_closed = [&](bool success) { ++closed; copied = success; };
    callbacks.on_prepare_image = [&] {
        ++acquisitions;
        if (!allow_capture) { return false; }
        RECT local = active->region();
        ::OffsetRect(&local, -source_bounds.left, -source_bounds.top);
        platform::BgraImage pixels;
        return platform::CropImage(source, local, pixels) && active->SetImage(std::move(pixels));
    };
    callbacks.on_document_committed = [&] {
        if (workspace.DocumentCommitted()) {
            ++attempts;
            if (!active->completing()) { active->CompleteCopy(); }
        }
    };
    int pins{};
    bool accept_pin = true;
    platform::BgraImage pinned;
    RECT pinned_source{};
    callbacks.on_pin = [&](platform::BgraImage image, const RECT& from) {
        ++pins;
        pinned = std::move(image);
        pinned_source = from;
        return accept_pin;
    };
    editor::ScreenshotEditor editor(callbacks);
    active = &editor;
    const auto open = [&] {
        workspace.Reset();
        workspace.EnterEditing();
        closed = attempts = acquisitions = 0;
        CHECK(editor.Open(region, &settings, nullptr));
        CHECK(!editor.has_image() && editor.Composite().empty());
    };
    open();
    const RECT expanded{-130, -50, 210, 190};
    editor.SetRegion(expanded);
    const RECT provisional = editor.region();
    CHECK(::EqualRect(&expanded, &provisional) != FALSE);
    editor.SetRegion(region);
    ::SetWindowPos(editor.hwnd(), nullptr, 200, 250, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    ::ValidateRect(editor.hwnd(), nullptr);
    RECT moving = region;
    ::OffsetRect(&moving, 5, 7);
    editor.SetRegion(moving, true);
    CHECK(!::GetUpdateRect(editor.hwnd(), nullptr, FALSE));
    RECT resizing = moving;
    resizing.right += 18;
    resizing.bottom += 12;
    editor.SetRegion(resizing, true);
    const RECT live_region = editor.region();
    CHECK(::EqualRect(&live_region, &resizing));
    CHECK(!::GetUpdateRect(editor.hwnd(), nullptr, FALSE) && !editor.has_image());
    editor.SetRegion(resizing, false); // Release/capture loss with unchanged coordinates.
    // This private window station has no visible compositor/update region;
    // the live-desktop frame test verifies the scheduled paint on release.
    ::ValidateRect(editor.hwnd(), nullptr);
    editor.SetRegion(resizing, false);
    CHECK(!::GetUpdateRect(editor.hwnd(), nullptr, FALSE));
    editor.SetRegion(region);
    ::UpdateWindow(editor.hwnd());
    CHECK(acquisitions == 0 && !editor.has_image() && !workspace.screenshot_fixed());
    workspace.SetMode(CaptureMode::Record);
    editor.Hide();
    workspace.SetMode(CaptureMode::Screenshot);
    editor.Show();
    CHECK(workspace.quick_return_armed() && !editor.has_image());
    // Real native toolbar action is the first acquisition, not Editing entry.
    SelectTool(editor, editor::ToolId::Rectangle);
    CHECK(acquisitions == 1 && editor.has_image() && workspace.screenshot_fixed());
    CHECK(workspace.quick_return_armed() && attempts == 0);
    workspace.SetMode(CaptureMode::Record);
    CHECK(workspace.mode() == CaptureMode::Screenshot);
    editor.SetRegion(expanded);
    CHECK(editor.Composite().pixels == expected.pixels);

    platform::BgraImage rendered;
    rendered.Reset(320, 220);
    {
        platform::GdiImageSurface surface(rendered);
        editor.RenderImage(surface.dc(), region);
    }
    CHECK(rendered.pixels == expected.pixels);
    const auto monitor = platform::MonitorForRect(region);
    for (UINT dpi : {96u, 120u, 144u, 192u, monitor.dpi}) {
        RECT proposed{monitor.work_area.right - 30, monitor.work_area.bottom - 30,
                      monitor.work_area.right + 600, monitor.work_area.bottom + 120};
        // The suggested DPI rectangle can cross onto an adjacent monitor.
        // Verify containment in that destination, not the original monitor.
        MONITORINFO destination{sizeof(destination)};
        CHECK(::GetMonitorInfoW(::MonitorFromRect(&proposed, MONITOR_DEFAULTTONEAREST), &destination));
        ::SendMessageW(editor.hwnd(), WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&proposed));
        RECT placement{};
        ::GetWindowRect(editor.hwnd(), &placement);
        CHECK(placement.left >= destination.rcWork.left && placement.right <= destination.rcWork.right);
        CHECK(placement.top >= destination.rcWork.top && placement.bottom <= destination.rcWork.bottom);
        CHECK(editor.Composite().pixels == expected.pixels && acquisitions == 1);
    }
    editor.ImagePointer(WM_LBUTTONDOWN, {-100, -20});
    editor.ImagePointer(WM_MOUSEMOVE, {140, 130});
    CHECK(attempts == 0 && editor.revision() == 0);
    CHECK(editor.Composite().pixels == expected.pixels);
    editor.ImagePointer(WM_LBUTTONUP, {140, 130});
    // The copy runs on a worker; the editor closes when it is on the clipboard.
    CHECK(attempts == 1 && editor.exporting() && editor.visible() && closed == 0);
    CHECK(PumpUntil([&] { return closed != 0; }));
    CHECK(attempts == 1 && closed == 1 && copied && !editor.visible() && !editor.exporting());
    CHECK(::IsClipboardFormatAvailable(CF_DIB));
    CHECK(::IsClipboardFormatAvailable(::RegisterClipboardFormatW(L"PNG")));
    CHECK(::OpenClipboard(nullptr));
    HGLOBAL dib = ::GetClipboardData(CF_DIB);
    const auto* header = static_cast<const BITMAPINFOHEADER*>(::GlobalLock(dib));
    CHECK(header && header->biWidth == 320 && std::abs(header->biHeight) == 220);
    if (header) { ::GlobalUnlock(dib); }
    ::CloseClipboard();
    editor.Destroy();

    open();
    SelectTool(editor, editor::ToolId::Rectangle);
    workspace.SetMode(CaptureMode::Record);
    CHECK(!workspace.quick_return_armed() && workspace.screenshot_fixed());
    for (int i = 0; i < 12; ++i) { Draw(editor, {-100 + i, -20 + i}, {120 + i, 120 + i}); }
    CHECK(editor.revision() == 12 && attempts == 0 && closed == 0 && acquisitions == 1);
    const auto annotated = editor.Composite();
    CHECK(annotated.pixels != expected.pixels && annotated.pixels.front() == expected.pixels.front());
    std::array<BYTE, 256> keys{};
    keys[VK_CONTROL] = 0x80;
    ::SetKeyboardState(keys.data());
    editor.Keyboard(WM_KEYDOWN, 'Z', 0);
    editor.Keyboard(WM_KEYDOWN, 'Y', 0);
    keys.fill(0);
    ::SetKeyboardState(keys.data());
    CHECK(editor.Composite().pixels == annotated.pixels);
    editor.SetRegion(expanded);
    CHECK(editor.Composite().pixels == annotated.pixels);
    CHECK(editor.CompleteCopy());
    CHECK(PumpUntil([&] { return closed != 0; }) && closed == 1 && !editor.visible());
    editor.Destroy();

    // No tool use: cancel acquires nothing; explicit copy acquires once.
    open();
    editor.Keyboard(WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(acquisitions == 0 && closed == 1 && !copied);
    editor.Destroy();
    open();
    CHECK(editor.CompleteCopy() && acquisitions == 1);
    CHECK(PumpUntil([&] { return closed != 0; }) && closed == 1 && copied);
    editor.Destroy();

    // Pin to screen (ADR-038): the island's Pin button acquires once, hands
    // the composite and its source over, and closes as an export.
    open();
    pins = 0;
    HWND pin_button = ::GetDlgItem(editor.hwnd(), 2409);
    CHECK(pin_button && (::GetWindowLongPtrW(pin_button, GWL_STYLE) & WS_VISIBLE));
    wchar_t pin_name[64]{};
    ::GetWindowTextW(pin_button, pin_name, 64);
    CHECK(std::wstring_view(pin_name) == L"Pin to screen (Ctrl+T)");
    // The commands stay on one row with Pin among them.
    RECT pin_rect{}, copy_rect{};
    ::GetWindowRect(pin_button, &pin_rect);
    ::GetWindowRect(::GetDlgItem(editor.hwnd(), 2404), &copy_rect);
    CHECK(pin_rect.top == copy_rect.top && pin_rect.left < copy_rect.left);
    ::SendMessageW(pin_button, BM_CLICK, 0, 0);
    CHECK(acquisitions == 1 && pins == 1 && closed == 1 && copied && !editor.visible());
    CHECK(pinned.pixels == expected.pixels && ::EqualRect(&pinned_source, &region) != FALSE);
    editor.Destroy();
    // Ctrl+T after drawing: the annotation is part of the pinned image.
    open();
    pins = 0;
    SelectTool(editor, editor::ToolId::Rectangle);
    Draw(editor, {-100, -20}, {120, 120});
    {
        std::array<BYTE, 256> control{};
        control[VK_CONTROL] = 0x80;
        ::SetKeyboardState(control.data());
        editor.Keyboard(WM_KEYDOWN, 'T', 0);
        control.fill(0);
        ::SetKeyboardState(control.data());
    }
    CHECK(pins == 1 && closed == 1 && pinned.width == 320 && pinned.height == 220 && pinned.pixels != expected.pixels);
    editor.Destroy();
    // A pin that cannot be made leaves the session and its image in place.
    open();
    pins = 0;
    accept_pin = false;
    ::SendMessageW(::GetDlgItem(editor.hwnd(), 2409), BM_CLICK, 0, 0);
    CHECK(pins == 1 && closed == 0 && editor.visible() && editor.has_image());
    accept_pin = true;
    editor.Destroy();

    // Failed acquisition keeps the provisional frame editable and retryable.
    open();
    allow_capture = false;
    SelectTool(editor, editor::ToolId::Rectangle);
    CHECK(acquisitions == 1 && !editor.has_image() && !workspace.screenshot_fixed());
    allow_capture = true;
    SelectTool(editor, editor::ToolId::Rectangle);
    CHECK(acquisitions == 2 && editor.has_image() && workspace.screenshot_fixed());
    editor.Destroy();

    // Real clipboard contention on the isolated station consumes one attempt.
    open();
    workspace.SetMode(CaptureMode::Record);
    workspace.SetMode(CaptureMode::Screenshot);
    SelectTool(editor, editor::ToolId::Ellipse);
    std::promise<bool> locked;
    auto locked_result = locked.get_future();
    std::promise<void> release;
    auto release_signal = release.get_future();
    std::thread holder([&] {
        HWND owner = ::CreateWindowExW(0, L"STATIC", L"clipboard lock", WS_POPUP, 0, 0, 1, 1,
                                       nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        const bool opened = ::OpenClipboard(owner) != FALSE;
        locked.set_value(opened);
        release_signal.wait();
        if (opened) { ::CloseClipboard(); }
        ::DestroyWindow(owner);
    });
    CHECK(locked_result.get());
    Draw(editor, {-80, 0}, {100, 100});
    // The clipboard is still held when the prepared copy is to be put on it.
    CHECK(PumpUntil([&] { return !editor.exporting(); }));
    CHECK(attempts == 1 && editor.visible() && closed == 0 && editor.revision() == 1);
    release.set_value();
    holder.join();
    Draw(editor, {-70, 10}, {110, 110});
    CHECK(attempts == 1 && editor.revision() == 2 && editor.visible());
    CHECK(editor.CompleteCopy());
    CHECK(PumpUntil([&] { return closed != 0; }) && closed == 1 && !editor.visible());
    editor.Destroy();

    // Enter, explicit Copy and cancellation use their actual text commit rules.
    // With "Hide pointer while typing" on, a typed letter hides the pointer
    // over Easnap's windows; every way out of the text shows it again.
    const auto display_count = [] {
        const int count = ::ShowCursor(TRUE) - 1;
        ::ShowCursor(FALSE);
        return count;
    };
    BOOL vanish = FALSE;
    POINT pointer{};
    const bool hides = ::SystemParametersInfoW(SPI_GETMOUSEVANISH, 0, &vanish, 0) && vanish && ::GetCursorPos(&pointer);
    const int shown_count = display_count();
    for (int completion : {0, 1, 2}) {
        open();
        workspace.SetMode(CaptureMode::Record);
        workspace.SetMode(CaptureMode::Screenshot);
        SelectTool(editor, editor::ToolId::Text);
        editor.ImagePointer(WM_LBUTTONDOWN, {-80, 0});
        editor.Keyboard(WM_CHAR, 'B', 0);
        CHECK(!editor.document().annotations().empty() && attempts == 0);
        CHECK(display_count() == shown_count - (hides ? 1 : 0));
        editor.Keyboard(WM_CHAR, 'C', 0);  // Hidden once, however many letters follow.
        CHECK(display_count() == shown_count - (hides ? 1 : 0));
        if (completion == 0) {
            editor.Keyboard(WM_CHAR, '\r', 0);
            CHECK(editor.visible() && attempts == 0); // Return inserts a paragraph.
            CHECK(editor.CompleteCopy());
        } else if (completion == 1) {
            CHECK(editor.CompleteCopy());
        } else {
            ::SendMessageW(editor.hwnd(), WM_CLOSE, 0, 0);
        }
        CHECK(PumpUntil([&] { return closed != 0; }));
        CHECK(closed == 1 && !editor.visible() && copied == (completion != 2));
        CHECK(attempts == (completion != 2 ? 1 : 0));
        CHECK(display_count() == shown_count);
        editor.Destroy();
    }
    std::printf("Pointer hidden while typing: %s\n", hides ? "checked" : "not applicable here (setting off or no pointer)");

    // Quick save writes into the screenshots folder on a worker. While it
    // runs, Copy, Save and Pin are off and nothing closes the editor; then
    // it closes as an export and leaves no staged file.
    test::TempFolder folder(L"easnap-editor-quick-save");
    CHECK(folder.ok());
    settings.quick_save_images = true;
    settings.image_folder = folder.path();
    settings.last_image_directory.clear();
    open();
    ::SendMessageW(::GetDlgItem(editor.hwnd(), 2405), BM_CLICK, 0, 0);
    CHECK(acquisitions == 1 && editor.exporting() && editor.visible() && closed == 0);
    CHECK(!::IsWindowEnabled(::GetDlgItem(editor.hwnd(), 2404)) && !::IsWindowEnabled(::GetDlgItem(editor.hwnd(), 2405)) &&
          !::IsWindowEnabled(::GetDlgItem(editor.hwnd(), 2409)));
    ::SendMessageW(editor.hwnd(), WM_CLOSE, 0, 0);
    editor.Keyboard(WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(!editor.CompleteCopy() && !editor.CompletePin() && editor.visible() && closed == 0);
    CHECK(PumpUntil([&] { return closed != 0; }) && closed == 1 && copied && !editor.exporting());
    const std::vector<std::wstring> saved = folder.Files(L"Easnap*.png");
    CHECK(saved.size() == 1 && folder.StagedFiles() == 0 && settings.last_image_directory.empty());
    if (saved.size() == 1) {
        platform::BgraImage decoded;
        CHECK(test::DecodeImageFile(folder.File(saved.front().c_str()), decoded));
        CHECK(decoded.width == 320 && decoded.height == 220 && decoded.pixels == expected.pixels);
    }
    editor.Destroy();
}

// Click the existing brush-size controls at 96 DPI with an unwrapped island.
void LockedToolCompletion() {
    const auto monitors = platform::EnumerateMonitors();
    CHECK(!monitors.empty());
    if (monitors.empty()) { return; }
    const auto bounds = monitors.front().bounds;
    const RECT region{bounds.left + 200, bounds.top + 200, bounds.left + 360, bounds.top + 320};
    const POINT point{region.left + 70, region.top + 60};
    capture::DesktopSnapshot snapshot;
    snapshot.virtual_bounds = platform::VirtualScreenBounds();
    app::AppSettings settings;
    for (editor::ToolId tool : {editor::ToolId::Pointer, editor::ToolId::Pen, editor::ToolId::Arrow,
                                editor::ToolId::Rectangle, editor::ToolId::Ellipse, editor::ToolId::Text, editor::ToolId::Mosaic}) {
        int attempts{}, acquisitions{};
        bool copied{};
        editor::ScreenshotEditor* active{};
        ui::OverlayController* host{};
        ui::OverlayController::Callbacks overlay_callbacks;
        overlay_callbacks.uses_annotation_tool = [&] { return active && active->uses_annotation_tool(); };
        overlay_callbacks.on_image_pointer = [&](UINT message, POINT pt) { active->ImagePointer(message, pt); };
        overlay_callbacks.on_screenshot_complete = [&] {
            ++attempts;
            static_cast<void>(active->CompleteCopy());
        };
        ui::OverlayController overlay(overlay_callbacks);
        host = &overlay;
        editor::ScreenshotEditor::Callbacks editor_callbacks;
        editor_callbacks.on_prepare_image = [&] {
            ++acquisitions;
            platform::BgraImage pixels;
            pixels.Reset(160, 120);
            std::fill(pixels.pixels.begin(), pixels.pixels.end(), 0xff4080c0);
            if (!active->SetImage(std::move(pixels))) { return false; }
            host->FixScreenshot();
            return true;
        };
        editor_callbacks.on_closed = [&](bool exported) {
            copied = exported;
            overlay.Hide();
        };
        editor::ScreenshotEditor editor(editor_callbacks);
        active = &editor;
        CHECK(overlay.Show(snapshot, point));
        overlay.selector().SetSelection(region);
        overlay.EnterEditing();
        CHECK(editor.Open(region, &settings, overlay.owner_window()));
        SelectTool(editor, tool);
        CHECK(acquisitions == 1 && overlay.workspace().screenshot_fixed() && !overlay.selector().enabled());
        POINT local = point;
        ::ScreenToClient(overlay.owner_window(), &local);
        const LPARAM location = MAKELPARAM(local.x, local.y);
        const HWND input = overlay.owner_window();
        ::SendMessageW(input, WM_LBUTTONDOWN, 0, location);
        ::SendMessageW(input, WM_LBUTTONUP, 0, location);
        ::SendMessageW(input, WM_LBUTTONDBLCLK, 0, location);
        const LPARAM dragged = MAKELPARAM(local.x + 25, local.y + 15);
        ::SendMessageW(input, WM_MOUSEMOVE, MK_LBUTTON, dragged);
        ::SendMessageW(input, WM_LBUTTONUP, 0, dragged);
        CHECK(attempts == 0 && editor.visible());
        const RECT unchanged = overlay.selector().selection();
        CHECK(::EqualRect(&region, &unchanged));

        std::promise<bool> clipboard_locked;
        std::promise<void> release_clipboard;
        auto released = release_clipboard.get_future();
        std::thread holder;
        if (tool == editor::ToolId::Rectangle) {
            holder = std::thread([&] {
                HWND owner = ::CreateWindowExW(0, L"STATIC", L"clipboard lock", WS_POPUP, 0, 0, 1, 1,
                                               nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
                const bool opened = ::OpenClipboard(owner) != FALSE;
                clipboard_locked.set_value(opened);
                released.wait();
                if (opened) { ::CloseClipboard(); }
                ::DestroyWindow(owner);
            });
            CHECK(clipboard_locked.get_future().get());
        }
        ::SendMessageW(input, WM_LBUTTONDOWN, 0, location);
        ::SendMessageW(input, WM_LBUTTONUP, 0, location);
        CHECK(attempts == 0 && editor.visible());
        const auto expected = editor.Composite(); // Preserve the tool's ordinary first-click behavior.
        ::SendMessageW(input, WM_LBUTTONDBLCLK, 0, location);
        CHECK(attempts == 0);
        ::SendMessageW(input, WM_LBUTTONUP, 0, location);
        CHECK(PumpUntil([&] { return !editor.exporting(); }));
        if (holder.joinable()) {
            CHECK(attempts == 1 && !copied && editor.visible() && overlay.workspace().screenshot_fixed());
            CHECK(editor.Composite().pixels == expected.pixels);
            release_clipboard.set_value();
            holder.join();
            ::SendMessageW(input, WM_LBUTTONDOWN, 0, location);
            ::SendMessageW(input, WM_LBUTTONUP, 0, location);
            ::SendMessageW(input, WM_LBUTTONDBLCLK, 0, location);
            ::SendMessageW(input, WM_LBUTTONUP, 0, location);
            CHECK(PumpUntil([&] { return !editor.exporting(); }));
        }
        CHECK(attempts == (tool == editor::ToolId::Rectangle ? 2 : 1) && copied && !editor.visible());
        CHECK(::IsClipboardFormatAvailable(CF_DIB));
        CHECK(::IsClipboardFormatAvailable(::RegisterClipboardFormatW(L"PNG")));
        if (::OpenClipboard(nullptr)) {
            HGLOBAL dib = ::GetClipboardData(CF_DIB);
            const auto* header = static_cast<const BITMAPINFOHEADER*>(::GlobalLock(dib));
            CHECK(header && header->biWidth == 160 && header->biHeight == 120 && header->biBitCount == 32);  // Bottom-up.
            if (header && header->biWidth == 160 && std::abs(header->biHeight) == 120 && header->biBitCount == 32) {
                const auto* pixels = reinterpret_cast<const uint32_t*>(reinterpret_cast<const BYTE*>(header) + header->biSize);
                for (int y = 0; y < 120; ++y) {
                    const auto* row = pixels + (header->biHeight < 0 ? y : 119 - y) * 160;
                    CHECK(std::equal(row, row + 160, expected.row(y), [](uint32_t a, uint32_t b) {
                        return (a & 0xffffff) == (b & 0xffffff);
                    }));
                }
            }
            if (header) { ::GlobalUnlock(dib); }
            ::CloseClipboard();
        } else {
            CHECK(false);
        }
        editor.Destroy();
        overlay.Destroy();
    }

    // Empty toolbar/info space and the native grip fix the image. Failed
    // acquisition stays retryable, and cancellation still works without pixels.
    for (bool grip : {false, true}) {
        bool capture_allowed = false;
        int acquisitions{};
        editor::ScreenshotEditor* active{};
        editor::ScreenshotEditor::Callbacks callbacks;
        callbacks.on_prepare_image = [&] {
            ++acquisitions;
            if (!capture_allowed) { return false; }
            platform::BgraImage pixels;
            pixels.Reset(160, 120);
            return active->SetImage(std::move(pixels));
        };
        editor::ScreenshotEditor editor(callbacks);
        active = &editor;
        CHECK(editor.Open(region, &settings, nullptr));
        RECT client{};
        ::GetClientRect(editor.hwnd(), &client);
        auto press = [&] {
            ::SendMessageW(editor.hwnd(), grip ? WM_NCLBUTTONDBLCLK : WM_LBUTTONDOWN,
                           grip ? HTCAPTION : 0, MAKELPARAM(client.right - 2, client.bottom - 2));
        };
        press();
        CHECK(acquisitions == 1 && !editor.has_image());
        capture_allowed = true;
        press();
        CHECK(acquisitions == 2 && editor.has_image());
        press();
        CHECK(acquisitions == 2);
        editor.Destroy();
    }
}

void SelectBrush(editor::ScreenshotEditor& editor, int index) {
    SelectTool(editor, editor::ToolId::Mosaic);
    ::SendMessageW(::GetDlgItem(editor.context_hwnd(), 2520), BM_CLICK, 0, 0);
    HWND popup = ::FindWindowW(L"EasnapScreenshotEditor", L"Brush sizes");
    CHECK(popup && (::GetWindowLongPtrW(popup, GWL_STYLE) & WS_VISIBLE));
    HWND button = ::GetDlgItem(popup, 2300 + index);
    CHECK(button && (::GetWindowLongPtrW(button, GWL_STYLE) & WS_VISIBLE));
    ::SendMessageW(button, BM_CLICK, 0, 0);
}

void MosaicAndDirtyRendering() {
    const RECT region{0, 0, 1920, 1080};
    platform::BgraImage source;
    source.Reset(1920, 1080);
    uint32_t noise = 17;
    for (auto& pixel : source.pixels) {
        noise = noise * 1664525u + 1013904223u;
        pixel = 0xff000000u | (noise & 0x00ffffffu);
    }
    editor::ScreenshotEditor* active{};
    HDC live_dc{};
    int repaints{};
    uint64_t damaged_pixels{};
    editor::ScreenshotEditor::Callbacks callbacks;
    callbacks.on_image_invalidated = [&](const RECT& damage) {
        if (live_dc) {
            ++repaints;
            damaged_pixels += static_cast<uint64_t>(platform::RectWidth(damage)) * platform::RectHeight(damage);
            active->RenderImage(live_dc, region, &damage);
        }
    };
    editor::ScreenshotEditor editor(callbacks);
    active = &editor;
    CHECK(editor.Open(region, nullptr, nullptr));
    CHECK(editor.SetImage(source));
    RECT placement{0, 100, 1100, 200};
    ::SendMessageW(editor.hwnd(), WM_DPICHANGED, MAKEWPARAM(96, 96), reinterpret_cast<LPARAM>(&placement));
    // Native size choice uses real production command routing.
    SelectBrush(editor, 0);
    Draw(editor, {250, 250}, {330, 280});
    const auto first = editor.Composite();
    CHECK(first.pixels != source.pixels);
    SelectBrush(editor, 2);
    Draw(editor, {100, 100}, {140, 150}); // Earlier origin + larger brush.
    const auto second = editor.Composite();
    CHECK(second.pixels != first.pixels);
    for (int y = 210; y < 315; ++y) {
        CHECK(std::equal(first.row(y) + 215, first.row(y) + 370, second.row(y) + 215));
    }
    std::array<BYTE, 256> keys{};
    keys[VK_CONTROL] = 0x80;
    ::SetKeyboardState(keys.data());
    editor.Keyboard(WM_KEYDOWN, 'Z', 0);
    CHECK(editor.Composite().pixels == first.pixels);
    editor.Keyboard(WM_KEYDOWN, 'Y', 0);
    CHECK(editor.Composite().pixels == second.pixels);
    keys.fill(0);
    ::SetKeyboardState(keys.data());
    SelectBrush(editor, 0);
    Draw(editor, {250, 250}, {330, 280});
    const auto overlap = editor.Composite();
    CHECK(overlap.pixels != second.pixels); // Overlap still increases redaction.
    for (int y = 60; y < 190; ++y) {
        CHECK(std::equal(second.row(y) + 60, second.row(y) + 185, overlap.row(y) + 60));
    }
    // Ordinary vector edits cannot perturb derived mosaic pixels.
    SelectTool(editor, editor::ToolId::Rectangle);
    Draw(editor, {700, 700}, {800, 800});
    const auto vector_edit = editor.Composite();
    for (int y = 60; y < 315; ++y) {
        CHECK(std::equal(overlap.row(y) + 60, overlap.row(y) + 370, vector_edit.row(y) + 60));
    }
    SelectTool(editor, editor::ToolId::Pen);
    platform::BgraImage incremental;
    incremental.Reset(1920, 1080);
    const auto started = std::chrono::steady_clock::now();
    {
        platform::GdiImageSurface surface(incremental);
        editor.RenderImage(surface.dc(), region);
        live_dc = surface.dc();
        editor.ImagePointer(WM_LBUTTONDOWN, {900, 400});
        for (LONG i = 1; i <= 240; ++i) { editor.ImagePointer(WM_MOUSEMOVE, {900 + i, 400 + i % 12}); }
        live_dc = nullptr;
    }
    const double elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    CHECK(repaints > 200 && damaged_pixels < static_cast<uint64_t>(1920 * 1080) * 10);
    platform::BgraImage full;
    full.Reset(1920, 1080);
    {
        platform::GdiImageSurface surface(full);
        editor.RenderImage(surface.dc(), region);
    }
    CHECK(full.pixels == incremental.pixels); // Partial repaint has no trails or stale pixels.
    editor.ImagePointer(WM_LBUTTONUP, {1140, 400});
    CHECK(editor.Composite().pixels != vector_edit.pixels);
    std::printf("Dirty render: %d updates, %.2f ms, %.1f%% of full-frame pixel work\n", repaints, elapsed_ms,
                100.0 * damaged_pixels / (static_cast<double>(repaints) * 1920 * 1080));
    // Expanding, reversing and shrinking shapes must erase their old preview,
    // including arrow heads, with the same pixels as a full repaint.
    for (int tool : {2, 3, 4}) { // Existing Arrow, Rectangle, Ellipse toolbar slots.
        SelectTool(editor, static_cast<editor::ToolId>(tool));
        {
            platform::GdiImageSurface surface(incremental);
            editor.RenderImage(surface.dc(), region);
            live_dc = surface.dc();
            editor.ImagePointer(WM_LBUTTONDOWN, {600, 400});
            for (POINT point : {POINT{1000, 650}, POINT{350, 250}, POINT{700, 450}}) {
                editor.ImagePointer(WM_MOUSEMOVE, point);
            }
            live_dc = nullptr;
        }
        {
            platform::GdiImageSurface surface(full);
            editor.RenderImage(surface.dc(), region);
        }
        CHECK(full.pixels == incremental.pixels);
        editor.ImagePointer(WM_LBUTTONUP, {700, 450});
    }
    editor.Destroy();
}

constexpr uint64_t kFnvSeed = 14695981039346656037ull;

uint64_t HashPixels(uint64_t hash, const platform::BgraImage& image) {
    hash ^= static_cast<uint64_t>(image.width) << 32 | static_cast<uint32_t>(image.height);
    hash *= 1099511628211ull;
    for (const uint32_t pixel : image.pixels) {
        hash ^= pixel & 0xffffffu;
        hash *= 1099511628211ull;
    }
    return hash;
}

/// What the editor shows on screen for `region`: the preview, with the
/// selection chrome and any stroke in progress.
uint64_t HashPreview(uint64_t hash, editor::ScreenshotEditor& editor, const RECT& region) {
    platform::BgraImage preview;
    preview.Reset(platform::RectWidth(region), platform::RectHeight(region));
    {
        platform::GdiImageSurface surface(preview);
        editor.RenderImage(surface.dc(), region);
    }
    return HashPixels(hash, preview);
}

/// How this machine draws a line of the annotation font at `image_scale`, in
/// both kinds of target the editor draws text into: a WIC bitmap for the
/// export and a GDI device context for the preview. Font versions, ClearType
/// tuning and the display scale all change text pixels, so recorded text
/// pixels are compared only where this matches the machine they came from.
uint64_t TextRenderingFingerprint(float image_scale) {
    auto& graphics = platform::GraphicsEnvironment::Get();
    if (!graphics.EnsureInitialized()) { return 0; }
    const auto format = graphics.CreateTextFormat(16.0f * (96.0f / 72.0f) * image_scale, DWRITE_FONT_WEIGHT_NORMAL);
    if (!format) { return 0; }
    constexpr std::wstring_view kProbe = L"Easnap Ag 0123 Review";
    constexpr int kWidth = 360, kHeight = 80;
    uint32_t scale_bits{};
    std::memcpy(&scale_bits, &image_scale, sizeof(scale_bits));
    uint64_t hash = (kFnvSeed ^ scale_bits) * 1099511628211ull;
    const auto draw = [&](ID2D1RenderTarget* target) {
        platform::ComPtr<ID2D1SolidColorBrush> brush;
        target->CreateSolidColorBrush(D2D1::ColorF(0.1f, 0.2f, 0.3f), &brush);
        if (!brush) { return false; }
        target->BeginDraw();
        target->Clear(D2D1::ColorF(D2D1::ColorF::White));
        target->DrawTextW(kProbe.data(), static_cast<UINT32>(kProbe.size()), format.Get(),
                          D2D1::RectF(4.0f, 4.0f, static_cast<float>(kWidth), static_cast<float>(kHeight)), brush.Get());
        return SUCCEEDED(target->EndDraw());
    };
    platform::ComPtr<IWICBitmap> bitmap;
    platform::ComPtr<ID2D1RenderTarget> wic_target;
    const auto wic_properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    if (FAILED(graphics.wic_factory()->CreateBitmap(kWidth, kHeight, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)) ||
        FAILED(graphics.d2d_factory()->CreateWicBitmapRenderTarget(bitmap.Get(), wic_properties, &wic_target)) ||
        !draw(wic_target.Get())) {
        return 0;
    }
    platform::BgraImage pixels;
    pixels.Reset(kWidth, kHeight);
    if (FAILED(bitmap->CopyPixels(nullptr, static_cast<UINT>(pixels.stride_bytes()),
                                  static_cast<UINT>(pixels.pixels.size() * sizeof(uint32_t)),
                                  reinterpret_cast<BYTE*>(pixels.pixels.data())))) {
        return 0;
    }
    hash = HashPixels(hash, pixels);
    platform::ComPtr<ID2D1DCRenderTarget> dc_target;
    const auto dc_properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
    if (FAILED(graphics.d2d_factory()->CreateDCRenderTarget(&dc_properties, &dc_target))) { return 0; }
    {
        platform::GdiImageSurface surface(pixels);
        const RECT bounds{0, 0, kWidth, kHeight};
        if (FAILED(dc_target->BindDC(surface.dc(), &bounds)) || !draw(dc_target.Get())) { return 0; }
    }
    return HashPixels(hash, pixels);
}

/// The pixels one machine recorded for the text annotations of
/// AnnotationRenderingIsStable, with the text fingerprint of that machine.
struct RecordedTextPixels {
    uint64_t fingerprint;  ///< TextRenderingFingerprint where they were recorded.
    uint64_t composite;    ///< The export of the whole document.
    uint64_t preview;      ///< The previews, each with one annotation selected.
};

/// Every annotation the editor draws, created through its own tools island,
/// property island and text field, must keep its exact pixels: in the export
/// (Composite), in the preview, with the selection chrome around each of them,
/// and while a stroke is still being drawn. Shapes and effects do not depend
/// on the machine and are compared everywhere. Text, tags, the watermark and
/// the rounded spotlight grow with the display scale of the capture and text
/// depends on the installed font, so those are compared where the text
/// fingerprint matches a recorded machine. That comparison is a test entry of
/// its own (`text_half`), skipped where the fingerprint matches no recorded
/// machine. Returns false only when the text half was asked for and could not
/// be compared.
bool AnnotationRenderingIsStable(bool text_half) {
    using editor::ToolId;
    constexpr uint64_t kShapesComposite = 0xe60aaf3809563a85ull;
    constexpr uint64_t kShapesPreview = 0x7b707412e27a8dc6ull;
    // The development machine: Windows 10 22H2, Segoe UI as shipped, 125 %.
    constexpr std::array<RecordedTextPixels, 1> kRecordedText{{
        {0x89eb983036b5b48full, 0x9a8ba84ef153f89cull, 0x5b5bd547ad173794ull},
    }};

    ui::theme::ApplyPreference(app::AppearanceTheme::Light);
    const RECT region{0, 0, 640, 400};
    platform::BgraImage source;
    source.Reset(640, 400);
    uint32_t noise = 91;
    for (int y = 0; y < source.height; ++y) {
        for (int x = 0; x < source.width; ++x) {
            noise = noise * 1664525u + 1013904223u;
            const uint32_t grain = (noise >> 24) & 31u;
            source.row(y)[x] = 0xff000000u | ((x * 255 / 640 + grain) & 255u) << 16 | ((y * 255 / 400 + grain) & 255u) << 8 |
                               (((x + y) * 3 + grain) & 255u);
        }
    }
    editor::ScreenshotEditor editor({});
    CHECK(editor.Open(region, nullptr, nullptr));
    CHECK(editor.SetImage(source));
    // The selection chrome keeps its size on screen; at 96 DPI it is the same
    // on every machine.
    RECT placement{0, 420, 1100, 520};
    ::SendMessageW(editor.hwnd(), WM_DPICHANGED, MAKEWPARAM(96, 96), reinterpret_cast<LPARAM>(&placement));
    const auto option = [&](int id) {
        HWND button = ::GetDlgItem(editor.context_hwnd(), id);
        CHECK(button && (::GetWindowLongPtrW(button, GWL_STYLE) & WS_VISIBLE));
        ::SendMessageW(button, BM_CLICK, 0, 0);
    };
    uint64_t preview = kFnvSeed, text_preview = kFnvSeed;
    uint64_t* stroke_preview = &preview;
    // A stroke through `points`; the preview is also taken before it ends.
    const auto stroke = [&](std::initializer_list<POINT> points) {
        editor.ImagePointer(WM_LBUTTONDOWN, *points.begin());
        for (auto point = points.begin() + 1; point != points.end(); ++point) { editor.ImagePointer(WM_MOUSEMOVE, *point); }
        *stroke_preview = HashPreview(*stroke_preview, editor, region);
        editor.ImagePointer(WM_LBUTTONUP, *(points.end() - 1));
    };
    const auto click = [&](POINT point) {
        editor.ImagePointer(WM_LBUTTONDOWN, point);
        editor.ImagePointer(WM_LBUTTONUP, point);
    };
    const auto count = [&] { return editor.document().annotations().size(); };

    SelectTool(editor, ToolId::Pen);
    option(editor::kColorButtons.Id(1));
    option(editor::kThicknessButtons.Id(2));
    stroke({{20, 30}, {50, 60}, {80, 40}, {110, 80}, {130, 50}});
    SelectTool(editor, ToolId::Arrow);
    option(editor::kColorButtons.Id(2));
    option(editor::kThicknessButtons.Id(1));
    stroke({{150, 90}, {200, 60}, {260, 30}});
    SelectTool(editor, ToolId::Rectangle);
    option(editor::kColorButtons.Id(3));
    option(editor::kThicknessButtons.Id(0));
    stroke({{280, 30}, {370, 100}});
    SelectTool(editor, ToolId::Ellipse);
    option(editor::kColorButtons.Id(4));
    option(editor::kThicknessButtons.Id(2));
    stroke({{390, 30}, {500, 110}});
    SelectTool(editor, ToolId::Line);
    option(editor::kColorButtons.Id(5));
    option(editor::kThicknessButtons.Id(1));
    stroke({{520, 110}, {620, 30}});
    SelectTool(editor, ToolId::Mosaic);
    option(editor::kBlurButton);
    SelectBrush(editor, 1);
    stroke({{30, 170}, {80, 170}, {130, 170}, {180, 170}});
    option(editor::kRegionMethodButton);
    option(editor::kPixelateButton);
    stroke({{220, 140}, {340, 230}});
    SelectTool(editor, ToolId::Spotlight);
    option(editor::kSpotlightRectangleButton);
    stroke({{370, 140}, {470, 230}});
    option(editor::kSpotlightEllipseButton);
    stroke({{500, 140}, {620, 230}});
    CHECK(count() == 9);
    const uint64_t shapes_composite = HashPixels(kFnvSeed, editor.Composite());
    // One point on the outline of each annotation selects it.
    SelectTool(editor, ToolId::Pointer);
    for (POINT point : {POINT{20, 30}, POINT{150, 90}, POINT{325, 30}, POINT{390, 70}, POINT{520, 110},
                        POINT{105, 154}, POINT{280, 140}, POINT{420, 140}, POINT{500, 185}}) {
        click(point);
        preview = HashPreview(preview, editor, region);
    }
    const POINT blank{630, 300};
    click(blank);
    preview = HashPreview(preview, editor, region);
    std::printf("Annotation shapes: composite=%016llx preview=%016llx\n", static_cast<unsigned long long>(shapes_composite),
                static_cast<unsigned long long>(preview));
    if (!text_half) {
        CHECK(shapes_composite == kShapesComposite);
        CHECK(preview == kShapesPreview);
    }

    // Text is typed into the editor's own text field and finished with Ctrl+Enter.
    stroke_preview = &text_preview;
    const auto text = [&](ToolId tool, int mode, int color, POINT at, const wchar_t* typed) {
        SelectTool(editor, ToolId::Pointer);
        click(blank);
        SelectTool(editor, tool);
        if (mode != 0) { option(mode); }
        option(editor::kColorButtons.Id(color));
        const size_t before = count();
        click(at);
        HWND host = ::FindWindowW(L"EasnapScreenshotEditor", L"Edit annotation text");
        HWND edit = host ? ::GetDlgItem(host, editor::kInlineTextEdit) : nullptr;
        CHECK(edit != nullptr);
        if (edit == nullptr) { return; }
        ::SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(typed));
        std::array<BYTE, 256> keys{};
        keys[VK_CONTROL] = 0x80;
        ::SetKeyboardState(keys.data());
        editor.Keyboard(WM_KEYDOWN, VK_RETURN, 0);
        keys.fill(0);
        ::SetKeyboardState(keys.data());
        CHECK(count() == before + 1 && editor.document().annotations().back().text == typed);
    };
    text(ToolId::Text, editor::kTextPlainButton, 6, {20, 260}, L"Plain text");
    text(ToolId::Text, editor::kTextFilledButton, 3, {200, 260}, L"Filled");
    text(ToolId::Text, editor::kTextOutlinedButton, 7, {380, 260}, L"Outlined");
    text(ToolId::Tag, 0, 2, {20, 320}, L"Tag");
    SelectTool(editor, ToolId::Pointer);
    click(blank);
    SelectTool(editor, ToolId::Spotlight);
    option(editor::kSpotlightRoundedButton);
    stroke({{300, 320}, {420, 390}});
    SelectTool(editor, ToolId::Watermark);
    ::SetWindowTextW(::GetDlgItem(editor.context_hwnd(), editor::kWatermarkTextEdit), L"Easnap");
    CHECK(count() == 15 && editor.document().annotations().back().tool == ToolId::Watermark);
    const auto composite = editor.Composite();
    const uint64_t text_composite = HashPixels(kFnvSeed, composite);
    CHECK(text_composite != shapes_composite);
    SelectTool(editor, ToolId::Pointer);
    for (POINT point : {POINT{24, 264}, POINT{204, 264}, POINT{384, 264}, POINT{24, 324}, POINT{300, 355}}) {
        click(point);
        text_preview = HashPreview(text_preview, editor, region);
    }
    click(blank);
    text_preview = HashPreview(text_preview, editor, region);
    const float image_scale = editor.document().annotations().back().style.image_scale;
    const uint64_t fingerprint = TextRenderingFingerprint(image_scale);
    std::printf("Annotation text: scale=%.2f fingerprint=%016llx composite=%016llx preview=%016llx\n", image_scale,
                static_cast<unsigned long long>(fingerprint), static_cast<unsigned long long>(text_composite),
                static_cast<unsigned long long>(text_preview));
    editor.Destroy();
    if (!text_half) { return true; }
    const auto recorded = std::find_if(kRecordedText.begin(), kRecordedText.end(),
                                       [&](const RecordedTextPixels& r) { return r.fingerprint == fingerprint; });
    if (recorded == kRecordedText.end()) {
        std::printf("Annotation text: not compared, this machine draws text differently from the recorded ones\n");
        return false;
    }
    std::printf("Annotation text: compared with the recorded pixels\n");
    CHECK(text_composite == recorded->composite);
    CHECK(text_preview == recorded->preview);
    return true;
}

void RecordingRoundTrip() {
    capture::DesktopSnapshot snapshot;
    snapshot.virtual_bounds = platform::VirtualScreenBounds();
    const auto monitors = platform::EnumerateMonitors();
    CHECK(!monitors.empty());
    if (monitors.empty()) { return; }
    for (const auto& monitor : monitors) {
        capture::MonitorFrame frame;
        frame.desktop_rect = monitor.bounds;
        frame.image.Reset(platform::RectWidth(monitor.bounds), platform::RectHeight(monitor.bounds));
        snapshot.monitors.push_back(std::move(frame));
    }
    ui::OverlayController overlay({});
    const RECT bounds = test::SelectedTestMonitor() ? test::SelectedTestMonitor()->bounds : monitors.front().bounds;
    const POINT center{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
    CHECK(overlay.Show(snapshot, center));
    overlay.SetMode(CaptureMode::Record);
    overlay.EnterEditing();
    int starts{};
    ui::RecordingControls::Callbacks callbacks;
    callbacks.on_start = [&](app::RecordingConfiguration) { ++starts; };
    ui::RecordingControls controls(callbacks);
    app::RecordingConfiguration initial;
    initial.format = media::RecordingFormat::Mp4;
    initial.mp4_audio = media::AudioSource::Both;
    initial.include_cursor = true;
    const RECT region{40, 100, 500, 440};
    CHECK(controls.ShowConfiguring(region, initial, true, overlay.panel_owner_window()));
    HWND panel = controls.hwnd();
    // Activation of either workspace surface must not raise its input/shading
    // planes above the configuration window and intercept its controls.
    const auto panel_on_top = [&] {
        RECT start{};
        ::GetWindowRect(::GetDlgItem(panel, IDOK), &start);
        const POINT hit{(start.left + start.right) / 2, (start.top + start.bottom) / 2};
        HWND target = ::WindowFromPoint(hit);
        return target == panel || ::IsChild(panel, target);
    };
    CHECK(panel_on_top());
    const HWND modes = ::FindWindowW(L"EasnapCaptureModes", nullptr);
    for (HWND activated : {modes, overlay.owner_window()}) {
        ::SetWindowPos(activated, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        ::SetActiveWindow(activated);
        CHECK(panel_on_top());
    }
    ::SetActiveWindow(panel);
    ::SetFocus(::GetDlgItem(panel, IDOK));
    const HWND focus = ::GetFocus();
    const HWND surface = overlay.owner_window();
    CHECK(::SendMessageW(surface, WM_MOUSEACTIVATE, reinterpret_cast<WPARAM>(panel),
                         MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)) == MA_NOACTIVATE);
    POINT local = center;
    ::ScreenToClient(surface, &local);
    for (UINT message : {WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK, WM_LBUTTONUP}) {
        ::SendMessageW(surface, message, 0, MAKELPARAM(local.x, local.y));
        CHECK(::GetActiveWindow() == panel && ::GetFocus() == focus);
    }
    const RECT unchanged = overlay.selector().selection();
    CHECK(::EqualRect(&bounds, &unchanged) && starts == 0 && overlay.workspace().recording_visible());
    ::SendMessageW(::GetDlgItem(panel, 106), BM_CLICK, 0, 0); // Existing GIF radio.
    ::SendMessageW(::GetDlgItem(panel, 109), BM_CLICK, 0, 0); // Existing Low preset.
    controls.Hide();
    CHECK(controls.ShowConfiguring(region, initial, true, overlay.panel_owner_window()));
    CHECK(controls.hwnd() == panel && starts == 0);
    auto selected = controls.configuration();
    CHECK(selected.format == media::RecordingFormat::Gif && selected.gif.preset == app::GifExportPreset::LowSize);
    ::SendMessageW(::GetDlgItem(panel, 105), BM_CLICK, 0, 0);
    selected = controls.configuration();
    CHECK(selected.format == media::RecordingFormat::Mp4);
    CHECK(selected.mp4_audio == media::AudioSource::Both && selected.include_cursor);
    CHECK(::IsWindowVisible(::GetDlgItem(panel, 111)) && ::IsWindowVisible(::GetDlgItem(panel, 112)));
    // Two real toggles must represent every backend route, retaining it through GIF.
    for (const auto expected : {media::AudioSource::Microphone, media::AudioSource::None,
                                media::AudioSource::SystemAudio, media::AudioSource::Both}) {
        const int toggle = expected == media::AudioSource::Microphone || expected == media::AudioSource::SystemAudio ? 111 : 112;
        ::SendMessageW(::GetDlgItem(panel, toggle), BM_CLICK, 0, 0);
        CHECK(controls.configuration().mp4_audio == expected);
        ::SendMessageW(::GetDlgItem(panel, 106), BM_CLICK, 0, 0);
        CHECK(app::EffectiveAudioSource(controls.configuration()) == media::AudioSource::None);
        CHECK(!::IsWindowVisible(::GetDlgItem(panel, 111)) && !::IsWindowVisible(::GetDlgItem(panel, 112)));
        ::SendMessageW(::GetDlgItem(panel, 105), BM_CLICK, 0, 0);
        CHECK(controls.configuration().mp4_audio == expected);
    }
    RECT panel_before{}, panel_after{};
    ::GetWindowRect(panel, &panel_before);
    ::ValidateRect(panel, nullptr);
    ::EnumChildWindows(panel, [](HWND child, LPARAM) -> BOOL {
        ::ValidateRect(child, nullptr); return TRUE; }, 0);
    const RECT moved_region{60, 120, 530, 470};
    // While the frame is dragged the panel neither moves nor repaints.
    for (int i = 0; i < 40; ++i) { controls.SetRegion(i % 2 ? moved_region : region, true); }
    ::GetWindowRect(panel, &panel_after);
    CHECK(::EqualRect(&panel_before, &panel_after) && !::GetUpdateRect(panel, nullptr, FALSE));
    const auto child_damaged = [&] {
        bool damage{};
        ::EnumChildWindows(panel, [](HWND child, LPARAM context) -> BOOL {
            if (::GetUpdateRect(child, nullptr, FALSE)) { *reinterpret_cast<bool*>(context) = true; }
            return TRUE; }, reinterpret_cast<LPARAM>(&damage));
        return damage;
    };
    CHECK(!child_damaged());
    // When the gesture ends the panel follows the frame: it is moved, not
    // laid out or painted again, and the same frame gives the same place.
    controls.SetRegion(moved_region, false);
    ::GetWindowRect(panel, &panel_after);
    CHECK(!::EqualRect(&panel_before, &panel_after));
    CHECK(panel_after.right - panel_after.left == panel_before.right - panel_before.left &&
          panel_after.bottom - panel_after.top == panel_before.bottom - panel_before.top);
    CHECK(!::GetUpdateRect(panel, nullptr, FALSE) && !child_damaged());
    controls.SetRegion(region, false);
    ::GetWindowRect(panel, &panel_after);
    CHECK(::EqualRect(&panel_before, &panel_after) && !::GetUpdateRect(panel, nullptr, FALSE) && !child_damaged());
    MSG outside{nullptr, WM_KEYDOWN, VK_RETURN, 0, 0, {0, 0}};
    CHECK(!controls.ProcessDialogMessage(outside) && starts == 0);
    auto visible_boundaries = [] {
        int count{};
        ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND window, LPARAM context) -> BOOL {
            wchar_t name[64]{}; ::GetClassNameW(window, name, 64);
            if (std::wstring_view(name) == L"EasnapRecordingBoundary" && ::IsWindowVisible(window)) {
                ++*reinterpret_cast<int*>(context);
            }
            return TRUE; }, reinterpret_cast<LPARAM>(&count));
        return count;
    };
    CHECK(visible_boundaries() == 0); // Workspace owns configuration selection chrome.
    controls.RetireWorkspace();
    CHECK(visible_boundaries() == 4); // Live recording restores its existing boundary.
    // The four strips close the corners of the frame they draw.
    RECT strips{LONG_MAX, LONG_MAX, LONG_MIN, LONG_MIN};
    std::vector<RECT> strip_rects;
    ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND window, LPARAM context) -> BOOL {
        wchar_t name[64]{}; ::GetClassNameW(window, name, 64);
        if (std::wstring_view(name) == L"EasnapRecordingBoundary") {
            RECT rect{}; ::GetWindowRect(window, &rect);
            reinterpret_cast<std::vector<RECT>*>(context)->push_back(rect);
        }
        return TRUE; }, reinterpret_cast<LPARAM>(&strip_rects));
    for (const RECT& rect : strip_rects) { ::UnionRect(&strips, &strips, &rect); }
    for (const POINT corner : {POINT{strips.left, strips.top}, POINT{strips.right - 1, strips.top},
                               POINT{strips.left, strips.bottom - 1}, POINT{strips.right - 1, strips.bottom - 1}}) {
        CHECK(std::any_of(strip_rects.begin(), strip_rects.end(), [&](const RECT& rect) { return ::PtInRect(&rect, corner) != FALSE; }));
    }
    // The smaller control bar takes its own place under the frame, centred.
    controls.SetSessionState(app::SessionState::RecordingActive);
    ::GetWindowRect(panel, &panel_after);
    CHECK(panel_after.right - panel_after.left < panel_before.right - panel_before.left);
    CHECK(std::abs((panel_after.left + panel_after.right) - (region.left + region.right)) <= 2);
    controls.SetSessionState(app::SessionState::RecordingConfiguring);
    ::SendMessageW(::GetDlgItem(panel, IDOK), BM_CLICK, 0, 0);
    CHECK(starts == 1); // Only the real Start command invokes the recording callback.
    controls.Destroy();
    overlay.Destroy();
}
// Optional live-desktop benchmark. Uses the production input, editor and native
// paint paths; no sleeps, simulated work, capture backend or clipboard changes.
// Timing is reported, never used as a machine-dependent correctness threshold.
void FramePerformance() {
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto monitors = platform::EnumerateMonitors();
    CHECK(!monitors.empty());
    if (monitors.empty()) { return; }
    capture::DesktopSnapshot snapshot;
    snapshot.virtual_bounds = platform::VirtualScreenBounds();
    for (const auto& monitor : monitors) {
        capture::MonitorFrame frame;
        frame.desktop_rect = monitor.bounds;
        frame.image.Reset(platform::RectWidth(monitor.bounds), platform::RectHeight(monitor.bounds));
        snapshot.monitors.push_back(std::move(frame));
    }
    const RECT bounds = test::SelectedTestMonitor() ? test::SelectedTestMonitor()->bounds : monitors.front().bounds;
    const LONG width = platform::RectWidth(bounds), height = platform::RectHeight(bounds);
    const RECT initial{bounds.left + width / 4, bounds.top + height / 3,
                       bounds.left + width * 3 / 4, bounds.top + height * 2 / 3};
    const POINT center{(initial.left + initial.right) / 2, (initial.top + initial.bottom) / 2};
    app::AppSettings settings;
    editor::ScreenshotEditor editor({});
    ui::RecordingControls controls({});
    ui::OverlayController::Callbacks callbacks;
    int region_changes{};
    ui::OverlayController* active_overlay{};
    bool first_open = true;
    double first_editor_open_ms{};
    callbacks.on_editing_changed = [&](CaptureMode mode, const RECT& region) {
        if (!first_open || mode != CaptureMode::Screenshot) { return; }
        const auto started = std::chrono::steady_clock::now();
        CHECK(editor.Open(region, &settings, active_overlay->owner_window()));
        first_editor_open_ms = std::chrono::duration<double, std::milli>(
                                   std::chrono::steady_clock::now() - started)
                                   .count();
        first_open = false;
    };
    callbacks.on_region_changed = [&](const RECT& region) {
        ++region_changes;
        const bool interacting = active_overlay && active_overlay->selector().interacting();
        editor.SetRegion(region, interacting);
        controls.SetRegion(region, interacting);
    };
    ui::OverlayController overlay(callbacks);
    active_overlay = &overlay;
    const auto show_started = std::chrono::steady_clock::now();
    CHECK(overlay.Show(snapshot, center));
    const double first_overlay_show_ms = std::chrono::duration<double, std::milli>(
                                             std::chrono::steady_clock::now() - show_started)
                                             .count();
    std::vector<HWND> planes;
    ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND window, LPARAM context) -> BOOL {
        wchar_t name[80]{}; ::GetClassNameW(window, name, 80);
        if (std::wstring_view(name) == L"EasnapOverlayDim" ||
            std::wstring_view(name) == L"EasnapOverlayChrome") {
            reinterpret_cast<std::vector<HWND>*>(context)->push_back(window);
        }
        return TRUE; }, reinterpret_cast<LPARAM>(&planes));
    auto paint = [&] {
        for (HWND plane : planes) {
            if (::GetUpdateRect(plane, nullptr, FALSE)) { ::SendMessageW(plane, WM_PAINT, 0, 0); }
        }
        if (editor.visible()) { ::UpdateWindow(editor.hwnd()); }
        if (controls.visible()) {
            ::RedrawWindow(controls.hwnd(), nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
        }
        ::GdiFlush();
    };
    const HWND input = overlay.owner_window();
    auto send = [&](UINT message, POINT point, WPARAM flags = 0) {
        ::ScreenToClient(input, &point);
        ::SendMessageW(input, message, flags, MAKELPARAM(point.x, point.y));
    };
    send(WM_LBUTTONDOWN, {initial.left, initial.top});
    const auto drag_started = std::chrono::steady_clock::now();
    send(WM_MOUSEMOVE, {initial.right, initial.bottom}, MK_LBUTTON);
    paint();
    const double first_drag_ms = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - drag_started)
                                     .count();
    const auto release_started = std::chrono::steady_clock::now();
    send(WM_LBUTTONUP, {initial.right, initial.bottom});
    paint();
    ::RedrawWindow(editor.hwnd(), nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
    ::GdiFlush();
    const double first_release_ms = std::chrono::duration<double, std::milli>(
                                        std::chrono::steady_clock::now() - release_started)
                                        .count();
    CHECK(!first_open && editor.visible() && overlay.workspace().screenshot_visible());
    const RECT first_region = overlay.selector().selection();
    CHECK(::EqualRect(&first_region, &initial));
    std::printf("First native selection: overlay %.2f ms, first drag+paint %.2f ms, "
                "release+editor+paint %.2f ms (editor.Open %.2f ms)\n",
                first_overlay_show_ms, first_drag_ms, first_release_ms, first_editor_open_ms);
    paint();
    const DWORD resources = ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS);
    for (bool record : {false, true}) {
        if (record) {
            editor.Hide();
            overlay.SetMode(CaptureMode::Record);
            CHECK(controls.ShowConfiguring(initial, {}, true));
        }
        for (bool resize : {false, true}) {
            overlay.selector().SetSelection(initial);
            overlay.RegionChanged();
            paint();
            const POINT start = resize ? POINT{initial.right, initial.bottom} : center;
            send(WM_LBUTTONDOWN, start);
            std::vector<double> timings;
            uint64_t dirty_pixels{};
            double input_ms{}, paint_ms{};
            const int before_changes = region_changes;
            POINT point{};
            for (int i = 0; i < 160; ++i) {
                const LONG delta = 12 + (i < 80 ? i : 159 - i);
                point = {start.x + delta, start.y + delta / 2};
                const auto begin = std::chrono::steady_clock::now();
                send(WM_MOUSEMOVE, point, MK_LBUTTON);
                const auto input_end = std::chrono::steady_clock::now();
                for (HWND plane : planes) {
                    HRGN damage = ::CreateRectRgn(0, 0, 0, 0);
                    if (::GetUpdateRgn(plane, damage, FALSE) > NULLREGION) {
                        const DWORD bytes = ::GetRegionData(damage, 0, nullptr);
                        std::vector<DWORD> storage((bytes + sizeof(DWORD) - 1) / sizeof(DWORD));
                        auto* data = reinterpret_cast<RGNDATA*>(storage.data());
                        if (::GetRegionData(damage, bytes, data)) {
                            const auto* rects = reinterpret_cast<const RECT*>(data->Buffer);
                            for (DWORD n = 0; n < data->rdh.nCount; ++n) {
                                dirty_pixels += static_cast<uint64_t>(rects[n].right - rects[n].left) *
                                                static_cast<uint64_t>(rects[n].bottom - rects[n].top);
                            }
                        }
                    }
                    ::DeleteObject(damage);
                }
                const auto paint_begin = std::chrono::steady_clock::now();
                paint();
                const auto end = std::chrono::steady_clock::now();
                const double input_time = std::chrono::duration<double, std::milli>(input_end - begin).count();
                const double paint_time = std::chrono::duration<double, std::milli>(end - paint_begin).count();
                input_ms += input_time;
                paint_ms += paint_time;
                timings.push_back(input_time + paint_time);
            }
            if (!record) { CHECK(!::GetUpdateRect(editor.hwnd(), nullptr, FALSE)); }
            send(WM_LBUTTONUP, point);
            if (!record && resize) { CHECK(::GetUpdateRect(editor.hwnd(), nullptr, FALSE)); }
            CHECK(region_changes == before_changes + 160); // 159 distinct positions + gesture completion.
            paint();
            RECT expected = initial;
            if (resize) {
                expected.right += 12;
                expected.bottom += 6;
            } else {
                ::OffsetRect(&expected, 12, 6);
            }
            const RECT actual = overlay.selector().selection();
            CHECK(::EqualRect(&expected, &actual));
            CHECK(!overlay.selector().interacting() && !editor.has_image());
            std::sort(timings.begin(), timings.end());
            std::printf("Frame %s %s: %ldx%ld, 160 updates, input %.2f ms, paint %.2f ms, "
                        "median %.3f ms, p95 %.3f ms, dirty %llu pixels, callbacks %d\n",
                        record ? "Record" : "Screenshot", resize ? "resize" : "move", width, height,
                        input_ms, paint_ms, timings[80], timings[152],
                        static_cast<unsigned long long>(dirty_pixels), region_changes - before_changes);
        }
    }
    // Release coordinates must be applied even without a final WM_MOUSEMOVE.
    // Capture loss must also finish the gesture and flush the duplicate readout.
    controls.Hide();
    overlay.SetMode(CaptureMode::Screenshot);
    editor.Show();
    for (bool cancel : {false, true}) {
        overlay.selector().SetSelection(initial);
        overlay.RegionChanged();
        paint();
        const POINT start{initial.right, initial.bottom};
        send(WM_LBUTTONDOWN, start);
        send(WM_MOUSEMOVE, {start.x + 20, start.y + 10}, MK_LBUTTON);
        CHECK(!::GetUpdateRect(editor.hwnd(), nullptr, FALSE));
        if (cancel) {
            ::ReleaseCapture();
        } else {
            send(WM_LBUTTONUP, {start.x + 23, start.y + 13});
        }
        RECT expected = initial;
        expected.right += cancel ? 20 : 23;
        expected.bottom += cancel ? 10 : 13;
        const RECT actual = overlay.selector().selection(), editor_region = editor.region();
        CHECK(::EqualRect(&expected, &actual) && ::EqualRect(&actual, &editor_region));
        CHECK(!overlay.selector().interacting() && ::GetUpdateRect(editor.hwnd(), nullptr, FALSE));
        paint();
    }
    std::printf("Frame GDI objects: warm %lu, final %lu\n", resources,
                ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS));
    controls.Destroy();
    editor.Destroy();
    overlay.Destroy();
}
// --- Islands around the frame ----------------------------------------------------------
//
/// The watermark field, in an editor whose watermark tool is chosen. Typed
/// past its width the field scrolls and keeps the caret after the last
/// letter. Esc in the field reverts what was typed since it took the focus,
/// every time. After Esc in the editor the sliders, the clear button and the
/// field still act on the image's one watermark instead of adding another.
void WatermarkEditing(editor::ScreenshotEditor& editor) {
    HWND context = editor.context_hwnd();
    HWND field = ::GetDlgItem(context, 2604);
    HWND clear = field ? ::GetDlgItem(field, 2605) : nullptr;
    CHECK(editor.has_image() && field && clear && ::IsWindowVisible(field));
    if (!field || !clear) { return; }
    const auto watermarks = [&] {
        std::vector<const editor::Annotation*> found;
        for (const auto& annotation : editor.document().annotations()) {
            if (annotation.tool == editor::ToolId::Watermark) { found.push_back(&annotation); }
        }
        return found;
    };
    const auto field_text = [&] {
        std::wstring text(static_cast<size_t>(::GetWindowTextLengthW(field)) + 1, L'\0');
        text.resize(static_cast<size_t>(::GetWindowTextW(field, text.data(), static_cast<int>(text.size()))));
        return text;
    };
    const auto type = [&](std::wstring_view text) {
        for (wchar_t letter : text) { ::SendMessageW(field, WM_CHAR, letter, 1); }
    };

    // Wider than the field: the text scrolls, the caret stays after its last
    // letter. The clear button shows while the pointer is over the field, as
    // it is while the user types there.
    ::SetFocus(field);
    ::ShowWindow(clear, SW_SHOWNOACTIVATE);
    bool scrolled = false, caret_after_text = true;
    for (int i = 0; i < 16; ++i) {
        type(L"W");
        const int length = ::GetWindowTextLengthW(field);
        RECT format{};
        ::SendMessageW(field, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&format));
        POINT caret{};
        const bool read = ::GetCaretPos(&caret) != FALSE;
        const LONG first = static_cast<short>(LOWORD(::SendMessageW(field, EM_POSFROMCHAR, 0, 0)));
        const LONG last = static_cast<short>(LOWORD(::SendMessageW(field, EM_POSFROMCHAR, static_cast<WPARAM>(length - 1), 0)));
        scrolled = scrolled || first < format.left;
        if (!read || last >= caret.x || caret.x > format.right || last >= format.right) {
            if (caret_after_text) {
                std::printf("Watermark caret at %d letters: caret=%ld last letter=%ld field=%ld..%ld read=%d\n", length,
                            caret.x, last, format.left, format.right, read ? 1 : 0);
            }
            caret_after_text = false;
        }
    }
    CHECK(scrolled && caret_after_text);
    CHECK(watermarks().size() == 1 && watermarks().front()->text == std::wstring(16, L'W'));

    // Esc in the field (the editor receives it) reverts the typing, and does
    // so again for what is typed after it.
    editor.Keyboard(WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(watermarks().empty() && field_text().empty() && ::GetFocus() == field);
    type(L"Mark");
    CHECK(watermarks().size() == 1 && watermarks().front()->text == L"Mark");
    editor.Keyboard(WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(watermarks().empty() && field_text().empty());
    type(L"Mark");
    ::SetFocus(editor.hwnd());  // Leaving the field keeps what it holds.
    CHECK(watermarks().size() == 1 && watermarks().front()->text == L"Mark");
    ::SetFocus(field);
    type(L"s");
    editor.Keyboard(WM_KEYDOWN, VK_ESCAPE, 0);  // Only what was typed since it took the focus again.
    CHECK(watermarks().size() == 1 && watermarks().front()->text == L"Mark" && field_text() == L"Mark");

    // Esc in the editor leaves the selection; the sliders, the clear button
    // and the field still act on the watermark.
    ::SetFocus(editor.hwnd());
    editor.Keyboard(WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(watermarks().size() == 1 && field_text() == L"Mark");
    for (const auto& [id, value] : {std::pair{2602, 55}, std::pair{2603, 40}}) {
        HWND slider = ::GetDlgItem(context, id);
        CHECK(slider != nullptr);
        ::SendMessageW(slider, TBM_SETPOS, TRUE, value);
        ::SendMessageW(context, WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, 0), reinterpret_cast<LPARAM>(slider));
    }
    CHECK(watermarks().size() == 1 && watermarks().front()->style.opacity == 55.0f && watermarks().front()->style.font_size == 40.0f);
    ::SendMessageW(field, WM_COMMAND, MAKEWPARAM(2605, BN_CLICKED), reinterpret_cast<LPARAM>(clear));
    CHECK(watermarks().size() == 1 && watermarks().front()->text.empty() && field_text().empty());
    type(L"Draft");
    ::SetFocus(editor.hwnd());
    CHECK(watermarks().size() == 1 && watermarks().front()->text == L"Draft" && watermarks().front()->style.opacity == 55.0f);

    // Another tool and back, then the clear button, with the focus in the
    // field and with the button taking it first: either way Esc still
    // reverts what is typed after the clearing, and keeps the clearing.
    for (const bool button_takes_focus : {false, true}) {
        SelectTool(editor, editor::ToolId::Rectangle);
        SelectTool(editor, editor::ToolId::Watermark);
        CHECK(::IsWindowVisible(field) && field_text() == L"Draft");
        ::SetFocus(field);
        ::ShowWindow(clear, SW_SHOWNOACTIVATE);
        if (button_takes_focus) {
            ::SetFocus(clear);
            ::SendMessageW(clear, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2, 2));
            ::SendMessageW(clear, WM_LBUTTONUP, 0, MAKELPARAM(2, 2));
        } else {
            ::SendMessageW(field, WM_COMMAND, MAKEWPARAM(2605, BN_CLICKED), reinterpret_cast<LPARAM>(clear));
        }
        CHECK(watermarks().size() == 1 && watermarks().front()->text.empty() && field_text().empty() && ::GetFocus() == field);
        type(L"Final");
        CHECK(watermarks().size() == 1 && watermarks().front()->text == L"Final");
        editor.Keyboard(WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK(watermarks().size() == 1 && watermarks().front()->text.empty() && field_text().empty());
        type(L"Draft");
        ::SetFocus(editor.hwnd());
        CHECK(watermarks().size() == 1 && watermarks().front()->text == L"Draft");
    }
}

// The mode island, the tools island and the recording panel as production
// windows, wired the way the coordinator wires them: none ever covers
// another, an island is over the frame only when nothing outside has room,
// and the mode island steps aside while the frame is dragged.
void IslandPlacement() {
    const auto monitors = platform::EnumerateMonitors();
    CHECK(!monitors.empty());
    if (monitors.empty()) { return; }
    capture::DesktopSnapshot snapshot;
    snapshot.virtual_bounds = platform::VirtualScreenBounds();
    for (const auto& each : monitors) {
        capture::MonitorFrame frame;
        frame.desktop_rect = each.bounds;
        frame.image.Reset(platform::RectWidth(each.bounds), platform::RectHeight(each.bounds));
        snapshot.monitors.push_back(std::move(frame));
    }
    const platform::MonitorInfo monitor = test::SelectedTestMonitor() ? *test::SelectedTestMonitor() : monitors.front();
    const RECT bounds = monitor.bounds, work = monitor.work_area;
    const LONG width = platform::RectWidth(bounds), height = platform::RectHeight(bounds);
    const LONG gap = ui::theme::Scaled(8, monitor.scale());
    const auto rect_of = [](HWND window) { RECT rect{}; ::GetWindowRect(window, &rect); return rect; };
    const auto overlaps = [](const RECT& a, const RECT& b) { RECT both{}; return ::IntersectRect(&both, &a, &b) != FALSE; };
    const auto same = [](const RECT& a, const RECT& b) { return ::EqualRect(&a, &b) != FALSE; };
    const auto within = [](const RECT& inner, const RECT& outer) {
        return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right && inner.bottom <= outer.bottom;
    };

    app::AppSettings settings;
    ui::OverlayController* active{};
    editor::ScreenshotEditor::Callbacks editor_callbacks;
    editor_callbacks.keep_clear = [&] { return active ? active->mode_island_rect() : RECT{}; };
    editor::ScreenshotEditor* editor_ptr{};
    // As the coordinator does: the first mark acquires the image and fixes the screenshot.
    editor_callbacks.on_prepare_image = [&] {
        platform::BgraImage pixels;
        const RECT region = active->selector().selection();
        pixels.Reset(platform::RectWidth(region), platform::RectHeight(region));
        if (!editor_ptr->SetImage(std::move(pixels))) { return false; }
        active->FixScreenshot();
        return true;
    };
    editor_callbacks.on_feature_used = [&] { if (active) { active->workspace().EditorFeatureUsed(); } };
    editor::ScreenshotEditor editor(editor_callbacks);
    editor_ptr = &editor;
    ui::RecordingControls controls({});
    ui::OverlayController::Callbacks callbacks;
    bool opened = false;
    int mode_moves = 0;
    callbacks.on_editing_changed = [&](CaptureMode mode, const RECT& region) {
        if (mode == CaptureMode::Screenshot && !opened) {
            CHECK(editor.Open(region, &settings, active->owner_window()));
            opened = true;
        }
    };
    callbacks.on_region_changed = [&](const RECT& region) {
        const bool interacting = active->selector().interacting();
        editor.SetRegion(region, interacting);
        controls.SetRegion(region, interacting);
    };
    callbacks.on_frame_interacting = [&](bool value) { editor.SetFrameInteracting(value); };
    callbacks.on_mode_island_moved = [&] { ++mode_moves; editor.SetRegion(active->selector().selection()); };
    ui::OverlayController overlay(callbacks);
    active = &overlay;
    CHECK(overlay.Show(snapshot, POINT{bounds.left + width / 2, bounds.top + height / 2}));

    const HWND modes = ::FindWindowW(L"EasnapCaptureModes", nullptr);
    CHECK(modes != nullptr && ::IsWindowVisible(modes));
    const RECT home = rect_of(modes);
    // Its home is the top centre of the monitor.
    CHECK(home.top == bounds.top && std::abs((home.left + home.right) - (bounds.left + bounds.right)) <= 2);
    CHECK(same(overlay.mode_island_rect(), home));

    const HWND input = overlay.owner_window();
    const auto send = [&](UINT message, POINT point, WPARAM flags = 0) {
        ::ScreenToClient(input, &point);
        ::SendMessageW(input, message, flags, MAKELPARAM(point.x, point.y));
    };
    /// The tools island with the room it keeps below it for its property
    /// island, as one rectangle; a property island that is shown lies inside it.
    const auto tools = [&] {
        RECT group = rect_of(editor.hwnd());
        group.bottom = group.top + editor.island_group_size().cy;
        if (::IsWindowVisible(editor.context_hwnd())) {
            const RECT context = rect_of(editor.context_hwnd());
            RECT both{};
            CHECK(::UnionRect(&both, &group, &context) && ::EqualRect(&both, &group));
        }
        return group;
    };
    /// Where production geometry puts an island of this size for this frame.
    const auto expected = [&](const RECT& frame, const RECT& island, const RECT& area, LONG margin, const RECT& keep_clear) {
        return ui::PlaceIslandForFrame(frame, bounds, area,
                                       SIZE{platform::RectWidth(island), platform::RectHeight(island)}, margin, keep_clear);
    };
    const auto set_frame = [&](const RECT& frame) { overlay.selector().SetSelection(frame); overlay.RegionChanged(); };

    // --- A first frame in the middle: the mode island hides while it is drawn.
    const RECT middle{bounds.left + width / 4, bounds.top + height / 3, bounds.left + width * 3 / 4, bounds.top + height * 2 / 3};
    send(WM_LBUTTONDOWN, {middle.left, middle.top});
    send(WM_MOUSEMOVE, {middle.right, middle.bottom}, MK_LBUTTON);
    CHECK(overlay.selector().interacting() && !::IsWindowVisible(modes));
    send(WM_LBUTTONUP, {middle.right, middle.bottom});
    CHECK(opened && editor.visible() && ::IsWindowVisible(modes) && same(rect_of(modes), home));
    RECT island = tools();
    CHECK(island.top == middle.bottom + gap && !overlaps(island, middle) && !overlaps(island, home) && within(island, work));
    CHECK(std::abs((island.left + island.right) - (middle.left + middle.right)) <= 2);

    // --- Pressing a handle without moving hides both islands; releasing restores them.
    send(WM_LBUTTONDOWN, {middle.right, middle.bottom});
    CHECK(!::IsWindowVisible(modes) && !::IsWindowVisible(editor.hwnd()));
    send(WM_LBUTTONUP, {middle.right, middle.bottom});
    CHECK(::IsWindowVisible(modes) && ::IsWindowVisible(editor.hwnd()) && same(rect_of(modes), home));
    CHECK(same(overlay.selector().selection(), middle) && same(tools(), island));

    // --- Stretched to the full height by its handles: the reported case.
    const POINT bottom_edge{(middle.left + middle.right) / 2, middle.bottom};
    send(WM_LBUTTONDOWN, bottom_edge);
    send(WM_MOUSEMOVE, {bottom_edge.x, bounds.bottom - 1}, MK_LBUTTON);
    CHECK(!::IsWindowVisible(modes) && !::IsWindowVisible(editor.hwnd()));
    send(WM_LBUTTONUP, {bottom_edge.x, bounds.bottom});
    const POINT top_edge{(middle.left + middle.right) / 2, middle.top};
    send(WM_LBUTTONDOWN, top_edge);
    send(WM_MOUSEMOVE, {top_edge.x, bounds.top + 1}, MK_LBUTTON);
    CHECK(!::IsWindowVisible(modes));
    send(WM_LBUTTONUP, {top_edge.x, bounds.top});
    const RECT tall = overlay.selector().selection();
    CHECK(tall.top == bounds.top && tall.bottom == bounds.bottom && tall.left == middle.left && tall.right == middle.right);
    CHECK(::IsWindowVisible(modes) && ::IsWindowVisible(editor.hwnd()) && !editor.has_image());
    CHECK(overlay.workspace().can_switch_mode());  // Nothing was fixed on the way.
    RECT mode = rect_of(modes);
    island = tools();
    CHECK(!overlaps(island, mode) && within(island, work));
    const ui::IslandPlacement tall_place = expected(tall, island, work, gap, mode);
    CHECK(island.left == tall_place.rect.left && island.top == tall_place.rect.top);
    if (tall_place.side == ui::IslandSide::InsideBottom) {
        // No room beside it on this display: over the bottom of the frame, far from the mode island.
        CHECK(overlaps(island, tall) && island.bottom == std::min(tall.bottom, work.bottom) - gap);
    } else {
        CHECK(!overlaps(island, tall));
    }
    // The mode island keeps the top edge whether or not the frame leaves it room.
    CHECK(mode.top == home.top && mode.bottom == home.bottom && (same(mode, home) || !overlaps(mode, tall)));

    // --- A narrow frame of full height at the left edge: the island goes beside it.
    const RECT narrow{bounds.left, bounds.top, bounds.left + width / 10, bounds.bottom};
    set_frame(narrow);
    island = tools();
    mode = rect_of(modes);
    const ui::IslandPlacement narrow_place = expected(narrow, island, work, gap, mode);
    CHECK(island.left == narrow_place.rect.left && island.top == narrow_place.rect.top);
    CHECK(!overlaps(island, mode) && within(island, work));
    if (narrow_place.side == ui::IslandSide::Right) {
        CHECK(island.left == narrow.right + gap && island.bottom == work.bottom && !overlaps(island, narrow));
    }

    // --- The frame takes the mode island's place and leaves room on its left.
    const LONG mode_width = home.right - home.left;
    const RECT covering{bounds.left + mode_width + 3 * gap, bounds.top, bounds.right, bounds.top + height / 2};
    if (covering.left < home.right && covering.left - gap - mode_width >= work.left) {
        set_frame(covering);
        mode = rect_of(modes);
        CHECK(::IsWindowVisible(modes) && mode.top == home.top && mode.right == covering.left - gap && !overlaps(mode, covering));
        CHECK(same(overlay.mode_island_rect(), mode));
        island = tools();
        CHECK(!overlaps(island, mode) && !overlaps(island, covering) && island.top == covering.bottom + gap);
        // The frame leaves: the mode island returns to its home.
        set_frame(middle);
        CHECK(same(rect_of(modes), home));
    } else {
        std::printf("The display is too narrow to move the mode island beside a frame; that case was not exercised.\n");
    }

    // --- The user moves the mode island: that is its home from then on, and the tools island yields.
    set_frame(middle);
    const RECT dropped{home.left - 6 * gap, home.top, home.right - 6 * gap, home.bottom};
    ::SetWindowPos(modes, nullptr, dropped.left, dropped.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    ::SendMessageW(modes, WM_EXITSIZEMOVE, 0, 0);
    CHECK(mode_moves == 1 && same(overlay.mode_island_rect(), dropped) && !overlaps(tools(), dropped));
    RECT nudged = middle;
    ::OffsetRect(&nudged, gap, gap);
    set_frame(nudged);
    CHECK(same(rect_of(modes), dropped));
    ::SetWindowPos(modes, nullptr, home.left, home.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    ::SendMessageW(modes, WM_EXITSIZEMOVE, 0, 0);
    CHECK(mode_moves == 2 && same(rect_of(modes), home));

    // --- Once the screenshot is fixed the mode island takes no room any more.
    set_frame(tall);
    CHECK(!platform::IsEmptyRect(overlay.mode_island_rect()));


    // --- Recording: the panel follows the same rule and follows the frame.
    editor.Hide();
    overlay.SetMode(CaptureMode::Record);
    CHECK(overlay.mode() == CaptureMode::Record);
    RECT available = work;
    available.top = std::max(available.top, home.bottom);  // The strip of the mode island.
    const LONG margin = ui::theme::Scaled(12, monitor.scale());
    set_frame(middle);
    CHECK(controls.ShowConfiguring(middle, {}, true, overlay.panel_owner_window()));
    RECT panel = rect_of(controls.hwnd());
    ui::IslandPlacement panel_place = expected(middle, panel, available, margin, RECT{});
    CHECK(panel.left == panel_place.rect.left && panel.top == panel_place.rect.top);
    CHECK(!overlaps(panel, rect_of(modes)) && within(panel, available));
    // While the frame is dragged the panel stays; at the end of the gesture it follows.
    send(WM_LBUTTONDOWN, {middle.right, middle.bottom});
    send(WM_MOUSEMOVE, {middle.right + 4 * gap, middle.bottom + 4 * gap}, MK_LBUTTON);
    CHECK(same(rect_of(controls.hwnd()), panel) && !::IsWindowVisible(modes));
    send(WM_LBUTTONUP, {middle.right + 4 * gap, middle.bottom + 4 * gap});
    const RECT grown = overlay.selector().selection();
    CHECK(grown.right == middle.right + 4 * gap && grown.bottom == middle.bottom + 4 * gap && ::IsWindowVisible(modes));
    panel = rect_of(controls.hwnd());
    panel_place = expected(grown, panel, available, margin, RECT{});
    CHECK(panel.left == panel_place.rect.left && panel.top == panel_place.rect.top);
    // Full height: beside the frame where the display has room, else over its bottom; never in the strip.
    set_frame(tall);
    panel = rect_of(controls.hwnd());
    panel_place = expected(tall, panel, available, margin, RECT{});
    CHECK(panel.left == panel_place.rect.left && panel.top == panel_place.rect.top);
    CHECK(!overlaps(panel, rect_of(modes)) && within(panel, available) && panel.top >= home.bottom);
    CHECK(panel_place.side == ui::IslandSide::InsideBottom ? overlaps(panel, tall) : !overlaps(panel, tall));
    // A panel the user has moved stays where it was put.
    ::SendMessageW(controls.hwnd(), WM_ENTERSIZEMOVE, 0, 0);
    const RECT placed_by_user{available.left + gap, available.top + gap, available.left + gap + platform::RectWidth(panel),
                              available.top + gap + platform::RectHeight(panel)};
    ::SetWindowPos(controls.hwnd(), nullptr, placed_by_user.left, placed_by_user.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    ::SendMessageW(controls.hwnd(), WM_EXITSIZEMOVE, 0, 0);
    set_frame(middle);
    CHECK(same(rect_of(controls.hwnd()), placed_by_user));

    // --- Choosing a tool fixes the screenshot and shows the property island.
    // The islands already keep room for it: nothing moves, even when the tools
    // island alone would have fitted below the frame and the group does not.
    controls.Destroy();
    editor.Hide();
    overlay.SetMode(CaptureMode::Screenshot);
    editor.Show();
    const LONG bare = platform::RectHeight(rect_of(editor.hwnd()));
    const RECT low{middle.left, middle.top, middle.right, work.bottom - 2 * gap - bare};
    set_frame(low);
    CHECK(!overlay.workspace().screenshot_fixed() && !::IsWindowVisible(editor.context_hwnd()));
    const RECT before = rect_of(editor.hwnd());
    const ui::IslandPlacement low_place = expected(low, tools(), work, gap, rect_of(modes));
    CHECK(before.left == low_place.rect.left && before.top == low_place.rect.top && !overlaps(tools(), low));
    SelectTool(editor, editor::ToolId::Rectangle);
    CHECK(overlay.workspace().screenshot_fixed() && editor.has_image() && ::IsWindowVisible(editor.context_hwnd()));
    CHECK(same(rect_of(editor.hwnd()), before));
    const POINT at{(low.left + low.right) / 2, (low.top + low.bottom) / 2};
    send(WM_LBUTTONDOWN, at, MK_LBUTTON);
    send(WM_MOUSEMOVE, {at.x + 40, at.y + 30}, MK_LBUTTON);
    send(WM_LBUTTONUP, {at.x + 40, at.y + 30});
    CHECK(same(rect_of(editor.hwnd()), before) && within(tools(), work) && !overlaps(tools(), low));
    SelectTool(editor, editor::ToolId::Watermark);
    WatermarkEditing(editor);
    SelectTool(editor, editor::ToolId::Pointer);
    CHECK(same(rect_of(editor.hwnd()), before) && !::IsWindowVisible(editor.context_hwnd()));

    editor.Destroy();
    overlay.Destroy();
}
/// Copying a tall image leaves the editor answering (ADR-031). A probe thread
/// that creates no window, so it shares no input queue with the editor,
/// sends WM_NULL with a 500 ms deadline and times each reply while the PNG
/// is encoded on the export worker. 500 ms keeps a wide margin over the few
/// milliseconds a free UI thread needs, even in a slow virtual machine, and
/// stays far below the seconds a synchronous encode of this image blocked.
/// The composite before the export stays on the UI thread; it is timed and
/// reported, not limited.
void ExportResponsiveness() {
    using Clock = std::chrono::steady_clock;
    constexpr int kWidth = 1920;
    constexpr int kHeight = 12000;
    constexpr UINT kProbeDeadlineMs = 500;
    // Noise does not compress, so the encode lasts long enough to measure.
    platform::BgraImage image;
    image.Reset(kWidth, kHeight);
    uint32_t state = 0x2545F491u;
    for (uint32_t& pixel : image.pixels) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        pixel = 0xff000000u | (state & 0x00ffffffu);
    }
    const auto monitors = platform::EnumerateMonitors();
    CHECK(!monitors.empty());
    if (monitors.empty()) { return; }
    RECT area = monitors.front().work_area;
    ::InflateRect(&area, -40, -40);
    app::AppSettings settings;
    int closed = 0;
    bool exported = false;
    editor::ScreenshotEditor::Callbacks callbacks;
    callbacks.on_closed = [&](bool value) {
        ++closed;
        exported = value;
    };
    editor::ScreenshotEditor editor(callbacks);
    CHECK(editor.OpenDocument(image, area, area.left, &settings, nullptr));
    CHECK(editor.document_mode() && editor.visible());
    const HWND target = editor.hwnd();
    // In Easnap the graphics device and the redacted base exist once the
    // image has been shown; here one composite makes them.
    CHECK(!editor.Composite().empty());

    struct Probe {
        std::atomic<bool> armed{false};
        std::atomic<unsigned> warmup{0};
        std::atomic<unsigned> replies{0};
        std::atomic<unsigned> replies_while_exporting{0};
        std::atomic<unsigned> missed{0};
        std::atomic<ULONGLONG> slowest_ms{0};
        std::atomic<bool> exporting{false};
        std::atomic<bool> done{false};
    } probe;
    const HANDLE stop = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(stop != nullptr);
    const HDESK desktop = ::GetThreadDesktop(::GetCurrentThreadId());
    std::thread prober([&] {
        // On the editor's desktop, without a window and without
        // AttachThreadInput: the deadline of each send holds.
        ::SetThreadDesktop(desktop);
        while (::WaitForSingleObject(stop, 20) == WAIT_TIMEOUT) {
            const bool armed = probe.armed.load();
            DWORD_PTR ignored = 0;
            const ULONGLONG before = ::GetTickCount64();
            const LRESULT replied =
                ::SendMessageTimeoutW(target, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, kProbeDeadlineMs, &ignored);
            const ULONGLONG elapsed = ::GetTickCount64() - before;
            if (!armed) {
                if (replied != 0) { ++probe.warmup; }
                continue;
            }
            if (elapsed > probe.slowest_ms.load()) { probe.slowest_ms.store(elapsed); }
            if (replied == 0) {
                ++probe.missed;
            } else {
                ++probe.replies;
                if (probe.exporting.load()) { ++probe.replies_while_exporting; }
            }
        }
        probe.done.store(true);
    });
    CHECK(PumpUntil([&] { return probe.warmup.load() >= 3; }, 10000));

    const Clock::time_point started = Clock::now();
    CHECK(editor.CompleteCopy());
    const long long composite_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
    CHECK(editor.exporting());
    probe.exporting.store(true);
    probe.armed.store(true);
    bool refusals_checked = false;
    const bool finished = PumpUntil([&] {
        probe.exporting.store(editor.exporting());
        if (!refusals_checked && editor.exporting() && probe.replies_while_exporting.load() >= 3) {
            refusals_checked = true;
            CHECK(::IsHungAppWindow(target) == FALSE);
            // A second Ctrl+C and a close request during the encode are refused.
            std::array<BYTE, 256> keys{};
            keys[VK_CONTROL] = 0x80;
            ::SetKeyboardState(keys.data());
            editor.Keyboard(WM_KEYDOWN, 'C', 0);
            keys.fill(0);
            ::SetKeyboardState(keys.data());
            ::SendMessageW(target, WM_CLOSE, 0, 0);
            CHECK(editor.exporting() && editor.visible() && closed == 0);
            CHECK(!::IsWindowEnabled(::GetDlgItem(target, 2404)) && !::IsWindowEnabled(::GetDlgItem(target, 2405)) &&
                  !::IsWindowEnabled(::GetDlgItem(target, 2409)));
        }
        return closed != 0;
    },
                                    90000);
    const long long total_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
    probe.exporting.store(false);
    // The probe stops while this thread still answers: a send in flight
    // would otherwise wait out its deadline against the join.
    ::SetEvent(stop);
    CHECK(PumpUntil([&] { return probe.done.load(); }, 5000));
    prober.join();
    ::CloseHandle(stop);

    std::printf("MEASURE export_responsiveness: copy of %d x %d on the clipboard after %lld ms (composite and start "
                "on the UI thread %lld ms); %u replies (%u during the export), %u missed, slowest reply %llu ms\n",
                kWidth, kHeight, total_ms, composite_ms, probe.replies.load(), probe.replies_while_exporting.load(),
                probe.missed.load(), probe.slowest_ms.load());
    CHECK(finished && closed == 1 && exported && !editor.visible());
    CHECK(refusals_checked);
    CHECK(probe.missed.load() == 0 && probe.slowest_ms.load() < kProbeDeadlineMs);
    CHECK(probe.replies_while_exporting.load() >= 3);

    // What the clipboard holds: the whole image as a bottom-up 32-bit DIB, and a PNG.
    CHECK(::IsClipboardFormatAvailable(CF_DIB));
    const UINT png_format = ::RegisterClipboardFormatW(L"PNG");
    CHECK(::IsClipboardFormatAvailable(png_format));
    if (::OpenClipboard(nullptr)) {
        HGLOBAL dib = ::GetClipboardData(CF_DIB);
        const auto* header = dib ? static_cast<const BITMAPINFOHEADER*>(::GlobalLock(dib)) : nullptr;
        CHECK(header && header->biWidth == kWidth && header->biHeight == kHeight && header->biBitCount == 32);
        CHECK(dib && ::GlobalSize(dib) >= sizeof(BITMAPINFOHEADER) + static_cast<SIZE_T>(kWidth) * kHeight * 4);
        if (header) { ::GlobalUnlock(dib); }
        HGLOBAL png = ::GetClipboardData(png_format);
        const auto* bytes = png ? static_cast<const BYTE*>(::GlobalLock(png)) : nullptr;
        CHECK(bytes && ::GlobalSize(png) > 8 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G');
        if (bytes) { ::GlobalUnlock(png); }
        ::CloseClipboard();
    } else {
        CHECK(false);
    }
    editor.Destroy();
}
} // namespace

int main(int argc, char** argv) {
    // Assertions name controls by their English text, whatever Windows speaks.
    easnap::strings::SetPreference(easnap::strings::LanguagePreference::English);
    CHECK(::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    if (argc > 1 && std::string_view(argv[1]) == "--islands") {
        ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IslandPlacement();
        platform::GraphicsEnvironment::Get().Shutdown();
        ::CoUninitialize();
        std::printf("Island placement: %d passed, %d failed\n", passed, failed);
        return failed ? 1 : 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--export-responsiveness") {
        std::thread responsiveness([] {
            PrivateDesktop desktop;
            if (!desktop.Open()) {
                std::fprintf(stderr, "Private clipboard desktop creation failed: %lu\n", ::GetLastError());
                ++failed;
                return;
            }
            ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ExportResponsiveness();
            platform::GraphicsEnvironment::Get().Shutdown();
            ::CoUninitialize();
            // The Copied notice closes on its own timer; end it before leaving the desktop.
            ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND window, LPARAM) -> BOOL {
                wchar_t name[64]{};
                ::GetClassNameW(window, name, 64);
                if (std::wstring_view(name) == L"EasnapCaptureCopiedNotice") { ::DestroyWindow(window); }
                return TRUE; }, 0);
        });
        responsiveness.join();
        std::printf("Export responsiveness: %d passed, %d failed\n", passed, failed);
        return failed ? 1 : 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--annotation-text") {
        bool compared = true;
        std::thread text_rendering([&compared] {
            PrivateDesktop desktop;
            if (!desktop.Open()) {
                std::fprintf(stderr, "Private clipboard desktop creation failed: %lu\n", ::GetLastError());
                ++failed;
                return;
            }
            ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            compared = AnnotationRenderingIsStable(true);
            platform::GraphicsEnvironment::Get().Shutdown();
            ::CoUninitialize();
        });
        text_rendering.join();
        std::printf("Annotation text rendering: %d passed, %d failed\n", passed, failed);
        if (failed) { return 1; }
        return compared ? 0 : 77;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--frame-performance") {
        ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        FramePerformance();
        platform::GraphicsEnvironment::Get().Shutdown();
        ::CoUninitialize();
        std::printf("Frame performance: %d passed, %d failed\n", passed, failed);
        return failed ? 1 : 0;
    }
    Policy();
    UndoHistoryIsCapped();
    PointerPolicy();
    RecordingRoundTrip();
    std::thread clipboard_tests([] {
        PrivateDesktop desktop;
        if (!desktop.Open()) {
            std::fprintf(stderr, "Private clipboard desktop creation failed: %lu\n", ::GetLastError());
            ++failed;
            return;
        }
        ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        EditorAndCompletion();
        LockedToolCompletion();
        MosaicAndDirtyRendering();
        AnnotationRenderingIsStable(false);
        platform::GraphicsEnvironment::Get().Shutdown();
        ::CoUninitialize();
        ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND window, LPARAM) -> BOOL {
            wchar_t name[64]{};
            ::GetClassNameW(window, name, 64);
            if (std::wstring_view(name) == L"EasnapCaptureCopiedNotice") { ::DestroyWindow(window); }
            return TRUE; }, 0);
    });
    clipboard_tests.join();
    std::printf("Capture workspace: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
