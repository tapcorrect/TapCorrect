#include "list_search.h"
#include "casing.h"

namespace
{
    // How the umlauts are written: as they are, as the plain vowel ("u"),
    // or with an e behind it ("ue").
    enum class Umlauts { Plain, WithE };

    std::wstring Fold(std::wstring_view text, Umlauts umlauts)
    {
        std::wstring folded;
        folded.reserve(text.size());
        for (wchar_t c : text)
        {
            c = Casing::Base(Casing::Lower(c));
            wchar_t vowel = c == 0x00E4 ? L'a' : c == 0x00F6 ? L'o' : c == 0x00FC ? L'u' : L'\0';
            if (vowel != L'\0')
            {
                folded += vowel;
                if (umlauts == Umlauts::WithE)
                    folded += L'e';
            }
            else if (c == 0x00DF || c == 0x1E9E)
                folded += L"ss";
            else
                folded += c;
        }
        return folded;
    }
}

bool ListSearch::Matches(std::wstring_view search, std::wstring_view text)
{
    size_t first = search.find_first_not_of(L' ');
    if (first == std::wstring_view::npos)
        return true;
    search = search.substr(first, search.find_last_not_of(L' ') - first + 1);
    for (Umlauts umlauts : { Umlauts::Plain, Umlauts::WithE })
    {
        if (Fold(text, umlauts).find(Fold(search, umlauts)) != std::wstring::npos)
            return true;
    }
    return false;
}
