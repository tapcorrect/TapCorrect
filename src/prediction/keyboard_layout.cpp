#include "casing.h"
#include "keyboard_layout.h"
#include "letter_mask.h"

#include <algorithm>


namespace
{
    std::wstring ToLower(std::wstring_view row)
    {
        std::wstring lower(row);
        for (auto &c : lower)
            c = static_cast<wchar_t>(Casing::Lower(c));
        return lower;
    }
}

KeyboardLayout::KeyboardLayout()
    : KeyboardLayout(L"qwertyuiop", L"asdfghjkl", L"zxcvbnm")
{
}

KeyboardLayout::KeyboardLayout(std::wstring_view top, std::wstring_view middle, std::wstring_view bottom)
{
    _rows[0] = ToLower(top);
    _rows[1] = ToLower(middle);
    _rows[2] = ToLower(bottom);
    // The first key may be a mark (Greek: the question mark).
    for (wchar_t key : _rows[0])
    {
        if (AlphabetOf(key) != Alphabet::Latin)
            _alphabet = AlphabetOf(key);
    }

    // Key i of a row touches keys i-1 and i+1 beside it, keys i and i+1 of
    // the row above (shifted left of it), and keys i-1 and i of the row
    // below (shifted right) - e.g. QWERTY "d": s, f; e, r; x, c.
    auto at = [&](int row, int column) -> wchar_t
    {
        if (row < 0 || row > 2 || column < 0 || column >= static_cast<int>(_rows[row].size()))
            return L' ';
        return _rows[row][column];
    };
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < static_cast<int>(_rows[row].size()); ++column)
        {
            wchar_t key = _rows[row][column];
            // A Hebrew or Arabic keyboard has keys that write marks or, as
            // Windows names them, Latin letters: no neighbours of a letter.
            auto other = [&](wchar_t c) { return c == L' ' || (_alphabet != Alphabet::Latin && AlphabetOf(c) != _alphabet); };
            if (other(key))
                continue;
            std::wstring &neighbors = _neighbors[key];
            for (wchar_t neighbor : { at(row, column - 1), at(row, column + 1),
                                      at(row - 1, column), at(row - 1, column + 1),
                                      at(row + 1, column - 1), at(row + 1, column) })
            {
                if (!other(neighbor))
                    neighbors += neighbor;
            }
        }
    }
    for (const auto &[key, neighbors] : _neighbors)
    {
        int bit = LetterBitIndex(key);
        if (bit == kOtherLetterBit)
            continue;
        for (wchar_t neighbor : neighbors)
        {
            int other = LetterBitIndex(neighbor);
            if (other != kOtherLetterBit)
                _neighborBits[bit] |= 1u << other;
        }
    }
}

KeyboardLayout KeyboardLayout::Qwerty()
{
    return KeyboardLayout();
}

KeyboardLayout KeyboardLayout::Qwertz()
{
    // 0x00FC/0x00F6/0x00E4: u/o/a with umlaut (source stays ASCII).
    const wchar_t top[] = { L'q', L'w', L'e', L'r', L't', L'z', L'u', L'i', L'o', L'p', 0x00FC, 0 };
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x00F6, 0x00E4, 0 };
    return KeyboardLayout(top, middle, L"yxcvbnm");
}

bool KeyboardLayout::AreAdjacent(wchar_t a, wchar_t b) const
{
    a = static_cast<wchar_t>(Casing::Lower(a));
    b = static_cast<wchar_t>(Casing::Lower(b));
    // The bits mean the letters of the keyboard's own alphabet.
    if (AlphabetOf(a) != _alphabet || AlphabetOf(b) != _alphabet)
        return false;
    int bitA = LetterBitIndex(a), bitB = LetterBitIndex(b);
    if (bitA != kOtherLetterBit && bitB != kOtherLetterBit)
        return ((_neighborBits[bitA] >> bitB) & 1u) != 0;
    // A key the bits don't cover (a layout with other letters): the slow way.
    auto it = _neighbors.find(a);
    return it != _neighbors.end() && it->second.find(b) != std::wstring::npos;
}

std::wstring_view KeyboardLayout::NeighborsOf(wchar_t key) const
{
    auto it = _neighbors.find(static_cast<wchar_t>(Casing::Lower(key)));
    return it != _neighbors.end() ? std::wstring_view(it->second) : std::wstring_view();
}

std::wstring KeyboardLayout::Keys() const
{
    std::wstring keys;
    for (const std::wstring &row : _rows)
    {
        for (wchar_t key : row)
        {
            if (key != L' ')
                keys += key;
        }
    }
    return keys;
}

bool KeyboardLayout::operator==(const KeyboardLayout &other) const
{
    return _rows[0] == other._rows[0] && _rows[1] == other._rows[1] && _rows[2] == other._rows[2] &&
        _writesSharpS == other._writesSharpS;
}
