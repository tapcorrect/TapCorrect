#include "shortcuts.h"

namespace
{
    constexpr wchar_t kRegistryKeyPath[] = L"Software\\PredictiveInput";

    const wchar_t *ValueName(Shortcuts::Action action)
    {
        switch (action)
        {
        case Shortcuts::Action::TakeRight: return L"KeyTakeRight";
        case Shortcuts::Action::Keep: return L"KeyKeep";
        case Shortcuts::Action::ToggleEnabled: return L"KeyToggleEnabled";
        default: return L"KeySwitchLanguage";
        }
    }

    bool IsGlobal(Shortcuts::Action action)
    {
        return action == Shortcuts::Action::ToggleEnabled || action == Shortcuts::Action::SwitchLanguage;
    }

    bool IsModifierVk(UINT vk)
    {
        switch (vk)
        {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN:
            return true;
        default:
            return false;
        }
    }

    // Stand-ins, not keys: VK_PROCESSKEY replaces a key an input method
    // took, VK_PACKET carries a character sent as text.
    bool IsStandIn(UINT vk)
    {
        return vk == VK_PROCESSKEY || vk == VK_PACKET || vk == 0xFF;
    }

    bool IsFunctionKey(UINT vk)
    {
        return vk >= VK_F1 && vk <= VK_F24;
    }

    // Keys that move, delete or end a line: taken by the bar they'd stop
    // working while it shows.
    bool IsReservedVk(UINT vk)
    {
        switch (vk)
        {
        case VK_SPACE: case VK_RETURN: case VK_BACK: case VK_DELETE:
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
        case VK_LWIN: case VK_RWIN: case VK_APPS:
            return true;
        default:
            return false;
        }
    }

    // Whether the key types a character with these modifiers on the current
    // keyboard layout (a letter, "@" with AltGr, "!" with Shift, a dead key).
    bool TypesText(Shortcuts::Key key)
    {
        // Ctrl or Alt alone with a key type nothing; both together are AltGr.
        bool ctrl = (key.modifiers & MOD_CONTROL) != 0;
        bool alt = (key.modifiers & MOD_ALT) != 0;
        if (ctrl != alt)
            return false;
        BYTE state[256] = {};
        if (key.modifiers & MOD_SHIFT)
            state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
        if (key.modifiers & MOD_CONTROL)
            state[VK_CONTROL] = state[VK_LCONTROL] = 0x80;
        if (key.modifiers & MOD_ALT)
            state[VK_MENU] = state[VK_LMENU] = 0x80;
        HKL layout = GetKeyboardLayout(0);
        UINT scan = MapVirtualKeyExW(key.vk, MAPVK_VK_TO_VSC, layout);
        wchar_t buffer[8] = {};
        // 0x4: leaves the keyboard's dead-key state alone.
        int result = ToUnicodeEx(key.vk, scan, state, buffer, 8, 0x4, layout);
        if (result < 0)
            return true; // a dead key
        for (int i = 0; i < result; ++i)
        {
            if (buffer[i] >= 0x20 && buffer[i] != 0x7F)
                return true;
        }
        return false;
    }

    // Allowed for the action at all (Check without the other actions).
    Shortcuts::Problem Allowed(Shortcuts::Action action, Shortcuts::Key key)
    {
        if (key.vk == 0 || IsStandIn(key.vk))
            return Shortcuts::Problem::Reserved;
        if (key.modifiers == 0 && (key.vk == VK_MENU || key.vk == VK_LWIN || key.vk == VK_RWIN))
            return Shortcuts::Problem::NotATap;
        if (key.IsTap())
            return IsGlobal(action) ? Shortcuts::Problem::NeedsModifier : Shortcuts::Problem::None;
        if (IsModifierVk(key.vk))
            return Shortcuts::Problem::NotATap;
        if (IsGlobal(action))
        {
            if (!(key.modifiers & (MOD_CONTROL | MOD_ALT)) && !IsFunctionKey(key.vk))
                return Shortcuts::Problem::NeedsModifier;
            if (TypesText(key))
                return Shortcuts::Problem::TypesText;
            return Shortcuts::Problem::None;
        }
        if (key.modifiers == 0 && IsReservedVk(key.vk))
            return Shortcuts::Problem::Reserved;
        if (TypesText(key))
            return Shortcuts::Problem::TypesText;
        return Shortcuts::Problem::None;
    }

    std::wstring KeyName(UINT vk, bool german)
    {
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
            return std::wstring(1, static_cast<wchar_t>(vk));
        if (IsFunctionKey(vk))
            return L"F" + std::to_wstring(vk - VK_F1 + 1);
        switch (vk)
        {
        case VK_CONTROL: return german ? L"Strg" : L"Ctrl";
        case VK_SHIFT: return german ? L"Umschalt" : L"Shift";
        case VK_MENU: return L"Alt";
        case VK_ESCAPE: return L"Esc";
        case VK_TAB: return L"Tab";
        case VK_RETURN: return german ? L"Eingabe" : L"Enter";
        case VK_SPACE: return german ? L"Leertaste" : L"Space";
        case VK_BACK: return german ? L"R\x00FC" L"cktaste" : L"Backspace";
        case VK_INSERT: return german ? L"Einfg" : L"Insert";
        case VK_DELETE: return german ? L"Entf" : L"Delete";
        case VK_HOME: return german ? L"Pos1" : L"Home";
        case VK_END: return german ? L"Ende" : L"End";
        case VK_PRIOR: return german ? L"Bild auf" : L"Page Up";
        case VK_NEXT: return german ? L"Bild ab" : L"Page Down";
        case VK_LEFT: return L"\x2190";
        case VK_UP: return L"\x2191";
        case VK_RIGHT: return L"\x2192";
        case VK_DOWN: return L"\x2193";
        case VK_PAUSE: return L"Pause";
        case VK_SNAPSHOT: return german ? L"Druck" : L"Print";
        default:
            break;
        }
        if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
            return (german ? L"Num " : L"Num ") + std::to_wstring(vk - VK_NUMPAD0);
        // The character the key has on this layout (",", "#", "\x00DF").
        UINT ch = MapVirtualKeyExW(vk, MAPVK_VK_TO_CHAR, GetKeyboardLayout(0)) & 0xFFFF;
        if (ch >= 0x20)
        {
            wchar_t text[2] = {static_cast<wchar_t>(ch), 0};
            CharUpperBuffW(text, 1);
            return std::wstring(text);
        }
        wchar_t name[64] = {};
        LONG scan = static_cast<LONG>(MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, GetKeyboardLayout(0)));
        if (scan != 0 && GetKeyNameTextW(scan << 16, name, 64) > 0)
            return name;
        wchar_t hex[16] = {};
        swprintf_s(hex, L"0x%02X", vk);
        return std::wstring(german ? L"Taste " : L"Key ") + hex;
    }
}

namespace Shortcuts
{
    Key Default(Action action)
    {
        switch (action)
        {
        case Action::TakeRight: return { VK_CONTROL, 0 };
        case Action::Keep: return { VK_ESCAPE, 0 };
        case Action::ToggleEnabled: return { 'Q', MOD_CONTROL | MOD_SHIFT };
        default: return { 'W', MOD_CONTROL | MOD_SHIFT };
        }
    }

    DWORD Pack(Key key)
    {
        return (static_cast<DWORD>(key.modifiers & 0xFFFF) << 16) | (key.vk & 0xFFFF);
    }

    Key Unpack(DWORD value, Action action)
    {
        if (value == 0)
            return Default(action);
        // Only the shape is checked here: the text service unpacks on every
        // key, in the app's thread, and asking the keyboard layout there
        // (TypesText) isn't for every key. The tray checks fully (Read).
        Key key{ value & 0xFFFF, (value >> 16) & (MOD_CONTROL | MOD_SHIFT | MOD_ALT) };
        if (key.vk == 0 || IsStandIn(key.vk) || (IsModifierVk(key.vk) && !key.IsTap()))
            return Default(action);
        return key;
    }

    Key Read(Action action)
    {
        DWORD value = 0;
        DWORD size = sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER, kRegistryKeyPath, ValueName(action), RRF_RT_REG_DWORD, nullptr, &value, &size);
        Key key = Unpack(value, action);
        return Allowed(action, key) == Problem::None ? key : Default(action);
    }

    void Write(Action action, Key key)
    {
        HKEY handle = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKeyPath, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE,
            nullptr, &handle, nullptr) != ERROR_SUCCESS)
        {
            return;
        }
        if (key == Default(action))
            RegDeleteValueW(handle, ValueName(action));
        else
        {
            DWORD value = Pack(key);
            RegSetValueExW(handle, ValueName(action), 0, REG_DWORD, reinterpret_cast<const BYTE *>(&value), sizeof(value));
        }
        RegCloseKey(handle);
    }

    std::wstring Name(Key key, bool german)
    {
        std::wstring name;
        if (key.modifiers & MOD_CONTROL)
            name += german ? L"Strg+" : L"Ctrl+";
        if (key.modifiers & MOD_SHIFT)
            name += german ? L"Umschalt+" : L"Shift+";
        if (key.modifiers & MOD_ALT)
            name += L"Alt+";
        return name + KeyName(key.vk, german);
    }

    Action Holder(Key key, Action except)
    {
        for (int i = 0; i < static_cast<int>(Action::Count); ++i)
        {
            Action other = static_cast<Action>(i);
            if (other != except && Read(other) == key)
                return other;
        }
        return Action::Count;
    }

    Problem Check(Action action, Key key)
    {
        Problem problem = Allowed(action, key);
        if (problem != Problem::None)
            return problem;
        return Holder(key, action) != Action::Count ? Problem::TakenByOther : Problem::None;
    }

    UINT HotkeyModifiers(Key key)
    {
        return key.modifiers | MOD_NOREPEAT;
    }
}
