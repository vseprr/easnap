#pragma once

#include <windows.h>

#include "ui/icons.h"

namespace easnap::ui {

enum class ButtonRole { Standard,
                        Primary,
                        Destructive,
                        Success };
struct ButtonStyle {
    Icon icon{Icon::None};
    ButtonRole role{ButtonRole::Standard};
    bool icon_only{false};
    bool swatch{false};
    COLORREF content_color{0}; // Annotation data, never a theme token.
    int sample{0}; // 1 = stroke width, 2 = mosaic footprint.
    float sample_size{0};
    bool segmented{false};
    bool preserve_disabled_visual{false}; // Keep a fading surface visually stable.
    bool hide_focus_line{false};
    bool dropdown{false}; // One icon button with an inset trailing chevron.
    bool circular{false}; // Round compact action with room for a soft drop shadow.
};
/// Everything a styled button's picture depends on at one moment: its style,
/// the native BUTTON state and caption, and the animated depth.
struct ButtonPaintState {
    ButtonStyle style;
    RECT client{};                 // Client rectangle of the button, in pixels.
    float scale{1};                // Monitor DPI scale of the button.
    bool window_enabled{true};     // IsWindowEnabled of the button.
    bool pressed{false};           // BST_PUSHED.
    bool checked{false};           // BST_CHECKED.
    bool focused{false};           // The button has the keyboard focus.
    bool focus_cues_hidden{false}; // UISF_HIDEFOCUS of the button's UI state.
    bool hot{false};               // The pointer is over the button.
    float depth{1};                // Current material depth of the animation.
    LONG_PTR type{BS_PUSHBUTTON};  // BS_TYPEMASK part of the window style.
    const wchar_t* text{L""};      // Caption; not drawn for icon-only buttons and swatches.
    HFONT font{};                  // Caption font (WM_GETFONT).
};
/// Paints a styled button into `dc`: the one painter of every styled BUTTON.
void PaintButtonFace(HDC dc, const ButtonPaintState& state);

// Subclasses the real BUTTON, retaining its original role, radio/check behavior,
// focus, enabled state and Windows accessibility provider.
[[nodiscard]] bool StyleButton(HWND button, ButtonStyle style = {});
void UpdateButtonStyle(HWND button, ButtonStyle style);
/// The client width a styled button needs to show its whole caption, in
/// pixels of its window; 0 for a button that draws no caption. Layout uses
/// it, so a caption that is longer in another language widens its button
/// instead of being cut.
[[nodiscard]] int ButtonContentWidth(HWND button);

/// One row of a surface's button table: everything that is fixed about a
/// styled button, so that its icon, caption or tooltip is changed in one place.
struct StyledButtonRow {
    int id{0};                       // Control identifier; 0 for none.
    DWORD window_style{0};           // BS_*, WS_TABSTOP and WS_GROUP bits.
    UINT caption{0};                 // String id of the window text, which is also the accessible name.
    ButtonStyle style{};             // Look in the first (or only) state.
    UINT tooltip{0};                 // String id of the tooltip; 0 for a button without one.
    Icon alternate_icon{Icon::None}; // Icon in the second state of a two-state button.
    UINT alternate_caption{0};       // Caption in the second state; 0 when it does not change.
};
/// The look of `row` in its second state: its style with the alternate icon.
[[nodiscard]] constexpr ButtonStyle AlternateStyle(const StyledButtonRow& row) noexcept {
    ButtonStyle style = row.style;
    if (row.alternate_icon != Icon::None) { style.icon = row.alternate_icon; }
    return style;
}
/// The caption string id of `row` in the first or the second state.
[[nodiscard]] constexpr UINT RowCaption(const StyledButtonRow& row, bool alternate) noexcept {
    return alternate && row.alternate_caption != 0 ? row.alternate_caption : row.caption;
}
/// Where a new button goes in its parent's client area, in pixels.
struct ButtonPlacement {
    int x{0}, y{0}, width{1}, height{1};
};
/// Creates the BUTTON `row` describes as a child of `parent`, with
/// `extra_style` (such as WS_VISIBLE) besides WS_CHILD and the row's bits, in
/// the first or the `alternate` state, and styles it. nullptr on failure.
[[nodiscard]] HWND CreateStyledButton(HWND parent, const StyledButtonRow& row, DWORD extra_style,
                                      ButtonPlacement placement = {}, bool alternate = false);
/// Registers the tooltip of `row`, if it has one, for `button` with `tooltip`;
/// `owner` is the window that receives the tooltip's notifications.
void AddButtonTooltip(HWND tooltip, HWND owner, HWND button, const StyledButtonRow& row);
[[nodiscard]] bool ActivateFocusedButton(MSG& message, HWND parent);

} // namespace easnap::ui
