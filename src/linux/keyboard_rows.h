// The keyboard's letter rows for autocorrect's neighbouring keys, as the
// layout in use gives them: read from the desktop's layout setting and
// compiled with xkbcommon, then corrected by every key that comes in (the
// app has already turned each physical key into the character the user's
// layout gives). The keys are the evdev codes 0x10 to 0x35, the same
// numbers as the PC scan codes Windows reads its rows from.
#pragma once

#include <array>
#include <functional>
#include <string>

#include "keyboard_layout.h"

// The XKB layout name and variant, as in "de" and "nodeadkeys".
struct XkbName
{
    std::string layout;
    std::string variant;
};

// The layout the desktop types with, best guess first: GNOME's most
// recently used layout source (what it keeps while an input method with
// the "default" layout is active), KDE's first layout, the system's
// keyboard configuration. Empty when none of them says.
XkbName CurrentXkbName();

// "de+nodeadkeys" -> { "de", "nodeadkeys" }; for comma lists, the first.
XkbName ParseXkbId(const std::string &id);

class KeyboardRows
{
public:
    // Reads the layout; calls changed whenever the desktop's layout
    // setting changes afterwards (GNOME), with the new rows in place.
    void Start(std::function<void()> changed);

    // A key and the character it gave without Shift. True when it told
    // something new (the rows changed).
    bool See(unsigned keycode, wchar_t ch);

    KeyboardLayout Layout() const;

    // The rows for a layout name; false when xkbcommon isn't there or
    // doesn't know it.
    bool LoadXkb(const XkbName &name);
    // The start when nothing names a layout: from the session's language.
    void LoadFromLanguage(const char *lang);

private:
    static constexpr unsigned kTop = 0x10;
    static constexpr unsigned kMiddle = 0x1E;
    static constexpr unsigned kBottom = 0x2C;
    static constexpr unsigned kLast = 0x35;

    void Load();
    void Fill(unsigned first, std::wstring_view keys);
    std::wstring Row(unsigned first, unsigned last) const;

    std::array<wchar_t, kLast - kTop + 1> _keys{};
    // False on a Swiss or Liechtenstein layout (KeyboardLayout::WritesSharpS).
    bool _writesSharpS = true;
    std::function<void()> _changed;
};
