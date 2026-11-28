#include "casing.h"
#include "language_detector.h"
#include "suggestion_engine.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string>

namespace
{
    std::wstring Normalized(std::wstring_view word)
    {
        std::wstring lower(word);
        for (wchar_t &c : lower)
            c = (c == 0x2018 || c == 0x2019) ? L'\'' : static_cast<wchar_t>(Casing::Lower(c));
        return lower;
    }
}

void TypedWords::Add(std::wstring_view word)
{
    // Without the space or mark after it, nor anything else around it.
    while (!word.empty() && !std::iswalnum(word.back()))
        word.remove_suffix(1);
    while (!word.empty() && !std::iswalnum(word.front()))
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
    : _english(english)
    , _german(german)
{
}

float LanguageDetector::WordEvidence(std::wstring_view lowerWord) const
{
    int english = _english.FrequencyOf(lowerWord);
    int german = _german.FrequencyOf(lowerWord);
    if (english == 0 && german == 0)
        return 0.0f; // a name, a typo, a word neither list has: no evidence
    // How common the word is in each list, relative to the list's size;
    // +1 so a word only one list has gets a large but finite ratio.
    double englishShare = (english + 1.0) / static_cast<double>((std::max<int64_t>)(1, _english.TotalFrequency()));
    double germanShare = (german + 1.0) / static_cast<double>((std::max<int64_t>)(1, _german.TotalFrequency()));
    float evidence = static_cast<float>(std::log(germanShare / englishShare));
    return std::clamp(evidence, -settings.maxWordEvidence, settings.maxWordEvidence);
}

float LanguageDetector::Evidence(std::wstring_view text, const TypedWords *typed, bool lastWordTyped,
    int *clearEnglish, int *clearGerman) const
{
    // How far back in what was typed a word may be found (a word typed and
    // then corrected is in there twice), and how many words of the text in
    // a row may be missing from it before the typed stretch ends.
    constexpr size_t kTypedWindow = 4;
    constexpr int kMaxMisses = 1;
    size_t typedPosition = typed != nullptr ? typed->Size() : 0;
    int misses = 0;
    float evidence = 0.0f;
    float weight = 1.0f;
    size_t end = text.size();
    // The word being typed, right at the caret, if there is one.
    bool atCaret = end > 0 && std::iswalnum(text[end - 1]);
    for (int words = 0; words < settings.contextWords && end > 0;)
    {
        // Skip to the end of the previous word, noting a sentence end on
        // the way.
        while (end > 0 && !std::iswalnum(text[end - 1]))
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
            hasDigit = hasDigit || std::iswdigit(c);
            c = (c == 0x2018 || c == 0x2019) ? L'\'' : static_cast<wchar_t>(Casing::Lower(c));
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
        float said = WordEvidence(word);
        if (clearGerman != nullptr && said >= settings.clearWordEvidence)
            ++*clearGerman;
        if (clearEnglish != nullptr && said <= -settings.clearWordEvidence)
            ++*clearEnglish;
        evidence += weight * said;
        ++words;
    }
    return evidence;
}

LanguageDetector::Language LanguageDetector::Detect(std::wstring_view textBeforeCaret, Language selected,
    const TypedWords *typed, bool lastWordTyped) const
{
    int clearEnglish = 0;
    int clearGerman = 0;
    float evidence = Evidence(textBeforeCaret, typed, lastWordTyped, &clearEnglish, &clearGerman);
    evidence += selected == Language::German ? settings.selectedBias : -settings.selectedBias;
    Language detected = evidence > 0.0f ? Language::German : Language::English;
    int forDetected = detected == Language::German ? clearGerman : clearEnglish;
    return detected != selected && forDetected < settings.wordsToSwitch ? selected : detected;
}
