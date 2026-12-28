#pragma once

#include <windows.h>

namespace easnap::ui {

/// Gives a native tooltip the application's colours, margins and rounded outline,
/// and keeps it out of screen captures each time it is shown.
void StyleTooltip(HWND tooltip);

} // namespace easnap::ui
