// Easnap developer tool - a picture of every window, for reviewing a design
// change at a glance.
//
// The production windows are created once per theme and printed into PNG
// contact sheets, <part>-<theme>.png. This is not a test: nothing is compared
// and CTest does not run it. It opens windows, so it runs in the test lab only
// (docs/testing.md).

#include "native_test_monitor.h"

#include "app/recording_workflow.h"
#include "editor/screenshot_editor.h"
#include "platform/bgra_image.h"
#include "platform/graphics_device.h"
#include "platform/image_output.h"
#include "platform/screen_geometry.h"
#include "strings/strings.h"
#include "ui/about_dialog.h"
#include "ui/buttons.h"
#include "ui/capture_workspace.h"
#include "ui/icons.h"
#include "ui/message_dialog.h"
#include "ui/overlay.h"
#include "ui/pinned_images.h"
#include "ui/popup_menu.h"
#include "ui/recording_controls.h"
#include "ui/scrollshot_controls.h"
#include "ui/settings_dialog.h"
#include "ui/tray_menu.h"
#include "ui/trim_window.h"
#include "ui/ui_theme.h"

#include <commctrl.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// The windows have to look as they do in Easnap.exe: common controls v6.
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

using namespace easnap;

constexpr int kExitFailed = 1;
constexpr int kExitUsage = 2;

// Long enough for the island fades and button animations to finish.
constexpr DWORD kSettleMs = 250;
// A dialog that has not been closed by then never will be.
constexpr DWORD kDialogDeadlineMs = 20000;

constexpr int kGifButton = 106;          // Its identifier in ui/recording_controls.cpp.
constexpr int kEditorToolBaseId = 2000;  // ToolId is added to it for a tool button.

constexpr int kSheetGap = 24;

// ---------------------------------------------------------------------------
// Capturing windows and composing sheets
// ---------------------------------------------------------------------------

/// Collects the pictures of one sheet and remembers everything that failed.
class Gallery {
public:
    explicit Gallery(std::wstring folder) : folder_(std::move(folder)) {}

    void Begin(std::string name) {
        name_ = std::move(name);
        shots_.clear();
    }

    void Fail(const char* what) {
        ++failures_;
        std::fprintf(stderr, "FAIL [%s]: %s\n", name_.c_str(), what);
    }

    /// The window's client area, or all of it with `whole` (a menu draws its
    /// border outside the client area).
    std::optional<platform::BgraImage> Print(HWND window, const char* what, bool whole = false) {
        RECT area{};
        if (window == nullptr || ::IsWindowVisible(window) == FALSE ||
            (whole ? ::GetWindowRect(window, &area) : ::GetClientRect(window, &area)) == FALSE ||
            ::IsRectEmpty(&area)) {
            Fail((std::string("window is not shown: ") + what).c_str());
            return std::nullopt;
        }
        platform::BgraImage image;
        image.Reset(area.right - area.left, area.bottom - area.top);
        BOOL printed = FALSE;
        {
            platform::GdiImageSurface surface(image);
            if (surface.valid()) {
                printed = ::PrintWindow(window, surface.dc(), whole ? 0 : PW_CLIENTONLY);
                ::GdiFlush();
            }
        }
        if (printed == FALSE) {
            Fail((std::string("window could not be printed: ") + what).c_str());
            return std::nullopt;
        }
        return image;
    }

    void Capture(HWND window, const char* what, bool whole = false) {
        if (auto image = Print(window, what, whole)) { Add(std::move(*image)); }
    }

    /// GDI leaves alpha at zero; the PNG must be opaque.
    void Add(platform::BgraImage image) {
        for (uint32_t& pixel : image.pixels) { pixel |= 0xff000000u; }
        shots_.push_back(std::move(image));
    }

    /// Lays the pictures out in rows no wider than `row_width` and saves them.
    void Save(int row_width, uint32_t background) {
        if (shots_.empty()) {
            Fail("nothing to save");
            return;
        }
        std::vector<POINT> places;
        int x = kSheetGap, y = kSheetGap, row_height = 0, width = 0;
        for (const platform::BgraImage& shot : shots_) {
            if (x > kSheetGap && x + shot.width > row_width) {
                x = kSheetGap;
                y += row_height + kSheetGap;
                row_height = 0;
            }
            places.push_back({x, y});
            x += shot.width + kSheetGap;
            width = (std::max)(width, x);
            row_height = (std::max)(row_height, shot.height);
        }
        platform::BgraImage sheet;
        sheet.Reset(width, y + row_height + kSheetGap);
        std::fill(sheet.pixels.begin(), sheet.pixels.end(), background);
        for (size_t index = 0; index < shots_.size(); ++index) {
            const platform::BgraImage& shot = shots_[index];
            for (int line = 0; line < shot.height; ++line) {
                std::copy_n(shot.row(line), shot.width, sheet.row(places[index].y + line) + places[index].x);
            }
        }
        Write(sheet);
        shots_.clear();
    }

    void Write(const platform::BgraImage& sheet) {
        const std::wstring path = folder_ + L"\\" + std::wstring(name_.begin(), name_.end()) + L".png";
        if (!platform::SaveImage(sheet, path)) {
            Fail("the PNG could not be written");
            return;
        }
        std::printf("wrote %ls\n", path.c_str());
    }

    [[nodiscard]] int failures() const { return failures_; }

private:
    std::wstring folder_;
    std::string name_;
    std::vector<platform::BgraImage> shots_;
    int failures_{0};
};

/// Dispatches messages for `duration`, so that a window finishes painting.
void Settle(DWORD duration = kSettleMs) {
    const ULONGLONG deadline = ::GetTickCount64() + duration;
    for (ULONGLONG now = ::GetTickCount64(); now < deadline; now = ::GetTickCount64()) {
        ::MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(deadline - now), QS_ALLINPUT);
        MSG message{};
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
    }
}

std::vector<HWND> VisibleThreadWindows(const wchar_t* class_name) {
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

/// While it lives, pictures and closes every dialog or menu of this thread
/// from inside its own message loop. A modal call cannot be left from outside,
/// so one that stays open past the deadline ends the process.
class ModalCloser {
public:
    enum class Kind { Dialog,
                      Menu };

    ModalCloser(Gallery& gallery, Kind kind) {
        state_ = {&gallery, kind, nullptr, 0, ::GetTickCount64(), 0};
        timer_ = ::SetTimer(nullptr, 0, 20, Tick);
        if (timer_ == 0) { gallery.Fail("no timer to close windows with"); }
    }
    ~ModalCloser() {
        if (timer_ != 0) { ::KillTimer(nullptr, timer_); }
    }
    ModalCloser(const ModalCloser&) = delete;
    ModalCloser& operator=(const ModalCloser&) = delete;

    [[nodiscard]] bool armed() const { return timer_ != 0; }
    [[nodiscard]] int closed() const { return state_.pictured; }

private:
    struct State {
        Gallery* gallery;
        Kind kind;
        HWND window;
        ULONGLONG seen;
        ULONGLONG started;
        int pictured;
    };

    static void CALLBACK Tick(HWND, UINT, UINT_PTR, DWORD) {
        const ULONGLONG now = ::GetTickCount64();
        if (now - state_.started > kDialogDeadlineMs) {
            state_.gallery->Fail("a dialog or menu did not close in time");
            std::fflush(nullptr);
            ::ExitProcess(kExitFailed);
        }
        const bool menu = state_.kind == Kind::Menu;
        const std::vector<HWND> windows = VisibleThreadWindows(menu ? L"#32768" : L"#32770");
        if (windows.empty()) { return; }
        if (windows.front() != state_.window) {
            state_.window = windows.front();
            state_.seen = now;
            return;
        }
        if (now - state_.seen < kSettleMs) { return; }
        // Zero marks a window that is already pictured but not yet gone.
        if (state_.seen != 0) {
            state_.gallery->Capture(state_.window, menu ? "menu" : "dialog", menu);
            ++state_.pictured;
            state_.seen = 0;
        }
        if (menu) {
            ::EndMenu();
        } else {
            ::PostMessageW(state_.window, WM_CLOSE, 0, 0);
        }
    }

    inline static State state_{};
    UINT_PTR timer_{0};
};

/// Runs `show`, which returns when its dialog or menu has closed, and pictures
/// what it opened.
template <typename Show>
void CaptureModal(Gallery& gallery, ModalCloser::Kind kind, const char* what, Show show) {
    const ModalCloser closer(gallery, kind);
    if (!closer.armed()) { return; }
    show();
    if (closer.closed() == 0) { gallery.Fail((std::string("not shown: ") + what).c_str()); }
}

/// Something to look at behind a frame, in a pin and under the magnifier:
/// coloured tiles on a light page.
platform::BgraImage Scene(int width, int height) {
    constexpr uint32_t kTiles[]{0xff2f6fdeu, 0xffe8553cu, 0xff38a169u, 0xfff2b134u, 0xff7b5cd6u};
    constexpr int kTile = 48;
    platform::BgraImage image;
    image.Reset(width, height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int column = x / kTile, row = y / kTile;
            const bool tile = (column + row) % 3 == 0 && x % kTile >= 6 && y % kTile >= 6;
            image.row(y)[x] = tile ? kTiles[static_cast<size_t>(column * 2 + row) % ARRAYSIZE(kTiles)] : 0xfff4f5f7u;
        }
    }
    return image;
}

capture::DesktopSnapshot Snapshot() {
    capture::DesktopSnapshot snapshot;
    snapshot.virtual_bounds = platform::VirtualScreenBounds();
    for (const platform::MonitorInfo& each : platform::EnumerateMonitors()) {
        capture::MonitorFrame frame;
        frame.desktop_rect = each.bounds;
        frame.image = Scene(static_cast<int>(platform::RectWidth(each.bounds)),
                            static_cast<int>(platform::RectHeight(each.bounds)));
        snapshot.monitors.push_back(std::move(frame));
    }
    return snapshot;
}

// ---------------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------------

/// Every icon at three sizes, then the icon button at three scales in each
/// state of its material, drawn by the production painters.
void Icons(Gallery& gallery) {
    constexpr int kColumns = 10, kCell = 112, kButtonRows = 120;
    const int count = static_cast<int>(ui::kIconCount) - 1;  // Without Icon::None.
    const ui::theme::Palette& palette = ui::theme::Current();
    platform::BgraImage sheet;
    sheet.Reset(kColumns * kCell, ((count + kColumns - 1) / kColumns) * kCell + kButtonRows);
    {
        platform::GdiImageSurface surface(sheet);
        if (!surface.valid()) {
            gallery.Fail("no surface for the icons");
            return;
        }
        const RECT all{0, 0, sheet.width, sheet.height};
        ui::theme::FillSolid(surface.dc(), all, palette.panel);
        for (int index = 0; index < count; ++index) {
            const int x = (index % kColumns) * kCell, y = (index / kColumns) * kCell;
            const auto icon = static_cast<ui::Icon>(index + 1);
            ui::DrawIcon(surface.dc(), {x + 8, y + 8, x + 80, y + 80}, icon, palette.text);
            ui::DrawIcon(surface.dc(), {x + 84, y + 8, x + 108, y + 32}, icon, palette.text);
            ui::DrawIcon(surface.dc(), {x + 84, y + 40, x + 103, y + 59}, icon, palette.text);
        }
        int x = 10;
        const int y = sheet.height - 100;
        for (const float scale : {1.0f, 1.25f, 1.5f}) {
            // Rest, hover, halfway, flat, halfway down, pressed.
            for (const float depth : {1.0f, 1.25f, 0.5f, 0.0f, -0.5f, -1.0f}) {
                const int edge = ui::theme::Scaled(40, scale);
                ui::ButtonPaintState button;
                button.style.icon = ui::Icon::Pen;
                button.style.icon_only = true;
                button.client = {0, 0, edge, edge};
                button.scale = scale;
                button.depth = depth;
                button.hot = depth > 1.0f;
                button.pressed = depth == -1.0f;
                const HDC memory = ::CreateCompatibleDC(surface.dc());
                const HBITMAP bitmap = ::CreateCompatibleBitmap(surface.dc(), edge, edge);
                const HGDIOBJ previous = ::SelectObject(memory, bitmap);
                ui::PaintButtonFace(memory, button);
                ::BitBlt(surface.dc(), x, y, edge, edge, memory, 0, 0, SRCCOPY);
                ::SelectObject(memory, previous);
                ::DeleteObject(bitmap);
                ::DeleteDC(memory);
                x += edge + 4;
            }
        }
        ::GdiFlush();
    }
    for (uint32_t& pixel : sheet.pixels) { pixel |= 0xff000000u; }
    gallery.Write(sheet);
}

void RecordingIsland(Gallery& gallery, const RECT& region) {
    ui::RecordingControls controls({});
    app::RecordingConfiguration configuration;
    if (!controls.ShowConfiguring(region, configuration, true, nullptr)) {
        gallery.Fail("the recording island did not open");
        return;
    }
    const auto picture = [&](const char* what) {
        Settle();
        gallery.Capture(controls.hwnd(), what);
    };
    picture("recording, MP4");
    ::SendMessageW(::GetDlgItem(controls.hwnd(), kGifButton), BM_CLICK, 0, 0);
    picture("recording, GIF");
    controls.RetireWorkspace();
    controls.SetSessionState(app::SessionState::RecordingActive);
    controls.SetElapsed(7'540'000'000ull);  // 12:34 in 100 ns units.
    picture("recording, active");
    controls.SetSessionState(app::SessionState::RecordingPaused);
    picture("recording, paused");
    controls.SetSessionState(app::SessionState::RecordingFinalizing);
    picture("recording, finishing");
    controls.Destroy();
}

void ScrollshotIsland(Gallery& gallery, const RECT& frame) {
    ui::ScrollshotControls controls({});
    if (!controls.Show(ui::ScrollshotControls::View::Start, frame, nullptr)) {
        gallery.Fail("the scrollshot island did not open");
        return;
    }
    Settle();
    gallery.Capture(controls.hwnd(), "scrollshot, start");
    if (!controls.Show(ui::ScrollshotControls::View::Capture, frame, nullptr)) {
        gallery.Fail("the scrollshot capture view did not open");
    } else {
        controls.SetStatus(strings::Format(IDS_SCROLLSHOT_SIZE, {L"1280", L"4200"}),
                           strings::Get(IDS_SCROLLSHOT_STATUS_SCROLL), false);
        Settle();
        gallery.Capture(controls.hwnd(), "scrollshot, capturing");
    }
    controls.Destroy();
}

void ModeIsland(Gallery& gallery, const platform::MonitorInfo& monitor) {
    ui::OverlayController overlay({});
    if (!overlay.Show(Snapshot(), POINT{monitor.bounds.left + 200, monitor.bounds.top + 200})) {
        gallery.Fail("the capture overlay did not open");
        return;
    }
    Settle();
    const std::vector<HWND> islands = VisibleThreadWindows(L"EasnapCaptureModes");
    gallery.Capture(islands.empty() ? nullptr : islands.front(), "mode island");
    overlay.Destroy();
}

uint32_t Bgra(COLORREF color) {
    return 0xff000000u | (static_cast<uint32_t>(GetRValue(color)) << 16) |
           (static_cast<uint32_t>(GetGValue(color)) << 8) | GetBValue(color);
}

/// The capture frame over the scene, shaded around it as on the screen. The
/// chrome is a window of the whole monitor, transparent where it has the key
/// colour; the picture is the part around the frame.
void CaptureFrame(Gallery& gallery, const ui::OverlayController& overlay, const platform::MonitorInfo& monitor,
                  const char* what) {
    Settle();
    const std::vector<HWND> chromes = VisibleThreadWindows(L"EasnapOverlayChrome");
    const auto on_monitor = std::find_if(chromes.begin(), chromes.end(), [&](HWND window) {
        RECT bounds{};
        return ::GetWindowRect(window, &bounds) != FALSE && ::EqualRect(&bounds, &monitor.bounds) != FALSE;
    });
    const auto chrome = gallery.Print(on_monitor == chromes.end() ? nullptr : *on_monitor, what);
    if (!chrome) { return; }
    const RECT frame = overlay.selector().selection();
    RECT around = frame;
    const int margin = ui::theme::Scaled(48, monitor.scale());
    ::InflateRect(&around, margin, margin);
    around = platform::ClampRectToBounds(around, monitor.bounds);
    const platform::BgraImage scene = Scene(chrome->width, chrome->height);
    const uint32_t key = Bgra(ui::theme::kChromeColorKey);
    platform::BgraImage picture;
    picture.Reset(static_cast<int>(platform::RectWidth(around)), static_cast<int>(platform::RectHeight(around)));
    for (int y = 0; y < picture.height; ++y) {
        for (int x = 0; x < picture.width; ++x) {
            const POINT at{around.left + x, around.top + y};
            const int column = at.x - monitor.bounds.left, row = at.y - monitor.bounds.top;
            const uint32_t drawn = chrome->row(row)[column] | 0xff000000u;
            uint32_t pixel = drawn;
            if (drawn == key) {
                pixel = scene.row(row)[column];
                if (::PtInRect(&frame, at) == FALSE) {
                    // The shade is black (kDim), so blending only darkens.
                    const uint32_t kept = 255u - ui::theme::kDimAlpha;
                    pixel = 0xff000000u | (((pixel >> 16) & 0xffu) * kept / 255u) << 16 |
                            (((pixel >> 8) & 0xffu) * kept / 255u) << 8 | ((pixel & 0xffu) * kept / 255u);
                }
            }
            picture.row(y)[x] = pixel;
        }
    }
    gallery.Add(std::move(picture));
}

/// The magnifier with both colour notations, then the capture frame in the
/// states that draw it differently.
void CaptureSurfaces(Gallery& gallery, const platform::MonitorInfo& monitor) {
    // The corner of a tile, so that the magnifier has an edge to show.
    const POINT pointer{monitor.bounds.left + 390, monitor.bounds.top + 342};
    ui::OverlayController overlay({});
    if (!overlay.Show(Snapshot(), pointer)) {
        gallery.Fail("the capture overlay did not open");
        return;
    }
    overlay.UpdatePointer(pointer);
    const auto magnifier = [&](const char* what) {
        overlay.Invalidate();
        Settle();
        const std::vector<HWND> windows = VisibleThreadWindows(L"EasnapCaptureMagnifier");
        gallery.Capture(windows.empty() ? nullptr : windows.front(), what);
    };
    magnifier("magnifier, RGB");
    overlay.color_readout().OnKeyDown(VK_SHIFT, false, false, false);
    static_cast<void>(overlay.color_readout().OnKeyUp(VK_SHIFT));
    magnifier("magnifier, hex");

    const POINT end{pointer.x + 420, pointer.y + 240};
    overlay.PointerDown(pointer, false, false, ::GetTickCount());
    overlay.PointerMove(end, true);
    overlay.PointerUp(end);
    const RECT dragged = overlay.selector().selection();
    if (platform::RectWidth(dragged) != end.x - pointer.x || platform::RectHeight(dragged) != end.y - pointer.y) {
        gallery.Fail("the drag did not select the frame");
    }
    CaptureFrame(gallery, overlay, monitor, "frame, screenshot");
    overlay.SetMode(ui::CaptureMode::Record);
    if (overlay.mode() != ui::CaptureMode::Record) { gallery.Fail("the frame did not change to recording"); }
    CaptureFrame(gallery, overlay, monitor, "frame, recording");
    overlay.SetMode(ui::CaptureMode::Scrollshot);
    overlay.BeginScrollshotCapture();
    if (overlay.mode() != ui::CaptureMode::Scrollshot) { gallery.Fail("the frame did not change to scrollshot"); }
    CaptureFrame(gallery, overlay, monitor, "frame, scrollshot");
    overlay.StopScrollshotCapture();
    const RECT viewport = overlay.selector().selection();
    overlay.BeginDocumentView(viewport);
    overlay.SetDocumentView(viewport, 0.3f, 0.25f, strings::Format(IDS_DOCUMENT_VIEW_LABEL, {L"1280", L"4200", L"100"}));
    CaptureFrame(gallery, overlay, monitor, "frame, stitched image");
    overlay.Destroy();
}

/// The notices of a finished, failed and running copy or save.
void Notices(Gallery& gallery, const RECT& region) {
    const auto picture = [&](const char* what) {
        const std::vector<HWND> notices = VisibleThreadWindows(L"EasnapCaptureCopiedNotice");
        gallery.Capture(notices.empty() ? nullptr : notices.front(), what);
        for (const HWND notice : notices) { ::DestroyWindow(notice); }
    };
    ui::ShowCaptureCopiedNotice(region);
    picture("notice, copied");
    ui::ShowCaptureSavedNotice(region);
    picture("notice, saved");
    for (const UINT text : {IDS_EDITOR_NOTICE_CLIPBOARD_UNAVAILABLE, IDS_EDITOR_NOTICE_SAVE_FAILED,
                            IDS_EDITOR_NOTICE_PIN_FAILED}) {
        ui::ShowCaptureStatusNotice(region, strings::Get(text));
        picture("notice, failure");
    }
    for (const UINT text : {IDS_SCROLLSHOT_STATUS_COPYING, IDS_SCROLLSHOT_STATUS_SAVING}) {
        // It appears only after a moment.
        const HWND notice = ui::ShowCaptureProgressNotice(region, strings::Get(text));
        const ULONGLONG deadline = ::GetTickCount64() + kDialogDeadlineMs;
        while (notice != nullptr && ::IsWindowVisible(notice) == FALSE && ::GetTickCount64() < deadline) { Settle(20); }
        picture("notice, in progress");
    }
}

/// Two pins, the newer one active, and the menu of a pin.
void Pins(Gallery& gallery, const RECT& region) {
    ui::PinnedImages pins(nullptr);
    RECT source = region;
    for (int index = 0; index < 2; ++index) {
        source.right = source.left + 360;
        source.bottom = source.top + 220;
        if (!pins.Pin(Scene(360, 220), source)) {
            gallery.Fail("a pin did not open");
            return;
        }
        ::OffsetRect(&source, 400, 0);
    }
    Settle();
    const std::vector<HWND> windows = pins.windows();
    // Said to the windows: no window is activated on a private desktop.
    ::SendMessageW(windows.front(), WM_ACTIVATE, WA_INACTIVE, 0);
    ::SendMessageW(windows.back(), WM_ACTIVATE, WA_ACTIVE, 0);
    Settle();
    for (const HWND window : windows) { gallery.Capture(window, "pin"); }
    CaptureModal(gallery, ModalCloser::Kind::Menu, "the menu of a pin", [&] {
        ::SendMessageW(windows.back(), WM_CONTEXTMENU, reinterpret_cast<WPARAM>(windows.back()),
                       MAKELPARAM(region.left + 40, region.top + 40));
    });
    pins.CloseAll();
}

/// The tray menu while idle and while a session runs, and its appearance
/// submenu, which needs the pointer to open from the menu itself.
void Menus(Gallery& gallery) {
    const HWND owner = ::CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                         ::GetModuleHandleW(nullptr), nullptr);
    if (owner == nullptr) {
        gallery.Fail("no window to own the menus");
        return;
    }
    ui::TrayMenuState state;
    state.hotkey_registered = true;
    state.hotkey_text = L"Ctrl + Shift + A";
    state.capture_cursor = true;
    state.appearance_follows_system = true;
    for (const bool idle : {true, false}) {
        state.idle = state.can_open_video = idle;
        CaptureModal(gallery, ModalCloser::Kind::Menu, "the tray menu", [&] { ui::ShowTrayMenu(owner, state); });
    }
    if (const HMENU appearance = ui::CreateAppearanceMenu(true)) {
        CaptureModal(gallery, ModalCloser::Kind::Menu, "the appearance menu", [&] {
            const ui::MenuThemeScope menu_theme(owner, appearance);
            ::TrackPopupMenuEx(appearance, TPM_RETURNCMD | TPM_NONOTIFY, 100, 100, owner, nullptr);
        });
        ::DestroyMenu(appearance);
    } else {
        gallery.Fail("the appearance menu was not created");
    }
    ::DestroyWindow(owner);
}

/// The toolbar island, then the property island of the tools that differ.
void Editor(Gallery& gallery, const RECT& region) {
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
    if (!editor.Open(region, &settings, nullptr)) {
        gallery.Fail("the editor did not open");
        return;
    }
    Settle();
    gallery.Capture(editor.hwnd(), "editor toolbar");
    for (const editor::ToolId tool : {editor::ToolId::Rectangle, editor::ToolId::Text, editor::ToolId::Tag,
                                      editor::ToolId::Mosaic, editor::ToolId::Spotlight, editor::ToolId::Watermark}) {
        const HWND button = ::GetDlgItem(editor.hwnd(), kEditorToolBaseId + static_cast<int>(tool));
        if (button == nullptr) {
            gallery.Fail("an editor tool button is missing");
            continue;
        }
        ::SendMessageW(button, BM_CLICK, 0, 0);
        Settle();
        // The toolbar again where its selected state is worth a second look.
        if (tool == editor::ToolId::Rectangle || tool == editor::ToolId::Mosaic) {
            gallery.Capture(editor.hwnd(), "editor toolbar");
        }
        gallery.Capture(editor.context_hwnd(), "editor properties");
    }
    editor.Destroy();
}

/// The trim window on a file that does not exist: it shows its preview error
/// and starts no preview process. A recording, then an opened video that can
/// only become a GIF, each while editing, exporting and cancelling.
void Trim(Gallery& gallery, const RECT& region) {
    ui::TrimWindow::Source opened_video;
    opened_video.kind = app::TrimSourceKind::External;
    opened_video.file_name = L"tatil.mp4";
    opened_video.mp4_allowed = false;
    for (const ui::TrimWindow::Source& source : {ui::TrimWindow::Source{}, opened_video}) {
        ui::TrimWindow trim({});
        const ModalCloser closer(gallery, ModalCloser::Kind::Dialog);
        if (!closer.armed()) { return; }
        if (!trim.Open(L"easnap-gallery-missing.mp4", region, source)) {
            gallery.Fail("the trim window did not open");
            return;
        }
        Settle();
        gallery.Capture(trim.hwnd(), "trim window");
        if (!source.mp4_allowed) {
            trim.SetStatus(strings::Get(IDS_EXTERNAL_GIF_ONLY_NOTICE));
            Settle();
            gallery.Capture(trim.hwnd(), "trim window, GIF only");
        }
        trim.SetExporting(true);
        Settle(2 * kSettleMs);  // The progress bar waits a moment before it appears.
        trim.SetExportProgress(0.4f);
        Settle();
        gallery.Capture(trim.hwnd(), "trim window, exporting");
        trim.SetExporting(true, true);
        Settle();
        gallery.Capture(trim.hwnd(), "trim window, cancelling");
        if (closer.closed() == 0) { gallery.Fail("not shown: the preview error"); }
        trim.Destroy();
    }
}

void Dialogs(Gallery& gallery) {
    constexpr auto kDialog = ModalCloser::Kind::Dialog;
    CaptureModal(gallery, kDialog, "the settings dialog", [] {
        ui::SettingsDialogModel model;
        model.image_folder = L"D:\\Pictures\\Easnap";
        model.video_folder = L"D:\\Videos";
        static_cast<void>(ui::ShowSettingsDialog(nullptr, model, {}));
    });
    CaptureModal(gallery, kDialog, "the confirmation dialog", [] {
        static_cast<void>(ui::ConfirmDestructive(nullptr, strings::Get(IDS_EDITOR_NOTICE_SAVE_FAILED), L"Easnap",
                                                 strings::Get(IDS_TRIM_DISCARD_BUTTON),
                                                 strings::Get(IDS_DIALOG_CANCEL)));
    });
    // A video that cannot be opened: the shortest and the longest reason.
    for (const UINT reason : {IDS_VIDEO_REFUSED_EXTENSION, IDS_VIDEO_REFUSED_MEDIA_FOUNDATION}) {
        CaptureModal(gallery, kDialog, "the video refusal", [reason] {
            ui::ShowErrorMessage(nullptr, strings::Format(reason, {L"tatil.mp4"}).c_str());
        });
    }
    CaptureModal(gallery, kDialog, "the About dialog", [] {
        ui::ShowAboutDialog(nullptr, [] { return ui::AboutShortcut{L"Ctrl + Shift + A", true}; });
    });
}

// ---------------------------------------------------------------------------
// Command line
// ---------------------------------------------------------------------------

struct Options {
    std::wstring folder;
    std::wstring theme{L"both"};
    std::wstring language{L"tr"};
    std::wstring part{L"all"};
};

void PrintUsage(std::FILE* stream) {
    std::fputs("usage: ui_gallery <outdir> [--theme light|dark|both] [--language tr|en]\n"
               "                  [--part icons|islands|capture|pins|menus|editor|trim|dialogs|all]\n"
               "Defaults: both themes, tr, all parts. Opens windows: run it in the test lab only.\n",
               stream);
}

bool IsOneOf(std::wstring_view value, std::initializer_list<std::wstring_view> allowed) {
    return std::find(allowed.begin(), allowed.end(), value) != allowed.end();
}

/// False for anything the usage text does not name.
bool Parse(int argc, wchar_t** argv, Options& options) {
    for (int index = 1; index < argc; ++index) {
        const std::wstring_view argument = argv[index];
        if (argument.rfind(L"--", 0) != 0) {
            if (argument.empty() || !options.folder.empty()) { return false; }
            options.folder = argument;
            continue;
        }
        if (index + 1 >= argc) { return false; }
        const std::wstring value = argv[++index];
        if (argument == L"--theme" && IsOneOf(value, {L"light", L"dark", L"both"})) {
            options.theme = value;
        } else if (argument == L"--language" && IsOneOf(value, {L"tr", L"en"})) {
            options.language = value;
        } else if (argument == L"--part" &&
                   IsOneOf(value, {L"icons", L"islands", L"capture", L"pins", L"menus", L"editor", L"trim",
                                   L"dialogs", L"all"})) {
            options.part = value;
        } else {
            return false;
        }
    }
    return !options.folder.empty();
}

void DrawSheets(Gallery& gallery, const Options& options, bool dark, const platform::MonitorInfo& monitor) {
    ui::theme::ApplyPreference(dark ? app::AppearanceTheme::Dark : app::AppearanceTheme::Light);
    const std::string suffix = dark ? "-dark" : "-light";
    const uint32_t background = dark ? 0xff707476u : 0xff8a9094u;
    const RECT region{monitor.bounds.left + 300, monitor.bounds.top + 160, monitor.bounds.left + 940,
                      monitor.bounds.top + 520};
    const auto wanted = [&](const wchar_t* part) { return options.part == L"all" || options.part == part; };

    if (wanted(L"icons")) {
        gallery.Begin("icons" + suffix);
        Icons(gallery);
    }
    if (wanted(L"islands")) {
        gallery.Begin("islands" + suffix);
        RecordingIsland(gallery, region);
        ScrollshotIsland(gallery, region);
        ModeIsland(gallery, monitor);
        gallery.Save(1500, background);
    }
    if (wanted(L"capture")) {
        gallery.Begin("capture" + suffix);
        CaptureSurfaces(gallery, monitor);
        Notices(gallery, region);
        gallery.Save(1900, background);
    }
    if (wanted(L"pins")) {
        gallery.Begin("pins" + suffix);
        Pins(gallery, region);
        gallery.Save(1150, background);
    }
    if (wanted(L"menus")) {
        gallery.Begin("menus" + suffix);
        Menus(gallery);
        gallery.Save(1150, background);
    }
    if (wanted(L"editor")) {
        gallery.Begin("editor" + suffix);
        Editor(gallery, region);
        gallery.Save(1150, background);
    }
    if (wanted(L"trim")) {
        gallery.Begin("trim" + suffix);
        Trim(gallery, region);
        gallery.Save(1900, background);
    }
    if (wanted(L"dialogs")) {
        gallery.Begin("dialogs" + suffix);
        Dialogs(gallery);
        gallery.Save(1900, background);
    }
}

int Run(const Options& options) {
    std::error_code error;
    std::filesystem::create_directories(options.folder, error);
    if (error) {
        std::fprintf(stderr, "FAIL: the output folder could not be created (%d)\n", error.value());
        return kExitFailed;
    }
    if (::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) == FALSE) {
        std::fputs("FAIL: per-monitor DPI awareness is unavailable\n", stderr);
        return kExitFailed;
    }
    if (FAILED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        std::fputs("FAIL: COM could not be initialised\n", stderr);
        return kExitFailed;
    }
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_PROGRESS_CLASS};
    ::InitCommonControlsEx(&controls);

    const auto monitors = platform::EnumerateMonitors();
    Gallery gallery(options.folder);
    if (monitors.empty()) {
        gallery.Fail("no monitor");
    } else {
        const platform::MonitorInfo monitor =
            test::SelectedTestMonitor() ? *test::SelectedTestMonitor() : monitors.front();
        std::printf("scale %.2f\n", monitor.scale());
        strings::SetPreference(options.language == L"en" ? strings::LanguagePreference::English
                                                         : strings::LanguagePreference::Turkish);
        if (options.theme != L"dark") { DrawSheets(gallery, options, false, monitor); }
        if (options.theme != L"light") { DrawSheets(gallery, options, true, monitor); }
    }
    platform::GraphicsEnvironment::Get().Shutdown();
    ::CoUninitialize();
    if (gallery.failures() != 0) {
        std::fprintf(stderr, "ui_gallery: %d part(s) failed\n", gallery.failures());
        return kExitFailed;
    }
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    // Answered before anything that would create a window or a COM object.
    if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
        PrintUsage(stdout);
        return 0;
    }
    Options options;
    if (!Parse(argc, argv, options)) {
        PrintUsage(stderr);
        return kExitUsage;
    }
    try {
        return Run(options);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return kExitFailed;
    }
}
