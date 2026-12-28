#include "ui/form_controls.h"

#include <commctrl.h>
#include <uxtheme.h>

#include <algorithm>

#include "platform/paint_buffer.h"
#include "ui/control_ids.h"
#include "ui/icons.h"
#include "ui/native_window.h"
#include "ui/ui_theme.h"

namespace easnap::ui {
namespace {
/// BufferedTextProc's reference data for an EDIT; a label has 0.
constexpr DWORD_PTR kBufferedEdit = 1;
/// A single-line EDIT draws its text at the top of its client area. Shrinks
/// that area to one line in the middle of `area`.
void CentreSingleLine(HWND edit, RECT& area) {
    if ((::GetWindowLongPtrW(edit, GWL_STYLE) & ES_MULTILINE) != 0) { return; }
    const HDC dc = ::CreateCompatibleDC(nullptr);
    if (dc == nullptr) { return; }
    const HGDIOBJ previous = ::SelectObject(dc, reinterpret_cast<HFONT>(::SendMessageW(edit, WM_GETFONT, 0, 0)));
    TEXTMETRICW metrics{};
    ::GetTextMetricsW(dc, &metrics);
    if (previous != nullptr) { ::SelectObject(dc, previous); }
    ::DeleteDC(dc);
    const LONG spare = area.bottom - area.top - metrics.tmHeight;
    if (spare <= 1) { return; }
    area.top += spare / 2;
    area.bottom = area.top + metrics.tmHeight;
}
LRESULT CALLBACK BufferedTextProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR reference) {
    if (message == WM_PRINT) { return ::DefWindowProcW(hwnd, message, wparam, lparam); }
    if (message == WM_NCDESTROY) {
        ::RemoveWindowSubclass(hwnd, BufferedTextProc, id);
        return ::DefSubclassProc(hwnd, message, wparam, lparam);
    }
    if (message == WM_NCCALCSIZE && reference == kBufferedEdit && lparam) {
        const LRESULT result = ::DefSubclassProc(hwnd, message, wparam, lparam);
        CentreSingleLine(hwnd, wparam ? reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam)->rgrc[0] : *reinterpret_cast<RECT*>(lparam));
        return result;
    }
    if (message == WM_SHOWWINDOW) { NativeRedrawGuard::VisibilityChanged(hwnd, wparam != 0); }
    if (message == WM_PAINT || message == WM_PRINTCLIENT || message == WM_ERASEBKGND) {
        PAINTSTRUCT ps{};
        HDC target = message == WM_PAINT ? ::BeginPaint(hwnd, &ps) : reinterpret_cast<HDC>(wparam);
        RECT r{};
        ::GetClientRect(hwnd, &r);
        const bool caret = ::HideCaret(hwnd) != FALSE;
        {
            platform::PaintBuffer buffer(target, r);
            theme::FillSolid(buffer.dc(), r, theme::Current().panel);
            ::DefSubclassProc(hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(buffer.dc()), PRF_CLIENT);
        }
        if (caret) { ::ShowCaret(hwnd); }
        if (message == WM_PAINT) { ::EndPaint(hwnd, &ps); }
        return message == WM_ERASEBKGND ? 1 : 0;
    }
    // An EDIT's typing is not suspended. Suspending redraw takes WS_VISIBLE
    // away and gives it back, which Windows takes for pointer movement: the
    // pointer it hides while the user types came back at every key. EDIT
    // draws its text on the same background as the buffered pass.
    const bool typing = message >= WM_KEYFIRST && message <= WM_KEYLAST;
    const bool update = (typing && reference != kBufferedEdit) || (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) ||
                        message == WM_SETTEXT || message == WM_SETFONT || message == WM_ENABLE || message == WM_SETFOCUS || message == WM_KILLFOCUS ||
                        message == EM_REPLACESEL || message == EM_SETSEL || message == WM_CUT || message == WM_PASTE || message == WM_CLEAR ||
                        message == WM_UNDO || message == EM_UNDO || message == WM_IME_COMPOSITION || message == WM_SIZE;
    const bool visible = (::GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_VISIBLE) != 0;
    NativeRedrawGuard guard(hwnd, update);
    // WM_SETREDRAW also took WS_VISIBLE away. An EDIT keeps its own no-redraw
    // flag, but one that is not visible neither scrolls its text to the caret
    // nor places the caret: once the text was wider than the field, the caret
    // stayed on one letter while the rest went out of sight. The text editor
    // does the same (ScreenshotEditor::TextEditProc).
    if (update && visible && reference == kBufferedEdit) {
        ::SetWindowLongPtrW(hwnd, GWL_STYLE, ::GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_VISIBLE);
    }
    if (message == theme::kChangedMessage) { ::InvalidateRect(hwnd, nullptr, FALSE); }
    const LRESULT result = ::DefSubclassProc(hwnd, message, wparam, lparam);
    if (message == WM_SETFONT && reference == kBufferedEdit) {
        // Another line height: centre the line again.
        ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    return result;
}
LRESULT CALLBACK SliderProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR) {
    if (message == WM_NCDESTROY) { ::RemoveWindowSubclass(hwnd, SliderProc, id); }
    if (message == WM_ERASEBKGND) { return 1; }
    if (message == WM_PAINT || message == WM_PRINTCLIENT) {
        PAINTSTRUCT ps{};
        HDC dc = message == WM_PAINT ? ::BeginPaint(hwnd, &ps) : reinterpret_cast<HDC>(wparam);
        RECT r{}, thumb{}, track{};
        ::GetClientRect(hwnd, &r);
        HDC destination = dc, buffer = ::CreateCompatibleDC(dc);
        HBITMAP bitmap = ::CreateCompatibleBitmap(dc, r.right, r.bottom);
        HGDIOBJ old = nullptr;
        if (buffer && bitmap) {
            old = ::SelectObject(buffer, bitmap);
            dc = buffer;
        }
        ::SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
        ::SendMessageW(hwnd, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&track));
        const float scale = ::GetDpiForWindow(hwnd) / 96.0f;
        const auto& p = theme::Current();
        theme::FillSolid(dc, r, p.panel);
        const LONG cy = (r.top + r.bottom) / 2;
        track.top = cy - theme::Scaled(3, scale);
        track.bottom = cy + theme::Scaled(3, scale);
        theme::DrawMaterial(dc, track, 3, scale, p.recessed, -1);
        const LONG x = (thumb.left + thumb.right) / 2;
        RECT fill = track;
        fill.right = x;
        ::InflateRect(&fill, 0, -theme::Scaled(1, scale));
        theme::FillRounded(dc, fill, theme::Scaled(2, scale), p.accent);
        const LONG radius = theme::Scaled(6, scale);
        theme::DrawMaterial(dc, {x - radius, cy - radius, x + radius, cy + radius}, 6, scale, p.raised, 0.9f);
        theme::FillRounded(dc, {x - radius / 2, cy - radius / 2, x + radius / 2, cy + radius / 2}, radius / 2, p.accent);
        if (old) {
            ::BitBlt(destination, 0, 0, r.right, r.bottom, buffer, 0, 0, SRCCOPY);
            ::SelectObject(buffer, old);
        }
        if (bitmap) { ::DeleteObject(bitmap); }
        if (buffer) { ::DeleteDC(buffer); }
        if (message == WM_PAINT) { ::EndPaint(hwnd, &ps); }
        return 0;
    }
    const bool input = message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP || message == WM_KEYDOWN || message == TBM_SETPOS;
    const bool suspend = input && (::GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_VISIBLE) != 0;
    if (suspend) { ::DefSubclassProc(hwnd, WM_SETREDRAW, FALSE, 0); }
    const LRESULT result = ::DefSubclassProc(hwnd, message, wparam, lparam);
    if (suspend) { ::DefSubclassProc(hwnd, WM_SETREDRAW, TRUE, 0); }
    if (message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP || message == WM_KEYDOWN ||
        message == WM_SETFOCUS || message == WM_KILLFOCUS || message == TBM_SETPOS || message == theme::kChangedMessage) { ::InvalidateRect(hwnd, nullptr, FALSE); }
    return result;
}
/// Keeps the EDIT of a combo box to its line of text. As tall as the box, it
/// covered the field's inner shadow and left a notch where it ended.
void PlaceComboEdit(HWND combo) {
    COMBOBOXINFO info{sizeof(info)};
    if (!::GetComboBoxInfo(combo, &info) || !info.hwndItem || info.hwndItem == combo) { return; }
    const float scale = ::GetDpiForWindow(combo) / 96.0f;
    RECT area{};
    ::GetClientRect(combo, &area);
    area.left += theme::Scaled(7, scale);
    area.right = std::max(area.left + 1, info.rcButton.left - theme::Scaled(3, scale));
    CentreSingleLine(info.hwndItem, area);
    ::SetWindowPos(info.hwndItem, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE);
}
/// A combo box selects its text whenever it is resized, refilled or closed, and its
/// EDIT shows that selection without the focus: the value looked half edited.
void ClearIdleComboSelection(HWND combo) {
    const HWND focus = ::GetFocus();
    if (focus == combo || ::IsChild(combo, focus)) { return; }
    ::SendMessageW(combo, CB_SETEDITSEL, 0, MAKELPARAM(-1, 0));
}
LRESULT CALLBACK InputProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR) {
    if (message == WM_NCDESTROY) { ::RemoveWindowSubclass(hwnd, InputProc, id); }
    if (message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX) { return ControlBackground(wparam, theme::Current().text); }
    wchar_t class_name[32]{};
    ::GetClassNameW(hwnd, class_name, 32);
    const bool combo = ::lstrcmpiW(class_name, L"COMBOBOX") == 0;
    if (combo && message == WM_PRINT) { return ::DefWindowProcW(hwnd, message, wparam, lparam); }
    if (combo && (message == WM_NCPAINT || message == WM_ERASEBKGND)) { return 1; }
    if (combo && (message == WM_PAINT || message == WM_PRINTCLIENT)) {
        PAINTSTRUCT ps{};
        HDC dc = message == WM_PAINT ? ::BeginPaint(hwnd, &ps) : reinterpret_cast<HDC>(wparam);
        RECT r{};
        ::GetClientRect(hwnd, &r);
        const float scale = ::GetDpiForWindow(hwnd) / 96.0f;
        platform::PaintBuffer buffer(dc, r);
        dc = buffer.dc();
        theme::FillSolid(dc, r, theme::Current().panel);
        RECT face = r;
        ::InflateRect(&face, -1, -1);
        theme::DrawMaterial(dc, face, 5, scale, theme::Current().panel, -1);
        COMBOBOXINFO info{sizeof(info)};
        ::GetComboBoxInfo(hwnd, &info);
        wchar_t value[32]{};
        ::GetWindowTextW(hwnd, value, 32);
        RECT label = r;
        label.left += theme::Scaled(7, scale);
        label.right = info.rcButton.left - theme::Scaled(3, scale);
        if (!info.hwndItem || info.hwndItem == hwnd) {
            theme::DrawLabel(dc, label, value, theme::Current().text, reinterpret_cast<HFONT>(::SendMessageW(hwnd, WM_GETFONT, 0, 0)), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        const LONG x = (info.rcButton.left + info.rcButton.right) / 2, y = (r.top + r.bottom) / 2, d = theme::Scaled(6, scale);
        DrawIcon(dc, {x - d, y - d, x + d, y + d}, Icon::ChevronDown, theme::Current().text);
        buffer.Present();
        if (message == WM_PAINT) { ::EndPaint(hwnd, &ps); }
        return 0;
    }
    if (message == WM_NCCALCSIZE) {
        const auto result = ::DefSubclassProc(hwnd, message, wparam, lparam);
        wchar_t name[32]{};
        ::GetClassNameW(hwnd, name, 32);
        if (::lstrcmpW(name, L"Edit") == 0 && lparam) {
            auto* rect = wparam ? &reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam)->rgrc[0] : reinterpret_cast<RECT*>(lparam);
            ::InflateRect(rect, -theme::Scaled(5, ::GetDpiForWindow(hwnd) / 96.0f), -theme::Scaled(3, ::GetDpiForWindow(hwnd) / 96.0f));
        }
        return result;
    }
    const LRESULT result = ::DefSubclassProc(hwnd, message, wparam, lparam);
    if (combo && (message == WM_SIZE || message == WM_SETFONT || message == CB_SETITEMHEIGHT)) { PlaceComboEdit(hwnd); }
    if (combo && (message == WM_SIZE || message == WM_SETTEXT || message == CB_SETCURSEL || message == CB_SHOWDROPDOWN ||
                  (message == WM_COMMAND && HIWORD(wparam) == EN_KILLFOCUS))) {
        ClearIdleComboSelection(hwnd);
    }
    if (message == WM_NCPAINT || message == WM_PAINT || message == WM_SETFOCUS || message == WM_KILLFOCUS || message == theme::kChangedMessage) {
        HDC dc = ::GetWindowDC(hwnd);
        RECT r{}, client{};
        ::GetWindowRect(hwnd, &r);
        ::GetClientRect(hwnd, &client);
        ::MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&client), 2);
        ::OffsetRect(&client, -r.left, -r.top);
        ::OffsetRect(&r, -r.left, -r.top);
        const auto saved = ::SaveDC(dc);
        ::ExcludeClipRect(dc, client.left, client.top, client.right, client.bottom);
        RECT face = r;
        ::InflateRect(&face, -1, -1);
        theme::DrawMaterial(dc, face, 4, ::GetDpiForWindow(hwnd) / 96.0f, theme::Current().panel, -1);

        ::RestoreDC(dc, saved);
        ::ReleaseDC(hwnd, dc);
    }
    return result;
}
LRESULT CALLBACK ProgressProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR) {
    if (message == WM_NCDESTROY) { ::RemoveWindowSubclass(hwnd, ProgressProc, id); }
    if (message == WM_PAINT || message == WM_PRINTCLIENT || message == WM_ERASEBKGND) {
        PAINTSTRUCT ps{};
        HDC dc = message == WM_PAINT ? ::BeginPaint(hwnd, &ps) : reinterpret_cast<HDC>(wparam);
        RECT r{};
        ::GetClientRect(hwnd, &r);
        const float scale = ::GetDpiForWindow(hwnd) / 96.0f;
        platform::PaintBuffer buffer(dc, r);
        dc = buffer.dc();
        theme::FillSolid(dc, r, theme::Current().panel);
        ::InflateRect(&r, -theme::Scaled(4, scale), -theme::Scaled(4, scale));
        const float radius = std::max(1.0f, (r.bottom - r.top) / (2 * scale));
        theme::DrawMaterial(dc, r, radius, scale, theme::Current().recessed, -1);
        const auto low = ::SendMessageW(hwnd, PBM_GETRANGE, TRUE, 0), high = ::SendMessageW(hwnd, PBM_GETRANGE, FALSE, 0), value = ::SendMessageW(hwnd, PBM_GETPOS, 0, 0);
        ::InflateRect(&r, -theme::Scaled(3, scale), -theme::Scaled(3, scale));
        if (high > low && value > low) {
            r.right = r.left + static_cast<LONG>((r.right - r.left) * std::clamp(static_cast<double>(value - low) / (high - low), 0.0, 1.0));
            theme::FillRounded(dc, r, std::max(1L, (r.bottom - r.top) / 2), theme::Current().accent);
        }
        buffer.Present();
        if (message == WM_PAINT) { ::EndPaint(hwnd, &ps); }
        return message == WM_ERASEBKGND ? 1 : 0;
    }
    const auto result = [&] { NativeRedrawGuard redraw(hwnd,message==PBM_SETPOS || message==PBM_SETRANGE32); return ::DefSubclassProc(hwnd,message,wparam,lparam); }();
    if (message == PBM_SETPOS || message == theme::kChangedMessage) { ::InvalidateRect(hwnd, nullptr, FALSE); }
    return result;
}
}  // namespace

bool DrawComboItem(const DRAWITEMSTRUCT& item) {
    if (item.CtlType != ODT_COMBOBOX) { return false; }
    const float scale = ::GetDpiForWindow(item.hwndItem) / 96.0f;
    const auto& p = theme::Current();
    theme::FillSolid(item.hDC, item.rcItem, p.panel);
    if (item.itemID == static_cast<UINT>(-1)) { return true; }
    wchar_t text[64]{};
    ::SendMessageW(item.hwndItem, CB_GETLBTEXT, item.itemID, reinterpret_cast<LPARAM>(text));
    RECT r = item.rcItem;
    ::InflateRect(&r, -theme::Scaled(5, scale), -theme::Scaled(3, scale));
    if (item.itemState & ODS_SELECTED) { theme::DrawMaterial(item.hDC, r, 6, scale, p.pressed, -1); }
    r.left += theme::Scaled(9, scale);
    theme::DrawLabel(item.hDC, r, text, item.itemState & ODS_SELECTED ? p.focus : p.text,
                     reinterpret_cast<HFONT>(::SendMessageW(item.hwndItem, WM_GETFONT, 0, 0)), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    return true;
}

bool StyleProgress(HWND progress) {
    if (!progress) { return false; }
    ::SetWindowTheme(progress, L"", L"");
    ::SetWindowLongPtrW(progress, GWL_STYLE, ::GetWindowLongPtrW(progress, GWL_STYLE) & ~WS_BORDER);
    ::SetWindowLongPtrW(progress, GWL_EXSTYLE, ::GetWindowLongPtrW(progress, GWL_EXSTYLE) & ~(WS_EX_CLIENTEDGE | WS_EX_STATICEDGE));
    ::SetWindowPos(progress, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return ::SetWindowSubclass(progress, ProgressProc, kProgressSubclass, 0) != FALSE;
}
bool StyleSlider(HWND slider) { return slider && ::SetWindowSubclass(slider, SliderProc, kSliderSubclass, 0); }
bool StyleLabel(HWND label) { return label && ::SetWindowSubclass(label, BufferedTextProc, kBufferedTextSubclass, 0); }
bool StyleInput(HWND input) {
    if (!input) { return false; }
    ::SetWindowTheme(input, L"", L"");
    ::SetWindowLongPtrW(input, GWL_STYLE, ::GetWindowLongPtrW(input, GWL_STYLE) & ~WS_BORDER);
    ::SetWindowLongPtrW(input, GWL_EXSTYLE, ::GetWindowLongPtrW(input, GWL_EXSTYLE) & ~WS_EX_CLIENTEDGE);
    if (!::SetWindowSubclass(input, InputProc, kInputSubclass, 0)) { return false; }
    wchar_t cls[32]{};
    ::GetClassNameW(input, cls, 32);
    if (::lstrcmpiW(cls, L"EDIT") == 0) {
        if (!::SetWindowSubclass(input, BufferedTextProc, kBufferedTextSubclass, kBufferedEdit)) { return false; }
    } else {
        ::SetWindowLongPtrW(input, GWL_STYLE, ::GetWindowLongPtrW(input, GWL_STYLE) | WS_CLIPCHILDREN);
        COMBOBOXINFO info{sizeof(info)};
        if (::GetComboBoxInfo(input, &info) && info.hwndItem && info.hwndItem != input) {
            ::SetWindowTheme(info.hwndItem, L"", L"");
            if (!::SetWindowSubclass(info.hwndItem, BufferedTextProc, kBufferedTextSubclass, kBufferedEdit)) { return false; }
        }
    }
    ::SetWindowPos(input, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    return true;
}
} // namespace easnap::ui
