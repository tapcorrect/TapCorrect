#include "casing.h"
#include "dictionary.h"
#include "file_path.h"
#include "letter_mask.h"
#include "utf8.h"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace
{
    // By the letter without its accent: "arbol" typed finds "\u00e1rbol" in the
    // same bucket (Casing::Base).
    size_t BucketLetter(wchar_t c)
    {
        return static_cast<size_t>(Casing::Base(Casing::Lower(c)));
    }

    size_t BucketKey(wchar_t firstChar, size_t length)
    {
        return (BucketLetter(firstChar) << 8) | length;
    }

    size_t BucketKey(wchar_t firstChar, wchar_t secondChar, size_t length)
    {
        return (BucketLetter(firstChar) << 32) | (BucketLetter(secondChar) << 8) | length;
    }

    std::wstring ToLower(std::wstring_view text)
    {
        std::wstring lower(text);
        for (auto &ch : lower)
            ch = static_cast<wchar_t>(Casing::Lower(ch));
        return lower;
    }
}

bool Dictionary::LoadFromFile(const std::wstring &path)
{
    std::ifstream file(FilePath(path), std::ios::binary);
    if (!file.is_open())
        return false;
    std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    // Decoded once into one buffer, plus a lowercase copy at the same
    // offsets; lines are just positions into those. (Building a string per
    // word, a hash map and per-entry vectors made loading a 100,000-word
    // list peak at 48 MB and take 170 ms, in every app.)
    const std::wstring text = Utf8ToWide(bytes);
    bytes.clear();
    bytes.shrink_to_fit();
    LoadFromText(text);
    return true;
}

void Dictionary::LoadFromText(const std::wstring &text)
{
    const std::wstring lower = ToLower(text);

    struct Line
    {
        uint32_t offset;
        uint32_t length;
        int frequency;
        uint32_t position; // line number among the valid lines - the file is sorted by frequency
    };
    std::vector<Line> lines;
    size_t lineStart = 0;
    while (lineStart < text.size())
    {
        size_t lineEnd = text.find(L'\n', lineStart);
        if (lineEnd == std::wstring::npos)
            lineEnd = text.size();
        size_t space = text.find(L' ', lineStart);
        if (space != std::wstring::npos && space > lineStart && space < lineEnd)
        {
            int frequency = 0;
            bool haveDigit = false;
            for (size_t i = space + 1; i < lineEnd && text[i] >= L'0' && text[i] <= L'9'; ++i)
            {
                frequency = frequency * 10 + (text[i] - L'0');
                haveDigit = true;
            }
            if (haveDigit)
            {
                lines.push_back({ static_cast<uint32_t>(lineStart), static_cast<uint32_t>(space - lineStart),
                    frequency, static_cast<uint32_t>(lines.size()) });
            }
        }
        lineStart = lineEnd + 1;
    }

    auto lowerOf = [&](const Line &line) { return std::wstring_view(lower).substr(line.offset, line.length); };
    auto textOf = [&](const Line &line) { return std::wstring_view(text).substr(line.offset, line.length); };

    // Sorted by lowercase word: the same word listed in several casings
    // (see IsValidCasing) ends up adjacent, in file order, and is merged
    // into one entry - counts added, the most frequent casing canonical.
    std::sort(lines.begin(), lines.end(), [&](const Line &a, const Line &b)
    {
        int order = lowerOf(a).compare(lowerOf(b));
        return order != 0 ? order < 0 : a.position < b.position;
    });

    std::wstring pool;
    std::wstring casingPool;
    std::vector<Word> words;
    std::unordered_map<uint32_t, std::vector<std::wstring>> otherCasings;
    std::vector<std::pair<uint32_t, uint32_t>> fileOrder; // (first file position, index)
    words.reserve(lines.size());
    fileOrder.reserve(lines.size());
    for (size_t first = 0; first < lines.size();)
    {
        size_t end = first + 1;
        while (end < lines.size() && lowerOf(lines[end]) == lowerOf(lines[first]))
            ++end;

        Word word{};
        word.offset = static_cast<uint32_t>(pool.size());
        word.length = lines[first].length;
        word.frequency = 0;
        size_t canonical = first;
        for (size_t i = first; i < end; ++i)
        {
            word.frequency += lines[i].frequency;
            if (lines[i].frequency > lines[canonical].frequency)
                canonical = i;
        }
        word.casing = kSameAsLowercase;
        if (textOf(lines[canonical]) != lowerOf(lines[canonical]))
        {
            word.casing = static_cast<uint32_t>(casingPool.size());
            casingPool += textOf(lines[canonical]);
        }
        word.letters = LetterMask(lowerOf(lines[first]));
        pool += lowerOf(lines[first]);

        uint32_t index = static_cast<uint32_t>(words.size());
        if (end - first > 1)
        {
            std::vector<std::wstring> &casings = otherCasings[index];
            for (size_t i = first; i < end; ++i)
                casings.emplace_back(textOf(lines[i]));
        }
        fileOrder.emplace_back(lines[first].position, index);
        words.push_back(word);
        first = end;
    }

    // Autocorrect's buckets keep file order (most frequent first): it
    // breaks confidence ties.
    std::sort(fileOrder.begin(), fileOrder.end());
    std::unordered_map<size_t, std::vector<uint32_t>> buckets;
    std::unordered_map<size_t, std::vector<uint32_t>> pairBuckets;
    for (const auto &[position, index] : fileOrder)
    {
        const Word &word = words[index];
        if (word.length > 0)
            buckets[BucketKey(pool[word.offset], word.length)].push_back(index);
        if (word.length > 1)
            pairBuckets[BucketKey(pool[word.offset], pool[word.offset + 1], word.length)].push_back(index);
    }

    _totalFrequency = 0;
    for (const Word &word : words)
        _totalFrequency += word.frequency;

    pool.shrink_to_fit();
    casingPool.shrink_to_fit();
    _pool = std::move(pool);
    _casingPool = std::move(casingPool);
    _words = std::move(words);
    _buckets = std::move(buckets);
    _pairBuckets = std::move(pairBuckets);
    _otherCasings = std::move(otherCasings);
}

std::wstring_view Dictionary::WordAt(uint32_t index) const
{
    const Word &word = _words[index];
    return std::wstring_view(_pool).substr(word.offset, word.length);
}

int Dictionary::FrequencyAt(uint32_t index) const
{
    return _words[index].frequency;
}

uint32_t Dictionary::LettersAt(uint32_t index) const
{
    return _words[index].letters;
}

int64_t Dictionary::Find(std::wstring_view lowerWord) const
{
    size_t low = 0, high = _words.size();
    while (low < high)
    {
        size_t middle = (low + high) / 2;
        if (WordAt(static_cast<uint32_t>(middle)) < lowerWord)
            low = middle + 1;
        else
            high = middle;
    }
    if (low < _words.size() && WordAt(static_cast<uint32_t>(low)) == lowerWord)
        return static_cast<int64_t>(low);
    return -1;
}

bool Dictionary::Contains(std::wstring_view word) const
{
    return Find(ToLower(word)) >= 0;
}

int Dictionary::FrequencyOf(std::wstring_view word) const
{
    int64_t index = Find(ToLower(word));
    return index >= 0 ? _words[static_cast<size_t>(index)].frequency : 0;
}

std::vector<std::pair<std::wstring, int>> Dictionary::FindCompletions(std::wstring_view prefix, size_t maxResults) const
{
    std::vector<std::pair<std::wstring, int>> results;
    if (maxResults == 0)
        return results;
    std::wstring lowerPrefix = ToLower(prefix);

    // Every word starting with the prefix is one contiguous run of the
    // sorted array: find its start, then keep the best maxResults (2-3 in
    // practice) while walking it - no sorting of the whole run.
    size_t low = 0, high = _words.size();
    while (low < high)
    {
        size_t middle = (low + high) / 2;
        if (WordAt(static_cast<uint32_t>(middle)) < lowerPrefix)
            low = middle + 1;
        else
            high = middle;
    }

    std::vector<uint32_t> best; // highest frequency first; ties keep the earlier (alphabetical) one
    for (size_t i = low; i < _words.size(); ++i)
    {
        std::wstring_view word = WordAt(static_cast<uint32_t>(i));
        if (word.substr(0, lowerPrefix.size()) != lowerPrefix)
            break;
        int frequency = _words[i].frequency;
        if (best.size() == maxResults && frequency <= _words[best.back()].frequency)
            continue;
        auto position = std::find_if(best.begin(), best.end(),
            [&](uint32_t other) { return frequency > _words[other].frequency; });
        best.insert(position, static_cast<uint32_t>(i));
        if (best.size() > maxResults)
            best.pop_back();
    }

    results.reserve(best.size());
    for (uint32_t index : best)
        results.emplace_back(std::wstring(WordAt(index)), _words[index].frequency);
    return results;
}

std::wstring Dictionary::CanonicalCasingOf(const std::wstring &lowerWord) const
{
    int64_t index = Find(lowerWord);
    if (index < 0)
        return lowerWord;
    const Word &word = _words[static_cast<size_t>(index)];
    if (word.casing == kSameAsLowercase)
        return lowerWord;
    return _casingPool.substr(word.casing, word.length);
}

bool Dictionary::IsValidCasing(const std::wstring &word) const
{
    std::wstring lower = ToLower(word);
    int64_t index = Find(lower);
    if (index < 0)
        return false;
    if (CanonicalCasingOf(lower) == word)
        return true;
    auto others = _otherCasings.find(static_cast<uint32_t>(index));
    return others != _otherCasings.end() &&
        std::find(others->second.begin(), others->second.end(), word) != others->second.end();
}

const std::vector<uint32_t> &Dictionary::WordsBucket(wchar_t firstChar, size_t length) const
{
    static const std::vector<uint32_t> kEmpty;
    auto it = _buckets.find(BucketKey(firstChar, length));
    return it != _buckets.end() ? it->second : kEmpty;
}

const std::vector<uint32_t> &Dictionary::WordsBucket(wchar_t firstChar, wchar_t secondChar, size_t length) const
{
    static const std::vector<uint32_t> kEmpty;
    auto it = _pairBuckets.find(BucketKey(firstChar, secondChar, length));
    return it != _pairBuckets.end() ? it->second : kEmpty;
}
