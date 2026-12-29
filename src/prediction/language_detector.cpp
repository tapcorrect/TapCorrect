#include "casing.h"
#include "char_classes.h"
#include "language_detector.h"
#include "suggestion_engine.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace
{
    std::wstring Normalized(std::wstring_view word)
    {
        std::wstring lower(word);
        for (wchar_t &c : lower)
            c = (c == 0x2018 || c == 0x2019 || c == 0x02BC || c == 0x05F3) ? L'\'' : static_cast<wchar_t>(Casing::Lower(c));
        return lower;
    }

    // Whether a lowercase word has a letter the language doesn't.
    bool HasForeignLetter(Languages::Language language, std::wstring_view lowerWord)
    {
        std::wstring_view foreign = Languages::InfoOf(language).foreignLetters;
        return !foreign.empty() && lowerWord.find_first_of(foreign) != std::wstring_view::npos;
    }
}

void TypedWords::Add(std::wstring_view word)
{
    // Without the space or mark after it, nor anything else around it.
    while (!word.empty() && !CharClasses::IsLetterOrDigit(word.back()))
        word.remove_suffix(1);
    while (!word.empty() && !CharClasses::IsLetterOrDigit(word.front()))
        word.remove_prefix(1);
    if (word.empty())
        return;
    _words.push_back(Normalized(word));
    if (_words.size() > kCapacity)
        _words.pop_front();
}

bool TypedWords::Contains(std::wstring_view lowerWord) const
{
    return std::find(_words.begin(), _words.end(), lowerWord) != _words.end();
}

size_t TypedWords::FindBefore(std::wstring_view lowerWord, size_t before, size_t window) const
{
    size_t end = (std::min)(before, _words.size());
    for (size_t i = end; i > 0 && end - i < window; --i)
    {
        if (_words[i - 1] == lowerWord)
            return i - 1;
    }
    return std::wstring::npos;
}

LanguageDetector::LanguageDetector(const Dictionary &english, const Dictionary &german)
{
    _lists[static_cast<int>(Language::English)] = &english;
    _lists[static_cast<int>(Language::German)] = &german;
}

void LanguageDetector::SetDictionary(Language language, const Dictionary *dictionary)
{
    _lists[static_cast<int>(language)] = dictionary;
}

float LanguageDetector::PairEvidence(Language a, Language b, std::wstring_view lowerWord) const
{
    const Dictionary *listA = _lists[static_cast<int>(a)];
    const Dictionary *listB = _lists[static_cast<int>(b)];
    if (listA == nullptr || listB == nullptr)
        return 0.0f;
    int countA = listA->FrequencyOf(lowerWord);
    int countB = listB->FrequencyOf(lowerWord);
    if (countA == 0 && countB == 0)
        return 0.0f; // a name, a typo, a word neither list has: no evidence
    // How common the word is in each list, relative to the list's size;
    // +1 so a word only one list has gets a large but finite ratio.
    double shareA = (countA + 1.0) / static_cast<double>((std::max<int64_t>)(1, listA->TotalFrequency()));
    double shareB = (countB + 1.0) / static_cast<double>((std::max<int64_t>)(1, listB->TotalFrequency()));
    float evidence = static_cast<float>(std::log(shareA / shareB));
    return std::clamp(evidence, -settings.maxWordEvidence, settings.maxWordEvidence);
}

unsigned LanguageDetector::WithLettersOf(std::wstring_view word, unsigned languages)
{
    std::wstring lower = Normalized(word);
    unsigned with = languages;
    for (const Languages::Info &info : Languages::kTable)
    {
        if (HasForeignLetter(info.language, lower))
            with &= ~Bit(info.language);
    }
    return with != 0 ? with : languages;
}

float LanguageDetector::WordEvidence(std::wstring_view lowerWord) const
{
    return PairEvidence(Language::German, Language::English, lowerWord);
}

std::vector<LanguageDetector::CountedWord> LanguageDetector::CountedWords(std::wstring_view text,
    const TypedWords *typed, bool lastWordTyped) const
{
    // How far back in what was typed a word may be found (a word typed and
    // then corrected is in there twice), and how many words of the text in
    // a row may be missing from it before the typed stretch ends.
    constexpr size_t kTypedWindow = 4;
    constexpr int kMaxMisses = 1;
    std::vector<CountedWord> counted;
    size_t typedPosition = typed != nullptr ? typed->Size() : 0;
    int misses = 0;
    float weight = 1.0f;
    size_t end = text.size();
    // The word being typed, right at the caret, if there is one.
    bool atCaret = end > 0 && CharClasses::IsLetterOrDigit(text[end - 1]);
    while (static_cast<int>(counted.size()) < settings.contextWords && end > 0)
    {
        // Skip to the end of the previous word, noting a sentence end on
        // the way.
        while (end > 0 && !CharClasses::IsLetterOrDigit(text[end - 1]))
        {
            wchar_t c = text[end - 1];
            if (c == L'.' || c == L'!' || c == L'?' || c == L'\n' || c == L'\r')
                weight = settings.earlierSentenceWeight;
            --end;
        }
        if (end == 0)
            break;
        size_t start = FindWordStart(text.substr(0, end));
        std::wstring word(text.substr(start, end - start));
        end = start;

        bool hasDigit = false;
        for (wchar_t &c : word)
        {
            hasDigit = hasDigit || CharClasses::IsDigit(c);
            c = (c == 0x2018 || c == 0x2019 || c == 0x02BC || c == 0x05F3) ? L'\'' : static_cast<wchar_t>(Casing::Lower(c));
        }
        bool current = atCaret;
        atCaret = false;
        if (hasDigit)
            continue;
        // Not typed - pasted, or in the field before: no evidence, and it
        // doesn't take a place among the words counted either.
        if (typed != nullptr)
        {
            if (current)
            {
                if (!lastWordTyped)
                    continue;
            }
            else
            {
                size_t found = typed->FindBefore(word, typedPosition, kTypedWindow);
                if (found == std::wstring::npos)
                {
                    if (++misses > kMaxMisses)
                        break;
                    continue;
                }
                typedPosition = found;
                misses = 0;
            }
        }
        counted.push_back({ std::move(word), weight });
    }
    return counted;
}

float LanguageDetector::Evidence(std::wstring_view text, const TypedWords *typed, bool lastWordTyped,
    int *clearEnglish, int *clearGerman) const
{
    float evidence = 0.0f;
    for (const CountedWord &counted : CountedWords(text, typed, lastWordTyped))
    {
        float said = WordEvidence(counted.word);
        if (clearGerman != nullptr && said >= settings.clearWordEvidence)
            ++*clearGerman;
        if (clearEnglish != nullptr && said <= -settings.clearWordEvidence)
            ++*clearEnglish;
        evidence += counted.weight * said;
    }
    return evidence;
}

LanguageDetector::Language LanguageDetector::Detect(std::wstring_view textBeforeCaret, Language selected,
    const TypedWords *typed, bool lastWordTyped, unsigned allowed) const
{
    return Pick(textBeforeCaret, selected, typed, lastWordTyped, allowed, settings.selectedBias, settings.wordsToSwitch);
}

LanguageDetector::Language LanguageDetector::Likeliest(std::wstring_view textBeforeCaret, Language first,
    const TypedWords *typed, bool lastWordTyped, unsigned allowed) const
{
    return Pick(textBeforeCaret, first, typed, lastWordTyped, allowed, 0.0f, 0);
}

float LanguageDetector::Against(Language a, Language b, const std::vector<CountedWord> &words) const
{
    float evidence = 0.0f;
    for (const CountedWord &counted : words)
        evidence += counted.weight * PairEvidence(a, b, counted.word);
    return evidence;
}

LanguageDetector::Language LanguageDetector::Pick(std::wstring_view textBeforeCaret, Language selected,
    const TypedWords *typed, bool lastWordTyped, unsigned allowed, float bias, int wordsToSwitch) const
{
    // Each other language that takes part is weighed against the selected
    // one, word by word (with two languages exactly the German/English
    // evidence above): it takes over when its evidence beats the tray's
    // bias and enough words are clearly not the selected one's. Of several,
    // the one that wins against the others.
    // Asking for words clear against every language taking part instead
    // left Spanish next to Portuguese and Italian, which share most words,
    // in the tray's language half the time.
    allowed |= Bit(selected);
    Language candidates[kLanguageCount];
    int candidateCount = 0;
    for (int i = 0; i < kLanguageCount; ++i)
    {
        if ((allowed & (1u << i)) != 0 && _lists[i] != nullptr && i != static_cast<int>(selected))
            candidates[candidateCount++] = static_cast<Language>(i);
    }
    if (candidateCount == 0 || _lists[static_cast<int>(selected)] == nullptr)
        return selected;

    std::vector<CountedWord> words = CountedWords(textBeforeCaret, typed, lastWordTyped);
    Language detected = selected;
    for (int c = 0; c < candidateCount; ++c)
    {
        Language language = candidates[c];
        float evidence = 0.0f;
        int clear = 0;
        for (const CountedWord &counted : words)
        {
            float said = PairEvidence(language, selected, counted.word);
            // Of two languages in one alphabet a letter only one of them has
            // settles it, also in a word neither list knows: no need to wait
            // for more words.
            bool notSelected = HasForeignLetter(selected, counted.word);
            if (Languages::InfoOf(selected).script == Languages::InfoOf(language).script &&
                notSelected != HasForeignLetter(language, counted.word))
            {
                said = notSelected ? settings.maxWordEvidence : -settings.maxWordEvidence;
                clear += notSelected ? wordsToSwitch : 0;
            }
            evidence += counted.weight * said;
            if (said >= settings.clearWordEvidence)
                ++clear;
        }
        if (clear < wordsToSwitch || evidence <= bias)
            continue;
        // Of two that may both take over, their own counts decide: next to
        // the tray's language close relatives look alike, their shared words
        // all say "not the tray's" as loudly as a word can (the cap).
        if (detected == selected || Against(language, detected, words) > 0.0f)
            detected = language;
    }
    return detected;
}
