// Easnap - screenshot annotation editor: the session, the document, the image
// and its export. Messages, keys and buttons are in screenshot_editor_input.cpp.
#include "editor/screenshot_editor.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "editor/annotation_tools.h"
#include "editor/toolbar_item.h"
#include "platform/graphics_device.h"
#include "platform/image_output.h"
#include "platform/screen_geometry.h"
#include "platform/window_class.h"
#include "strings/strings.h"
#include "ui/buttons.h"
#include "ui/capture_exclusion.h"
#include "ui/capture_workspace.h"
#include "ui/control_ids.h"
#include "ui/image_export_outcome.h"
#include "ui/pointer.h"
#include "ui/popup_menu.h"
#include "ui/ui_theme.h"

namespace easnap::editor {
namespace {

constexpr wchar_t kEditorClassName[] = L"EasnapScreenshotEditor";

/// Native movable tool island; image planes belong to the capture workspace.
constexpr DWORD kEditorStyle = WS_POPUP | WS_CLIPCHILDREN;
constexpr DWORD kEditorExStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_CONTROLPARENT;

// Smallest useful window, in device-independent pixels of the client area.
constexpr float kMinClientWidth = 460.0f;
constexpr float kMinClientHeight = kToolbarRowHeight;

/// Grows `rect` by the non-client frame of `style`. Uses the per-monitor aware
/// entry point when the running build of Windows offers it (capability probing,
/// never an OS version check) and falls back to the classic API otherwise.
void AdjustForNonClient(RECT& rect, UINT dpi) {
    using AdjustForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const AdjustForDpiFn adjust_for_dpi = [] {
        HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
        return user32 == nullptr ? nullptr
                                 : reinterpret_cast<AdjustForDpiFn>(reinterpret_cast<void*>(
                                       ::GetProcAddress(user32, "AdjustWindowRectExForDpi")));
    }();
    if (adjust_for_dpi != nullptr && adjust_for_dpi(&rect, kEditorStyle, FALSE, kEditorExStyle, dpi) != FALSE) {
        return;
    }
    ::AdjustWindowRectEx(&rect, kEditorStyle, FALSE, kEditorExStyle);
}

}  // namespace

ScreenshotEditor::ScreenshotEditor(Callbacks callbacks) : callbacks_(std::move(callbacks)) {}

ScreenshotEditor::~ScreenshotEditor() { Destroy(); }

bool ScreenshotEditor::CreateToolbarControls() {
    // The tools island's buttons first, then the property island's: the order
    // inside each parent window is its tab and z-order.
    if (!toolbar_.CreateButtons(hwnd_, *this)) { return false; }
    if (!context_panel_.CreateButtons(toolbar_.tooltip(), *this)) { return false; }
    toolbar_.AddScrollshotDisabledTip(hwnd_);
    SyncToolbarControls();
    return true;
}

std::optional<size_t> ScreenshotEditor::WatermarkIndex() const {
    const auto& items = document_.annotations();
    const auto found = std::find_if(items.begin(), items.end(), [](const auto& a) { return a.tool == ToolId::Watermark; });
    return found != items.end() ? std::optional<size_t>(static_cast<size_t>(found - items.begin())) : std::nullopt;
}
std::optional<size_t> ScreenshotEditor::ContextAnnotation() const {
    if (selected_ && *selected_ < document_.annotations().size()) { return selected_; }
    // Esc leaves the selection, not the watermark: its field still shows the
    // watermark's text, so its text, clear button and sliders keep acting on it.
    return tool_ == ToolId::Watermark ? WatermarkIndex() : std::nullopt;
}
ToolId ScreenshotEditor::ContextTool() const {
    const auto index = ContextAnnotation();
    return index ? document_.annotations()[*index].tool : tool_;
}
AnnotationStyle ScreenshotEditor::ContextStyle() const {
    const auto index = ContextAnnotation();
    return index ? document_.annotations()[*index].style : style_;
}
void ScreenshotEditor::Select(std::optional<size_t> index) {
    selected_ = index;
    if (selected_ && *selected_ >= document_.annotations().size()) { selected_.reset(); }
    ReflowToolbar();
    Invalidate();
}
void ScreenshotEditor::ChangeStyle(const AnnotationStyle& value) {
    const auto revision = document_.revision();
    if (const auto target = ContextAnnotation()) {
        const bool shared_opacity = document_.annotations()[*target].tool == ToolId::Spotlight && document_.annotations()[*target].style.opacity != value.opacity;
        const bool own_transaction = shared_opacity && !document_.in_transaction();
        if (own_transaction) { document_.BeginTransaction(); }
        if (shared_opacity) {
            for (size_t i = 0; i < document_.annotations().size(); ++i)
                if (document_.annotations()[i].tool == ToolId::Spotlight) {
                    auto region = document_.annotations()[i];
                    region.style.opacity = value.opacity;
                    document_.Replace(i, std::move(region));
                }
        }
        auto annotation = document_.annotations()[*target];
        annotation.style = value;
        document_.Replace(*target, std::move(annotation));
        if (own_transaction) { document_.CommitTransaction(); }
        if (text_editor_.editing()) { text_editor_.Layout(); }
    } else {
        style_ = value;
    }
    context_panel_.Sync(false);
    Invalidate();
    NotifyMutation(revision);
}
void ScreenshotEditor::CommitContextTransaction() {
    if (!context_owns_transaction_) { return; }
    context_owns_transaction_ = false;
    document_.CommitTransaction();
}
void ScreenshotEditor::OpenContextTransaction() {
    if (!document_.in_transaction()) {
        context_owns_transaction_ = true;
        document_.BeginTransaction();
    }
}
void ScreenshotEditor::CancelContextTransaction() {
    context_owns_transaction_ = false;
    document_.CancelTransaction();
}
void ScreenshotEditor::ClearWatermarkField(HWND field) {
    document_.BeginTransaction();
    ::SetWindowTextW(field, L"");
    document_.CommitTransaction();
    context_owns_transaction_ = false;
}
void ScreenshotEditor::SetWatermarkText(std::wstring text) {
    if (selected_ && *selected_ >= document_.annotations().size()) { selected_.reset(); }
    // The image has one watermark: the field edits it whether or not it
    // is selected, and creates it only when there is none.
    const auto target = ContextAnnotation();
    Annotation a;
    if (target) {
        a = document_.annotations()[*target];
    } else {
        a.tool = ToolId::Watermark;
        a.style = style_;
        a.style.opacity = 30;
        a.points = {{0, 0}, {static_cast<float>(source_image_.width), static_cast<float>(source_image_.height)}};
    }
    a.text = std::move(text);
    if (target) {
        document_.Replace(*target, std::move(a));
        selected_ = target;
    } else {
        document_.Apply(std::move(a));
        selected_ = document_.annotations().size() - 1;
    }
    context_panel_.Sync();
    Invalidate();
}
const Annotation* ScreenshotEditor::SelectedAnnotation() const {
    return selected_ && *selected_ < document_.annotations().size() ? &document_.annotations()[*selected_] : nullptr;
}
float ScreenshotEditor::HandleReach() const { return 9 * scale_ / view_.zoom; }
RECT ScreenshotEditor::IslandKeepClear() const { return callbacks_.keep_clear ? callbacks_.keep_clear() : RECT{}; }
SIZE ScreenshotEditor::island_group_size() const noexcept { return context_panel_.GroupSize(); }
void ScreenshotEditor::SetFrameInteracting(bool interacting) {
    if (frame_interacting_ == interacting) { return; }
    frame_interacting_ = interacting;
    if (interacting) {
        context_panel_.ShowBrushPopup(false);
        ::ShowWindow(hwnd_, SW_HIDE);
        if (context_panel_.island()) { ::ShowWindow(context_panel_.island(), SW_HIDE); }
    } else if (visible_) {
        context_panel_.Place(true);
        ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
}

LRESULT ScreenshotEditor::ForwardButtonKey(UINT message, WPARAM key, LPARAM flags) {
    return HandleMessage(hwnd_, message, key, flags);
}

void ScreenshotEditor::BrushMethodHovered() { context_panel_.OnBrushMethodHover(); }

void ScreenshotEditor::SyncToolbarControls() const {
    if (!hwnd_) { return; }
    const auto style = ContextStyle();
    toolbar_.SyncButtons(hwnd_, {ContextTool(), document_.CanUndo(), document_.CanRedo(), exporting(), has_image()}, toolbar_font_);
    context_panel_.SyncButtons(style, toolbar_font_);
}

void ScreenshotEditor::ReflowToolbar() {
    if (!hwnd_) { return; }
    BuildToolbar(static_cast<float>(toolbar_.client_width()));
    context_panel_.BeginContentChange();
    const int height = toolbar_.height();
    RECT current{};
    ::GetWindowRect(hwnd_, &current);
    const auto monitor = platform::MonitorForRect(current);
    current.bottom = current.top + height;
    current = platform::ClampRectToBounds(current, monitor.work_area);
    ::SetWindowPos(hwnd_, nullptr, current.left, current.top, current.right - current.left, current.bottom - current.top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
    SyncToolbarControls();
    context_panel_.Sync();
    context_panel_.Place(!island_user_positioned_);
    context_panel_.EndContentChange();
}

bool ScreenshotEditor::ProcessDialogMessage(MSG& message) const {
    if (!visible_) { return false; }
    for (HWND parent : {text_editor_.host(), context_panel_.brush_popup(), context_panel_.island(), hwnd_}) {
        if (parent && (message.hwnd == parent || ::IsChild(parent, message.hwnd))) {
            if (parent == text_editor_.host()) { return false; } // EDIT owns multiline Return, arrows and clipboard keys.
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
                if (::SendMessageW(context_panel_.Control(kFontSizeCombo), CB_GETDROPPEDSTATE, 0, 0)) {
                    ::SendMessageW(context_panel_.Control(kFontSizeCombo), CB_SHOWDROPDOWN, FALSE, 0);
                } else {
                    ::SendMessageW(hwnd_, WM_KEYDOWN, VK_ESCAPE, message.lParam);
                }
                return true;
            }
            return ui::ConsumePopupInput(message.message, message.wParam) || ui::ActivateFocusedButton(message, parent) || ::IsDialogMessageW(parent, &message) != FALSE;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

void ScreenshotEditor::BuildToolbar(float available_width) {
    toolbar_.Build(available_width, scale_);
    context_panel_.Build(available_width);
}

void ScreenshotEditor::LayoutClient(int client_width, int client_height) {
    toolbar_.Resize(client_width, client_height);
    // The rows span the client width, which BuildToolbar is given.
    BuildToolbar(static_cast<float>(toolbar_.client_width()));
    if (!document_mode_) { ResetFixedView(); }
    SyncToolbarControls();
}

LRESULT ScreenshotEditor::OnGetMinMaxInfo(LPARAM lparam) const {
    RECT minimum{0, 0, static_cast<LONG>(kMinClientWidth * scale_),
                 static_cast<LONG>(kMinClientHeight * scale_)};
    AdjustForNonClient(minimum, static_cast<UINT>(std::lround(scale_ * 96.0f)));
    auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
    info->ptMinTrackSize.x = platform::RectWidth(minimum);
    info->ptMinTrackSize.y = platform::RectHeight(minimum);
    return 0;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void ScreenshotEditor::ResetSession() {
    context_panel_.ResetSession();
    // Undo/redo is strictly per session: nothing from a previous capture may be
    // reachable once that capture is gone.
    document_.Reset();
    selected_.reset();
    gesture_.Reset();
    frame_interacting_ = false;
    island_user_positioned_ = false;
    text_editor_.Reset();
    painter_.ForgetImage();
}

void ScreenshotEditor::CreateTextFormats() {
    HFONT font = ui::theme::CreateUiFont(ui::theme::kBodyFontSize, scale_, false);
    if (font) {
        if (toolbar_font_) { ::DeleteObject(toolbar_font_); }
        toolbar_font_ = font;
        SyncToolbarControls();
    }
}

bool ScreenshotEditor::Open(const RECT& screen_region, app::AppSettings* settings, HWND owner) {
    if (platform::IsEmptyRect(screen_region)) {
        return false;
    }
    Destroy();
    BeginSession(screen_region, settings);
    return CreateWindows(screen_region, owner);
}

bool ScreenshotEditor::OpenDocument(platform::BgraImage& image, const RECT& view_area, LONG preferred_left,
                                    app::AppSettings* settings, HWND owner) {
    if (image.empty() || platform::IsEmptyRect(view_area)) {
        return false;
    }
    Destroy();
    const ImageView view = LayoutImageView(image.width, image.height, view_area, preferred_left,
                                           FitWidthZoom(image.width, view_area), 0.0f, 0.0f);
    BeginSession(view.viewport, settings);
    document_mode_ = true;
    view_area_ = view_area;
    view_preferred_left_ = preferred_left;
    // The windows come first: only an editor that opened may take the image.
    if (!CreateWindows(view.viewport, owner)) {
        return false;
    }
    source_image_ = std::move(image);
    image = platform::BgraImage{};
    painter_.InvalidateEffects();
    ApplyView(view);
    return true;
}

void ScreenshotEditor::BeginSession(const RECT& frame, app::AppSettings* settings) {
    source_bounds_ = frame;
    region_ = frame;
    settings_ = settings;
    scale_ = platform::MonitorForRect(frame).scale();
    ResetSession();
    closed_reported_ = false;
    tool_ = ToolId::Pointer;
    style_ = AnnotationStyle{};
    style_.thickness = kThicknessOptions[1];
    style_.brush_size = kBrushSizeOptions[1];
    style_.font_size = 16.0f;
    style_.image_scale = scale_;
}

bool ScreenshotEditor::CreateWindows(const RECT& screen_region, HWND owner) {
    static bool class_registered = [] {
        WNDCLASSEXW wc{};
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = platform::BoundWindowProc<ScreenshotEditor, &ScreenshotEditor::HandleMessage>;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = platform::LoadAppIcon(::GetSystemMetrics(SM_CXICON));
        wc.hIconSm = platform::LoadAppIcon(::GetSystemMetrics(SM_CXSMICON));
        wc.lpszClassName = kEditorClassName;
        return platform::RegisterWindowClass(wc);
    }();
    if (!class_registered) {
        return false;
    }

    BuildToolbar(std::min(kIslandWidth * scale_,
                          static_cast<float>(platform::RectWidth(platform::MonitorForRect(screen_region).work_area))));
    const RECT window = toolbar_.InitialWindowRect(screen_region, scale_);
    hwnd_ = ::CreateWindowExW(kEditorExStyle, kEditorClassName, strings::Get(IDS_EDITOR_WINDOW_TITLE), kEditorStyle,
                              static_cast<int>(window.left), static_cast<int>(window.top),
                              static_cast<int>(platform::RectWidth(window)),
                              static_cast<int>(platform::RectHeight(window)), owner, nullptr,
                              ::GetModuleHandleW(nullptr), this);
    if (hwnd_ == nullptr) {
        platform::LogMessage(L"CreateWindowEx(editor) failed (error %lu)", ::GetLastError());
        return false;
    }

    RECT client{};
    ::GetClientRect(hwnd_, &client);
    LayoutClient(static_cast<int>(platform::RectWidth(client)), static_cast<int>(platform::RectHeight(client)));

    context_panel_.AdoptIsland(::CreateWindowExW(kEditorExStyle | WS_EX_LAYERED, kEditorClassName, strings::Get(IDS_EDITOR_CONTEXT_TITLE), kEditorStyle, window.left, window.bottom + 8,
                                                 static_cast<int>(window.right - window.left), 48, hwnd_, nullptr, ::GetModuleHandleW(nullptr), this));
    // This title identifies the pop-up to tests (FindWindow); it is not localized.
    context_panel_.AdoptBrushPopup(::CreateWindowExW(kEditorExStyle, kEditorClassName, L"Brush sizes", kEditorStyle, window.left, window.bottom,
                                                     static_cast<int>(kBrushPopupWidth * scale_), static_cast<int>((kToolbarRowHeight + 6) * scale_), hwnd_, nullptr, ::GetModuleHandleW(nullptr), this));
    if (context_panel_.brush_popup()) { static_cast<void>(ui::ExcludeFromCapture(context_panel_.brush_popup())); }
    if (!context_panel_.island() || !context_panel_.brush_popup() || !CreateToolbarControls()) {
        Destroy();
        return false;
    }
    context_panel_.CreateControls();
    if (!context_panel_.Control(kFontSizeCombo) || !context_panel_.Control(kEffectStrengthSlider) || !context_panel_.Control(kWatermarkTextEdit)) {
        Destroy();
        return false;
    }
    // The property island is layered already: it fades in.
    ::SetLayeredWindowAttributes(context_panel_.island(), 0, 255, LWA_ALPHA);
    static_cast<void>(ui::ExcludeFromCapture(context_panel_.island()));
    static_cast<void>(ui::ExcludeFromCapture(hwnd_));
    CreateTextFormats();
    RebuildRedactedBase();

    Show();
    ReflowToolbar();
    return true;
}

bool ScreenshotEditor::SetImage(platform::BgraImage image) {
    if (has_image() || image.empty() || image.width != platform::RectWidth(region_) ||
        image.height != platform::RectHeight(region_)) { return false; }
    source_image_ = std::move(image);
    source_bounds_ = region_;
    ResetFixedView();
    painter_.InvalidateEffects();
    Invalidate();
    return true;
}

void ScreenshotEditor::Show() {
    visible_ = true;
    ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    context_panel_.Place();
    Invalidate();
}

void ScreenshotEditor::Hide() {
    visible_ = false;
    text_editor_.RestorePointer();
    context_panel_.ShowBrushPopup(false);
    ::ShowWindow(hwnd_, SW_HIDE);
    if (context_panel_.island()) { ::ShowWindow(context_panel_.island(), SW_HIDE); }
    text_editor_.HideHost();
}

void ScreenshotEditor::SetRegion(const RECT& region, bool interacting) {
    if (has_image() || platform::IsEmptyRect(region)) { return; }
    if (!::EqualRect(&region_, &region)) { island_user_positioned_ = false; }
    region_ = region;
    SetFrameInteracting(interacting);
    if (!interacting) { context_panel_.Place(true); }
}

bool ScreenshotEditor::EnsureImage() {
    if (has_image()) { return true; }
    if (callbacks_.on_prepare_image && callbacks_.on_prepare_image() && has_image()) { return true; }
    ui::ShowCaptureStatusNotice(region_, strings::Get(IDS_EDITOR_NOTICE_CAPTURE_FAILED));
    Invalidate();
    return false;
}

bool ScreenshotEditor::FeatureUsed() {
    if (!EnsureImage()) { return false; }
    if (callbacks_.on_feature_used) { callbacks_.on_feature_used(); }
    return true;
}

void ScreenshotEditor::NotifyMutation(uint64_t previous_revision) {
    if (document_.revision() != previous_revision && callbacks_.on_document_committed) {
        callbacks_.on_document_committed();
    }
}

void ScreenshotEditor::ImagePointer(UINT message, POINT point) {
    if (!visible_ || modal_active_) { return; }
    if (exporting()) {
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) { RefuseWhileExporting(); }
        return;
    }
    switch (message) {
        case WM_LBUTTONDOWN:
            if (FeatureUsed()) { BeginStroke(point); }
            break;
        case WM_LBUTTONDBLCLK: {
            if (!FeatureUsed()) { break; }
            const auto hit = document_.HitTest(ToImagePoint(point), 5.0f / view_.zoom);
            if (hit && IsTextTool(document_.annotations()[*hit].tool)) {
                CancelStroke();
                text_editor_.Start(hit, point);
                text_editor_.ForwardDoubleClick(point);
            } else if (text_editor_.editing()) {
                // A blank double-click is the continuation of the first press,
                // not another creation request. It can only finish an edit.
                text_editor_.Commit();
                Select({});
            } else if (!IsTextTool(tool_)) {
                BeginStroke(point);
            }
            break;
        }
        case WM_MOUSEMOVE: UpdateStroke(point); break;
        case WM_LBUTTONUP: EndStroke(point); break;
        case WM_CAPTURECHANGED: CancelStroke(); break;
        default: break;
    }
}

void ScreenshotEditor::Keyboard(UINT message, WPARAM key, LPARAM flags) {
    if (visible_ && !modal_active_) { HandleMessage(hwnd_, message, key, flags); }
}

bool ScreenshotEditor::CompleteCopy() {
    if (exporting()) {
        RefuseWhileExporting();
        return false;
    }
    if (!EnsureImage()) { return false; }
    completing_ = true;
    text_editor_.Commit();
    completing_ = false;
    // Composited here: the worker never sees the editor's own pixels.
    platform::BgraImage image = Composite();
    if (image.empty()) {
        ui::ShowCaptureStatusNotice(region_, strings::Get(IDS_EDITOR_NOTICE_NOTHING_TO_COPY));
        Invalidate();
        return false;
    }
    return StartExport(platform::ImageExportTarget::Clipboard,
                       std::make_shared<const platform::BgraImage>(std::move(image)), {});
}

bool ScreenshotEditor::CompletePin() {
    if (exporting()) {
        RefuseWhileExporting();
        return false;
    }
    if (!callbacks_.on_pin || !EnsureImage()) { return false; }
    platform::BgraImage image = CompositeCommitted();
    if (image.empty()) {
        ui::ShowCaptureStatusNotice(region_, strings::Get(IDS_EDITOR_NOTICE_PIN_FAILED));
        Invalidate();
        return false;
    }
    if (!callbacks_.on_pin(std::move(image), region_)) {
        // Failure safety: the session stays open so no capture is lost.
        ui::ShowCaptureStatusNotice(region_, strings::Get(IDS_EDITOR_NOTICE_PIN_FAILED));
        Invalidate();
        return false;
    }
    platform::LogMessage(L"Screenshot pinned to the screen");
    Close(true);
    return true;
}

void ScreenshotEditor::RequestDiscard() {
    if (modal_active_) { return; }  // Already asking, or a file dialog is open.
    if (exporting()) {
        // The image is being copied or saved; the editor closes when that ends.
        RefuseWhileExporting();
        return;
    }
    if ((has_annotations() || document_mode_) && callbacks_.on_confirm_discard) {
        // The workspace stays enabled under the question; it must not draw.
        modal_active_ = true;
        const bool discard = callbacks_.on_confirm_discard();
        modal_active_ = false;
        if (!discard) { return; }
    }
    Close(false);
}

void ScreenshotEditor::Close(bool exported) {
    if (exporting()) {
        // Only the end of the session closes an editor during an export.
        export_.Discard();
        export_.End();
    }
    Hide();
    if (hwnd_ != nullptr) {
        ::ShowWindow(hwnd_, SW_HIDE);
    }
    visible_ = false;
    // The editing session is over: drop the whole command history before anyone
    // can reopen the window, so undo/redo never leaks across captures.
    ResetSession();
    if (!closed_reported_) {
        closed_reported_ = true;
        if (callbacks_.on_closed) {
            callbacks_.on_closed(exported);
        }
    }
}

void ScreenshotEditor::Destroy() {
    export_.Discard();
    if (export_.running()) { export_.End(); }
    context_panel_.DestroyBrushPopup();
    text_editor_.DestroyHost();
    context_panel_.DestroyIsland();
    text_editor_.ReleaseFont();
    ResetSession();

    toolbar_.DestroyTooltip();
    painter_.ReleaseDevice();
    if (hwnd_ != nullptr) {
        platform::UnbindWindowOwner(hwnd_);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (toolbar_font_) {
        ::DeleteObject(toolbar_font_);
        toolbar_font_ = nullptr;
    }
    source_image_ = platform::BgraImage{};
    document_mode_ = false;
    visible_ = false;
}

void ScreenshotEditor::Invalidate() const {
    SyncToolbarControls();
    if (has_image() && callbacks_.on_image_invalidated) { callbacks_.on_image_invalidated(region_); }
}

RECT ScreenshotEditor::DesktopDamage(const RECT& source_damage) const {
    return platform::IntersectRects(view_.DesktopPixels(source_damage), region_);
}

void ScreenshotEditor::InvalidateImage(const RECT& source_damage) const {
    if (!has_image() || !callbacks_.on_image_invalidated) { return; }
    const RECT damage = DesktopDamage(source_damage);
    if (!platform::IsEmptyRect(damage)) { callbacks_.on_image_invalidated(damage); }
}

void ScreenshotEditor::ResetFixedView() {
    view_ = ImageView{};
    view_.viewport = source_bounds_;
    view_.image_width = source_image_.width;
    view_.image_height = source_image_.height;
}

void ScreenshotEditor::ApplyView(const ImageView& view, bool notify) {
    const bool moved = ::EqualRect(&view.viewport, &region_) == FALSE;
    view_ = view;
    region_ = view.viewport;
    if (text_editor_.editing()) { text_editor_.Layout(); }
    // The workspace moves its image plane before anything is repainted into it.
    if (notify && callbacks_.on_view_changed) { callbacks_.on_view_changed(view_); }
    if (moved && hwnd_ && !island_user_positioned_) { context_panel_.Place(true); }
    Invalidate();
}

void ScreenshotEditor::ScrollDocument(float delta_x, float delta_y) {
    if (!document_mode_ || !has_image()) { return; }
    const ImageView next = LayoutImageView(source_image_.width, source_image_.height, view_area_, view_preferred_left_,
                                           view_.zoom, view_.scroll_x + delta_x, view_.scroll_y + delta_y);
    if (next.scroll_x != view_.scroll_x || next.scroll_y != view_.scroll_y) { ApplyView(next); }
}

void ScreenshotEditor::ZoomDocument(float zoom, POINT anchor) {
    if (!document_mode_ || !has_image()) { return; }
    // Zoom around a point of the picture: the pointer when it is over the
    // viewport, otherwise the viewport's centre.
    if (::PtInRect(&region_, anchor) == FALSE) {
        anchor = POINT{(region_.left + region_.right) / 2, (region_.top + region_.bottom) / 2};
    }
    const ImageView next = ZoomImageView(view_, view_area_, view_preferred_left_, zoom, anchor);
    if (next.zoom != view_.zoom) { ApplyView(next); }
}

void ScreenshotEditor::Wheel(int delta, bool control, bool shift, POINT desktop_point) {
    if (!document_mode_ || !visible_ || !has_image() || gesture_.active() || delta == 0) { return; }
    if (control) {
        ZoomDocument(StepZoom(view_.zoom, delta > 0 ? 1 : -1), desktop_point);
        return;
    }
    // One wheel notch moves 96 DIP of the screen, whatever the scale.
    const float step = 96.0f * scale_ / view_.zoom * (static_cast<float>(delta) / static_cast<float>(WHEEL_DELTA));
    if (shift) {
        ScrollDocument(-step, 0.0f);
    } else {
        ScrollDocument(0.0f, -step);
    }
}

platform::BgraImage ScreenshotEditor::TakeImage() {
    platform::BgraImage image = std::move(source_image_);
    source_image_ = platform::BgraImage{};
    return image;
}

// ---------------------------------------------------------------------------
// Interaction
// ---------------------------------------------------------------------------

bool ScreenshotEditor::WantsPointer(POINT point) const {
    // While exporting, a click on the image is refused here instead of
    // completing the screenshot a second time.
    if (exporting() || text_editor_.editing() || gesture_.active() || selected_) { return true; }
    const auto p = ToImagePoint(point);
    return tool_ != ToolId::Pointer || document_.HitTest(p, 5.0f / view_.zoom).has_value();
}
HCURSOR ScreenshotEditor::ImageCursor(POINT point) const {
    if (exporting()) { return ::LoadCursorW(nullptr, IDC_APPSTARTING); }
    const auto p = ToImagePoint(point);
    if (selected_ && *selected_ < document_.annotations().size()) {
        const auto& selected = document_.annotations()[*selected_];
        if (const auto handle = HandleAt(selected, p, HandleReach())) {
            return ::LoadCursorW(nullptr, selected.Handles().size() == 2 ? IDC_CROSS : *handle % 2 == 0 ? IDC_SIZENWSE
                                                                                                        : IDC_SIZENESW);
        }
    }
    const bool movable = document_.HitTest(p, 5.0f / view_.zoom).has_value();
    return ::LoadCursorW(nullptr, movable ? IDC_SIZEALL : CursorFor(tool_));
}
void ScreenshotEditor::BeginStroke(POINT point) {
    context_panel_.ShowBrushPopup(false);
    if (text_editor_.editing()) {
        // Repeated clicks on the active object keep its editing session alive.
        // Only an actual outside click commits; that click never creates text.
        if (selected_ && document_.annotations()[*selected_].HitTest(ToImagePoint(point), 5.0f / view_.zoom)) {
            text_editor_.ForwardClick(point);
            return;
        }
        text_editor_.Commit();
        Select({});
        // Commit can remove an empty annotation and shift later indices.
        const auto hit = document_.HitTest(ToImagePoint(point), 5.0f / view_.zoom);
        if (hit && IsTextTool(document_.annotations()[*hit].tool)) {
            text_editor_.Start(hit, point);
        }
        return;
    }
    if (!visible_) { return; }
    const auto p = ToImagePoint(point);
    std::optional<size_t> handle;
    if (const Annotation* selected = SelectedAnnotation()) { handle = HandleAt(*selected, p, HandleReach()); }
    // Hover-hit objects are selectable and movable with every creation tool.
    // Handles appear only after an explicit selection click.
    const std::optional<size_t> hit = handle ? selected_ : document_.HitTest(p, 5.0f / view_.zoom);
    if (hit) {
        Select(hit);
        gesture_.BeginTransform(document_.annotations()[*hit], p, handle);
        context_owns_transaction_ = false;
        document_.BeginTransaction();
        return;
    }
    if (tool_ == ToolId::Watermark) { return; }
    const bool leave_text_selection = IsTextTool(tool_) && selected_ && IsTextTool(document_.annotations()[*selected_].tool);
    Select({});
    // A selected text object is still the current interaction target after a
    // select/drag. Its first outside press only leaves that state; a later
    // blank press with no active selection may create the next text object.
    if (leave_text_selection) { return; }
    if (tool_ == ToolId::Pointer) { return; }
    if (IsTextTool(tool_)) {
        text_editor_.Start({}, point);
        return;
    }
    Annotation stroke;
    stroke.tool = tool_;
    stroke.style = style_;
    stroke.points = {p, p};
    if (tool_ == ToolId::Spotlight)
        for (const auto& a : document_.annotations())
            if (a.tool == ToolId::Spotlight) {
                stroke.style.opacity = a.style.opacity;
                break;
            }
    gesture_.BeginStroke(std::move(stroke));
    InvalidateImage(gesture_.PendingDamage(scale_, view_.zoom));
}
void ScreenshotEditor::UpdateStroke(POINT point) {
    const auto p = ToImagePoint(point);
    if (gesture_.transforming() && selected_) {
        if (*selected_ >= document_.annotations().size()) { return; }
        auto updated = gesture_.Transformed(p, source_image_.width, source_image_.height);
        // Only the annotation where it was and where it is, with its
        // selection chrome, is repainted. Pixels a moved effect changes
        // elsewhere are found when the paint recomputes the effects
        // (RebuildRedactedBase). The toolbar does not change during the drag;
        // EndStroke brings it up to date.
        const size_t index = *selected_;
        const RECT before = AnnotationDamage(document_.annotations()[index], true, scale_, view_.zoom);
        const uint64_t revision = document_.revision();
        document_.Replace(index, std::move(updated));
        if (document_.revision() == revision) { return; }
        const RECT after = AnnotationDamage(document_.annotations()[index], true, scale_, view_.zoom);
        RECT damage{};
        ::UnionRect(&damage, &before, &after);
        InvalidateImage(damage);
        return;
    }
    // A spotlight that switches the darkening on changes every pixel; the
    // paint that recomputes it invalidates the rest (RebuildRedactedBase).
    if (const auto damage = gesture_.ExtendStroke(p, scale_, view_.zoom)) { InvalidateImage(*damage); }
}
void ScreenshotEditor::EndStroke(POINT point) {
    if (gesture_.transforming()) {
        UpdateStroke(point);
        gesture_.EndTransform();
        document_.CommitTransaction();
        // Delete or undo during the drag leaves no selected annotation to compare.
        const bool moved = selected_ && *selected_ < document_.annotations().size() && !gesture_.original().Same(document_.annotations()[*selected_]);
        if (callbacks_.on_document_committed && moved) { callbacks_.on_document_committed(); }
        Invalidate();
        return;
    }
    if (!gesture_.pending() || !gesture_.drawing()) { return; }
    const auto revision = document_.revision();
    UpdateStroke(point);
    if (auto stroke = gesture_.FinishStroke()) {
        document_.Apply(std::move(*stroke));
        selected_.reset();
    }
    ReflowToolbar();
    Invalidate();
    NotifyMutation(revision);
}
void ScreenshotEditor::CancelStroke() {
    if (gesture_.transforming()) {
        document_.CancelTransaction();
        gesture_.EndTransform();
        Invalidate();
    }
    if (!gesture_.drawing()) { return; }
    // A cancelled spotlight takes its darkening back from the whole picture;
    // the paint that recomputes the effects invalidates what lies outside.
    InvalidateImage(gesture_.CancelStroke(scale_, view_.zoom));
}

// ---------------------------------------------------------------------------
// Text field owner
// ---------------------------------------------------------------------------

TextEditorView ScreenshotEditor::text_view() const {
    return {view_.origin(), view_.zoom, scale_, document_mode_ ? region_ : source_bounds_, region_};
}
HWND ScreenshotEditor::CreateTextHost(POINT point) {
    // This title identifies the text host to tests (FindWindow); it is not localized.
    return ::CreateWindowExW(kEditorExStyle, kEditorClassName, L"Edit annotation text", kEditorStyle,
                             point.x, point.y, 100, 50, hwnd_, nullptr, ::GetModuleHandleW(nullptr), this);
}
void ScreenshotEditor::BeginTextTransaction() {
    context_owns_transaction_ = false;
    document_.BeginTransaction();
}
void ScreenshotEditor::BeginMoveFromText(POINT point) {
    if (!visible_ || !selected_) { return; }
    gesture_.BeginTransform(document_.annotations()[*selected_], ToImagePoint(point), std::nullopt);
    context_owns_transaction_ = false;
    document_.BeginTransaction();
    ::SetCapture(hwnd_);
    ::SetFocus(hwnd_);
}
void ScreenshotEditor::TextCommitted() {
    gesture_.ForgetPending();
    if (callbacks_.on_document_committed) { callbacks_.on_document_committed(); }
    Invalidate();
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

void ScreenshotEditor::RebuildRedactedBase(const RECT* painting) {
    if (!has_image()) { return; }
    const RECT changed = painter_.UpdateEffects(source_image_, document_, gesture_.pending());
    if (::IsRectEmpty(&changed)) { return; }
    // Whatever invalidated this paint, every changed pixel reaches the
    // screen: what the paint does not cover is invalidated for the next one,
    // which finds nothing left to recompute.
    const RECT shown = DesktopDamage(changed);
    RECT covered{};
    if (!platform::IsEmptyRect(shown) && (painting == nullptr || !::IntersectRect(&covered, &shown, painting) || !::EqualRect(&covered, &shown))) {
        InvalidateImage(changed);
    }
}

void ScreenshotEditor::RenderImage(HDC dc, const RECT& bounds, const RECT* repaint) {
    if (!has_image() || !platform::GraphicsEnvironment::Get().EnsureInitialized() || !dc) { return; }
    RECT client{0, 0, platform::RectWidth(bounds), platform::RectHeight(bounds)};
    if (repaint) { client = platform::IntersectRects(client, *repaint); }
    RECT painting = client;
    ::OffsetRect(&painting, bounds.left, bounds.top);
    RebuildRedactedBase(&painting);
    painter_.Paint(dc, POINT{bounds.left, bounds.top}, client,
                   {source_image_, document_, gesture_.pending(), SelectedAnnotation(), view_, scale_, document_mode_});
}

// ---------------------------------------------------------------------------
// Export
// ---------------------------------------------------------------------------

platform::BgraImage ScreenshotEditor::Composite() {
    RebuildRedactedBase();
    return CompositeAnnotations(painter_.base(), document_.annotations());
}
platform::BgraImage ScreenshotEditor::CompositeCommitted() {
    completing_ = true;
    text_editor_.Commit();
    completing_ = false;
    return Composite();
}

bool ScreenshotEditor::SaveToFile() {
    if (exporting()) {
        RefuseWhileExporting();
        return false;
    }
    if (!EnsureImage()) { return false; }
    text_editor_.Commit();
    // Committing the text can complete the screenshot, which copies it.
    if (!visible_ || exporting()) { return false; }
    platform::BgraImage composite = Composite();
    if (composite.empty()) {
        ui::ShowCaptureStatusNotice(region_, strings::Get(IDS_EDITOR_NOTICE_NOTHING_TO_SAVE));
        Invalidate();
        return false;
    }
    auto image = std::make_shared<const platform::BgraImage>(std::move(composite));
    auto destination = ChooseSaveDestination(true);
    if (!destination || !visible_) { return false; }  // Cancelled: keep editing.
    return StartExport(platform::ImageExportTarget::File, std::move(image), std::move(*destination));
}

std::optional<ui::ImageSaveDestination> ScreenshotEditor::ChooseSaveDestination(bool allow_quick) {
    bool dialog = false;
    auto destination = ui::ChooseImageDestination(hwnd_, settings_, allow_quick, [&] {
        // Topmost owned islands and combo lists must not cover a native file
        // dialog. Freeze their timers/placement during its nested message loop.
        dialog = true;
        modal_active_ = true;
        context_panel_.ShowBrushPopup(false);
        context_panel_.StopForDialog();
        toolbar_.SuspendTooltips();
        ::ShowWindow(context_panel_.island(), SW_HIDE);
    });
    if (dialog) {
        modal_active_ = false;
        toolbar_.ResumeTooltips();
        if (visible_) { context_panel_.Place(); }
    }
    return destination;
}

bool ScreenshotEditor::StartExport(platform::ImageExportTarget target, std::shared_ptr<const platform::BgraImage> image,
                                   ui::ImageSaveDestination destination) {
    if (!export_.Start(hwnd_, region_, target, std::move(image), std::move(destination))) {
        // Another export of Easnap is still running, from a pin or a Scrollshot.
        RefuseWhileExporting();
        return false;
    }
    return true;
}

void ScreenshotEditor::ExportStarted() {
    context_panel_.ShowBrushPopup(false);
    // The property island changes the image as well.
    if (context_panel_.island()) { ::EnableWindow(context_panel_.island(), FALSE); }
    SyncToolbarControls();
}

void ScreenshotEditor::ExportEnded() {
    if (context_panel_.island()) { ::EnableWindow(context_panel_.island(), TRUE); }
    SyncToolbarControls();
}

void ScreenshotEditor::OnExportCompleted(platform::ImageExportJob::Generation generation) {
    std::optional<FinishedExport> finished = export_.TakeResult(generation);
    if (!finished) { return; }  // From an export that was dropped.
    platform::ImageExportResult& result = finished->result;
    std::shared_ptr<const platform::BgraImage> image = std::move(finished->image);
    const ui::ImageSaveDestination destination = std::move(finished->destination);
    ui::RefreshCursor();
    const bool published = result.status == platform::ImageExportStatus::Succeeded &&
                           result.target == platform::ImageExportTarget::Clipboard &&
                           platform::PublishClipboardImage(hwnd_, result.clipboard);
    switch (ui::ChooseImageExportOutcome(result.status, result.target, published, destination.quick, visible_)) {
        case ui::ImageExportOutcome::Copied:
            platform::LogMessage(L"Screenshot copied to the clipboard");
            ui::ShowCaptureCopiedNotice(region_);
            Close(true);
            return;
        case ui::ImageExportOutcome::Saved:
            ui::RecordImageSaved(settings_, destination);
            if (destination.quick) {
                platform::LogMessage(L"Screenshot saved without a dialog");
                ui::ShowCaptureSavedNotice(region_);
            } else {
                platform::LogMessage(L"Screenshot exported successfully");
            }
            Close(true);
            return;
        case ui::ImageExportOutcome::RetryWithDialog: {
            // The screenshots folder could not be written: the dialog offers
            // every other place for the same image.
            auto chosen = ChooseSaveDestination(false);
            if (chosen && visible_ &&
                StartExport(platform::ImageExportTarget::File, std::move(image), std::move(*chosen))) {
                return;
            }
            break;
        }
        case ui::ImageExportOutcome::CopyFailed:
            // Failure safety: the session stays open so no capture is lost.
            // Also when the image was prepared but the clipboard could not be
            // opened.
            ui::ShowCaptureStatusNotice(region_, strings::Get(IDS_EDITOR_NOTICE_CLIPBOARD_UNAVAILABLE));
            break;
        case ui::ImageExportOutcome::SaveFailed:
            ui::ShowCaptureStatusNotice(region_, strings::Get(IDS_EDITOR_NOTICE_SAVE_FAILED));
            break;
        case ui::ImageExportOutcome::Cancelled: break;
    }
    Invalidate();
    if (callbacks_.on_export_ended) { callbacks_.on_export_ended(); }
}

void ScreenshotEditor::RefuseWhileExporting() { ::MessageBeep(MB_ICONWARNING); }

}  // namespace easnap::editor
