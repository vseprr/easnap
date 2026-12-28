#include "ui/native_window.h"

#include <commctrl.h>
// Before oleacc.h: this file defines the accessibility GUIDs it uses.
#include <initguid.h>
#include <oleacc.h>

#include "platform/paint_buffer.h"
#include "platform/platform_utils.h"
#include "ui/control_ids.h"
#include "ui/ui_theme.h"

namespace easnap::ui {
namespace {
constexpr wchar_t kRedrawGuard[] = L"Easnap.NativeRedrawGuard";

LRESULT CALLBACK AccessibleNameProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR) {
    if (message == WM_NCDESTROY) {
        platform::ComPtr<IAccPropServices> properties;
        if (SUCCEEDED(::CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&properties)))) {
            const MSAAPROPID property = PROPID_ACC_NAME;
            properties->ClearHwndProps(hwnd, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, &property, 1);
        }
        ::RemoveWindowSubclass(hwnd, AccessibleNameProc, id);
    }
    return ::DefSubclassProc(hwnd, message, wparam, lparam);
}
}  // namespace

NativeRedrawGuard::NativeRedrawGuard(HWND window, bool enabled) {
    if (!enabled || !window || ::GetPropW(window, kRedrawGuard) || !(::GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE)) { return; }
    if (!::SetPropW(window, kRedrawGuard, this)) { return; }
    window_ = window;
    ::SendMessageW(window_, WM_SETREDRAW, FALSE, 0);
}
NativeRedrawGuard::~NativeRedrawGuard() {
    if (!window_ || !::IsWindow(window_) || ::GetPropW(window_, kRedrawGuard) != this) { return; }
    ::RemovePropW(window_, kRedrawGuard);
    ::SendMessageW(window_, WM_SETREDRAW, TRUE, 0);
    if (!visible_) { ::ShowWindow(window_, SW_HIDE); }
    ::InvalidateRect(window_, nullptr, FALSE);
}
void NativeRedrawGuard::VisibilityChanged(HWND window, bool visible) {
    if (auto* guard = static_cast<NativeRedrawGuard*>(::GetPropW(window, kRedrawGuard))) { guard->visible_ = visible; }
}
void RoundWindow(HWND window, float radius) {
    if (!window) { return; }
    RECT r{};
    ::GetWindowRect(window, &r);
    const int d = theme::Scaled(radius * 2, ::GetDpiForWindow(window) / 96.0f);
    HRGN region = ::CreateRoundRectRgn(0, 0, r.right - r.left + 1, r.bottom - r.top + 1, d, d);
    HRGN current = ::CreateRectRgn(0, 0, 0, 0);
    const bool same = current && ::GetWindowRgn(window, current) != ERROR && ::EqualRgn(current, region);
    if (current) { ::DeleteObject(current); }
    if (region && (same || !::SetWindowRgn(window, region, TRUE))) { ::DeleteObject(region); }
}
void DrawSeparator(HDC dc, const RECT& r, float scale) {
    const LONG x = (r.left + r.right) / 2;
    theme::DrawSolidLine(dc, {x, r.top}, {x, r.bottom}, theme::Current().separator, theme::Scaled(1, scale));
}
void SetAccessibleName(HWND control, const wchar_t* name) {
    platform::ComPtr<IAccPropServices> properties;
    if (control && SUCCEEDED(::CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&properties))) &&
        ::SetWindowSubclass(control, AccessibleNameProc, kAccessibleNameSubclass, 0)) {
        properties->SetHwndPropStr(control, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, PROPID_ACC_NAME, name);
    }
}
void PaintNativePanel(HWND window, float scale) {
    PAINTSTRUCT paint{};
    HDC dc = ::BeginPaint(window, &paint);
    RECT client{};
    ::GetClientRect(window, &client);
    platform::PaintBuffer buffer(dc, client);
    theme::DrawPanel(buffer.dc(), client, scale);
    buffer.Present();
    ::EndPaint(window, &paint);
}
LRESULT ControlBackground(WPARAM dc, COLORREF text) {
    auto target = reinterpret_cast<HDC>(dc);
    ::SetTextColor(target, text);
    ::SetBkColor(target, theme::Current().panel);
    ::SetDCBrushColor(target, theme::Current().panel);
    return reinterpret_cast<LRESULT>(::GetStockObject(DC_BRUSH));
}
} // namespace easnap::ui
