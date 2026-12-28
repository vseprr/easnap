#include "ui/popup_menu.h"

#include <commctrl.h>

#include <array>
#include <string>
#include <vector>

#include "app/appearance_theme.h"
#include "strings/strings.h"
#include "ui/control_ids.h"
#include "ui/icons.h"
#include "ui/ui_theme.h"

namespace easnap::ui {
namespace {
unsigned popup_depth = 0;
std::array<bool, 256> swallowed_keys{};
bool swallowed_left = false;
bool swallowed_right = false;

LRESULT CALLBACK MenuHook(int code, WPARAM wparam, LPARAM lparam) {
    if (code >= 0) {
        const auto* call = reinterpret_cast<CWPSTRUCT*>(lparam);
        if (call->message == WM_WINDOWPOSCHANGED || call->message == WM_SHOWWINDOW) {
            wchar_t name[32]{};
            ::GetClassNameW(call->hwnd, name, ARRAYSIZE(name));
            // Menus are the system's own windows, with their own animation and
            // shadow, so they are not made layered; they keep the plain
            // exclusion (ADR-008).
            if (::lstrcmpW(name, L"#32768") == 0) { ::SetWindowDisplayAffinity(call->hwnd, 0x11); }
        }
    }
    return ::CallNextHookEx(nullptr, code, wparam, lparam);
}
}  // namespace

HMENU CreateAppearanceMenu(bool follows_system) {
    HMENU menu = ::CreatePopupMenu();
    if (menu) {
        ::AppendMenuW(menu, MF_STRING, kAppearanceSystem, strings::Get(IDS_SETTINGS_SAME_AS_WINDOWS));
        ::AppendMenuW(menu, MF_STRING, kAppearanceLight, strings::Get(IDS_SHELL_APPEARANCE_LIGHT));
        ::AppendMenuW(menu, MF_STRING, kAppearanceDark, strings::Get(IDS_SHELL_APPEARANCE_DARK));
        ::CheckMenuRadioItem(menu, kAppearanceLight, kAppearanceSystem,
                             follows_system                                      ? kAppearanceSystem
                             : theme::Preference() == app::AppearanceTheme::Dark ? kAppearanceDark
                                                                                 : kAppearanceLight,
                             MF_BYCOMMAND);
    }
    return menu;
}
struct MenuThemeScope::State {
    struct Item {
        HMENU menu;
        UINT index;
        UINT type;
        ULONG_PTR original;
        std::wstring text;
        bool submenu;
    };
    HWND owner{};
    HFONT font{};
    float scale{1};
    std::vector<std::unique_ptr<Item>> items;
    std::vector<HMENU> menus;
    static LRESULT CALLBACK Proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR reference) {
        auto* self = reinterpret_cast<State*>(reference);
        if (message == WM_MEASUREITEM) {
            auto* measure = reinterpret_cast<MEASUREITEMSTRUCT*>(lparam);
            if (measure && measure->CtlType == ODT_MENU) {
                auto* item = reinterpret_cast<Item*>(measure->itemData);
                HDC dc = ::GetDC(hwnd);
                const auto old = ::SelectObject(dc, self->font);
                SIZE text{};
                ::GetTextExtentPoint32W(dc, item->text.c_str(), static_cast<int>(item->text.size()), &text);
                ::SelectObject(dc, old);
                ::ReleaseDC(hwnd, dc);
                measure->itemWidth = static_cast<UINT>(text.cx + theme::Scaled(theme::kMenuTextAllowance, self->scale));
                measure->itemHeight = theme::Scaled((item->type & MFT_SEPARATOR) ? theme::kMenuSeparatorHeight : theme::kMenuItemHeight, self->scale);
                return TRUE;
            }
        }
        if (message == WM_DRAWITEM) {
            const auto* draw = reinterpret_cast<DRAWITEMSTRUCT*>(lparam);
            if (draw && draw->CtlType == ODT_MENU) {
                const auto* item = reinterpret_cast<Item*>(draw->itemData);
                const auto& p = theme::Current();
                theme::FillSolid(draw->hDC, draw->rcItem, p.panel);
                if (item->type & MFT_SEPARATOR) {
                    RECT line = draw->rcItem;
                    line.top = (line.top + line.bottom) / 2;
                    line.bottom = line.top + 1;
                    ::InflateRect(&line, -theme::Scaled(theme::kMenuSeparatorInset, self->scale), 0);
                    theme::FillSolid(draw->hDC, line, p.border);
                    return TRUE;
                }
                if (draw->itemState & ODS_SELECTED) {
                    RECT face = draw->rcItem;
                    ::InflateRect(&face, -theme::Scaled(theme::kMenuSelectionInsetX, self->scale), -theme::Scaled(theme::kMenuSelectionInsetY, self->scale));
                    theme::DrawMaterial(draw->hDC, face, theme::kMenuSelectionRadius, self->scale, p.panel, theme::kMenuSelectionDepth);
                }
                const auto ink = draw->itemState & ODS_DISABLED ? p.disabled : p.text;
                RECT label = draw->rcItem;
                label.left += theme::Scaled(theme::kMenuLabelInset, self->scale);
                label.right -= theme::Scaled(theme::kMenuLabelTrailing, self->scale);
                const auto split = item->text.find(L'\t');
                const auto title = item->text.substr(0, split);
                theme::DrawLabel(draw->hDC, label, title.c_str(), ink, self->font, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                if (split != std::wstring::npos) { theme::DrawLabel(draw->hDC, label, item->text.substr(split + 1).c_str(), p.muted_text, self->font, DT_RIGHT | DT_VCENTER | DT_SINGLELINE); }
                RECT icon = draw->rcItem;
                icon.left += theme::Scaled(theme::kMenuCheckInset, self->scale);
                icon.right = icon.left + theme::Scaled(theme::kMenuCheckSize, self->scale);
                icon.top = (icon.top + icon.bottom - theme::Scaled(theme::kMenuCheckSize, self->scale)) / 2;
                icon.bottom = icon.top + theme::Scaled(theme::kMenuCheckSize, self->scale);
                if (draw->itemState & ODS_CHECKED) { DrawIcon(draw->hDC, icon, Icon::Check, p.focus); }
                if (item->submenu) {
                    const LONG x = draw->rcItem.right - theme::Scaled(theme::kMenuArrowInset, self->scale), y = (draw->rcItem.top + draw->rcItem.bottom) / 2, d = theme::Scaled(theme::kMenuArrowSize, self->scale);
                    theme::DrawSolidLine(draw->hDC, {x - d, y - d}, {x, y}, ink, 1);
                    theme::DrawSolidLine(draw->hDC, {x, y}, {x - d, y + d}, ink, 1);
                    // Windows draws its own submenu arrow into the item after
                    // this message, in the system's colours: a second arrow
                    // beside this one. Clip the item so it cannot.
                    ::ExcludeClipRect(draw->hDC, draw->rcItem.left, draw->rcItem.top, draw->rcItem.right, draw->rcItem.bottom);
                }
                return TRUE;
            }
        }
        return ::DefSubclassProc(hwnd, message, wparam, lparam);
    }
    void Add(HMENU menu) {
        menus.push_back(menu);
        MENUINFO background{sizeof(background)};
        background.fMask = MIM_BACKGROUND;
        background.hbrBack = ::CreateSolidBrush(theme::Current().panel);
        ::SetMenuInfo(menu, &background);
        brushes.push_back(background.hbrBack);
        const int count = ::GetMenuItemCount(menu);
        for (int i = 0; i < count; ++i) {
            wchar_t text[256]{};
            MENUITEMINFOW info{sizeof(info)};
            info.fMask = MIIM_FTYPE | MIIM_DATA | MIIM_STRING | MIIM_SUBMENU;
            info.dwTypeData = text;
            info.cch = 256;
            if (!::GetMenuItemInfoW(menu, i, TRUE, &info)) { continue; }
            auto item = std::make_unique<Item>(Item{menu, static_cast<UINT>(i), info.fType, info.dwItemData, text, info.hSubMenu != nullptr});
            if (info.hSubMenu) { Add(info.hSubMenu); }
            info.fMask = MIIM_FTYPE | MIIM_DATA;
            info.fType |= MFT_OWNERDRAW;
            info.dwItemData = reinterpret_cast<ULONG_PTR>(item.get());
            if (::SetMenuItemInfoW(menu, i, TRUE, &info)) { items.push_back(std::move(item)); }
        }
    }
    std::vector<HBRUSH> brushes;
    ~State() {
        if (owner) { ::RemoveWindowSubclass(owner, Proc, kMenuOwnerSubclass); }
        for (const auto& item : items) {
            MENUITEMINFOW info{sizeof(info)};
            info.fMask = MIIM_FTYPE | MIIM_DATA;
            info.fType = item->type;
            info.dwItemData = item->original;
            ::SetMenuItemInfoW(item->menu, item->index, TRUE, &info);
        }
        for (HMENU menu : menus) {
            MENUINFO info{sizeof(info)};
            info.fMask = MIM_BACKGROUND;
            info.hbrBack = nullptr;
            ::SetMenuInfo(menu, &info);
        }
        for (HBRUSH brush : brushes) { ::DeleteObject(brush); }
        if (font) { ::DeleteObject(font); }
    }
};
MenuThemeScope::MenuThemeScope(HWND owner, HMENU menu) : state_(std::make_unique<State>()) {
    state_->owner = owner;
    state_->scale = ::GetDpiForWindow(owner) / 96.0f;
    state_->font = theme::CreateUiFont(theme::kBodyFontSize, state_->scale, false);
    if (::SetWindowSubclass(owner, State::Proc, kMenuOwnerSubclass, reinterpret_cast<DWORD_PTR>(state_.get()))) { state_->Add(menu); }
}
MenuThemeScope::~MenuThemeScope() = default;

PopupScope::PopupScope(HWND invoker) : invoker_(invoker) {
    ++popup_depth;
    hook_ = ::SetWindowsHookExW(WH_CALLWNDPROC, MenuHook, nullptr, ::GetCurrentThreadId());
}
PopupScope::~PopupScope() {
    if (hook_) { ::UnhookWindowsHookEx(hook_); }
    --popup_depth;
    for (const int key : {VK_ESCAPE, VK_RETURN, VK_SPACE}) { swallowed_keys[key] = (::GetAsyncKeyState(key) & 0x8000) != 0; }
    swallowed_left = (::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    swallowed_right = (::GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    if (::IsWindow(invoker_) && ::IsWindowVisible(invoker_)) { ::SetFocus(invoker_); }
}
bool PopupActive() noexcept { return popup_depth != 0; }
bool ConsumePopupInput(UINT message, WPARAM key) noexcept {
    const bool keyboard = message == WM_KEYDOWN || message == WM_KEYUP || message == WM_CHAR;
    const bool left = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK || message == WM_LBUTTONUP;
    const bool right = message == WM_RBUTTONDOWN || message == WM_RBUTTONUP;
    if (PopupActive() && (keyboard || left || right)) { return true; }
    if (keyboard && key < swallowed_keys.size() && swallowed_keys[key]) {
        if (message == WM_KEYUP) { swallowed_keys[key] = false; }
        return true;
    }
    if (left && swallowed_left) {
        if (message == WM_LBUTTONUP) { swallowed_left = false; }
        return true;
    }
    if (right && swallowed_right) {
        if (message == WM_RBUTTONUP) { swallowed_right = false; }
        return true;
    }
    return false;
}
void ShowAppearanceMenu(HWND invoker) {
    const UINT command = theme::Preference() == app::AppearanceTheme::Light ? kAppearanceDark : kAppearanceLight;
    ::SendMessageW(::GetAncestor(invoker, GA_ROOT), WM_COMMAND, command, 0);
}
} // namespace easnap::ui
