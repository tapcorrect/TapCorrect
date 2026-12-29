#pragma once

#include "casing.h"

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

// Greek does the same: alpha to omega with the final sigma are 25 bits, the
// vowels with a tonos or dieresis have the shared bit.
constexpr bool IsGreek(wchar_t c) { return c >= 0x0370 && c < 0x0400; }
constexpr int kGreekLetterCount = 0x03C9 - 0x03B1 + 1;

// Hebrew: 27 letters, the five forms at a word's end among them.
constexpr bool IsHebrew(wchar_t c) { return c >= 0x0590 && c < 0x0600; }
constexpr int kHebrewLetterCount = 0x05EA - 0x05D0 + 1;

// Arabic: the 29 letters that are no variant of another one (Casing::Base),
// then teh marbuta and alef maksura, which have keys of their own. The alefs
// with madda or hamza and the waw and yeh with hamza have the shared bit.
constexpr bool IsArabic(wchar_t c) { return c >= 0x0600 && c < 0x0700; }
constexpr wchar_t kArabicLetters[] = {
    0x0621, 0x0627, 0x0628, 0x062A, 0x062B, 0x062C, 0x062D, 0x062E, 0x062F, 0x0630, 0x0631, 0x0632, 0x0633, 0x0634, 0x0635,
    0x0636, 0x0637, 0x0638, 0x0639, 0x063A, 0x0641, 0x0642, 0x0643, 0x0644, 0x0645, 0x0646, 0x0647, 0x0648, 0x064A,
    0x0629, 0x0649
};
constexpr int kArabicLetterCount = static_cast<int>(sizeof(kArabicLetters) / sizeof(kArabicLetters[0]));
struct ArabicBits
{
    signed char bits[0x0650 - 0x0620] = {};
    constexpr ArabicBits()
    {
        for (signed char &bit : bits)
            bit = kOtherLetterBit;
        for (int i = 0; i < kArabicLetterCount; ++i)
            bits[kArabicLetters[i] - 0x0620] = static_cast<signed char>(i);
    }
};
inline constexpr ArabicBits kArabicBits;

// Which alphabet's letters a bit means.
enum class Alphabet { Latin, Cyrillic, Greek, Hebrew, Arabic };
constexpr Alphabet AlphabetOf(wchar_t c)
{
    return IsCyrillic(c) ? Alphabet::Cyrillic : IsGreek(c) ? Alphabet::Greek
        : IsHebrew(c) ? Alphabet::Hebrew : IsArabic(c) ? Alphabet::Arabic : Alphabet::Latin;
}

inline int LetterBitIndex(wchar_t c)
{
    if (c >= L'a' && c <= L'z')
        return c - L'a';
    if (IsGreek(c))
        return c >= 0x03B1 && c <= 0x03C9 ? c - 0x03B1 : kOtherLetterBit;
    if (IsHebrew(c))
        return c >= 0x05D0 && c <= 0x05EA ? c - 0x05D0 : kOtherLetterBit;
    if (IsArabic(c))
        return c >= 0x0620 && c < 0x0650 ? kArabicBits.bits[c - 0x0620] : kOtherLetterBit;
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
inline LettersOfBit LettersFor(int bit, Alphabet alphabet)
{
    if (bit >= kOtherLetterBit)
        return {};
    if (alphabet == Alphabet::Greek)
        return { bit < kGreekLetterCount ? static_cast<wchar_t>(0x03B1 + bit) : wchar_t(0), 0 };
    if (alphabet == Alphabet::Hebrew)
        return { bit < kHebrewLetterCount ? static_cast<wchar_t>(0x05D0 + bit) : wchar_t(0), 0 };
    if (alphabet == Alphabet::Arabic)
        return { bit < kArabicLetterCount ? kArabicLetters[bit] : wchar_t(0), 0 };
    if (alphabet == Alphabet::Cyrillic)
        return bit < 26 ? LettersOfBit{ static_cast<wchar_t>(0x0430 + bit), 0 }
            : LettersOfBit{ kExtraCyrillic[bit - 26][0], kExtraCyrillic[bit - 26][1] };
    return { bit < 26 ? static_cast<wchar_t>(L'a' + bit) : kExtraLetters[bit - 26], 0 };
}

// In the mask a Greek vowel counts as the one without its accent: most
// Greek words have one, and the shared bit, a twin of every vowel, ruled
// out next to nothing. The bound this gives is still never too high. The
// variants of Hebrew and Arabic letters alike.
constexpr bool MaskHasBaseLetters(Alphabet alphabet)
{
    return alphabet == Alphabet::Greek || alphabet == Alphabet::Hebrew || alphabet == Alphabet::Arabic;
}
inline int MaskBitIndex(wchar_t c)
{
    return LetterBitIndex(MaskHasBaseLetters(AlphabetOf(c)) ? Casing::Base(c) : c);
}

inline uint32_t LetterMask(std::wstring_view word)
{
    uint32_t mask = 0;
    for (wchar_t c : word)
        mask |= 1u << MaskBitIndex(c);
    return mask;
}
