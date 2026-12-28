#include "ui/buttons.h"

#include <commctrl.h>

#include <algorithm>
#include <cmath>
#include <new>
#include <string>

#include "platform/paint_buffer.h"
#include "strings/strings.h"
#include "ui/animation.h"
#include "ui/control_ids.h"
#include "ui/native_window.h"
#include "ui/ui_theme.h"

namespace easnap::ui {
namespace {
struct ButtonData {
    ButtonStyle style;
    bool hot{false};
    float depth{1}, from{1}, target{1};
    double started{0};  // AnimationNow() when the depth began to change; 0 at rest.
    float duration{theme::kButtonHoverMs};
};
/// Moves the depth to where it is now; false once it has arrived.
bool Advance(ButtonData& data) {
    if (data.started == 0) { return false; }
    const float t = AnimationProgress(data.started, data.duration);
    // Steps finer than the eye sees would only fill the material cache.
    data.depth = std::round((data.from + (data.target - data.from) * t) * 64.0f) / 64.0f;
    if (t < 1.0f) { return true; }
    data.depth = data.target;
    data.started = 0;
    return false;
}
void Retarget(HWND hwnd, ButtonData& data) {
    static_cast<void>(Advance(data));
    const bool pressed = (::SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    const bool checked = ::SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const float target = !::IsWindowEnabled(hwnd) && !data.style.preserve_disabled_visual ? 0.0f : pressed ? -1.0f
                                                                                               : checked   ? -1.0f
                                                                                               : data.hot  ? 1.25f
                                                                                                           : 1.0f;
    if (target == data.target) { return; }
    data.from = data.depth;
    data.target = target;
    data.duration = pressed ? theme::kButtonPressMs : checked        ? theme::kButtonCheckMs
                                                  : data.from < 0.0f ? theme::kButtonReleaseMs
                                                                     : theme::kButtonHoverMs;
    if (theme::AnimationsEnabled() && ::IsWindowVisible(hwnd)) {
        data.started = AnimationNow();
        StartAnimation(hwnd, kButtonSubclass);
    } else {
        data.depth = target;
        data.started = 0;
        StopAnimation(hwnd, kButtonSubclass);
    }
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void PaintButton(HWND hwnd, HDC dc, ButtonData& data) {
    static_cast<void>(Advance(data));
    ButtonPaintState state;
    state.style = data.style;
    state.scale = static_cast<float>(::GetDpiForWindow(hwnd)) / 96.0f;
    ::GetClientRect(hwnd, &state.client);
    state.window_enabled = ::IsWindowEnabled(hwnd) != FALSE;
    state.pressed = (::SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    state.checked = ::SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED;
    state.focused = ::GetFocus() == hwnd;
    state.focus_cues_hidden = state.focused && (::SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) != 0;
    state.hot = data.hot;
    state.depth = data.depth;
    state.type = ::GetWindowLongPtrW(hwnd, GWL_STYLE) & BS_TYPEMASK;
    wchar_t text[256]{};
    ::GetWindowTextW(hwnd, text, ARRAYSIZE(text));
    state.text = text;
    state.font = reinterpret_cast<HFONT>(::SendMessageW(hwnd, WM_GETFONT, 0, 0));
    PaintButtonFace(dc, state);
}

LRESULT CALLBACK ButtonProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR reference) {
    if (message == WM_PRINT) { return ::DefWindowProcW(hwnd, message, wparam, lparam); }
    auto* data = reinterpret_cast<ButtonData*>(reference);
    if (message == WM_SETTEXT && lparam) {
        const int length = ::GetWindowTextLengthW(hwnd);
        std::wstring current(static_cast<size_t>(length) + 1, L'\0');
        ::GetWindowTextW(hwnd, current.data(), length + 1);
        if (::lstrcmpW(current.c_str(), reinterpret_cast<const wchar_t*>(lparam)) == 0) { return TRUE; }
    }
    if (message == WM_NCDESTROY) {
        StopAnimation(hwnd, kButtonSubclass);
        ::RemoveWindowSubclass(hwnd, ButtonProc, kButtonSubclass);
        delete data;
        return ::DefSubclassProc(hwnd, message, wparam, lparam);
    }
    if (message == WM_TIMER && wparam == kButtonSubclass) {
        if (Advance(*data)) {
            AnimationFrameSeen(hwnd, kButtonSubclass);
        } else {
            StopAnimation(hwnd, kButtonSubclass);
        }
        ::InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (message == WM_PAINT || message == WM_PRINTCLIENT || message == WM_ERASEBKGND) {
        PAINTSTRUCT paint{};
        HDC dc = message == WM_PAINT ? ::BeginPaint(hwnd, &paint) : reinterpret_cast<HDC>(wparam);
        RECT r{};
        ::GetClientRect(hwnd, &r);
        // USER32 can request erase after WINDOWPOSCHANGED's paint, with the
        // final newly exposed region. Publish the complete control to that DC.
        platform::PaintBuffer buffer(dc, r);
        PaintButton(hwnd, buffer.dc(), *data);
        buffer.Present();
        if (message == WM_PAINT) { ::EndPaint(hwnd, &paint); }
        return message == WM_ERASEBKGND ? 1 : 0;
    }
    if (message == WM_MOUSEMOVE && !data->hot) {
        data->hot = true;
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        ::TrackMouseEvent(&track);
        Retarget(hwnd, *data);
        ::InvalidateRect(hwnd, nullptr, FALSE);
    }
    if (message == WM_MOUSELEAVE) {
        data->hot = false;
        Retarget(hwnd, *data);
        ::InvalidateRect(hwnd, nullptr, FALSE);
    }
    if (message == WM_SHOWWINDOW) { NativeRedrawGuard::VisibilityChanged(hwnd, wparam != 0); }
    // Input dispatch must remain visible: automatic radio groups enumerate
    // visible siblings during activation. Their nested state messages own paint.
    const bool changes_pixels = message == BM_SETCHECK || message == BM_SETSTATE || message == BM_SETSTYLE ||
                                message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ENABLE || message == WM_SETTEXT;
    const LRESULT result = [&] {
        NativeRedrawGuard redraw(hwnd, changes_pixels);
        return ::DefSubclassProc(hwnd, message, wparam, lparam);
    }();
    if (!::IsWindow(hwnd)) { return result; }
    switch (message) {
        case BM_SETCHECK:
        case BM_SETSTATE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
        case WM_SETTEXT:
        case WM_THEMECHANGED:
        case theme::kChangedMessage:
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
            Retarget(hwnd, *data);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            break;
        default: break;
    }
    return result;
}
}  // namespace

void PaintButtonFace(HDC dc, const ButtonPaintState& state) {
    const ButtonStyle& style = state.style;
    const auto& p = theme::Current();
    const float scale = state.scale;
    const RECT& client = state.client;
    theme::FillSolid(dc, client, p.panel);
    RECT face = client;
    ::InflateRect(&face, -theme::Scaled(theme::kButtonFaceInset, scale), -theme::Scaled(theme::kButtonFaceInset, scale));
    const bool enabled = state.window_enabled || style.preserve_disabled_visual;
    const bool pressed = state.pressed;
    const bool checked = state.checked;
    const auto type = state.type;
    const bool choice = type == BS_CHECKBOX || type == BS_AUTOCHECKBOX || type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON;
    // Colour follows the depth, so face, ink and shadow move as one body.
    const float sunk = p.high_contrast ? (checked || pressed ? 1.0f : 0.0f) : std::clamp(-state.depth, 0.0f, 1.0f);
    const float lifted = p.high_contrast ? (state.hot ? 1.0f : 0.0f) : std::clamp((state.depth - 1.0f) / 0.25f, 0.0f, 1.0f);
    COLORREF fill = theme::Mix(theme::Mix(p.raised, p.hover, lifted), p.pressed, sunk);
    if (choice && enabled && !p.high_contrast) { fill = theme::Mix(fill, p.accent, theme::kSelectedTint * sunk); }
    COLORREF ink = !enabled ? p.disabled : choice ? theme::Mix(p.text, p.focus, sunk)
                                                  : p.text;
    // The accent itself is too light for text: 2.7:1 on the light face.
    if (enabled && style.role == ButtonRole::Primary) { ink = p.focus; }
    if (enabled && style.role == ButtonRole::Destructive) { ink = p.error; }
    if (enabled && style.role == ButtonRole::Success) { ink = p.success; }
    if (p.high_contrast && pressed) {
        fill = p.accent;
        ink = p.on_accent;
    }
    const float face_radius = style.circular || style.swatch ? std::min(face.right - face.left, face.bottom - face.top) / (2 * scale) : theme::kControlRadius;
    theme::DrawMaterial(dc, face, face_radius, scale, fill, state.depth, style.circular);
    if (state.focused && !style.hide_focus_line && !state.focus_cues_hidden) {
        // Keyboard focus is a neutral underline, independent of latched depth.
        const LONG inset = theme::Scaled(theme::kButtonFocusInset, scale);
        theme::DrawSolidLine(dc, {face.left + inset, face.bottom + 2}, {face.right - inset, face.bottom + 2}, p.text, 1);
    }
    const LONG size = theme::Scaled(style.circular ? theme::kButtonCircularIconSize : theme::kButtonIconSize, scale);
    const LONG cy = (face.top + face.bottom) / 2;
    RECT icon{face.left + theme::Scaled(theme::kButtonIconInset, scale), cy - size / 2, 0, cy - size / 2 + size};
    if (style.icon_only || style.swatch) { icon.left = (face.left + face.right - size) / 2; }
    if (style.icon_only && style.dropdown) { icon.left -= theme::Scaled(theme::kButtonDropdownShift, scale); }
    icon.right = icon.left + size;
    if (style.sample != 0) {
        icon.left = (face.left + face.right - size) / 2;
        icon.right = icon.left + size;
        if (style.sample == 1) {
            theme::DrawSolidLine(dc, {icon.left, cy}, {icon.right, cy}, ink, theme::Scaled(style.sample_size, scale));
        } else {
            const LONG radius = theme::Scaled(2 + style.sample_size / 10.0f, scale);
            const LONG cx = (face.left + face.right) / 2;
            theme::FillRounded(dc, {cx - radius, cy - radius, cx + radius, cy + radius}, radius, ink);
        }
    } else if (style.swatch) {
        theme::FillRoundedBordered(dc, icon, size / 2, style.content_color, p.control_border, 1);
        const LONG mark = size / 6;
        if (checked) { DrawIcon(dc, {icon.left + mark, icon.top + mark, icon.right - mark, icon.bottom - mark}, Icon::Check, GetRValue(style.content_color) + GetGValue(style.content_color) + GetBValue(style.content_color) > theme::kSwatchCheckThreshold ? theme::kSwatchCheckDark : theme::kSwatchCheckLight); }
    } else if (style.icon != Icon::None && style.icon_only) {
        DrawIcon(dc, icon, style.icon, ink);
    }
    if (style.dropdown) {
        const LONG chevron = theme::Scaled(theme::kButtonChevronSize, scale);
        const LONG right = face.right - theme::Scaled(theme::kButtonChevronInset, scale);
        DrawIcon(dc, {right - chevron, cy - chevron / 2, right, cy + chevron / 2}, Icon::ChevronDown, ink);
    }
    if (!style.icon_only && !style.swatch) {
        if (style.icon != Icon::None && (!choice || style.segmented)) {
            // A command, or one of the modes: icon and caption sit centred as
            // one. Options keep theirs in a column at the left edge.
            RECT text{};
            const HGDIOBJ previous = state.font != nullptr ? ::SelectObject(dc, state.font) : nullptr;
            ::DrawTextW(dc, state.text, -1, &text, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            if (previous != nullptr) { ::SelectObject(dc, previous); }
            const LONG content = size + theme::Scaled(theme::kButtonIconLabelGap, scale) + text.right;
            icon.left = std::max(icon.left, (face.left + face.right - content) / 2);
            icon.right = icon.left + size;
        }
        RECT label = face;
        ::InflateRect(&label, -theme::Scaled(theme::kButtonLabelInset, scale), 0);
        UINT format = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
        if (style.icon != Icon::None) {
            DrawIcon(dc, icon, style.icon, ink);
            label.left = icon.right + theme::Scaled(theme::kButtonIconLabelGap, scale);
            format = DT_LEFT | DT_VCENTER | DT_SINGLELINE;
        }
        if (choice && style.icon == Icon::None && !style.segmented) {
            // The marker is there in both states, so a choice reads as one.
            const LONG box = theme::Scaled(theme::kButtonCheckSize, scale), left = face.left + theme::Scaled(theme::kButtonCheckInset, scale);
            const RECT check{left, cy - box / 2, left + box, cy - box / 2 + box};
            const float marked = enabled ? sunk : checked ? 1.0f
                                                          : 0.0f;
            const int stroke = theme::Scaled(theme::kButtonCheckStroke, scale);
            const COLORREF border = enabled ? theme::Mix(p.muted_text, ink, marked) : ink;
            if (type == BS_AUTOCHECKBOX || type == BS_CHECKBOX) {
                theme::FillRoundedBordered(dc, check, theme::Scaled(theme::kButtonCheckRadius, scale), theme::Mix(fill, ink, marked), border, stroke);
                const LONG mark = box / 8;
                if (marked > 0.5f) { DrawIcon(dc, {check.left + mark, check.top + mark, check.right - mark, check.bottom - mark}, Icon::Check, fill); }
            } else {
                theme::FillRoundedBordered(dc, check, box / 2, fill, border, stroke);
                const LONG inset = std::lround(static_cast<float>(box) * (0.5f - 0.24f * marked));
                if (2 * inset < box) { theme::FillRounded(dc, {check.left + inset, check.top + inset, check.right - inset, check.bottom - inset}, (box - 2 * inset) / 2, ink); }
            }
            label.left = check.right + theme::Scaled(theme::kButtonCheckLabelGap, scale);
            format = DT_LEFT | DT_VCENTER | DT_SINGLELINE;
        }
        theme::DrawLabel(dc, label, state.text, ink, state.font, format);
    }
}

bool StyleButton(HWND button, ButtonStyle style) {
    if (!button) { return false; }
    auto* data = new (std::nothrow) ButtonData{style};
    if (!data) { return false; }
    if (!::SetWindowSubclass(button, ButtonProc, kButtonSubclass, reinterpret_cast<DWORD_PTR>(data))) {
        delete data;
        return false;
    }
    return true;
}
void UpdateButtonStyle(HWND button, ButtonStyle style) {
    DWORD_PTR data{};
    if (::GetWindowSubclass(button, ButtonProc, kButtonSubclass, &data)) {
        reinterpret_cast<ButtonData*>(data)->style = style;
        ::InvalidateRect(button, nullptr, FALSE);
    }
}
int ButtonContentWidth(HWND button) {
    DWORD_PTR reference{};
    if (!button || !::GetWindowSubclass(button, ButtonProc, kButtonSubclass, &reference)) { return 0; }
    const ButtonStyle& style = reinterpret_cast<ButtonData*>(reference)->style;
    if (style.icon_only || style.swatch) { return 0; }
    wchar_t text[256]{};
    const int length = ::GetWindowTextW(button, text, ARRAYSIZE(text));
    if (length == 0) { return 0; }
    const float scale = static_cast<float>(::GetDpiForWindow(button)) / 96.0f;
    SIZE extent{};
    if (HDC dc = ::CreateCompatibleDC(nullptr)) {
        const HGDIOBJ previous = ::SelectObject(dc, reinterpret_cast<HFONT>(::SendMessageW(button, WM_GETFONT, 0, 0)));
        ::GetTextExtentPoint32W(dc, text, length, &extent);
        ::SelectObject(dc, previous);
        ::DeleteDC(dc);
    }
    // The same insets PaintButton applies: 6 around the face, 6 beside the
    // caption, and what an icon or a check mark takes on the left.
    int lead = theme::Scaled(theme::kButtonLabelInset, scale);
    const auto type = ::GetWindowLongPtrW(button, GWL_STYLE) & BS_TYPEMASK;
    if (style.icon != Icon::None) {
        lead = theme::Scaled(theme::kButtonIconInset + theme::kButtonIconSize + theme::kButtonIconLabelGap, scale);
    } else if ((type == BS_AUTOCHECKBOX || type == BS_AUTORADIOBUTTON || type == BS_RADIOBUTTON) && !style.segmented) {
        lead = theme::Scaled(theme::kButtonCheckInset + theme::kButtonCheckSize + theme::kButtonCheckLabelGap, scale);
    }
    return 2 * theme::Scaled(theme::kButtonFaceInset, scale) + lead + static_cast<int>(extent.cx) + theme::Scaled(theme::kButtonLabelInset, scale);
}
HWND CreateStyledButton(HWND parent, const StyledButtonRow& row, DWORD extra_style, ButtonPlacement placement, bool alternate) {
    HWND button = ::CreateWindowExW(0, L"BUTTON", strings::Get(RowCaption(row, alternate)), WS_CHILD | extra_style | row.window_style,
                                    placement.x, placement.y, placement.width, placement.height, parent,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(row.id)), ::GetModuleHandleW(nullptr), nullptr);
    if (button && !StyleButton(button, alternate ? AlternateStyle(row) : row.style)) {
        ::DestroyWindow(button);
        return nullptr;
    }
    return button;
}
void AddButtonTooltip(HWND tooltip, HWND owner, HWND button, const StyledButtonRow& row) {
    if (tooltip == nullptr || button == nullptr || row.tooltip == 0) { return; }
    TOOLINFOW info{sizeof(info)};
    info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    info.hwnd = owner;
    info.uId = reinterpret_cast<UINT_PTR>(button);
    info.lpszText = const_cast<wchar_t*>(strings::Get(row.tooltip));
    ::SendMessageW(tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
}
bool ActivateFocusedButton(MSG& message, HWND parent) {
    if (message.message != WM_KEYDOWN || message.wParam != VK_RETURN || !::IsChild(parent, message.hwnd)) { return false; }
    wchar_t name[16]{};
    ::GetClassNameW(message.hwnd, name, ARRAYSIZE(name));
    if (::lstrcmpiW(name, L"BUTTON") || !::IsWindowEnabled(message.hwnd)) { return false; }
    ::SendMessageW(message.hwnd, BM_CLICK, 0, 0);
    return true;
}
} // namespace easnap::ui
