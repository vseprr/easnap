#include "ui/tooltip.h"

#include <commctrl.h>
#include <uxtheme.h>

#include "ui/capture_exclusion.h"
#include "ui/control_ids.h"
#include "ui/native_window.h"
#include "ui/ui_theme.h"

namespace easnap::ui {
namespace {
void RefreshTooltip(HWND window) {
    ::SendMessageW(window, TTM_SETTIPBKCOLOR, theme::Current().tooltip, 0);
    ::SendMessageW(window, TTM_SETTIPTEXTCOLOR, theme::Current().text, 0);
    ::InvalidateRect(window, nullptr, FALSE);
}

LRESULT CALLBACK TooltipProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                             UINT_PTR, DWORD_PTR) {
    if (message == WM_NCDESTROY) { ::RemoveWindowSubclass(window, TooltipProc, kTooltipSubclass); }
    if (message == theme::kChangedMessage) {
        RefreshTooltip(window);
        return 0;
    }
    if (message == WM_WINDOWPOSCHANGING && (reinterpret_cast<const WINDOWPOS*>(lparam)->flags & SWP_SHOWWINDOW) != 0) {
        // A tooltip is a layered window that has not been composed until it is
        // first shown, and Windows refuses its exclusion before that (measured:
        // the affinity reads 0 afterwards). Exclude it as each showing begins.
        DWORD affinity = 0;
        if (!::GetWindowDisplayAffinity(window, &affinity) || affinity != 0x11) {
            static_cast<void>(::SetWindowDisplayAffinity(window, 0x11));
        }
    }
    const LRESULT result = ::DefSubclassProc(window, message, wparam, lparam);
    if (message == WM_WINDOWPOSCHANGED) { RoundWindow(window, theme::kTooltipRadius); }
    if (message == WM_PAINT) {
        // The outline follows the rounded shape the window was given.
        HRGN shape = ::CreateRectRgn(0, 0, 0, 0);
        if (shape != nullptr && ::GetWindowRgn(window, shape) != ERROR) {
            if (HDC dc = ::GetDC(window)) {
                ::SetDCBrushColor(dc, theme::Current().control_border);
                ::FrameRgn(dc, shape, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)), 1, 1);
                ::ReleaseDC(window, dc);
            }
        }
        if (shape != nullptr) { ::DeleteObject(shape); }
    }
    return result;
}
}  // namespace

void StyleTooltip(HWND tooltip) {
    if (!tooltip) { return; }
    // Native tooltip colors are ignored while visual styles are active. Keep
    // its native behavior/provider, with application-owned accessible colors.
    ::SetWindowTheme(tooltip, L"", L"");
    ::SetWindowSubclass(tooltip, TooltipProc, kTooltipSubclass, 0);
    // Windows draws the class shadow in a window of its own, which cannot be
    // excluded: it stayed in pictures at the rounded corners.
    ::SetClassLongPtrW(tooltip, GCL_STYLE, ::GetClassLongPtrW(tooltip, GCL_STYLE) & ~static_cast<ULONG_PTR>(CS_DROPSHADOW));
    // The classic square frame gives way to the outline TooltipProc draws.
    ::SetWindowLongPtrW(tooltip, GWL_STYLE, ::GetWindowLongPtrW(tooltip, GWL_STYLE) & ~WS_BORDER);
    const float scale = static_cast<float>(::GetDpiForWindow(tooltip)) / 96.0f;
    const LONG x = theme::Scaled(theme::kTooltipMarginX, scale), y = theme::Scaled(theme::kTooltipMarginY, scale);
    const RECT margin{x, y, x, y};
    ::SendMessageW(tooltip, TTM_SETMARGIN, 0, reinterpret_cast<LPARAM>(&margin));
    ::SendMessageW(tooltip, TTM_SETMAXTIPWIDTH, 0, theme::Scaled(theme::kTooltipMaxWidth, scale));
    static_cast<void>(ExcludeFromCapture(tooltip));
    RefreshTooltip(tooltip);
}
} // namespace easnap::ui
