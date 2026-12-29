#pragma once

#include <cstdint>
#include <string_view>

// A word's letters as bits: a-z, the three umlauts, sharp s, n with tilde
// (a key of its own on Spanish keyboards); every other character - the
// accented vowels among them - shares one bit. Dictionary keeps one per word, and Autocorrector
// bounds the edit distance from them before computing it (a shared bit only
// ever makes that bound lower, never wrong) - see autocorrect.cpp.
constexpr int kOtherLetterBit = 31;
constexpr wchar_t kExtraLetters[] = { 0x00E4, 0x00F6, 0x00FC, 0x00DF, 0x00F1 }; // ä ö ü ß ñ
constexpr int kExtraLetterCount = static_cast<int>(sizeof(kExtraLetters) / sizeof(kExtraLetters[0]));
constexpr int kTildeNBit = 26 + 4;

// Cyrillic letters take the same bits, in their own way: a word is written in
// one alphabet, and so are the words it is compared with. The 26 letters from
// a to shcha have the bits of a-z; of the others, Russian and Ukrainian share
// two bits for letters only one of them has (yeru and i, e and ie). Hard sign,
// io, yi and ghe with upturn have the shared bit.
constexpr bool IsCyrillic(wchar_t c) { return c >= 0x0400 && c < 0x0530; }
constexpr wchar_t kExtraCyrillic[][2] = {
    { 0x044B, 0x0456 }, { 0x044C, 0 }, { 0x044D, 0x0454 }, { 0x044E, 0 }, { 0x044F, 0 }
};

inline int LetterBitIndex(wchar_t c)
{
    if (c >= L'a' && c <= L'z')
        return c - L'a';
    if (IsCyrillic(c))
    {
        if (c >= 0x0430 && c <= 0x0449)
            return c - 0x0430;
        for (int i = 0; i < kExtraLetterCount; ++i)
        {
            if (c == kExtraCyrillic[i][0] || c == kExtraCyrillic[i][1])
                return 26 + i;
        }
        return kOtherLetterBit;
    }
    for (int i = 0; i < kExtraLetterCount; ++i)
    {
        if (c == kExtraLetters[i])
            return 26 + i;
    }
    return kOtherLetterBit;
}

// The letters a bit stands for in an alphabet: one, or two of which a
// keyboard has one; 0 for none (the shared bit).
struct LettersOfBit
{
    wchar_t first = 0;
    wchar_t second = 0;
};
inline LettersOfBit LettersFor(int bit, bool cyrillic)
{
    if (bit >= kOtherLetterBit)
        return {};
    if (cyrillic)
        return bit < 26 ? LettersOfBit{ static_cast<wchar_t>(0x0430 + bit), 0 }
            : LettersOfBit{ kExtraCyrillic[bit - 26][0], kExtraCyrillic[bit - 26][1] };
    return { bit < 26 ? static_cast<wchar_t>(L'a' + bit) : kExtraLetters[bit - 26], 0 };
}

inline uint32_t LetterMask(std::wstring_view word)
{
    uint32_t mask = 0;
    for (wchar_t c : word)
        mask |= 1u << LetterBitIndex(c);
    return mask;
}
