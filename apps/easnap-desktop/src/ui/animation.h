#pragma once

#include <windows.h>

namespace easnap::ui {

/// Milliseconds on the high-resolution clock every animation is measured with.
[[nodiscard]] double AnimationNow() noexcept;
/// How far an animation is, 0 to 1: fast at first, settling at the end.
[[nodiscard]] float AnimationProgress(double started, float duration) noexcept;
/// Sends `window` WM_TIMER with `timer` once per composed frame. The handler
/// answers each with AnimationFrameSeen while it goes on, or StopAnimation.
void StartAnimation(HWND window, UINT_PTR timer);
void AnimationFrameSeen(HWND window, UINT_PTR timer);
void StopAnimation(HWND window, UINT_PTR timer);

} // namespace easnap::ui
