#pragma once

#include <windows.h>

namespace easnap::ui {

[[nodiscard]] bool StyleSlider(HWND slider);
[[nodiscard]] bool StyleInput(HWND input);
[[nodiscard]] bool StyleLabel(HWND label);
[[nodiscard]] bool StyleProgress(HWND progress);
[[nodiscard]] bool DrawComboItem(const DRAWITEMSTRUCT& item);

} // namespace easnap::ui
