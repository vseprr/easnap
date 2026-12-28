#pragma once

#include <windows.h>

namespace easnap::ui {

/// Hides the pointer while the user types, when "Hide pointer while typing"
/// is on, until the pointer really moves. Windows shows the pointer it hid
/// again at the next move, resize or region change of any window, and a
/// text box that grows with its text makes one at every key.
class TypingPointer final {
public:
    TypingPointer() = default;
    ~TypingPointer() { Restore(); }
    TypingPointer(const TypingPointer&) = delete;
    TypingPointer& operator=(const TypingPointer&) = delete;
    /// After a typed character: hides the pointer if the setting asks for it.
    /// `timer_owner` receives kTypingPointerTimer to watch for movement.
    void Typed(HWND timer_owner);
    /// From the owner's WM_TIMER with kTypingPointerTimer: shows the pointer once it moved.
    void Poll();
    /// Shows the pointer again: typing ended, the input lost the focus or its
    /// window closes.
    void Restore();
    [[nodiscard]] bool hidden() const noexcept { return hidden_; }

private:
    HWND timer_owner_{};
    POINT origin_{};
    bool hidden_{false};
};

/// Asks the window under the pointer for its cursor again, when it belongs
/// to this thread: a window that starts or ends busy work shows it at once.
void RefreshCursor();

} // namespace easnap::ui
