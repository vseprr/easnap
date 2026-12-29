// Easnap - screenshot annotation editor: window messages, keys and buttons.
//
// The other half of ScreenshotEditor is screenshot_editor.cpp: the session,
// the document, the image and its export. What a message, a shortcut or a
// button does starts here and is carried out there.
#include "editor/screenshot_editor.h"

#include <windowsx.h>

#include <algorithm>
#include <utility>

#include "editor/annotation_tools.h"
#include "editor/key_commands.h"
#include "editor/toolbar_item.h"
#include "platform/app_messages.h"
#include "platform/screen_geometry.h"
#include "ui/control_ids.h"
#include "ui/native_window.h"
#include "ui/popup_menu.h"
#include "ui/ui_theme.h"

namespace easnap::editor {

// ---------------------------------------------------------------------------
// Messages
// ---------------------------------------------------------------------------

LRESULT ScreenshotEditor::HandleMessage(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (ui::ConsumePopupInput(message, wparam)) { return 0; }
    if (message == platform::kMsgImageExportCompleted && hwnd == hwnd_) {
        OnExportCompleted(static_cast<platform::ImageExportJob::Generation>(wparam));
        return 0;
    }
    if (message == WM_SETCURSOR && exporting()) { return OnBusyCursor(); }
    // The property island's timers, slider scrolls and font size list.
    if (const auto handled = context_panel_.HandleMessage(hwnd, message, wparam, lparam)) { return *handled; }
    // The typing pointer's timer and the text field's control colour.
    if (const auto handled = text_editor_.HandleMessage(message, wparam, lparam)) { return *handled; }
    const bool auxiliary = hwnd_ && hwnd != hwnd_;
    if (auxiliary) {
        if (const auto handled = OnAuxiliaryMessage(hwnd, message, wparam)) { return *handled; }
    }
    if (message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX || message == WM_CTLCOLORSTATIC) {
        return ui::ControlBackground(wparam, ui::theme::Current().text);
    }
    switch (message) {
        case ui::theme::kChangedMessage: return OnThemeChanged(hwnd);
        case WM_COMMAND: OnCommand(LOWORD(wparam), HIWORD(wparam)); return 0;
        case WM_PRINTCLIENT: toolbar_.Paint(reinterpret_cast<HDC>(wparam), scale_); return 0;
        case WM_NCHITTEST: return OnNcHitTest(hwnd, lparam);
        case WM_NCLBUTTONDBLCLK: return OnGripDoubleClick(wparam);
        case WM_NCLBUTTONDOWN:
            if (OnGripPress(wparam)) { return 0; }
            break;
        case WM_ENTERSIZEMOVE: return OnEnterSizeMove(auxiliary);
        case WM_WINDOWPOSCHANGED: OnWindowPosChanged(auxiliary); break;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: return OnPaint(hwnd);
        case WM_SIZE: return OnSize(wparam, lparam);
        case WM_GETMINMAXINFO: return OnGetMinMaxInfo(lparam);
        case WM_DPICHANGED: return OnDpiChanged(hwnd, wparam, lparam);
        case WM_MOVING: return OnMoving(lparam);
        case WM_MOUSEMOVE: return OnPointerMove(hwnd, lparam);
        case WM_LBUTTONDOWN: return OnPointerDown(hwnd, lparam);
        case WM_LBUTTONDBLCLK: return OnPointerDoubleClick();
        case WM_LBUTTONUP: return OnPointerUp(hwnd, lparam);
        case WM_CAPTURECHANGED: return OnCaptureChanged();
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL: return OnMouseWheel(message, wparam, lparam);
        case WM_CHAR: text_editor_.OnCharacter(static_cast<wchar_t>(wparam)); return 0;
        case WM_KEYDOWN: OnKeyDown(wparam, lparam); return 0;
        case WM_CLOSE: RequestDiscard(); return 0;
        case WM_DESTROY: return 0;
        default: break;
    }
    return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT ScreenshotEditor::OnBusyCursor() {
    ::SetCursor(::LoadCursorW(nullptr, IDC_APPSTARTING));
    return TRUE;
}

std::optional<LRESULT> ScreenshotEditor::OnAuxiliaryMessage(HWND hwnd, UINT message, WPARAM wparam) {
    if (message == WM_SIZE || message == WM_DPICHANGED || message == WM_GETMINMAXINFO) { return 0; }
    if (message == WM_NCHITTEST) { return HTCLIENT; }
    if (message == WM_PAINT || message == WM_PRINTCLIENT) {
        PAINTSTRUCT ps{};
        HDC dc = message == WM_PAINT ? ::BeginPaint(hwnd, &ps) : reinterpret_cast<HDC>(wparam);
        if (hwnd == text_editor_.host()) {
            RECT bounds{};
            ::GetWindowRect(hwnd, &bounds);
            RenderImage(dc, bounds);
        } else {
            context_panel_.Paint(dc, hwnd);
        }
        if (message == WM_PAINT) { ::EndPaint(hwnd, &ps); }
        return 0;
    }
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP || message == WM_MOUSEMOVE || message == WM_CAPTURECHANGED) { return 0; }
    return std::nullopt;
}

LRESULT ScreenshotEditor::OnThemeChanged(HWND hwnd) {
    ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    return 0; // No document/history/fade/placement work.
}

LRESULT ScreenshotEditor::OnNcHitTest(HWND hwnd, LPARAM lparam) {
    POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    ::ScreenToClient(hwnd, &point);
    if (::ChildWindowFromPointEx(hwnd, point, CWP_SKIPINVISIBLE) == hwnd) { return HTCAPTION; }
    return HTCLIENT;
}

LRESULT ScreenshotEditor::OnGripDoubleClick(WPARAM hit) {
    if (hit == HTCAPTION) { FeatureUsed(); }
    return 0; // Grip double-click never maximizes or completes.
}

bool ScreenshotEditor::OnGripPress(WPARAM hit) {
    // The grip is part of the floating toolbar. Fix the image before
    // Windows enters its native move loop; moving the island remains allowed.
    return hit == HTCAPTION && !FeatureUsed();
}

LRESULT ScreenshotEditor::OnEnterSizeMove(bool auxiliary) {
    if (!auxiliary) { island_user_positioned_ = true; }
    return 0;
}

void ScreenshotEditor::OnWindowPosChanged(bool auxiliary) {
    if (!auxiliary) { context_panel_.Place(); }
}

LRESULT ScreenshotEditor::OnPaint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC dc = ::BeginPaint(hwnd, &ps);
    toolbar_.Paint(dc, scale_);
    ::EndPaint(hwnd, &ps);
    return 0;
}

LRESULT ScreenshotEditor::OnSize(WPARAM kind, LPARAM lparam) {
    if (kind == SIZE_MINIMIZED) {
        return 0;
    }
    const int width = static_cast<int>(LOWORD(lparam));
    const int height = static_cast<int>(HIWORD(lparam));
    LayoutClient(width, height);
    Invalidate();
    return 0;
}

LRESULT ScreenshotEditor::OnDpiChanged(HWND hwnd, WPARAM wparam, LPARAM lparam) {
    scale_ = static_cast<float>(HIWORD(wparam)) / 96.0f;
    CreateTextFormats();
    const auto* suggested = reinterpret_cast<const RECT*>(lparam);
    if (suggested != nullptr) {
        const auto monitor = platform::MonitorForRect(*suggested);
        RECT available = monitor.work_area;
        available.top = std::max(available.top, monitor.bounds.top + ui::theme::Scaled(ui::theme::kModeIslandHeight, scale_));
        const LONG width = std::min(platform::RectWidth(available), static_cast<LONG>(kIslandWidth * scale_));
        BuildToolbar(static_cast<float>(width));
        const LONG height = toolbar_.height();
        const RECT placement = platform::ClampRectToBounds(
            RECT{suggested->left, suggested->top, suggested->left + width, suggested->top + height}, available);
        ::SetWindowPos(hwnd, nullptr, placement.left, placement.top, platform::RectWidth(placement),
                       platform::RectHeight(placement), SWP_NOZORDER | SWP_NOACTIVATE);
    }
    // CreateTextFormats replaced the shared font; the context island
    // still holds the deleted handle until its controls are resynced.
    context_panel_.Sync();
    Invalidate();
    return 0;
}

LRESULT ScreenshotEditor::OnMoving(LPARAM lparam) {
    auto* proposed = reinterpret_cast<RECT*>(lparam);
    if (proposed) {
        const auto monitor = platform::MonitorForRect(*proposed);
        RECT available = monitor.work_area;
        available.top = std::max(available.top, monitor.bounds.top +
                                                    ui::theme::Scaled(ui::theme::kModeIslandHeight, monitor.scale()));
        *proposed = platform::ClampRectToBounds(*proposed, available);
    }
    return TRUE;
}

LRESULT ScreenshotEditor::OnPointerMove(HWND hwnd, LPARAM lparam) {
    const POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    if ((gesture_.active()) && ::GetCapture() == hwnd) {
        POINT desktop = pt;
        ::ClientToScreen(hwnd, &desktop);
        UpdateStroke(desktop);
    }
    return 0;
}

LRESULT ScreenshotEditor::OnPointerDown(HWND hwnd, LPARAM lparam) {
    ::SetFocus(hwnd);
    const POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    if (const auto item = toolbar_.HitTest(pt)) {
        OnToolbarActivated(*item);
    } else {
        FeatureUsed();
    } // Padding and empty toolbar space also fix the image.
    return 0;
}

LRESULT ScreenshotEditor::OnPointerDoubleClick() {
    FeatureUsed();
    return 0;
}

LRESULT ScreenshotEditor::OnPointerUp(HWND hwnd, LPARAM lparam) {
    // Finish the stroke *before* releasing capture: ReleaseCapture sends
    // WM_CAPTURECHANGED synchronously, which cancels an unfinished one.
    if (gesture_.active()) {
        POINT desktop{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ::ClientToScreen(hwnd, &desktop);
        EndStroke(desktop);
    }
    if (::GetCapture() == hwnd) {
        ::ReleaseCapture();
    }
    return 0;
}

LRESULT ScreenshotEditor::OnCaptureChanged() {
    // Losing capture (alt-tab, resize, ...) must not leave a half stroke.
    CancelStroke();
    return 0;
}

LRESULT ScreenshotEditor::OnMouseWheel(UINT message, WPARAM wparam, LPARAM lparam) {
    // An island that holds the focus receives the wheel where Windows
    // routes it by focus. It belongs to the document all the same.
    const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
    const WORD keys = GET_KEYSTATE_WPARAM(wparam);
    const bool horizontal = message == WM_MOUSEHWHEEL;
    Wheel(horizontal ? -delta : delta, (keys & MK_CONTROL) != 0, horizontal || (keys & MK_SHIFT) != 0,
          POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)});
    return 0;
}

// ---------------------------------------------------------------------------
// Buttons and keys
// ---------------------------------------------------------------------------

void ScreenshotEditor::OnCommand(int id, int notification) {
    if (id == IDCANCEL) {
        RequestDiscard();
        return;
    }
    // The text field's EN_CHANGE.
    if (text_editor_.HandleCommand(id, notification)) { return; }
    // The property island's font size box, watermark field and clear button.
    if (context_panel_.HandleCommand(id, notification) || context_panel_.syncing()) { return; }
    if (notification == BN_CLICKED) {
        if (const auto item = toolbar_.Find(id)) {
            OnToolbarActivated(*item);
            return;
        }
        if (const auto item = context_panel_.Find(id)) { OnToolbarActivated(*item); }
    }
}

void ScreenshotEditor::OnKeyDown(WPARAM key, LPARAM flags) {
    if (exporting()) {
        // Nothing may change or end the image while it is copied or saved.
        if (key != VK_CONTROL && key != VK_SHIFT && key != VK_MENU) { RefuseWhileExporting(); }
        return;
    }
    if (text_editor_.ForwardKeyDown(key, flags)) { return; }
    if (key == VK_ESCAPE && (gesture_.active() || document_.in_transaction())) {
        // The rollback can remove the selected annotation (a watermark created in this transaction).
        CancelStroke();
        document_.CancelTransaction();
        if (selected_ && *selected_ >= document_.annotations().size()) { selected_.reset(); }
        // In the watermark field Esc reverts what was typed since the field
        // took the focus. The focus stays there, so the next Esc reverts what
        // is typed after this one, however often it is pressed.
        if (context_owns_transaction_ && ::GetFocus() == context_panel_.Control(kWatermarkTextEdit) && PropertiesOf(ContextTool()).watermark) {
            document_.BeginTransaction();
        } else {
            context_owns_transaction_ = false;
        }
        context_panel_.Sync();
        Invalidate();
        return;
    }
    if (key == VK_ESCAPE && selected_) {
        Select({});
        return;
    }
    if (key == VK_DELETE && selected_) {
        document_.Remove(*selected_);
        Select({});
        return;
    }
    if (selected_ && *selected_ < document_.annotations().size() && key >= VK_LEFT && key <= VK_DOWN) {
        auto a = document_.annotations()[*selected_];
        const float step = (::GetKeyState(VK_SHIFT) & 0x8000) ? 10.0f : 1.0f;
        for (auto& p : a.points) {
            p.x += key == VK_LEFT ? -step : key == VK_RIGHT ? step
                                                            : 0;
            p.y += key == VK_UP ? -step : key == VK_DOWN ? step
                                                         : 0;
        }
        document_.Replace(*selected_, std::move(a));
        Invalidate();
        return;
    }
    if (key == VK_TAB) {
        ::SetFocus(::GetDlgItem(hwnd_, kToolButtons.first));
        return;
    }
    const bool control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (const auto command = FindKeyCommand(key, control, shift, document_mode_)) { RunKeyCommand(*command); }
}

void ScreenshotEditor::RunKeyCommand(KeyCommand command) {
    const float page = static_cast<float>(platform::RectHeight(region_)) / view_.zoom * 0.9f;
    const POINT centre{(region_.left + region_.right) / 2, (region_.top + region_.bottom) / 2};
    switch (command) {
        case KeyCommand::ScrollPageUp: ScrollDocument(0.0f, -page); return;
        case KeyCommand::ScrollPageDown: ScrollDocument(0.0f, page); return;
        case KeyCommand::ScrollToTop: ScrollDocument(0.0f, -static_cast<float>(source_image_.height)); return;
        case KeyCommand::ScrollToBottom: ScrollDocument(0.0f, static_cast<float>(source_image_.height)); return;
        case KeyCommand::ScrollUp: ScrollDocument(0.0f, -48.0f * scale_ / view_.zoom); return;
        case KeyCommand::ScrollDown: ScrollDocument(0.0f, 48.0f * scale_ / view_.zoom); return;
        case KeyCommand::ScrollLeft: ScrollDocument(-48.0f * scale_ / view_.zoom, 0.0f); return;
        case KeyCommand::ScrollRight: ScrollDocument(48.0f * scale_ / view_.zoom, 0.0f); return;
        case KeyCommand::ZoomIn: ZoomDocument(StepZoom(view_.zoom, 1), centre); return;
        case KeyCommand::ZoomOut: ZoomDocument(StepZoom(view_.zoom, -1), centre); return;
        case KeyCommand::ZoomToFitWidth: ZoomDocument(FitWidthZoom(source_image_.width, view_area_), centre); return;
        case KeyCommand::ZoomToActualSize: ZoomDocument(1.0f, centre); return;
        case KeyCommand::Undo:
        case KeyCommand::Redo: {
            // The selection is cleared even when the image cannot be fixed.
            selected_.reset();
            if (!FeatureUsed()) { return; }
            const auto revision = document_.revision();
            if (command == KeyCommand::Redo) {
                document_.Redo();
            } else {
                document_.Undo();
            }
            Invalidate();
            NotifyMutation(revision);
            return;
        }
        case KeyCommand::Copy:
            if (!FeatureUsed()) { return; }
            CompleteCopy();
            return;
        case KeyCommand::Save:
            if (!FeatureUsed()) { return; }
            SaveToFile();
            return;
        case KeyCommand::Pin:
            if (!FeatureUsed()) { return; }
            CompletePin();
            return;
        case KeyCommand::Discard: RequestDiscard(); return;
        case KeyCommand::None: return;  // No row names it; see EveryKeyBindingHasCommand.
    }
}

void ScreenshotEditor::OnToolbarActivated(ToolbarItem item) {
    if (exporting() && !(item.kind == ToolbarItem::Kind::Command && item.command == kCommandTheme)) {
        RefuseWhileExporting();
        return;
    }
    if (item.kind == ToolbarItem::Kind::Command && item.command == kCommandCancel) {
        RequestDiscard();
        return;
    }
    if (item.kind == ToolbarItem::Kind::Command && item.command == kCommandScrollshot) {
        if (!has_image() && callbacks_.on_scrollshot) { callbacks_.on_scrollshot(); }
        return;
    }
    if (item.kind == ToolbarItem::Kind::Command && item.command == kCommandTheme) {
        const auto value = ui::theme::Preference() == app::AppearanceTheme::Light ? app::AppearanceTheme::Dark : app::AppearanceTheme::Light;
        if (callbacks_.on_appearance) {
            callbacks_.on_appearance(value);
        } else {
            ui::theme::ApplyPreference(value);
            ui::theme::NotifyWindows();
        }
        return;
    }
    if (!FeatureUsed()) { return; }
    if (item.identifier == kBrushMethodButton && ContextStyle().method == EffectMethod::Brush) {
        context_panel_.ShowBrushPopup(!::IsWindowVisible(context_panel_.brush_popup()));
        return;
    }
    if (item.kind == ToolbarItem::Kind::Command && item.command == kCommandCopy) {
        CompleteCopy();
        return;
    }
    if (item.kind == ToolbarItem::Kind::Command && item.command == kCommandPin) {
        CompletePin();
        return;
    }
    const auto revision = document_.revision();
    if (item.kind == ToolbarItem::Kind::Tool || item.kind == ToolbarItem::Kind::Command) {
        context_panel_.ShowBrushPopup(false);
        text_editor_.Commit();
        document_.CommitTransaction();
        CancelStroke();
    }
    if (!visible_) { return; }
    auto style = ContextStyle();
    switch (item.kind) {
        case ToolbarItem::Kind::Tool:
            tool_ = item.tool;
            selected_.reset();
            if (tool_ == ToolId::Watermark) {
                const auto& items = document_.annotations();
                for (size_t i = 0; i < items.size(); ++i)
                    if (items[i].tool == ToolId::Watermark) {
                        selected_ = i;
                        break;
                    }
            }
            break;
        case ToolbarItem::Kind::Color:
            style.color = item.color;
            ChangeStyle(style);
            break;
        case ToolbarItem::Kind::Thickness:
            style.thickness = item.thickness;
            ChangeStyle(style);
            break;
        case ToolbarItem::Kind::BrushSize:
            style.brush_size = item.brush_size;
            ChangeStyle(style);
            context_panel_.ShowBrushPopup(false);
            break;
        case ToolbarItem::Kind::Option:
            if (kTextModeButtons.Contains(item.identifier)) { style.text_mode = static_cast<TextMode>(kTextModeButtons.Index(item.identifier)); }
            if (kEffectButtons.Contains(item.identifier)) { style.effect = static_cast<EffectMode>(kEffectButtons.Index(item.identifier)); }
            if (kEffectMethodButtons.Contains(item.identifier)) {
                // Application method is a new-tool default. Existing region or
                // brush geometry retains its transform contract.
                if (selected_) {
                    selected_.reset();
                    style = style_;
                }
                tool_ = ToolId::Mosaic;
                style.method = static_cast<EffectMethod>(kEffectMethodButtons.Index(item.identifier));
            }
            if (kSpotlightShapeButtons.Contains(item.identifier)) { style.shape = static_cast<SpotlightShape>(kSpotlightShapeButtons.Index(item.identifier)); }
            ChangeStyle(style);
            break;
        case ToolbarItem::Kind::Command:
            selected_.reset();
            if (item.command == kCommandUndo) { document_.Undo(); }
            if (item.command == kCommandRedo) { document_.Redo(); }
            if (item.command == kCommandClear) { document_.Clear(); }
            if (item.command == kCommandSave && SaveToFile()) { return; }
            break;
    }
    ReflowToolbar();
    Invalidate();
    NotifyMutation(revision);
    if (item.identifier == kBrushMethodButton) { context_panel_.ShowBrushPopup(true); }
}

}  // namespace easnap::editor
