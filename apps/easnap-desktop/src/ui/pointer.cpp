#include "ui/pointer.h"

#include "ui/control_ids.h"

namespace easnap::ui {
void TypingPointer::Typed(HWND timer_owner) {
    if (hidden_ || timer_owner == nullptr) { return; }
    BOOL vanish = FALSE;
    if (!::SystemParametersInfoW(SPI_GETMOUSEVANISH, 0, &vanish, 0) || !vanish) { return; }
    if (!::GetCursorPos(&origin_) || ::SetTimer(timer_owner, kTypingPointerTimer, 30, nullptr) == 0) { return; }
    timer_owner_ = timer_owner;
    hidden_ = true;
    // The display count belongs to this thread: the pointer hides over its
    // windows only, and every other application still shows it.
    ::ShowCursor(FALSE);
}
void TypingPointer::Poll() {
    POINT now{};
    if (hidden_ && ::GetCursorPos(&now) && (now.x != origin_.x || now.y != origin_.y)) { Restore(); }
}
void TypingPointer::Restore() {
    if (!hidden_) { return; }
    hidden_ = false;
    if (timer_owner_ != nullptr && ::IsWindow(timer_owner_)) { ::KillTimer(timer_owner_, kTypingPointerTimer); }
    timer_owner_ = nullptr;
    ::ShowCursor(TRUE);
}
void RefreshCursor() {
    POINT point{};
    if (::GetCursorPos(&point) == FALSE) { return; }
    HWND under = ::WindowFromPoint(point);
    if (under == nullptr || ::GetWindowThreadProcessId(under, nullptr) != ::GetCurrentThreadId()) { return; }
    const LRESULT hit = ::SendMessageW(under, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y));
    ::SendMessageW(under, WM_SETCURSOR, reinterpret_cast<WPARAM>(under), MAKELPARAM(static_cast<WORD>(hit), WM_MOUSEMOVE));
}
} // namespace easnap::ui
