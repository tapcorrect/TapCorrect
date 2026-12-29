#pragma once

// Upper and lower case of a character, umlauts included. std::towlower and
// std::towupper only know A-Z in the "C" locale, the one every process here
// runs in (we're a guest in other apps: setlocale isn't ours to call) - so
// "Über" was never found under "über", and got "corrected" to "Überraschung".
// Covers Latin-1, the French oe ligature and y with diaeresis, the Polish,
// Turkish, Czech and Romanian letters, Cyrillic and Greek, which is all the word lists use; "ß" has
// no capital here and stays as it is.
namespace Casing
{
    // Turkish has two letters where others have one i: with a dot (capital
    // U+0130) and without (small U+0131), and I is the capital of the one
    // without. True on this thread while a Turkish engine works
    // (DottedIScope); only looked at for "I" and "i" themselves.
    inline thread_local bool g_dottedI = false;

    // Sets that for as long as it lives.
    class DottedIScope
    {
    public:
        explicit DottedIScope(bool on) : _before(g_dottedI) { g_dottedI = on; }
        ~DottedIScope() { g_dottedI = _before; }
        DottedIScope(const DottedIScope &) = delete;
        DottedIScope &operator=(const DottedIScope &) = delete;

    private:
        bool _before;
    };

    // The small letters of Czech beyond Latin-1 (c, d, e, n, r, s, t and z
    // with caron, u with ring) and of Romanian (a with breve, s and t with
    // comma, and the t with cedilla older keyboards write; the s with cedilla
    // is Turkish too). The capital comes right before each.
    constexpr bool IsCzechOrRomanianSmall(wchar_t c)
    {
        return c == 0x010D || c == 0x010F || c == 0x011B || c == 0x0148 || c == 0x0159 || c == 0x0161 || c == 0x0165 ||
            c == 0x016F || c == 0x017E || c == 0x0103 || c == 0x0219 || c == 0x021B || c == 0x0163;
    }

    inline wchar_t Lower(wchar_t c)
    {
        if (c == L'I' && g_dottedI)
            return 0x0131;
        if (c == 0x0130)
            return L'i';
        if (c == 0x011E || c == 0x015E) // Turkish g with breve, s with cedilla
            return static_cast<wchar_t>(c + 1);
        // Greek: the capitals, then those with a tonos.
        if (c >= 0x0391 && c <= 0x03AB && c != 0x03A2)
            return static_cast<wchar_t>(c + 0x20);
        if (c == 0x0386)
            return 0x03AC;
        if (c >= 0x0388 && c <= 0x038A)
            return static_cast<wchar_t>(c + 0x25);
        if (c == 0x038C)
            return 0x03CC;
        if (c == 0x038E || c == 0x038F)
            return static_cast<wchar_t>(c + 0x3F);
        // Cyrillic, with the letters only Ukrainian has.
        if (c >= 0x0400 && c <= 0x042F)
            return static_cast<wchar_t>(c + (c >= 0x0410 ? 0x20 : 0x50));
        if (c == 0x0490)
            return 0x0491;
        if ((c >= L'A' && c <= L'Z') || (c >= 0x00C0 && c <= 0x00DE && c != 0x00D7))
            return static_cast<wchar_t>(c + 0x20);
        if (c == 0x0152)
            return 0x0153;
        if (c == 0x0178)
            return 0x00FF;
        // Polish (Latin Extended-A): the capital comes right before the
        // small letter, o with acute is Latin-1.
        if (c == 0x0104 || c == 0x0106 || c == 0x0118 || c == 0x0141 || c == 0x0143 || c == 0x015A ||
            c == 0x0179 || c == 0x017B || IsCzechOrRomanianSmall(static_cast<wchar_t>(c + 1)))
        {
            return static_cast<wchar_t>(c + 1);
        }
        return c;
    }

    // The letter without its accent, for a lowercase letter: the accented
    // vowels, n with tilde, c with cedilla and the Polish letters (a and e
    // with ogonek, l with stroke, the acutes and z with dot) become the
    // plain letter -
    // what a keyboard without them types instead. The Danish and Norwegian ae
    // and o with stroke (typed a and o), the Turkish letters and
    // the Cyrillic io, yi and ghe with upturn (typed ie, i and ghe) alike (Spanish "tambien" for
    // "tambi\u00e9n", "nino" for "ni\u00f1o"). The umlauts and sharp s stay
    // as they are: they're keys of their own on the keyboards that write
    // them, and German treats them as letters ("Mutter" and "M\u00fctter").
    constexpr wchar_t Base(wchar_t c)
    {
        if (c < 0x00E0)
            return c;
        if (c <= 0x00E3 || c == 0x00E5)
            return L'a';
        if (c == 0x00E7)
            return L'c';
        if (c >= 0x00E8 && c <= 0x00EB)
            return L'e';
        if (c >= 0x00EC && c <= 0x00EF)
            return L'i';
        if (c == 0x00F1)
            return L'n';
        if (c >= 0x00F2 && c <= 0x00F5)
            return L'o';
        if (c == 0x00E6)
            return L'a';
        if (c == 0x00F8)
            return L'o';
        if (c >= 0x00F9 && c <= 0x00FB)
            return L'u';
        if (c == 0x00FD || c == 0x00FF)
            return L'y';
        if (c == 0x0105)
            return L'a';
        if (c == 0x0107)
            return L'c';
        if (c == 0x0119)
            return L'e';
        if (c == 0x0142)
            return L'l';
        if (c == 0x0144)
            return L'n';
        if (c == 0x015B)
            return L's';
        if (c == 0x017A || c == 0x017C)
            return L'z';
        if (c == 0x011F)
            return L'g';
        if (c == 0x0131)
            return L'i';
        if (c == 0x015F)
            return L's';
        if (c == 0x0103)
            return L'a';
        if (c == 0x010D)
            return L'c';
        if (c == 0x010F)
            return L'd';
        if (c == 0x011B)
            return L'e';
        if (c == 0x0148)
            return L'n';
        if (c == 0x0159)
            return L'r';
        if (c == 0x0161 || c == 0x0219)
            return L's';
        if (c == 0x0165 || c == 0x021B || c == 0x0163)
            return L't';
        if (c == 0x016F)
            return L'u';
        if (c == 0x017E)
            return L'z';
        if (c >= 0x0390 && c <= 0x03CE)
        {
            switch (c)
            {
            case 0x03AC: return 0x03B1;
            case 0x03AD: return 0x03B5;
            case 0x03AE: return 0x03B7;
            case 0x0390: case 0x03AF: case 0x03CA: return 0x03B9;
            case 0x03CC: return 0x03BF;
            case 0x03B0: case 0x03CB: case 0x03CD: return 0x03C5;
            case 0x03CE: return 0x03C9;
            case 0x03C2: return 0x03C3; // sigma as it is written at a word's end
            default: return c;
            }
        }
        // Hebrew: the five letters with a form of their own at a word's end.
        if (c == 0x05DA || c == 0x05DD || c == 0x05DF || c == 0x05E3 || c == 0x05E5)
            return static_cast<wchar_t>(c + 1);
        // Arabic: alef with madda or hamza is typed as the plain one, waw and
        // yeh with hamza alike; teh marbuta as heh, alef maksura as yeh.
        if (c == 0x0622 || c == 0x0623 || c == 0x0625)
            return 0x0627;
        if (c == 0x0624)
            return 0x0648;
        if (c == 0x0626 || c == 0x0649)
            return 0x064A;
        if (c == 0x0629)
            return 0x0647;
        if (c == 0x0451)
            return 0x0435;
        if (c == 0x0457)
            return 0x0456;
        if (c == 0x0491)
            return 0x0433;
        return c;
    }

    // Whether typed is meant without its mark ("a" for a with ogonek), or
    // is the other z with a mark for a z: lowercase letters.
    constexpr bool LacksMarkOf(wchar_t typed, wchar_t meant)
    {
        return typed != meant && Base(typed) == Base(meant) && (typed == Base(typed) || Base(typed) == L'z');
    }

    // Base, and the a, o and u umlauts, o with stroke and ae too: for a
    // language typed without them (LanguageRules::TypedWithoutMarks). a ring
    // is in Base already.
    constexpr wchar_t BaseWithoutUmlauts(wchar_t c)
    {
        if (c == 0x00E4)
            return L'a';
        if (c == 0x00F6)
            return L'o';
        if (c == 0x00FC)
            return L'u';
        if (c == 0x00F8)
            return L'o';
        if (c == 0x00E6)
            return L'a';
        return Base(c);
    }

    // The letter that BaseWithoutUmlauts makes this one of; 0 for others.
    constexpr wchar_t UmlautOf(wchar_t c)
    {
        return static_cast<wchar_t>(c == L'a' ? 0x00E4 : c == L'o' ? 0x00F6 : c == L'u' ? 0x00FC : 0);
    }

    inline wchar_t Upper(wchar_t c)
    {
        if (c == L'i' && g_dottedI)
            return 0x0130;
        if (c == 0x0131)
            return L'I';
        if (c == 0x011F || c == 0x015F)
            return static_cast<wchar_t>(c - 1);
        if (c >= 0x03B1 && c <= 0x03CB)
            return static_cast<wchar_t>(c == 0x03C2 ? 0x03A3 : c - 0x20);
        if (c == 0x03AC)
            return 0x0386;
        if (c >= 0x03AD && c <= 0x03AF)
            return static_cast<wchar_t>(c - 0x25);
        if (c == 0x03CC)
            return 0x038C;
        if (c == 0x03CD || c == 0x03CE)
            return static_cast<wchar_t>(c - 0x3F);
        if (c >= 0x0430 && c <= 0x045F)
            return static_cast<wchar_t>(c - (c <= 0x044F ? 0x20 : 0x50));
        if (c == 0x0491)
            return 0x0490;
        if ((c >= L'a' && c <= L'z') || (c >= 0x00E0 && c <= 0x00FE && c != 0x00F7))
            return static_cast<wchar_t>(c - 0x20);
        if (c == 0x0153)
            return 0x0152;
        if (c == 0x00FF)
            return 0x0178;
        if (c == 0x0105 || c == 0x0107 || c == 0x0119 || c == 0x0142 || c == 0x0144 || c == 0x015B ||
            c == 0x017A || c == 0x017C || IsCzechOrRomanianSmall(c))
        {
            return static_cast<wchar_t>(c - 1);
        }
        return c;
    }
}
