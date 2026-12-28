#pragma once

#include <windows.h>

namespace easnap::ui {

// Native controls can draw synchronously from input/state messages, outside
// WM_PAINT. Suspend that drawing while retaining USER32 input and accessibility.
class NativeRedrawGuard final {
public:
    explicit NativeRedrawGuard(HWND window, bool enabled = true);
    ~NativeRedrawGuard();
    NativeRedrawGuard(const NativeRedrawGuard&) = delete;
    NativeRedrawGuard& operator=(const NativeRedrawGuard&) = delete;
    static void VisibilityChanged(HWND window, bool visible);

private:
    HWND window_{};
    bool visible_{true};
};

void RoundWindow(HWND window, float radius = 8.0f);
void DrawSeparator(HDC dc, const RECT& rect, float scale);
void SetAccessibleName(HWND control, const wchar_t* name);
/// Paints the uniform panel of a native window (dialogs, Settings, trim) in WM_PAINT.
void PaintNativePanel(HWND window, float scale);
[[nodiscard]] LRESULT ControlBackground(WPARAM dc, COLORREF text);

} // namespace easnap::ui
