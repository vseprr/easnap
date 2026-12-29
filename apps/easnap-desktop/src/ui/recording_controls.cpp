#include "ui/recording_controls.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <utility>

#include "platform/paint_buffer.h"
#include "platform/platform_utils.h"
#include "platform/screen_geometry.h"
#include "platform/window_class.h"
#include "strings/strings.h"
#include "ui/buttons.h"
#include "ui/capture_exclusion.h"
#include "ui/control_ids.h"
#include "ui/form_controls.h"
#include "ui/icons.h"
#include "ui/island_layout.h"
#include "ui/native_window.h"
#include "ui/popup_menu.h"
#include "ui/tooltip.h"
#include "ui/ui_theme.h"
#include <windowsx.h>
#include <commctrl.h>

namespace easnap::ui {
namespace {

constexpr wchar_t kPanelClassName[] = L"EasnapRecordingControls";
constexpr wchar_t kBoundaryClassName[] = L"EasnapRecordingBoundary";
constexpr UINT kStatusTimerIntervalMs = 250;

// Metrics in device-independent pixels.
constexpr int kPanelWidth = 390;
constexpr int kActivePanelWidth = 310;
constexpr int kNarrowPanelWidth = 340;  // Below this, the options take one column.
constexpr int kPanelInset = 16;         // Panel edge to the buttons.
/// Text starts where the button faces do.
constexpr int kPanelTextInset = kPanelInset + static_cast<int>(theme::kButtonFaceInset);
constexpr int kOptionRow = 48;      // From one row of buttons to the next.
constexpr int kCancelWidth = 92;
constexpr int kStopWidth = 80;      // What the English caption needs.
constexpr int kActiveRowTop = 10;   // The one row shown while recording.
constexpr int kStatusInset = 36;    // Panel edge to the text shown while saving.
constexpr int kBoundaryThickness = 3;

constexpr DWORD kPanelStyle = WS_POPUP | WS_CLIPCHILDREN;

/// The recording panel's buttons, indexes into kRecordingButtons. The panel
/// creates them in a fixed order among its labels (CreatePanelControls).
enum RecordingButton : size_t {
    kStartButton,
    kAppearanceButton,
    kFormatMp4Button,
    kFormatGifButton,
    kSystemAudioButton,
    kMicrophoneButton,
    kGifHighQualityButton,
    kGifLowSizeButton,
    kIncludeCursorButton,
    kCancelButton,
    kPauseResumeButton,
    kStopButton,
    kRecordingButtonCount
};
/// One row per button of the recording panel. Only Appearance has a tooltip;
/// Pause/Resume shows Play and "Resume" while the recording is paused.
constexpr std::array<StyledButtonRow, kRecordingButtonCount> kRecordingButtons{{
    {IDOK, WS_TABSTOP | WS_GROUP | BS_DEFPUSHBUTTON, IDS_SESSION_RECORD_START, {Icon::Record, ButtonRole::Primary}},
    {kRecordingAppearance, WS_TABSTOP | BS_PUSHBUTTON, IDS_SESSION_RECORD_APPEARANCE, {Icon::Appearance, ButtonRole::Standard, true}, IDS_SESSION_RECORD_APPEARANCE_TOOLTIP},
    {kRecordingFormatMp4, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE, IDS_SESSION_RECORD_FORMAT_MP4},
    {kRecordingFormatGif, WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE, IDS_SESSION_RECORD_FORMAT_GIF},
    {kRecordingAudioSystem, WS_TABSTOP | WS_GROUP | BS_AUTOCHECKBOX | BS_PUSHLIKE, IDS_SESSION_RECORD_SYSTEM_AUDIO, {Icon::SystemAudio}},
    {kRecordingAudioMicrophone, WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE, IDS_SESSION_RECORD_MICROPHONE, {Icon::Microphone}},
    {kRecordingGifHighQuality, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE, IDS_SESSION_RECORD_GIF_HIGH_QUALITY},
    {kRecordingGifLowSize, WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE, IDS_SESSION_RECORD_GIF_LOW_SIZE},
    {kRecordingIncludeCursor, WS_TABSTOP | WS_GROUP | BS_AUTOCHECKBOX | BS_PUSHLIKE, IDS_SESSION_RECORD_INCLUDE_CURSOR, {Icon::Cursor}},
    {IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, IDS_DIALOG_CANCEL},
    {kRecordingPauseResume, WS_TABSTOP | BS_CHECKBOX | BS_PUSHLIKE, IDS_SESSION_RECORD_PAUSE, {Icon::Pause, ButtonRole::Standard, true}, 0, Icon::Play, IDS_SESSION_RECORD_RESUME},
    {kRecordingStop, WS_TABSTOP | BS_PUSHBUTTON, IDS_SESSION_RECORD_STOP, {Icon::Stop, ButtonRole::Destructive}},
}};
constexpr DWORD kPanelExStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_CONTROLPARENT;

[[nodiscard]] LONG ClampCoordinate(LONG value, LONG minimum, LONG maximum) noexcept {
    if (maximum < minimum) {
        return minimum;
    }
    return (std::clamp)(value, minimum, maximum);
}

void AdjustPanelRect(RECT& rect, UINT dpi) {
    using AdjustForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const auto adjust_for_dpi = []() -> AdjustForDpiFn {
        HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
        return user32 == nullptr
                   ? nullptr
                   : reinterpret_cast<AdjustForDpiFn>(reinterpret_cast<void*>(
                         ::GetProcAddress(user32, "AdjustWindowRectExForDpi")));
    }();
    if (adjust_for_dpi != nullptr &&
        adjust_for_dpi(&rect, kPanelStyle, FALSE, kPanelExStyle, dpi) != FALSE) {
        return;
    }
    ::AdjustWindowRectEx(&rect, kPanelStyle, FALSE, kPanelExStyle);
}

void SetControlVisible(HWND control, bool visible) {
    if (control != nullptr) {
        ::ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
    }
}

void SetControlFont(HWND control, HFONT font) {
    if (control != nullptr && font != nullptr) {
        ::SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
}

[[nodiscard]] bool ApplyCaptureExclusion(HWND hwnd) {
    return ExcludeFromCapture(hwnd);
}

}  // namespace

class RecordingControls::Window final {
public:
    explicit Window(RecordingControls& owner) : owner_(owner) {}
    ~Window() { Destroy(); }

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    [[nodiscard]] bool Create() {
        if (!EnsureWindowClasses()) {
            return false;
        }

        panel_ = ::CreateWindowExW(
            kPanelExStyle, kPanelClassName, strings::Get(IDS_SESSION_RECORD_PANEL_TITLE), kPanelStyle,
            CW_USEDEFAULT, CW_USEDEFAULT, 1, 1, nullptr, nullptr,
            ::GetModuleHandleW(nullptr), this);
        if (panel_ == nullptr || !CreatePanelControls()) {
            Destroy();
            return false;
        }

        bool excluded = ApplyCaptureExclusion(panel_);
        for (HWND& boundary : boundaries_) {
            boundary = ::CreateWindowExW(
                WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                kBoundaryClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                ::GetModuleHandleW(nullptr), this);
            if (boundary == nullptr) {
                Destroy();
                return false;
            }
            excluded = ApplyCaptureExclusion(boundary) && excluded;
        }
        if (!excluded) {
            platform::LogMessage(
                L"One or more recording UI windows could not be excluded from desktop capture");
        }

        const auto audio = owner_.configuration_.mp4_audio;
        ::SendMessageW(audio_system_, BM_SETCHECK,
                       audio == media::AudioSource::SystemAudio || audio == media::AudioSource::Both ? BST_CHECKED : BST_UNCHECKED, 0);
        ::SendMessageW(audio_microphone_, BM_SETCHECK,
                       audio == media::AudioSource::Microphone || audio == media::AudioSource::Both ? BST_CHECKED : BST_UNCHECKED, 0);
        ::SendMessageW(owner_.configuration_.format == media::RecordingFormat::Gif
                           ? format_gif_
                           : format_mp4_,
                       BM_SETCHECK, BST_CHECKED, 0);
        ::SendMessageW(
            owner_.configuration_.gif.preset ==
                    app::GifExportPreset::LowSize
                ? gif_low_size_
                : gif_high_quality_,
            BM_SETCHECK, BST_CHECKED, 0);
        ::SendMessageW(include_cursor_, BM_SETCHECK,
                       owner_.configuration_.include_cursor ? BST_CHECKED
                                                            : BST_UNCHECKED,
                       0);
        return true;
    }

    [[nodiscard]] app::RecordingConfiguration CurrentConfiguration() const {
        auto configuration = owner_.configuration_;
        if (!panel_) { return configuration; }
        configuration.mp4_audio = SelectedAudioSource();
        configuration.include_cursor = ::SendMessageW(include_cursor_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        return configuration;
    }

    void Destroy() noexcept {
        if (tooltip_ != nullptr) {
            ::DestroyWindow(tooltip_);
            tooltip_ = nullptr;
        }
        if (panel_ != nullptr) {
            ::KillTimer(panel_, kRecordingStatusTimer);
            ::DestroyWindow(panel_);
            panel_ = nullptr;
        }
        for (HWND& boundary : boundaries_) {
            if (boundary != nullptr) {
                ::DestroyWindow(boundary);
                boundary = nullptr;
            }
        }
        if (ui_font_ != nullptr) {
            ::DeleteObject(ui_font_);
            ui_font_ = nullptr;
        }
        if (title_font_ != nullptr) {
            ::DeleteObject(title_font_);
            title_font_ = nullptr;
        }
        if (elapsed_font_ != nullptr) {
            ::DeleteObject(elapsed_font_);
            elapsed_font_ = nullptr;
        }
    }

    void UpdateForState(bool initial_placement = false) {
        if (panel_ == nullptr) {
            return;
        }
        const app::RecordingControlPolicy policy =
            app::RecordingControlsForState(owner_.state_);
        const bool configuring = owner_.state_ == app::SessionState::RecordingConfiguring;
        const bool finalizing = owner_.state_ == app::SessionState::RecordingFinalizing;
        const app::RecordingCapabilities capabilities =
            app::CapabilitiesForRecordingFormat(owner_.configuration_.format);

        const wchar_t* title = strings::Get(IDS_SESSION_RECORD_CONFIGURE_TITLE);
        if (owner_.state_ == app::SessionState::RecordingActive) {
            title = L"Recording";
        } else if (owner_.state_ == app::SessionState::RecordingPaused) {
            title = L"Recording paused";
        } else if (finalizing) {
            title = L"Finalizing recording";
        }
        ::SetWindowTextW(title_, title);
        const StyledButtonRow& pause_resume = kRecordingButtons[kPauseResumeButton];
        ::SetWindowTextW(pause_resume_, strings::Get(RowCaption(pause_resume, policy.can_resume)));
        if (finalizing) {
            ::SetWindowTextW(status_, strings::Get(IDS_SESSION_RECORD_FINISHING));
        }

        SetControlVisible(title_, configuring);
        SetControlVisible(appearance_, configuring);
        SetControlVisible(format_label_, false);
        SetControlVisible(format_mp4_, configuring);
        SetControlVisible(format_gif_, configuring);
        SetControlVisible(gif_quality_label_,
                          configuring && capabilities.shows_gif_quality);
        SetControlVisible(gif_high_quality_,
                          configuring && capabilities.shows_gif_quality);
        SetControlVisible(gif_low_size_,
                          configuring && capabilities.shows_gif_quality);
        SetControlVisible(audio_label_, configuring && capabilities.supports_audio);
        SetControlVisible(audio_system_, configuring && capabilities.supports_audio);
        SetControlVisible(audio_microphone_, configuring && capabilities.supports_audio);
        SetControlVisible(include_cursor_, configuring && capabilities.supports_cursor);
        SetControlVisible(start_, policy.can_start);
        SetControlVisible(cancel_, policy.can_cancel);
        SetControlVisible(elapsed_, !configuring && !finalizing);
        SetControlVisible(status_, finalizing || (configuring && !error_.empty()));
        SetControlVisible(pause_resume_, policy.can_pause || policy.can_resume);
        SetControlVisible(stop_, policy.can_stop);
        ::EnableWindow(start_, policy.can_start);
        ::EnableWindow(cancel_, policy.can_cancel);
        ::EnableWindow(pause_resume_, policy.can_pause || policy.can_resume);
        ::EnableWindow(stop_, policy.can_stop);
        UpdateButtonStyle(pause_resume_, policy.can_resume ? AlternateStyle(pause_resume) : pause_resume.style);
        ::SendMessageW(pause_resume_, BM_SETCHECK, policy.can_resume ? BST_CHECKED : BST_UNCHECKED, 0);
        ::InvalidateRect(elapsed_, nullptr, FALSE);

        ::KillTimer(panel_, kRecordingStatusTimer);
        if (owner_.state_ == app::SessionState::RecordingActive ||
            owner_.state_ == app::SessionState::RecordingPaused || finalizing) {
            ::SetTimer(panel_, kRecordingStatusTimer, kStatusTimerIntervalMs, nullptr);
        }

        Layout(initial_placement, false, initial_placement);
        for (HWND boundary : boundaries_) {
            ::InvalidateRect(boundary, nullptr, FALSE);
        }
        ::InvalidateRect(panel_, nullptr, FALSE);
    }

    void SetError(const std::wstring& message) {
        const bool changed = message != error_;
        error_ = message;
        ::SetWindowTextW(status_, error_.c_str());
        UpdateForState();
        // The message changes the height of the panel; it keeps its side of the frame.
        if (changed) { FollowFrame(); }
    }

    void SetElapsed(uint64_t active_duration_100ns) {
        if (elapsed_ != nullptr &&
            (owner_.state_ == app::SessionState::RecordingActive ||
             owner_.state_ == app::SessionState::RecordingPaused)) {
            const std::wstring text = app::FormatRecordingElapsed(active_duration_100ns);
            if (text != elapsed_text_) {
                elapsed_text_ = text;
                ::SetWindowTextW(elapsed_, text.c_str());
            }
        }
    }

    void Layout(bool initial_placement, bool clamp_to_work_area,
                bool update_boundaries) {
        if (panel_ == nullptr) {
            return;
        }
        RECT current_rect{};
        const bool have_current_rect =
            !initial_placement && ::GetWindowRect(panel_, &current_rect) != FALSE;
        const platform::MonitorInfo monitor = platform::MonitorForRect(
            have_current_rect ? current_rect : owner_.region_);
        const float scale = monitor.scale();
        RECT available = monitor.work_area;
        if (owner_.workspace_hosted_) {
            available.top = (std::max)(available.top,
                                       monitor.bounds.top + theme::Scaled(theme::kModeIslandHeight, scale));
        }
        const bool configuring = owner_.state_ == app::SessionState::RecordingConfiguring;
        const bool active = owner_.state_ == app::SessionState::RecordingActive ||
                            owner_.state_ == app::SessionState::RecordingPaused;
        // "Stop" fits kStopWidth. A longer caption in another language widens the
        // button, and the island with it, instead of being cut.
        const int stop_extra = active ? std::max(0, StopButtonWidthDip(scale) - kStopWidth) : 0;
        const int desired_width = theme::ScaledInt((active ? kActivePanelWidth : kPanelWidth) + stop_extra, scale);
        const int client_width = std::min(desired_width, static_cast<int>(available.right - available.left));
        const bool narrow = client_width < theme::ScaledInt(kNarrowPanelWidth, scale);
        const int client_height_dip = configuring ? (narrow ? 308 : 268) + (error_.empty() ? 0 : 60) : 60;
        const int client_height = theme::ScaledInt(client_height_dip, scale);
        RECT outer{0, 0, client_width, client_height};
        AdjustPanelRect(outer, monitor.dpi);
        const int outer_width = static_cast<int>(outer.right - outer.left);
        const int outer_height = static_cast<int>(outer.bottom - outer.top);
        const LONG margin = theme::ScaledInt(theme::kIslandMargin, scale);

        LONG x = have_current_rect ? current_rect.left : owner_.region_.left;
        LONG y = have_current_rect ? current_rect.top : owner_.region_.top;
        if (initial_placement) {
            // The rule every island follows: outside the frame while anything
            // outside has room, else over its bottom (ui/island_layout.h). The
            // strip of the mode island is not part of `available`.
            const RECT placed = PlaceIslandForFrame(owner_.region_, monitor.bounds, available,
                                                    SIZE{outer_width, outer_height}, margin, RECT{})
                                    .rect;
            x = placed.left;
            y = placed.top;
            user_positioned_ = false;
        } else if (have_current_rect && (platform::RectWidth(current_rect) != outer_width ||
                                         platform::RectHeight(current_rect) != outer_height)) {
            // The control bar of a recording is smaller than the options it
            // replaces: it is placed for its own size, or stays centred where
            // the user put the panel.
            const bool beside_frame = platform::MonitorForRect(owner_.region_).handle == monitor.handle;
            if (!user_positioned_ && beside_frame) {
                const RECT placed = PlaceIslandForFrame(owner_.region_, monitor.bounds, available,
                                                        SIZE{outer_width, outer_height}, margin, RECT{})
                                        .rect;
                x = placed.left;
                y = placed.top;
            } else {
                x += (static_cast<LONG>(platform::RectWidth(current_rect)) - outer_width) / 2;
            }
            x = ClampCoordinate(x, monitor.work_area.left, monitor.work_area.right - outer_width);
            y = ClampCoordinate(y, monitor.work_area.top, monitor.work_area.bottom - outer_height);
        } else if (clamp_to_work_area) {
            x = ClampCoordinate(x, monitor.work_area.left,
                                monitor.work_area.right - outer_width);
            y = ClampCoordinate(y, monitor.work_area.top,
                                monitor.work_area.bottom - outer_height);
        }

        const UINT position_flags =
            SWP_NOACTIVATE | (initial_placement ? 0 : SWP_NOZORDER) |
            (owner_.visible_ ? SWP_SHOWWINDOW : 0);
        if (owner_.workspace_hosted_) {
            x = ClampCoordinate(x, available.left, available.right - outer_width);
            y = ClampCoordinate(y, available.top, available.bottom - outer_height);
        }
        ::SetWindowPos(panel_, initial_placement ? HWND_TOPMOST : nullptr, x, y,
                       outer_width, outer_height, position_flags);
        RoundWindow(panel_);
        LayoutPanelControls(scale, client_width, client_height);
        if (update_boundaries) {
            LayoutBoundaries(scale);
        }
        if (initial_placement || clamp_to_work_area) {
            RebuildFonts(scale);
        }
    }

    /// The frame was moved or resized while recording is being configured.
    /// The panel follows it by the same rule, unless the user has put the
    /// panel somewhere: then it stays there.
    void FollowFrame() {
        if (panel_ == nullptr || user_positioned_ || !owner_.workspace_hosted_ || owner_.frame_interacting_ ||
            owner_.state_ != app::SessionState::RecordingConfiguring) {
            return;
        }
        RECT current{};
        if (::GetWindowRect(panel_, &current) == FALSE) { return; }
        const platform::MonitorInfo monitor = platform::MonitorForRect(owner_.region_);
        RECT available = monitor.work_area;
        available.top = (std::max)(available.top, monitor.bounds.top +
                                                      theme::Scaled(theme::kModeIslandHeight, monitor.scale()));
        const RECT placed = PlaceIslandForFrame(
                                owner_.region_, monitor.bounds, available,
                                SIZE{platform::RectWidth(current), platform::RectHeight(current)}, theme::ScaledInt(theme::kIslandMargin, monitor.scale()), RECT{})
                                .rect;
        if (placed.left != current.left || placed.top != current.top) {
            ::SetWindowPos(panel_, nullptr, placed.left, placed.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    void Activate() const {
        if (panel_ == nullptr) {
            return;
        }
        ::ShowWindow(panel_, SW_SHOWNORMAL);
        ::SetWindowPos(panel_, HWND_TOPMOST, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        ::SetForegroundWindow(panel_);
        if (owner_.state_ == app::SessionState::RecordingConfiguring) {
            ::SetFocus(start_);
        } else if (owner_.state_ == app::SessionState::RecordingActive ||
                   owner_.state_ == app::SessionState::RecordingPaused) {
            ::SetFocus(pause_resume_);
        }
    }

    void Hide() const noexcept {
        if (panel_ != nullptr) {
            ::KillTimer(panel_, kRecordingStatusTimer);
            ::ShowWindow(panel_, SW_HIDE);
        }
        for (HWND boundary : boundaries_) {
            if (boundary != nullptr) {
                ::ShowWindow(boundary, SW_HIDE);
            }
        }
    }

    [[nodiscard]] bool ProcessDialogMessage(MSG& message) const {
        return panel_ != nullptr && owner_.visible_ &&
               (message.hwnd == panel_ || ::IsChild(panel_, message.hwnd)) &&
               (ConsumePopupInput(message.message, message.wParam) ||
                ActivateFocusedButton(message, panel_) || ::IsDialogMessageW(panel_, &message) != FALSE);
    }

    [[nodiscard]] HWND hwnd() const noexcept { return panel_; }

private:
    [[nodiscard]] static bool EnsureWindowClasses() {
        static const bool registered = [] {
            WNDCLASSEXW panel_class{};
            panel_class.style = CS_HREDRAW | CS_VREDRAW;
            panel_class.lpfnWndProc = platform::BoundWindowProc<Window, &Window::HandlePanelMessage>;
            panel_class.hInstance = ::GetModuleHandleW(nullptr);
            panel_class.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
            panel_class.hbrBackground = nullptr;
            panel_class.lpszClassName = kPanelClassName;
            if (!platform::RegisterWindowClass(panel_class)) { return false; }

            WNDCLASSEXW boundary_class{};
            boundary_class.style = CS_HREDRAW | CS_VREDRAW;
            boundary_class.lpfnWndProc = platform::BoundWindowProc<Window, &Window::HandleBoundaryMessage>;
            boundary_class.hInstance = ::GetModuleHandleW(nullptr);
            // These windows are visual-only. Leaving their class cursor unset
            // prevents a transparent boundary from briefly replacing the
            // underlying application's cursor during composition updates.
            boundary_class.hCursor = nullptr;
            boundary_class.lpszClassName = kBoundaryClassName;
            return platform::RegisterWindowClass(boundary_class);
        }();
        return registered;
    }

    LRESULT HandlePanelMessage(HWND hwnd, UINT message, WPARAM wparam,
                               LPARAM lparam) {
        if (ConsumePopupInput(message, wparam)) { return 0; }
        switch (message) {
            case WM_NCDESTROY:
                // Destroying an owner also destroys its owned HWNDs. The C++
                // view can survive until deferred cleanup; never retain handles
                // to the panel or its already-destroyed controls in that gap.
                panel_ = nullptr;
                owner_.visible_ = false;
                for (HWND* control : {&title_, &elapsed_, &status_, &format_label_,
                                      &format_mp4_, &format_gif_, &gif_quality_label_, &gif_high_quality_,
                                      &gif_low_size_, &audio_label_, &appearance_, &tooltip_, &audio_system_,
                                      &audio_microphone_, &include_cursor_, &start_, &cancel_, &pause_resume_, &stop_}) {
                    *control = nullptr;
                }
                for (HWND boundary : boundaries_)
                    if (boundary) { ::ShowWindow(boundary, SW_HIDE); }
                platform::UnbindWindowOwner(hwnd);
                break;
            case theme::kChangedMessage:
                ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
                for (HWND boundary : boundaries_) { ::InvalidateRect(boundary, nullptr, FALSE); }
                return 0;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT:
            case WM_PRINTCLIENT: {
                PAINTSTRUCT ps{};
                HDC dc = message == WM_PAINT ? ::BeginPaint(hwnd, &ps) : reinterpret_cast<HDC>(wparam);
                RECT client{};
                ::GetClientRect(hwnd, &client);
                const float scale = ::GetDpiForWindow(hwnd) / 96.0f;
                platform::PaintBuffer buffer(dc, client);
                dc = buffer.dc();
                theme::DrawPanel(dc, client, scale);
                if (owner_.state_ != app::SessionState::RecordingConfiguring) {
                    theme::DrawGrip(dc, {0, 0, theme::Scaled(theme::kPanelGripWidth, scale), client.bottom}, scale);
                }
                buffer.Present();
                if (message == WM_PAINT) { ::EndPaint(hwnd, &ps); }
                return 0;
            }
            case WM_NCHITTEST: {
                POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                ::ScreenToClient(hwnd, &point);
                const HWND child = ::ChildWindowFromPointEx(hwnd, point, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
                // Informational labels and every unused part of an island can
                // drag it. Only actual input controls reserve their hit area.
                wchar_t class_name[32]{};
                if (child && child != hwnd) { ::GetClassNameW(child, class_name, ARRAYSIZE(class_name)); }
                return child && child != hwnd && ::lstrcmpiW(class_name, L"STATIC") != 0 ? HTCLIENT : HTCAPTION;
            }
            case WM_NCLBUTTONDBLCLK: return 0;
            case WM_COMMAND:
                HandleCommand(LOWORD(wparam));
                return 0;
            case WM_CLOSE:
                HandleCancelOrStop();
                return 0;
            case WM_TIMER:
                if (wparam == kRecordingStatusTimer && owner_.callbacks_.on_status_tick) {
                    owner_.callbacks_.on_status_tick();
                }
                return 0;
            case WM_ENTERSIZEMOVE:
                // Where the user puts the panel is where it stays.
                user_positioned_ = true;
                break;
            case WM_MOVING: {
                if (owner_.workspace_hosted_) {
                    auto* proposed = reinterpret_cast<RECT*>(lparam);
                    const auto monitor = platform::MonitorForRect(*proposed);
                    RECT available = monitor.work_area;
                    available.top = std::max(available.top, monitor.bounds.top +
                                                                theme::Scaled(theme::kModeIslandHeight, monitor.scale()));
                    *proposed = platform::ClampRectToBounds(*proposed, available);
                    return TRUE;
                }
                break;
            }
            case WM_DPICHANGED:
                // Adopt the suggested rectangle first: layout reads the scale of
                // the monitor under the window while painting reads the window's
                // own DPI, and mid-drag the two must name the same monitor.
                if (const auto* suggested = reinterpret_cast<const RECT*>(lparam)) {
                    ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                                   static_cast<int>(platform::RectWidth(*suggested)),
                                   static_cast<int>(platform::RectHeight(*suggested)),
                                   SWP_NOZORDER | SWP_NOACTIVATE);
                }
                owner_.RefreshLayout();
                return 0;
            case WM_CTLCOLORSTATIC: {
                const COLORREF text = reinterpret_cast<HWND>(lparam) == elapsed_
                                          ? (owner_.state_ == app::SessionState::RecordingPaused ? theme::Current().paused : theme::Current().text)
                                          : (reinterpret_cast<HWND>(lparam) == status_ && !error_.empty() ? theme::Current().error : theme::Current().muted_text);
                return ControlBackground(wparam, text);
            }
            default:
                break;
        }
        return ::DefWindowProcW(hwnd, message, wparam, lparam);
    }

    LRESULT HandleBoundaryMessage(HWND hwnd, UINT message, WPARAM wparam,
                                  LPARAM lparam) const {
        switch (message) {
            case WM_NCHITTEST:
                return HTTRANSPARENT;
            case WM_SETCURSOR:
                return FALSE;
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT: {
                PAINTSTRUCT paint{};
                HDC dc = ::BeginPaint(hwnd, &paint);
                RECT client{};
                ::GetClientRect(hwnd, &client);
                theme::FillSolid(dc, client, BoundaryColor());
                ::EndPaint(hwnd, &paint);
                return 0;
            }
            default:
                break;
        }
        return ::DefWindowProcW(hwnd, message, wparam, lparam);
    }

    [[nodiscard]] bool CreatePanelControls() {
        // Creation order is tab and z-order: buttons and labels interleave.
        title_ = CreateLabel(L"Record screen", SS_LEFT, kRecordingTitle);
        start_ = CreateButton(kStartButton);
        appearance_ = CreateButton(kAppearanceButton);
        format_label_ = CreateLabel(L"Format", SS_LEFT, kRecordingFormatLabel);
        format_mp4_ = CreateButton(kFormatMp4Button);
        format_gif_ = CreateButton(kFormatGifButton);
        audio_label_ = CreateLabel(strings::Get(IDS_SESSION_RECORD_AUDIO_LABEL), SS_LEFT, kRecordingAudioLabel);
        audio_system_ = CreateButton(kSystemAudioButton);
        audio_microphone_ = CreateButton(kMicrophoneButton);
        gif_quality_label_ = CreateLabel(strings::Get(IDS_SESSION_RECORD_GIF_QUALITY_LABEL), SS_LEFT, kRecordingGifQualityLabel);
        gif_high_quality_ = CreateButton(kGifHighQualityButton);
        gif_low_size_ = CreateButton(kGifLowSizeButton);
        include_cursor_ = CreateButton(kIncludeCursorButton);
        cancel_ = CreateButton(kCancelButton);
        elapsed_ = CreateLabel(L"00:00:00", SS_CENTER | SS_CENTERIMAGE, kRecordingElapsed);
        status_ = CreateLabel(L"", SS_LEFT, kRecordingStatus);
        pause_resume_ = CreateButton(kPauseResumeButton);
        stop_ = CreateButton(kStopButton);
        for (HWND control : {title_, start_, appearance_, format_label_, format_mp4_, format_gif_, audio_label_,
                             audio_system_, audio_microphone_, gif_quality_label_, gif_high_quality_, gif_low_size_, include_cursor_,
                             cancel_, elapsed_, status_, pause_resume_, stop_}) {
            if (!control) { return false; }
        }
        tooltip_ = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, nullptr,
                                     WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, panel_, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        if (tooltip_) {
            // In RecordingButton order.
            const std::array<HWND, kRecordingButtonCount> buttons{start_, appearance_, format_mp4_, format_gif_,
                                                                  audio_system_, audio_microphone_, gif_high_quality_, gif_low_size_,
                                                                  include_cursor_, cancel_, pause_resume_, stop_};
            for (size_t i = 0; i < buttons.size(); ++i) { AddButtonTooltip(tooltip_, panel_, buttons[i], kRecordingButtons[i]); }
            StyleTooltip(tooltip_);
        }
        return true;
    }

    /// A hidden styled button of the panel, as its kRecordingButtons row says.
    [[nodiscard]] HWND CreateButton(RecordingButton button) const {
        return CreateStyledButton(panel_, kRecordingButtons[button], 0);
    }

    /// A hidden buffered STATIC of the panel.
    [[nodiscard]] HWND CreateLabel(const wchar_t* text, DWORD style, int id) const {
        HWND control = ::CreateWindowExW(
            0, L"STATIC", text, WS_CHILD | style, 0, 0, 1, 1, panel_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            ::GetModuleHandleW(nullptr), nullptr);
        if (control && !StyleLabel(control)) {
            ::DestroyWindow(control);
            return nullptr;
        }
        return control;
    }

    void HandleCommand(int id) {
        const app::RecordingControlPolicy policy =
            app::RecordingControlsForState(owner_.state_);
        switch (id) {
            case kRecordingAppearance:
                if (policy.can_start) { ShowAppearanceMenu(appearance_); }
                break;
            case kAppearanceLight:
            case kAppearanceDark:
                if (owner_.callbacks_.on_appearance) {
                    owner_.callbacks_.on_appearance(id == kAppearanceDark
                                                        ? app::AppearanceTheme::Dark
                                                        : app::AppearanceTheme::Light);
                }
                break;
            case kRecordingAudioSystem:
            case kRecordingAudioMicrophone:
                if (policy.can_start) { owner_.configuration_.mp4_audio = SelectedAudioSource(); }
                break;
            case kRecordingIncludeCursor:
                if (policy.can_start) { owner_.configuration_.include_cursor = ::SendMessageW(include_cursor_, BM_GETCHECK, 0, 0) == BST_CHECKED; }
                break;
            case IDOK:
                if (policy.can_start && owner_.callbacks_.on_start) {
                    owner_.configuration_.mp4_audio = SelectedAudioSource();
                    owner_.configuration_.include_cursor =
                        ::SendMessageW(include_cursor_, BM_GETCHECK, 0, 0) ==
                        BST_CHECKED;
                    owner_.callbacks_.on_start(owner_.configuration_);
                }
                break;
            case kRecordingFormatMp4:
            case kRecordingFormatGif:
                if (!policy.can_start) { break; }
                owner_.configuration_.mp4_audio = SelectedAudioSource();
                owner_.configuration_.format =
                    id == kRecordingFormatGif ? media::RecordingFormat::Gif
                                              : media::RecordingFormat::Mp4;
                UpdateForState();
                break;
            case kRecordingGifHighQuality:
                if (!policy.can_start) { break; }
                owner_.configuration_.gif.preset =
                    app::GifExportPreset::HighQuality;
                break;
            case kRecordingGifLowSize:
                if (!policy.can_start) { break; }
                owner_.configuration_.gif.preset =
                    app::GifExportPreset::LowSize;
                break;
            case IDCANCEL:
                HandleCancelOrStop();
                break;
            case kRecordingPauseResume:
                if (policy.can_pause && owner_.callbacks_.on_pause) {
                    owner_.callbacks_.on_pause();
                } else if (policy.can_resume && owner_.callbacks_.on_resume) {
                    owner_.callbacks_.on_resume();
                }
                break;
            case kRecordingStop:
                if (policy.can_stop && owner_.callbacks_.on_stop) {
                    owner_.callbacks_.on_stop();
                }
                break;
            default:
                break;
        }
    }

    void HandleCancelOrStop() {
        const app::RecordingControlPolicy policy =
            app::RecordingControlsForState(owner_.state_);
        if (policy.can_cancel && owner_.callbacks_.on_cancel) {
            owner_.callbacks_.on_cancel();
        } else if (policy.can_stop && owner_.callbacks_.on_stop) {
            owner_.callbacks_.on_stop();
        }
    }

    [[nodiscard]] media::AudioSource SelectedAudioSource() const noexcept {
        const bool system = ::SendMessageW(audio_system_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const bool microphone = ::SendMessageW(audio_microphone_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        return system ? (microphone ? media::AudioSource::Both : media::AudioSource::SystemAudio)
                      : (microphone ? media::AudioSource::Microphone : media::AudioSource::None);
    }

    /// At least kStopWidth.
    [[nodiscard]] int StopButtonWidthDip(float scale) const {
        return std::max(kStopWidth, static_cast<int>(std::ceil(static_cast<float>(ButtonContentWidth(stop_)) / scale)));
    }

    void LayoutPanelControls(float scale, int client_width, int client_height) {
        const int width = static_cast<int>(static_cast<float>(client_width) / scale);
        const bool narrow = width < kNarrowPanelWidth;
        const auto move = [scale](HWND control, int x, int y, int w, int h) {
            ::MoveWindow(control, static_cast<int>(x * scale), static_cast<int>(y * scale),
                         theme::ScaledInt(w, scale), theme::ScaledInt(h, scale), TRUE);
        };
        if (owner_.state_ == app::SessionState::RecordingConfiguring) {
            const int content = width - 2 * kPanelInset, text_width = content - 2 * (kPanelTextInset - kPanelInset);
            const int second = narrow ? kPanelInset : kPanelInset + content / 2, second_row = narrow ? 204 : 164;
            const int last_row = second_row + kOptionRow;
            move(title_, kPanelTextInset, 16, content - 60, 24);
            move(appearance_, width - kPanelInset - theme::kButtonHeight, 8, theme::kButtonHeight, theme::kButtonHeight);
            move(start_, kPanelInset, 48, content, 48);
            move(format_mp4_, kPanelInset, 96, content / 2, theme::kButtonHeight);
            move(format_gif_, kPanelInset + content / 2, 96, content / 2, theme::kButtonHeight);
            move(audio_label_, kPanelTextInset, 144, text_width, 20);
            move(gif_quality_label_, kPanelTextInset, 144, text_width, 20);
            const int half = narrow ? content : content / 2;
            move(audio_system_, kPanelInset, 164, half, theme::kButtonHeight);
            move(gif_high_quality_, kPanelInset, 164, half, theme::kButtonHeight);
            move(audio_microphone_, second, second_row, half, theme::kButtonHeight);
            move(gif_low_size_, second, second_row, half, theme::kButtonHeight);
            move(include_cursor_, kPanelInset, last_row, content - kCancelWidth, theme::kButtonHeight);
            move(cancel_, kPanelInset + content - kCancelWidth, last_row, kCancelWidth, theme::kButtonHeight);
            if (!error_.empty()) { move(status_, kPanelTextInset, last_row + 44, text_width, 56); }
        } else if (owner_.state_ == app::SessionState::RecordingFinalizing) {
            move(status_, kStatusInset, 8, width - kStatusInset - kPanelInset, 44);
            // Centred, whether it takes one line or two.
            RECT box{};
            ::GetWindowRect(status_, &box);
            wchar_t text[256]{};
            ::GetWindowTextW(status_, text, ARRAYSIZE(text));
            RECT lines{0, 0, box.right - box.left, 0};
            if (HDC dc = ::CreateCompatibleDC(nullptr)) {
                const HGDIOBJ previous = ::SelectObject(dc, reinterpret_cast<HFONT>(::SendMessageW(status_, WM_GETFONT, 0, 0)));
                ::DrawTextW(dc, text, -1, &lines, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
                ::SelectObject(dc, previous);
                ::DeleteDC(dc);
            }
            const int shown = std::min(static_cast<int>(lines.bottom), client_height);
            ::MoveWindow(status_, theme::ScaledInt(kStatusInset, scale), (client_height - shown) / 2, box.right - box.left, shown, TRUE);
        } else {
            const int stop = StopButtonWidthDip(scale);
            move(pause_resume_, 28, kActiveRowTop, theme::kButtonHeight, theme::kButtonHeight);
            move(elapsed_, 72, kActiveRowTop, width - 84 - stop, theme::kButtonHeight);
            move(stop_, width - 8 - stop, kActiveRowTop, stop, theme::kButtonHeight);
        }
    }

    void LayoutBoundaries(float scale) {
        if (owner_.workspace_hosted_) {
            for (HWND boundary : boundaries_) { ::ShowWindow(boundary, SW_HIDE); }
            return;
        }
        const int thickness = theme::ScaledInt(kBoundaryThickness, scale);
        const RECT virtual_screen = platform::VirtualScreenBounds();
        const RECT& region = owner_.region_;
        const int width = static_cast<int>(platform::RectWidth(region));
        const int height = static_cast<int>(platform::RectHeight(region));
        if (width <= 0 || height <= 0) {
            return;
        }

        const LONG top = region.top - thickness >= virtual_screen.top
                             ? region.top - thickness
                             : region.top;
        const LONG bottom = region.bottom + thickness <= virtual_screen.bottom
                                ? region.bottom
                                : region.bottom - thickness;
        const LONG left = region.left - thickness >= virtual_screen.left
                              ? region.left - thickness
                              : region.left;
        const LONG right = region.right + thickness <= virtual_screen.right
                               ? region.right
                               : region.right - thickness;
        const UINT flags = SWP_NOACTIVATE | (owner_.visible_ ? SWP_SHOWWINDOW : 0);
        // The horizontal strips reach over the vertical ones, closing the corners.
        ::SetWindowPos(boundaries_[0], HWND_TOPMOST, left, top, right + thickness - left,
                       thickness, flags);
        ::SetWindowPos(boundaries_[1], HWND_TOPMOST, left, bottom, right + thickness - left,
                       thickness, flags);
        ::SetWindowPos(boundaries_[2], HWND_TOPMOST, left, region.top, thickness,
                       height, flags);
        ::SetWindowPos(boundaries_[3], HWND_TOPMOST, right, region.top, thickness,
                       height, flags);
    }

    void RebuildFonts(float scale) {
        HFONT new_ui = theme::CreateUiFont(theme::kBodyFontSize, scale, false);
        HFONT new_title = theme::CreateUiFont(theme::kHeadingFontSize, scale, true);
        HFONT new_elapsed = theme::CreateUiFont(theme::kHeadingFontSize, scale, true);
        if (new_ui == nullptr || new_title == nullptr || new_elapsed == nullptr) {
            if (new_ui != nullptr) {
                ::DeleteObject(new_ui);
            }
            if (new_title != nullptr) {
                ::DeleteObject(new_title);
            }
            if (new_elapsed != nullptr) {
                ::DeleteObject(new_elapsed);
            }
            return;
        }

        for (HWND control : {audio_label_, audio_system_, appearance_, gif_quality_label_, gif_high_quality_, gif_low_size_,
                             audio_microphone_, format_label_,
                             format_mp4_, format_gif_, include_cursor_, start_, cancel_,
                             pause_resume_, stop_, status_}) {
            SetControlFont(control, new_ui);
        }
        SetControlFont(title_, new_title);
        SetControlFont(elapsed_, new_elapsed);

        if (ui_font_ != nullptr) {
            ::DeleteObject(ui_font_);
        }
        if (title_font_ != nullptr) {
            ::DeleteObject(title_font_);
        }
        if (elapsed_font_ != nullptr) {
            ::DeleteObject(elapsed_font_);
        }
        ui_font_ = new_ui;
        title_font_ = new_title;
        elapsed_font_ = new_elapsed;
    }

    [[nodiscard]] COLORREF BoundaryColor() const noexcept {
        if (owner_.state_ == app::SessionState::RecordingPaused) {
            return theme::Current().paused;
        }
        return theme::Current().record_border;
    }

    RecordingControls& owner_;
    HWND panel_{nullptr};
    bool user_positioned_{false};
    std::array<HWND, 4> boundaries_{};
    HWND title_{nullptr};
    HWND elapsed_{nullptr};
    HWND status_{nullptr};
    HWND format_label_{nullptr};
    HWND format_mp4_{nullptr};
    HWND format_gif_{nullptr};
    HWND gif_quality_label_{nullptr};
    HWND gif_high_quality_{nullptr};
    HWND gif_low_size_{nullptr};
    HWND audio_label_{nullptr};
    HWND appearance_{nullptr};
    HWND tooltip_{nullptr};
    HWND audio_system_{nullptr};
    HWND audio_microphone_{nullptr};
    HWND include_cursor_{nullptr};
    HWND start_{nullptr};
    HWND cancel_{nullptr};
    HWND pause_resume_{nullptr};
    HWND stop_{nullptr};
    HFONT ui_font_{nullptr};
    HFONT title_font_{nullptr};
    HFONT elapsed_font_{nullptr};
    std::wstring elapsed_text_{L"00:00:00"};
    std::wstring error_;
};

RecordingControls::RecordingControls(Callbacks callbacks)
    : callbacks_(std::move(callbacks)) {}

RecordingControls::~RecordingControls() { Destroy(); }

bool RecordingControls::ShowConfiguring(
    const RECT& region, app::RecordingConfiguration configuration, bool workspace_hosted, HWND workspace_owner) {
    if (!app::IsValidRecordingConfiguration(configuration)) {
        return false;
    }
    workspace_hosted_ = workspace_hosted;
    region_ = region;
    if (window_ && !window_->hwnd()) { window_.reset(); }
    if (window_) {
        ::SetWindowLongPtrW(window_->hwnd(), GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(workspace_owner));
        visible_ = true;
        window_->UpdateForState();
        // The frame may have changed while another mode was shown.
        window_->FollowFrame();
        window_->Activate();
        return true;
    }
    configuration_ = configuration;
    state_ = app::SessionState::RecordingConfiguring;
    window_ = std::make_unique<Window>(*this);
    if (!window_->Create()) {
        window_.reset();
        return false;
    }
    ::SetWindowLongPtrW(window_->hwnd(), GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(workspace_owner));
    visible_ = true;
    window_->UpdateForState(true);
    window_->Activate();
    return true;
}

void RecordingControls::SetRegion(const RECT& region, bool interacting) {
    const bool changed = ::EqualRect(&region_, &region) == FALSE;
    region_ = region;
    frame_interacting_ = interacting;
    if (!window_ || !visible_) { return; }
    if (workspace_hosted_) {
        // In a workspace the overlay owns the frame. The panel waits for the
        // end of the gesture and then follows the frame; one the user placed
        // stays. Its controls and fonts do not depend on the frame.
        if (!interacting) { window_->FollowFrame(); }
    } else if (changed) {
        // RetireWorkspace lays out the live recording boundary using the latest region.
        window_->Layout(false, true, true);
    }
}

void RecordingControls::RetireWorkspace() {
    workspace_hosted_ = false;
    // Recording outlives the selection workspace; release ownership before its
    // overlay windows are destroyed.
    if (window_) { ::SetWindowLongPtrW(window_->hwnd(), GWLP_HWNDPARENT, 0); }
    if (window_) { window_->Layout(false, true, true); }
}

app::RecordingConfiguration RecordingControls::configuration() const {
    return window_ ? window_->CurrentConfiguration() : configuration_;
}

void RecordingControls::SetSessionState(app::SessionState state) {
    state_ = state;
    if (window_ != nullptr) {
        window_->UpdateForState();
    }
}

void RecordingControls::SetElapsed(uint64_t active_duration_100ns) {
    if (window_ != nullptr) {
        window_->SetElapsed(active_duration_100ns);
    }
}

void RecordingControls::SetError(const std::wstring& message) {
    if (window_) { window_->SetError(message); }
}

void RecordingControls::Activate() {
    if (window_ != nullptr && visible_) {
        window_->Activate();
    }
}

void RecordingControls::RefreshLayout() {
    if (window_ != nullptr) {
        window_->Layout(false, true, true);
    }
}

void RecordingControls::Hide() {
    visible_ = false;
    if (window_ != nullptr) {
        window_->Hide();
    }
}

void RecordingControls::Destroy() {
    visible_ = false;
    window_.reset();
}

bool RecordingControls::ProcessDialogMessage(MSG& message) const {
    return window_ != nullptr && window_->ProcessDialogMessage(message);
}

HWND RecordingControls::hwnd() const noexcept {
    return window_ != nullptr ? window_->hwnd() : nullptr;
}

}  // namespace easnap::ui
