#pragma once

#include <windows.h>

namespace easnap::ui {

/// True on Windows builds that can keep a window out of every screen capture
/// (10.0.19041 and later). Earlier builds show such a window as a black box.
[[nodiscard]] bool CaptureExclusionSupported();
/// True when, in addition, every visible window of this process is excluded,
/// apart from windows marked as screen content.
[[nodiscard]] bool CanCaptureVisibleWindows();
/// Marks a window whose pixels belong in captures, such as a pinned image
/// (ADR-038): `CanCaptureVisibleWindows` does not wait for its exclusion.
void MarkAsScreenContent(HWND window);
/// Removes the mark; called before the window is destroyed.
void RemoveScreenContentMark(HWND window) noexcept;
[[nodiscard]] bool IsScreenContent(HWND window) noexcept;
/// Keeps a top-level window out of every screen capture. A window that is not
/// layered becomes layered at full opacity first: on Windows 10 a plain
/// excluded window that is shown again or moved over content that is not
/// redrawn leaves a black hole of its shape in Desktop Duplication and in a
/// GDI blit of the screen, and a layered one does not (ADR-008).
[[nodiscard]] bool ExcludeFromCapture(HWND window);

} // namespace easnap::ui
