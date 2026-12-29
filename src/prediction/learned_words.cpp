#include "casing.h"
#include "char_classes.h"
#include "learned_words.h"
#include "utf8.h"

#include <algorithm>

namespace
{
    // Typographic apostrophes (Word's "smart quotes") stored plainly, the
    // way the word lists spell them and SuggestionEngine looks words up.
    std::wstring PlainApostrophes(std::wstring word)
    {
        std::replace_if(word.begin(), word.end(), [](wchar_t c) { return c == 0x2018 || c == 0x2019 || c == 0x02BC || c == 0x05F3; }, L'\'');
        return word;
    }

    bool EqualIgnoringCase(std::wstring_view a, std::wstring_view b)
    {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
            [](wchar_t x, wchar_t y) { return Casing::Lower(x) == Casing::Lower(y); });
    }
}

void LearnedWords::Parse(const std::string &utf8)
{
    _entries.clear();
    std::wstring text = Utf8ToWide(utf8);
    size_t start = 0;
    while (start < text.size())
    {
        size_t end = text.find(L'\n', start);
        if (end == std::wstring::npos)
            end = text.size();
        std::wstring_view line = std::wstring_view(text).substr(start, end - start);
        if (!line.empty() && line.back() == L'\r')
            line.remove_suffix(1);
        if (!line.empty() && line.front() == L'-')
        {
            if (IsLearnable(line.substr(1)))
                TakeBack(line.substr(1));
        }
        else if (IsLearnable(line))
        {
            Add(std::wstring(line));
        }
        start = end + 1;
    }
}

void LearnedWords::Add(std::wstring word)
{
    word = PlainApostrophes(std::move(word));
    for (Entry &entry : _entries)
    {
        if (entry.word == word)
        {
            ++entry.timesKept;
            return;
        }
    }
    _entries.push_back({ std::move(word), 1 });
}

void LearnedWords::Remove(std::wstring_view word)
{
    std::erase_if(_entries, [&](const Entry &entry) { return EqualIgnoringCase(entry.word, word); });
}

void LearnedWords::TakeBack(std::wstring_view word)
{
    std::wstring plain = PlainApostrophes(std::wstring(word));
    auto entry = std::find_if(_entries.begin(), _entries.end(), [&](const Entry &e) { return e.word == plain; });
    if (entry != _entries.end() && --entry->timesKept <= 0)
        _entries.erase(entry);
}

int LearnedWords::TimesKept(std::wstring_view word) const
{
    for (const Entry &entry : _entries)
    {
        if (entry.word == word)
            return entry.timesKept;
    }
    return 0;
}

int LearnedWords::KeepLearnedFrom(int times)
{
    int raised = 0;
    for (Entry &entry : _entries)
    {
        if (entry.timesKept >= times && entry.timesKept < kTimesToLearn)
        {
            entry.timesKept = kTimesToLearn;
            ++raised;
        }
    }
    return raised;
}

std::string LearnedWords::Serialize() const
{
    std::string text;
    for (const Entry &entry : _entries)
    {
        for (int i = 0; i < entry.timesKept; ++i)
            text += Line(entry.word);
    }
    return text;
}

std::string LearnedWords::Line(std::wstring_view word)
{
    return WideToUtf8(PlainApostrophes(std::wstring(word))) + "\n";
}

std::string LearnedWords::TakeBackLine(std::wstring_view word)
{
    return "-" + Line(word);
}

bool LearnedWords::IsLearnable(std::wstring_view word)
{
    if (word.size() < 2 || word.size() > 31 || word.front() == L'-')
        return false;
    bool haveLetter = false;
    for (wchar_t c : word)
    {
        if (CharClasses::IsLetter(c))
            haveLetter = true;
        else if (!CharClasses::IsDigit(c) && c != L'\'' && c != L'-' && c != 0x2018 && c != 0x2019 && c != 0x02BC && c != 0x05F3)
            return false;
    }
    return haveLetter;
}
