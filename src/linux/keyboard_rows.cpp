#include "keyboard_rows.h"

#include "gnome_settings.h"

#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <string_view>

#ifdef TC_HAVE_XKBCOMMON
#include <xkbcommon/xkbcommon.h>
#endif

namespace
{
    constexpr const char *kGnomeSchema = "org.gnome.desktop.input-sources";

    std::string Trim(std::string text)
    {
        const char *blank = " \t\r\n\"";
        size_t first = text.find_first_not_of(blank);
        if (first == std::string::npos)
            return {};
        size_t last = text.find_last_not_of(blank);
        return text.substr(first, last - first + 1);
    }

    std::string FirstOfList(const std::string &list)
    {
        return Trim(list.substr(0, list.find(',')));
    }

    // GNOME's settings object, kept for the change signals; null without
    // GNOME's schemas.
    GSettings *GnomeSettings()
    {
        static GSettings *settings = SettingsIfInstalled(kGnomeSchema);
        return settings;
    }

    // The first ('xkb', id) entry of a source list.
    std::string FirstXkbSource(GSettings *settings, const char *key)
    {
        for (const auto &[type, id] : ReadInputSources(settings, key))
        {
            if (type == "xkb")
                return id;
        }
        return {};
    }

    XkbName FromGnome()
    {
        GSettings *settings = GnomeSettings();
        if (settings == nullptr)
            return {};
        // The most recently used layout is the one GNOME keeps while an
        // input method with the "default" layout is active.
        std::string id = FirstXkbSource(settings, "mru-sources");
        if (id.empty())
            id = FirstXkbSource(settings, "sources");
        return ParseXkbId(id);
    }

    // key=value lines, as in kxkbrc and /etc/default/keyboard.
    std::string ValueOf(const std::string &path, std::string_view key)
    {
        std::ifstream file(path);
        std::string line;
        while (std::getline(file, line))
        {
            if (line.compare(0, key.size(), key) == 0 && line.size() > key.size() && line[key.size()] == '=')
                return Trim(line.substr(key.size() + 1));
        }
        return {};
    }

    XkbName FromKde()
    {
        const char *config = std::getenv("XDG_CONFIG_HOME");
        const char *home = std::getenv("HOME");
        std::string folder = config != nullptr && *config != 0 ? config : (home != nullptr ? std::string(home) + "/.config" : std::string());
        if (folder.empty())
            return {};
        std::string path = folder + "/kxkbrc";
        return { FirstOfList(ValueOf(path, "LayoutList")), FirstOfList(ValueOf(path, "VariantList")) };
    }

    // Option "XkbLayout" "de" in an X server configuration file.
    XkbName FromXorgConf(const std::string &path)
    {
        std::ifstream file(path);
        std::string line;
        XkbName name;
        while (std::getline(file, line))
        {
            std::istringstream words(line);
            std::string option, key, value;
            words >> option >> key >> value;
            if (option != "Option")
                continue;
            if (key == "\"XkbLayout\"")
                name.layout = FirstOfList(value);
            else if (key == "\"XkbVariant\"")
                name.variant = FirstOfList(value);
        }
        return name;
    }

    XkbName FromSystem()
    {
        XkbName name = FromXorgConf("/etc/X11/xorg.conf.d/00-keyboard.conf");
        if (!name.layout.empty())
            return name;
        return { FirstOfList(ValueOf("/etc/default/keyboard", "XKBLAYOUT")),
                 FirstOfList(ValueOf("/etc/default/keyboard", "XKBVARIANT")) };
    }
}

XkbName ParseXkbId(const std::string &id)
{
    std::string first = FirstOfList(id);
    size_t plus = first.find('+');
    if (plus == std::string::npos)
        return { first, {} };
    return { first.substr(0, plus), first.substr(plus + 1) };
}

XkbName CurrentXkbName()
{
    for (XkbName (*source)() : { FromGnome, FromKde, FromSystem })
    {
        XkbName name = source();
        if (!name.layout.empty())
            return name;
    }
    return {};
}

void KeyboardRows::Start(std::function<void()> changed)
{
    _changed = std::move(changed);
    Load();
    if (GSettings *settings = GnomeSettings())
    {
        auto reload = +[] (GSettings *, const char *, gpointer self) {
            auto *rows = static_cast<KeyboardRows *>(self);
            rows->Load();
            if (rows->_changed)
                rows->_changed();
        };
        g_signal_connect(settings, "changed::mru-sources", G_CALLBACK(reload), this);
        g_signal_connect(settings, "changed::sources", G_CALLBACK(reload), this);
    }
}

void KeyboardRows::Load()
{
    // A new layout: what earlier keys taught belongs to the old one.
    _keys = {};
    XkbName name = CurrentXkbName();
    std::string_view lang = std::getenv("LANG") != nullptr ? std::getenv("LANG") : "";
    _writesSharpS = name.layout.empty() ? !lang.starts_with("de_CH") && !lang.starts_with("de_LI") : name.layout != "ch";
    if (!LoadXkb(name))
        LoadFromLanguage(std::getenv("LANG"));
}

bool KeyboardRows::LoadXkb(const XkbName &name)
{
#ifdef TC_HAVE_XKBCOMMON
    if (name.layout.empty())
        return false;
    xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (context == nullptr)
        return false;
    xkb_rule_names names{};
    names.layout = name.layout.c_str();
    names.variant = name.variant.c_str();
    xkb_keymap *keymap = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    bool loaded = keymap != nullptr;
    if (loaded)
    {
        std::array<wchar_t, kLast - kTop + 1> keys{};
        for (unsigned code = kTop; code <= kLast; ++code)
        {
            // XKB keycodes are the evdev codes plus 8. Level 0 is the key
            // without Shift; a dead key gives no character (a blank, as on
            // Windows).
            const xkb_keysym_t *syms = nullptr;
            int count = xkb_keymap_key_get_syms_by_level(keymap, code + 8, 0, 0, &syms);
            uint32_t ch = count > 0 ? xkb_keysym_to_utf32(syms[0]) : 0;
            keys[code - kTop] = ch > ' ' && ch < 0x10000 ? static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))) : 0;
        }
        _keys = keys;
        xkb_keymap_unref(keymap);
    }
    xkb_context_unref(context);
    return loaded;
#else
    (void)name;
    return false;
#endif
}

void KeyboardRows::LoadFromLanguage(const char *lang)
{
    // As Windows reads these layouts (a dead key is a blank).
    std::string_view code = lang != nullptr ? std::string_view(lang).substr(0, 2) : std::string_view();
    if (code == "de")
    {
        Fill(kTop, std::wstring(L"qwertzuiop") + wchar_t(0x00FC) + L"+");
        Fill(kMiddle, std::wstring(L"asdfghjkl") + wchar_t(0x00F6) + wchar_t(0x00E4) + L"#");
        Fill(kBottom, L"yxcvbnm,.-");
    }
    else if (code == "es")
    {
        Fill(kTop, L"qwertyuiop +");
        Fill(kMiddle, std::wstring(L"asdfghjkl") + wchar_t(0x00F1) + L" ");
        Fill(kBottom, L"zxcvbnm,.-");
    }
    else if (code == "pt")
    {
        // c with cedilla right of "l", in Portugal and Brazil alike.
        Fill(kTop, L"qwertyuiop+ ");
        Fill(kMiddle, std::wstring(L"asdfghjkl") + wchar_t(0x00E7) + L" ");
        Fill(kBottom, L"zxcvbnm,.-");
    }
    else
    {
        Fill(kTop, L"qwertyuiop[]");
        Fill(kMiddle, L"asdfghjkl;'");
        Fill(kBottom, L"zxcvbnm,./");
    }
}

bool KeyboardRows::See(unsigned keycode, wchar_t ch)
{
    if (keycode < kTop || keycode > kLast || ch <= L' ')
        return false;
    ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    if (_keys[keycode - kTop] == ch)
        return false;
    _keys[keycode - kTop] = ch;
    return true;
}

KeyboardLayout KeyboardRows::Layout() const
{
    KeyboardLayout layout(Row(kTop, kTop + 11), Row(kMiddle, kMiddle + 10), Row(kBottom, kBottom + 9));
    layout.SetWritesSharpS(_writesSharpS);
    return layout;
}

void KeyboardRows::Fill(unsigned first, std::wstring_view keys)
{
    for (size_t i = 0; i < keys.size(); ++i)
        _keys[first - kTop + i] = keys[i] == L' ' ? 0 : keys[i];
}

std::wstring KeyboardRows::Row(unsigned first, unsigned last) const
{
    std::wstring keys;
    for (unsigned code = first; code <= last; ++code)
        keys += _keys[code - kTop] != 0 ? _keys[code - kTop] : L' ';
    return keys;
}
