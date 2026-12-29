#pragma once

#include "letter_mask.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

// Which letter keys sit next to each other, so autocorrect can price a
// plausible fat-finger typo (an adjacent key) cheaper than an arbitrary
// substitution. Built from the keyboard's three letter rows as the user's
// layout labels them - US: "qwertyuiop[]", "asdfghjkl;'", "zxcvbnm,./";
// German: "qwertzuiopü+", "asdfghjklöä", "yxcvbnm,.-" - assuming the usual
// stagger (each row a bit to the right of the one above). The text service
// reads the rows from the active Windows keyboard layout, so this follows
// the physical keyboard actually in use, whatever language is being
// predicted.
// Characters the rows don't have, or a space placeholder, are just never
// adjacent to anything.
class KeyboardLayout
{
public:
    KeyboardLayout(); // US QWERTY
    KeyboardLayout(std::wstring_view top, std::wstring_view middle, std::wstring_view bottom);

    static KeyboardLayout Qwerty();
    static KeyboardLayout Qwertz();

    bool AreAdjacent(wchar_t a, wchar_t b) const;

    // The alphabet its letters are in (letter_mask.h).
    Alphabet LettersAlphabet() const { return _alphabet; }

    // The keys next to key (lowercase, any order); empty for a key the
    // rows don't have.
    std::wstring_view NeighborsOf(wchar_t key) const;

    // Every letter key of the layout, row by row (lowercase).
    std::wstring Keys() const;

    // Whether German is written with the sharp s on it: not on a Swiss
    // keyboard, where ss is the right spelling.
    bool WritesSharpS() const { return _writesSharpS; }
    void SetWritesSharpS(bool writes) { _writesSharpS = writes; }

    // Same rows (lowercased) and sharp s as another layout.
    bool operator==(const KeyboardLayout &other) const;

private:
    std::wstring _rows[3];
    Alphabet _alphabet = Alphabet::Latin;
    bool _writesSharpS = true;
    std::unordered_map<wchar_t, std::wstring> _neighbors;
    // The same as bits (letter_mask.h), for AreAdjacent: autocorrect asks
    // it for every cell of every edit-distance table, and a hash lookup
    // there was most of what a keystroke cost.
    uint32_t _neighborBits[32] = {};
};
