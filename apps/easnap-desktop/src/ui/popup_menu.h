#pragma once

#include <windows.h>

#include <memory>

namespace easnap::ui {

/// Same as Windows, Light, Dark. `follows_system` marks the first one.
[[nodiscard]] HMENU CreateAppearanceMenu(bool follows_system);

// Native menu/dialog semantics stay with USER32; only owned presentation changes.
class MenuThemeScope final {
public:
    MenuThemeScope(HWND owner, HMENU menu);
    ~MenuThemeScope();
    MenuThemeScope(const MenuThemeScope&) = delete;
    MenuThemeScope& operator=(const MenuThemeScope&) = delete;

private:
    struct State;
    std::unique_ptr<State> state_;
};

// Covers native menu input and capture exclusion; scope also used by the tray.
class PopupScope final {
public:
    explicit PopupScope(HWND invoker);
    ~PopupScope();
    PopupScope(const PopupScope&) = delete;
    PopupScope& operator=(const PopupScope&) = delete;

private:
    HWND invoker_{};
    HHOOK hook_{};
};
[[nodiscard]] bool PopupActive() noexcept;
[[nodiscard]] bool ConsumePopupInput(UINT message, WPARAM key = 0) noexcept;
// The owning window handles kAppearanceLight/kAppearanceDark in WM_COMMAND,
// including native accessibility activation of a menu item.
void ShowAppearanceMenu(HWND invoker);

} // namespace easnap::ui
