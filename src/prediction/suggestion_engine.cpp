#include "casing.h"
#include "char_classes.h"
#include "suggestion_engine.h"
#include "utf8.h"
#include "word_set.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <fstream>
#include <vector>

namespace
{
    // The same letters but for accents: "nino" and "ni\u00f1o" (Casing::Base).
    bool OnlyAccentsDiffer(std::wstring_view lowerA, std::wstring_view lowerB, wchar_t (*plain)(wchar_t))
    {
        if (lowerA.size() != lowerB.size() || lowerA == lowerB)
            return false;
        for (size_t i = 0; i < lowerA.size(); ++i)
        {
            if (plain(lowerA[i]) != plain(lowerB[i]))
                return false;
        }
        return true;
    }

    // A word at or above this main-dictionary frequency is treated as
    // "confidently a plain word" - name capitalization is never offered
    // for it, even if it also happens to be a known name (e.g. "mark").
    // Below it (or absent from the main dictionary entirely), a name match
    // is considered the more likely reading, matching how a phone keyboard
    // treats "marc" (rare as a plain word - it's a corpus-frequency
    // leak, not real common usage) differently from "mark" (a genuinely
    // common word). Picked to sit between real examples seen in this
    // dictionary (marc=5610, lucas=12659 should capitalize; mark=61805
    // should not) - hand-picked, not corpus-tuned, same as the rest of
    // autocorrect's thresholds.
    constexpr int kCommonWordFrequencyThreshold = 20000;

    // A letter with an accent, an umlaut or a sharp s in it.
    bool HasAccent(const std::wstring &text)
    {
        return std::any_of(text.begin(), text.end(),
            [](wchar_t c) { return Casing::BaseWithoutUmlauts(Casing::Lower(c)) != Casing::Lower(c) || c == 0x00DF; });
    }

    // What one not-yet-typed letter of a completion costs, against a
    // correction, in autocorrect's edit-cost units (a wrong key is 0.35-1.0) -
    // see Suggest. Measured: Space mid-word kept the typed start 41% of the
    // time with corrections always winning, 95% at 0.25, typo fixing
    // unchanged.
    constexpr float kUntypedLetterCost = 0.25f;
    // A correction that puts back one left-out letter against a completion
    // that adds two or more: how many times as common it has to be. A short
    // word is more often the start of a longer one ("inst", "fals").
    constexpr size_t kLeftOutLetterMinTyped = 5;
    constexpr int kLeftOutLetterRatio = 1;
    constexpr int kLeftOutLetterRatioShort = 5;

    // Up to this edit cost a correction that keeps the letter count beats
    // any completion - one adjacent-key substitution (0.35) or one swap
    // (0.2), see autocorrect.cpp and Suggest.
    constexpr float kSameLengthSlipCost = 0.35f;

    // How common a learned word counts as, for ranking it among completions
    // and corrections: like a fairly common word (the word lists' counts
    // run from 1 to millions; "mark" is 61,805). Above most rare words, so
    // "Predi" offers the learned "PredictiveInput" before "predilection",
    // but below everyday ones - a learned word never pushes "the" aside.
    constexpr int kLearnedWordFrequency = 10000;

    // The typographic apostrophe. Word (like other apps with "smart
    // quotes") turns a typed ' into a typographic quote as you type: with a
    // German proofing language first into 0x2018 (the German closing single
    // quote), then into this once the word is finished.
    constexpr wchar_t kTypographicApostrophe = 0x2019;

    // U+02BC is the letter apostrophe, part of Ukrainian words.
    constexpr wchar_t kLetterApostrophe = 0x02BC;
    // The Hebrew geresh, which most keyboards write as an apostrophe.
    constexpr wchar_t kGeresh = 0x05F3;

    // The marks above and below Hebrew and Arabic letters (vowels and more).
    constexpr bool IsLetterMark(wchar_t c)
    {
        return (c >= 0x0591 && c <= 0x05C7 && c != 0x05BE && c != 0x05C0 && c != 0x05C3 && c != 0x05C6) ||
            (c >= 0x0610 && c <= 0x061A) || (c >= 0x064B && c <= 0x065F) || c == 0x0670;
    }

    // A quote mark between two Hebrew letters stands in an abbreviation, it
    // closes nothing.
    bool IsInnerQuote(std::wstring_view text, size_t at)
    {
        auto isHebrew = [](wchar_t c) { return c >= 0x05D0 && c <= 0x05EA; };
        return (text[at] == L'"' || text[at] == 0x05F4 || text[at] == 0x201D) && at > 0 && at + 1 < text.size() &&
            isHebrew(text[at - 1]) && isHebrew(text[at + 1]);
    }

    // Written in a way no word list has: with vowel marks, stretched
    // (tatweel), as a Hebrew abbreviation, in ligature characters, or with
    // letters of Persian or Urdu. Such a word is left alone.
    bool IsWrittenSpecially(std::wstring_view word)
    {
        return std::any_of(word.begin(), word.end(), [](wchar_t c)
        {
            return IsLetterMark(c) || c == 0x0640 || c == L'"' || c == 0x05F4 || c == 0x201D || (c >= 0x05EF && c <= 0x05F2) ||
                (c >= 0x066E && c <= 0x06FF) || (c >= 0x0750 && c <= 0x077F) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFC);
        });
    }

    bool IsApostrophe(wchar_t c)
    {
        return c == L'\'' || c == 0x2018 || c == kTypographicApostrophe || c == kLetterApostrophe || c == kGeresh;
    }

    std::wstring ToLower(std::wstring text)
    {
        for (auto &ch : text)
            ch = static_cast<wchar_t>(Casing::Lower(ch));
        return text;
    }

    // Uppercases just the first character; word is assumed already
    // lowercase (matching how Dictionary/Autocorrector store entries).
    std::wstring Capitalize(std::wstring word)
    {
        if (!word.empty())
            word[0] = static_cast<wchar_t>(Casing::Upper(word[0]));
        return word;
    }

    // If the user typed this word with an initial capital, a completion/
    // correction that would otherwise come back lowercase (e.g. German
    // function words like "wie" that are deliberately stored lowercase -
    // see resources/dictionaries/de_DE.txt) keeps
    // that capital instead of silently lowercasing what the user typed.
    // Doesn't touch anything else about the suggestion's casing - a word
    // the dictionary stores capitalized (a real noun) stays capitalized
    // either way, this only ever adds a capital, never removes one.
    // A capital right after a lowercase letter: "iPhone", "eBay",
    // "McDonald's", "PredictiveInput" - typed that way on purpose. The
    // casing fix leaves it alone (it turned "iPhone" into the list's
    // "iphone"), and a sentence start doesn't make it "IPhone". A slip of
    // Shift ("HAus") has no such capital and is still fixed.
    bool HasInnerCapital(const std::wstring &word)
    {
        for (size_t i = 1; i < word.size(); ++i)
        {
            if (CharClasses::IsUpper(word[i]) && CharClasses::IsLower(word[i - 1]))
                return true;
        }
        return false;
    }

    // Capitals the language writes for more than one letter (LanguageRules::
    // CapitalLetters): "Ij..." becomes "IJ...".
    std::wstring CompleteCapital(const LanguageRules &rules, std::wstring text)
    {
        if (text.size() < 2 || !CharClasses::IsUpper(text[0]) || !CharClasses::IsLower(text[1]))
            return text;
        size_t capitals = rules.CapitalLetters(ToLower(text));
        for (size_t i = 1; i < capitals && i < text.size(); ++i)
            text[i] = static_cast<wchar_t>(Casing::Upper(text[i]));
        return text;
    }

    std::wstring MatchLeadingCase(const std::wstring &typed, std::wstring suggestion)
    {
        if (!typed.empty() && !suggestion.empty() &&
            CharClasses::IsUpper(typed[0]) && CharClasses::IsLower(suggestion[0]))
        {
            suggestion[0] = static_cast<wchar_t>(Casing::Upper(suggestion[0]));
        }
        return suggestion;
    }

    // Abbreviations that end in a period without ending the sentence, so
    // the word after them stays lowercase. Lowercase, without the final
    // period ("z.B." -> "z.b"). Hand-picked common ones for German and
    // English, not an exhaustive list - same spirit as autocorrect's other
    // hand-picked thresholds. Deliberately left out: words that are also
    // normal sentence-final words ("no", "ms" as in "100 ms.").
    const wchar_t *const kAbbreviations[] = {
        L"z.b", L"d.h", L"u.a", L"o.a", L"z.t", L"u.u", L"usw", L"bzw", L"ca", L"vgl",
        L"evtl", L"ggf", L"inkl", L"bspw", L"bzgl", L"zzgl", L"etc", L"nr", L"dr", L"prof",
        L"str", L"e.g", L"i.e", L"vs", L"mr", L"mrs", L"st", L"approx",
        L"sr", L"sra", L"srta", L"ud", L"uds", L"p\x00E1g", L"aprox", L"ee.uu",
        L"sig", L"sigg", L"sig.ra", L"dott", L"dott.ssa", L"avv", L"pag",
        L"dhr", L"mevr", L"mw", L"drs", L"bijv", L"bv", L"blz", L"t.a.v", L"d.w.z", L"m.a.w", L"i.p.v",
        L"mme", L"mmes", L"mlle", L"mlles", L"cf", L"p.ex", L"boul",
        L"np", L"tzw", L"m.in", L"tj", L"ul", L"godz", L"zob", L"wg", L"\x015Bw",
        L"f.eks", L"evt", L"jf", L"pga", L"mv", L"hhv", L"vedr",
        L"t.ex", L"bl.a", L"osv", L"dvs", L"m.fl", L"m.m", L"kl", L"t.o.m", L"fr.o.m", L"s.k",
        // Ukrainian: napr, dyv, vul, prosp, pl, obl, rr, st, im, prof and more.
        L"\x043D\x0430\x043F\x0440", L"\x0434\x0438\x0432", L"\x0432\x0443\x043B", L"\x043F\x0440\x043E\x0441\x043F", L"\x043F\x043B", L"\x043E\x0431\x043B", L"\x0440\x0440", L"\x0441\x0442", L"\x0456\x043C", L"\x043F\x0440\x043E\x0444", L"\x0434\x043E\x0446", L"\x0430\x043A\x0430\x0434", L"\x0442.\x0437\x0432", L"\x0442.\x0434", L"\x0442.\x043F",
        // Russian: t.e, t.k, t.n, napr, sm, ul, im, prof.
        L"\x0442.\x0435", L"\x0442.\x043A", L"\x0442.\x043D", L"\x043D\x0430\x043F\x0440", L"\x0441\x043C",
        L"\x0443\x043B", L"\x0438\x043C", L"\x043F\x0440\x043E\x0444",
        L"dll", L"dsb", L"dst", L"tsb", L"yth", L"jl", L"bpk", L"sdr", L"hlm", L"a.n", L"s.d", L"u.p", L"d.a",
        L"vb", L"bkz", L"yy", L"sn", L"do\x00E7", L"cad", L"hz",
        // Czech: napr, popr, mj, tzn, tzv, resp, cca.
        L"nap\x0159", L"pop\x0159", L"mj", L"tzn", L"tzv", L"resp", L"cca",
        // Norwegian.
        L"f.eks", L"jf",
    };

    bool IsQuoteOrBracket(wchar_t c)
    {
        static const wchar_t kQuotesAndBrackets[] = {
            L'"', L'\'', 0x201C, 0x201D, 0x201E, 0x201A, 0x2018, 0x2019, 0x00AB, 0x00BB, 0x2039, 0x203A,
            L'(', L')', L'[', L']', L'{', L'}', 0 };
        return c != L'\0' && std::wcschr(kQuotesAndBrackets, c) != nullptr;
    }

    // Whether the word starting at text[wordStart] begins a sentence, the
    // way a phone keyboard decides whether to auto-capitalize: at the start
    // of the text, after a line break, or after ".", "!" or "?" followed by
    // whitespace. atDocumentStart says whether text reaches back to the
    // start of the document, so "nothing before the word" really means the
    // start of the field rather than just the edge of the text we were given.
    bool IsSentenceStart(std::wstring_view text, size_t wordStart, bool atDocumentStart)
    {
        size_t i = wordStart;

        // Opening quotes/brackets right before the word: „hallo, (hello -
        // and the Spanish opening question and exclamation marks (0x00BF,
        // 0x00A1), which belong to the sentence they open: "¿qué" at its
        // start gets a capital, "Hola, ¿qué tal?" doesn't.
        while (i > 0 && (IsQuoteOrBracket(text[i - 1]) || text[i - 1] == 0x00BF || text[i - 1] == 0x00A1))
            --i;

        bool sawSpace = false;
        while (i > 0 && (text[i - 1] == L' ' || text[i - 1] == L'\t' || text[i - 1] == 0x00A0)) // 0x00A0: no-break space
        {
            --i;
            sawSpace = true;
        }

        if (i == 0)
            return atDocumentStart;
        if (text[i - 1] == L'\n' || text[i - 1] == L'\r')
            return true; // a new line/paragraph starts a new sentence
        if (!sawSpace)
            return false; // "end.next", or "z.b" while still typing the abbreviation

        // Closing quotes/brackets after the punctuation: 'he said "no." then'
        while (i > 0 && IsQuoteOrBracket(text[i - 1]))
            --i;
        if (i == 0)
            return false;

        wchar_t punctuation = text[i - 1];
        if (punctuation == L'!' || punctuation == L'?' || punctuation == 0x061F) // the Arabic question mark
            return true;
        // The Greek question mark: a semicolon after a Greek word, or the
        // character of its own (0x037E).
        if (punctuation == 0x037E ||
            (punctuation == L';' && i >= 2 && Languages::ScriptOf(text[i - 2]) == Languages::Script::Greek))
        {
            return true;
        }
        if (punctuation != L'.')
            return false; // includes ':' ';' ',' and the ellipsis character

        // A period: an ellipsis ("hmm... ja"), a number ("am 16. oktober",
        // German ordinals/dates), an initial ("J. R.") or a known
        // abbreviation don't end the sentence.
        if (i >= 2 && text[i - 2] == L'.')
            return false;
        size_t tokenEnd = i - 1;
        size_t tokenStart = tokenEnd;
        while (tokenStart > 0 && (CharClasses::IsLetterOrDigit(text[tokenStart - 1]) || text[tokenStart - 1] == L'.'))
            --tokenStart;
        std::wstring token(text.substr(tokenStart, tokenEnd - tokenStart));
        if (token.empty())
            return true;

        bool allDigits = true;
        for (wchar_t c : token)
            allDigits = allDigits && CharClasses::IsDigit(c);
        if (allDigits)
            return false;
        if (token.size() == 1 && CharClasses::IsLetter(token[0]))
            return false;

        token = ToLower(std::move(token));
        for (const wchar_t *abbreviation : kAbbreviations)
        {
            if (token == abbreviation)
                return false;
        }
        return true;
    }
}

size_t FindWordStart(std::wstring_view text)
{
    size_t start = text.size();
    while (start > 0)
    {
        wchar_t c = text[start - 1];
        bool inWord = CharClasses::IsLetterOrDigit(c) ||
            (IsApostrophe(c) && start >= 2 && CharClasses::IsLetterOrDigit(text[start - 2])) ||
            (IsLetterMark(c) && start >= 2 && (CharClasses::IsLetter(text[start - 2]) || IsLetterMark(text[start - 2]))) ||
            IsInnerQuote(text, start - 1);
        if (!inWord)
            break;
        --start;
    }
    return start;
}

namespace
{
    // Names with one spelling only: the product's own. Whatever casing was
    // typed, and with a plural or genitive s, the name comes back as it is
    // written; nothing else can be learned for it. nullopt for any other
    // word.
    std::optional<std::wstring> FixedSpellingOf(const std::wstring &typed)
    {
        static const wchar_t *const kNames[] = { L"TapCorrect" };
        std::wstring lower = ToLower(typed);
        std::replace_if(lower.begin(), lower.end(), IsApostrophe, L'\'');
        for (const wchar_t *name : kNames)
        {
            std::wstring lowerName = ToLower(name);
            if (lower.compare(0, lowerName.size(), lowerName) != 0)
                continue;
            std::wstring ending = lower.substr(lowerName.size());
            if (ending.empty() || ending == L"s" || ending == L"'s")
                return name + ToLower(typed.substr(lowerName.size()));
        }
        return std::nullopt;
    }
}

SuggestionEngine::SuggestionEngine()
    : _autocorrector(_predictor.GetDictionary())
    , _nameCorrector(_names)
    , _learnedCorrector(_learned)
    , _counts(std::make_shared<WordCounts>())
    , _otherCounts(std::make_shared<WordCounts>())
{
}

void SuggestionEngine::SetLearnedWords(const LearnedWords &learned)
{
    Casing::DottedIScope dottedI(_dottedI);
    const Dictionary &dictionary = _predictor.GetDictionary();
    std::wstring lines;
    // How often each word was kept, in any casing: a shortcut kept often
    // enough is left as typed (SetShortcuts).
    std::unordered_map<std::wstring, int> timesKept;
    for (const LearnedWords::Entry &entry : learned.Entries())
        timesKept[ToLower(entry.word)] += entry.timesKept;
    _taughtWords.clear();
    for (const LearnedWords::Entry &entry : learned.Entries())
    {
        if (entry.timesKept >= LearnedWords::kTimesToLearn)
            _taughtWords.insert(ToLower(entry.word));
    }
    _keptShortcuts.clear();
    for (const auto &[lower, times] : timesKept)
    {
        if (times >= kTimesToKeepShortcut)
            _keptShortcuts.insert(lower);
    }
    for (const LearnedWords::Entry &entry : learned.Entries())
    {
        std::wstring lower = ToLower(entry.word);
        if (FixedSpellingOf(entry.word))
            continue; // a name with one spelling: nothing else is learned for it
        bool contraction = _contractions.Lookup(lower).has_value();
        if (dictionary.IsValidCasing(entry.word) && !contraction)
            continue; // already left alone as it is - nothing to teach
        if (entry.timesKept < LearnedWords::kTimesToLearn)
            continue;
        lines += entry.word + L" " + std::to_wstring(kLearnedWordFrequency) + L"\n";
    }
    _learned.LoadFromText(lines);
}

void SuggestionEngine::SetShortcuts(bool on, const UserShortcuts &user)
{
    Casing::DottedIScope dottedI(_dottedI);
    _shortcutsOn = on;
    _shortcuts.clear();
    for (const TextShortcut &shortcut : _shippedShortcuts)
    {
        if (!user.IsRemoved(shortcut.typed))
            _shortcuts[shortcut.typed] = shortcut.expansion;
    }
    for (const TextShortcut &shortcut : user.own)
        _shortcuts[shortcut.typed] = shortcut.expansion;
}

const std::wstring *SuggestionEngine::ShortcutFor(const std::wstring &lowerWord) const
{
    auto it = _shortcuts.find(lowerWord);
    return it == _shortcuts.end() ? nullptr : &it->second;
}

bool SuggestionEngine::IsUnknownWord(const std::wstring &word) const
{
    Casing::DottedIScope dottedI(_dottedI);
    // Letters (and apostrophes inside: "y'know"), no digits - a code or a
    // number typed three times isn't a word to complete.
    if (word.size() < 3 || !CharClasses::IsLetter(word.front()) || !CharClasses::IsLetter(word.back()))
        return false;
    for (wchar_t c : word)
    {
        if (!CharClasses::IsLetter(c) && !IsApostrophe(c))
            return false;
    }
    if (FixedSpellingOf(word))
        return false;
    std::wstring lower = ToLower(word);
    std::replace_if(lower.begin(), lower.end(), IsApostrophe, L'\'');
    // "l'amico" is no new word when "amico" is known.
    if (size_t elided = _rules->ElidedLength(lower); elided > 0 && _predictor.GetDictionary().Contains(lower.substr(elided)))
        return false;
    return !_predictor.GetDictionary().Contains(lower) && !_names.Contains(lower) && !_abbreviations.contains(lower) &&
        !(_learned.WordCount() > 0 && _learned.Contains(lower)) && !(_keptWords != nullptr && _keptWords->contains(lower)) &&
        !(_otherLanguage != nullptr && _otherLanguage->FrequencyOf(lower) >= _otherLanguageMinFrequency);
}

int SuggestionEngine::AccentTwinFrequency(const std::wstring &lowerWord) const
{
    const Dictionary &dictionary = _predictor.GetDictionary();
    if (lowerWord.empty())
        return 0;
    int best = 0;
    // The buckets go by the first letter without its accent, so the twins
    // share one.
    auto scan = [&](wchar_t first)
    {
        for (uint32_t index : dictionary.WordsBucket(first, lowerWord.size()))
        {
            std::wstring_view other = dictionary.WordAt(index);
            if (OnlyAccentsDiffer(lowerWord, other, _plain))
                best = (std::max)(best, dictionary.FrequencyAt(index));
        }
    };
    scan(lowerWord[0]);
    // With the dots as accents, a first letter under another letter.
    if (_rules->TypedWithoutMarks() && Casing::UmlautOf(lowerWord[0]) != 0)
        scan(Casing::UmlautOf(lowerWord[0]));
    return best;
}

bool SuggestionEngine::IsSwapOfFarCommonerWord(const std::wstring &lowerWord) const
{
    // Swapped letters are the likeliest slip there is, so "heir" in German
    // text is "hier", not the English word: only when that word is far more
    // common here than the typed one is there ("sit" and "its" are "ist", 15
    // and 17 times as common; "wrist" is "wirst", 13 times; "heir" and
    // "hier", 120 times). "lasts" and "lasst", 8 times, stay apart.
    if (lowerWord.size() < 3)
        return false;
    const Dictionary &dictionary = _predictor.GetDictionary();
    int64_t needed = static_cast<int64_t>(_otherLanguage->FrequencyOf(lowerWord)) * kSwapFrequencyRatio;
    std::wstring swapped = lowerWord;
    for (size_t i = 0; i + 1 < swapped.size(); ++i)
    {
        std::swap(swapped[i], swapped[i + 1]);
        bool commoner = swapped != lowerWord && dictionary.FrequencyOf(swapped) >= needed;
        std::swap(swapped[i], swapped[i + 1]);
        if (commoner)
            return true;
    }
    return false;
}

std::wstring SuggestionEngine::SwapOfRareCapitalWord(const std::wstring &lowerWord) const
{
    const Dictionary &dictionary = _predictor.GetDictionary();
    if (lowerWord.size() < 3 || !dictionary.Contains(lowerWord) || dictionary.IsValidCasing(lowerWord))
        return {};
    int64_t needed = static_cast<int64_t>(dictionary.FrequencyOf(lowerWord)) * kSwapOfOwnWordRatio;
    std::wstring best;
    int bestFrequency = 0;
    std::wstring swapped = lowerWord;
    for (size_t i = 0; i + 1 < swapped.size(); ++i)
    {
        std::swap(swapped[i], swapped[i + 1]);
        int frequency = swapped != lowerWord && dictionary.IsValidCasing(swapped) ? dictionary.FrequencyOf(swapped) : 0;
        bool commonerByCounts = !_counts->IsLoaded() ||
            static_cast<int64_t>(_counts->CountOf(swapped)) >=
                static_cast<int64_t>(_counts->CountOf(lowerWord)) * kSwapOfOwnWordCountRatio;
        if (frequency >= needed && frequency > bestFrequency && commonerByCounts)
        {
            best = swapped;
            bestFrequency = frequency;
        }
        std::swap(swapped[i], swapped[i + 1]);
    }
    return best;
}

std::wstring SuggestionEngine::PreferredSpellingOf(const std::wstring &offered) const
{
    std::wstring lower = ToLower(offered);
    auto found = _spellingPairs->find(lower);
    if (found == _spellingPairs->end() || found->second.british == (_spelling == Spelling::British) ||
        _taughtWords.contains(lower))
    {
        return {};
    }
    const std::wstring &twin = found->second.twin;
    return CharClasses::IsUpper(offered[0]) ? Capitalize(twin) : twin;
}

void SuggestionEngine::SetOtherLanguage(const Dictionary *other, int minFrequency)
{
    _otherLanguage = other;
    _otherLanguageMinFrequency = minFrequency;
}

int SuggestionEngine::FrequencyOf(const std::wstring &lowerWord) const
{
    int frequency = _predictor.GetDictionary().FrequencyOf(lowerWord);
    if (frequency == 0 && _learned.WordCount() > 0)
        frequency = _learned.FrequencyOf(lowerWord);
    return frequency;
}

std::optional<Autocorrector::Suggestion> SuggestionEngine::SuggestCorrection(const std::wstring &word, bool nounMeant) const
{
    auto correction = _autocorrector.Suggest(word, nounMeant);
    // Learned words are correction targets too ("Predictiveinptu" ->
    // "PredictiveInput") - but a word the list has is never "corrected" to
    // one, the same as Autocorrector never touches a valid word.
    if (_learned.WordCount() == 0 || _predictor.GetDictionary().Contains(word))
        return correction;
    auto learned = _learnedCorrector.Suggest(word);
    if (!learned)
        return correction;
    if (!correction)
        return learned;
    auto score = [&](const Autocorrector::Suggestion &s)
    {
        return s.confidence + Autocorrector::kFrequencyWeight *
            std::log10(static_cast<float>((std::max)(1, FrequencyOf(ToLower(s.text)))));
    };
    return score(*learned) > score(*correction) ? learned : correction;
}

std::vector<Candidate> SuggestionEngine::SuggestCompletions(const std::wstring &word) const
{
    // Never the typed word itself: an entry equal to the prefix is its own
    // "completion" in the sorted run, and showed up as the right word
    // ("is" for "is") or the middle ("das" for "das").
    std::wstring lowerWord = ToLower(word);
    std::vector<Candidate> completions = _predictor.Complete(word, 3);
    std::erase_if(completions, [&](const Candidate &c) { return ToLower(c.text) == lowerWord; });
    if (completions.size() > 2)
        completions.resize(2);
    if (_learned.WordCount() == 0)
    {
        PreferShorterCompletion(completions);
        return completions;
    }
    for (auto &[lower, frequency] : _learned.FindCompletions(word, 3))
    {
        if (lower == lowerWord)
            continue;
        // A learned casing ("haus") replaces the list's ("Haus").
        std::erase_if(completions, [&](const Candidate &c) { return ToLower(c.text) == lower; });
        Candidate candidate;
        candidate.text = _learned.CanonicalCasingOf(lower);
        candidate.score = static_cast<float>(frequency);
        candidate.replaceCharacters = static_cast<int>(word.size());
        completions.push_back(std::move(candidate));
    }
    std::stable_sort(completions.begin(), completions.end(),
        [](const Candidate &a, const Candidate &b) { return a.score > b.score; });
    if (completions.size() > 2)
        completions.resize(2);
    PreferShorterCompletion(completions);
    return completions;
}

void SuggestionEngine::PreferShorterCompletion(std::vector<Candidate> &completions) const
{
    // Two completions about as common: the one that adds fewer letters
    // first, as a phone keyboard does. "vie" is "viel" (176,767), not
    // "vielleicht" (212,216); "riesi" is "riesig", not "riesige". The longer
    // word stays on the right, one click or Ctrl away. Only when the longer word goes on
    // from the shorter one: "mand" stays "Mandanten", not the name "Mandy".
    if (completions.size() < 2 || completions[1].text.size() >= completions[0].text.size() ||
        !ToLower(completions[0].text).starts_with(ToLower(completions[1].text)))
    {
        return;
    }
    float first = static_cast<float>(FrequencyOf(ToLower(completions[0].text)));
    float second = static_cast<float>(FrequencyOf(ToLower(completions[1].text)));
    if (second >= first * kShorterCompletionRatio)
        std::swap(completions[0], completions[1]);
}

bool SuggestionEngine::Load(const std::wstring &directory, const std::wstring &language)
{
    std::optional<Languages::Language> known = Languages::FromCode(language);
    _dottedI = known && Languages::InfoOf(*known).dottedI;
    Casing::DottedIScope dottedI(_dottedI);
    bool ok = _predictor.LoadDictionary(directory + language + L".txt");
    ok = _names.LoadFromFile(directory + language + L"_names.txt") && ok;
    ok = _contractions.LoadFromFile(directory + language + L"_contractions.txt") && ok;
    ok = LoadAbbreviations(directory + language + L"_abbreviations.txt") && ok;
    // Optional too; used only once the user turns shortcuts on.
    _shippedShortcuts = LoadShortcutList(directory + language + L"_shortcuts.txt");
    SetShortcuts(_shortcutsOn, UserShortcuts());
    _counts = WordCounts::Shared(directory + language + L"_counts.bin");
    // The language's own rules (languages/), with their data files.
    _rules = known ? MakeLanguageRules(*known, _predictor.GetDictionary(), _counts) : std::make_unique<LanguageRules>();
    _rules->Load(directory, language);
    _autocorrector.SetMarksLeftOut(_rules->MarksAreLeftOut());
    bool loose = _rules->TypedWithoutMarks();
    _plain = loose ? &Casing::BaseWithoutUmlauts : &Casing::Base;
    _autocorrector.SetUmlautsAreAccents(loose);
    _nameCorrector.SetUmlautsAreAccents(loose);
    _learnedCorrector.SetUmlautsAreAccents(loose);
    // Text that borrows another language's words ("nice", "online", and in
    // German English stems with German endings, "switchen"): that
    // language's counts tell those from typos (IsOtherLanguageWord). Shared
    // with its own engine's copy.
    if (known && Languages::InfoOf(*known).borrowsFrom)
        _otherCounts = WordCounts::Shared(directory + Languages::InfoOf(*Languages::InfoOf(*known).borrowsFrom).code + L"_counts.bin");
    return ok;
}

bool SuggestionEngine::TakesSpaceAfterCorrection(wchar_t c) const
{
    return ReplacesSpaceAfterCorrection(c) && !_rules->SpaceBeforeMark(c);
}

bool SuggestionEngine::OccursAsOften(const std::wstring &lowerWord, const std::wstring &lowerOther, float ratio) const
{
    if (lowerWord.size() < kMinCountedLength)
        return false;
    float count = _counts->CountOf(lowerWord);
    return count > 0.0f && count >= _counts->CountOf(lowerOther) * ratio;
}

bool SuggestionEngine::IsSlipFromCommonWord(const Autocorrector::Suggestion &correction) const
{
    return correction.edits <= 1 &&
        _predictor.GetDictionary().FrequencyOf(ToLower(correction.text)) >= kCommonWordFrequencyThreshold;
}

bool SuggestionEngine::IsOtherLanguageWord(const std::wstring &lowerWord, const Autocorrector::Suggestion &correction) const
{
    if (_otherLanguage == nullptr || !_otherCounts->IsLoaded() || lowerWord.size() < 3 ||
        !std::all_of(lowerWord.begin(), lowerWord.end(), [](wchar_t c) { return CharClasses::IsLetter(c); }))
    {
        return false;
    }
    bool twoChanges = correction.edits >= 2;
    // Three letters only against two changes ("cmd" isn't "come").
    if (lowerWord.size() < 4 && !twoChanges)
        return false;
    // Swapped letters of a far commoner word here: "heir" is "hier".
    if (_otherLanguage->FrequencyOf(lowerWord) > 0 && IsSwapOfFarCommonerWord(lowerWord))
        return false;
    // The word itself, by the counts; a stem (weaker: it only looks like the
    // word) needs kOtherStemFactor times as much.
    // A correction that only adds letters is a completion: the word isn't
    // finished ("Washingt").
    std::wstring lowerCorrection = ToLower(correction.text);
    if (lowerCorrection.size() > lowerWord.size() && lowerCorrection.starts_with(lowerWord))
        return false;
    // Only the accents missing: English text writes Spanish words and names
    // without them ("El Nino", "Jose"), so its counts can't tell.
    if (OnlyAccentsDiffer(lowerWord, lowerCorrection, _plain))
        return false;
    float ownCount = _otherCounts->CountOf(lowerWord);
    // The start of a word here, too ("Famil", "Comput", "mitt", "kritis" -
    // English Wikipedia has every fragment and name a few times): only by
    // the word's own count, and only if that beats the completion as well.
    // A stem never counts then ("richt" is "richtig", not "rich-t").
    int completion = BestCompletionFrequency(lowerWord);
    if (completion > 0 && ownCount < static_cast<float>(completion) * kOtherRatioForCompletion)
        return false;
    // Nor when the correction is shorter: a letter too many is a typo, not
    // an ending ("less-en" is "lesen", "pack-ken" is "packen"). Only a
    // language that puts its endings on borrowed stems has a stem count.
    bool stemsCount = completion == 0 && lowerCorrection.size() >= lowerWord.size();
    float evidence = stemsCount
        ? (std::max)(ownCount, _rules->BorrowedStemCount(lowerWord, *_otherLanguage, *_otherCounts) / kOtherStemFactor)
        : ownCount;
    if (evidence <= 0.0f)
        return false;
    // How common the word it would become is here: Wikipedia's count, or the
    // list's (from subtitles) where that's higher - Wikipedia hardly says
    // "dein" or "bist", so "dien" and "Vist" looked English against them.
    auto weight = [&](const std::wstring &lower)
    {
        return (std::max)(_counts->CountOf(lower), static_cast<float>(_predictor.GetDictionary().FrequencyOf(lower)));
    };
    if (twoChanges)
        return evidence >= kOtherMinCountForTwoChanges && evidence >= weight(lowerCorrection) * kOtherRatioForTwoChanges;
    // How easily a slip makes the typed word from the correction. Unlike
    // IsRareWord, a slip in the first letter is a slip here too ("duhig" is
    // "ruhig", whatever English Wikipedia has): only a key far from the
    // right one ("switchen", "switcher") is the lower tier.
    float distance = (1.0f - correction.confidence) * static_cast<float>(lowerWord.size());
    bool likelySlip = lowerCorrection.size() != lowerWord.size() || distance < 0.999f;
    return evidence >= weight(lowerCorrection) * (likelySlip ? kOtherRatioForSlip : kOtherRatioForChange);
}

int SuggestionEngine::CompletionMinFrequency(size_t typedLength)
{
    // "ot" -> "other", "wi" -> "wir", "hel" -> "help", "kei" -> "keine",
    // "Emai" -> "Email" (276) stay; "bl" -> "bleiben" (67,238), "eie" ->
    // "Eier" and "Limi" -> "limitierte" (72) don't.
    switch (typedLength)
    {
    case 0:
    case 1:
    case 2:
        return 100000;
    case 3:
        return 20000;
    case 4:
        return 200;
    default:
        return 0;
    }
}

bool SuggestionEngine::IsName(const std::wstring &lowerWord) const
{
    if (_names.Contains(lowerWord))
        return true;
    // Capitalized only, in this list and the other language's: "Peter",
    // "Anna" - a noun is small in English ("Auto" is "auto").
    const Dictionary &dictionary = _predictor.GetDictionary();
    std::wstring capitalized = Capitalize(lowerWord);
    return _otherLanguage != nullptr && dictionary.IsValidCasing(capitalized) && !dictionary.IsValidCasing(lowerWord) &&
        _otherLanguage->IsValidCasing(capitalized) && !_otherLanguage->IsValidCasing(lowerWord);
}

bool SuggestionEngine::IsRareWord(const std::wstring &lowerWord, const Autocorrector::Suggestion &correction, float firstSlipRatio) const
{
    // How easily the typed word comes from the other by accident: a
    // neighbouring key, swapped letters, one letter missing or too many.
    // Any other wrong letter hardly happens, so then the other word has to be
    // far more common for it to be meant ("einträgt", "Einträge": "t" and "e"
    // are two keys apart). The same for -em, which the list lacks for many
    // adjectives: "modernem", "modernen", "n" and "m" being neighbours.
    // More than one edit - two slips ("Seesen" isn't "Dessen", "Queren"
    // isn't "Wurden") - and a word the counts know at all is the one
    // meant. The costs are autocorrect.cpp's: a slip in the first letter
    // is priced above a mid-word one and counts as less likely, by the
    // caller's ratio ("Deiche" isn't "Reiche", "bogel" is "Vogel"); not likely is a letter missing in front
    // ("Teuerung" isn't "Steuerung").
    std::wstring lowerCorrection = ToLower(correction.text);
    float distance = (1.0f - correction.confidence) * static_cast<float>(lowerWord.size());
    bool adjectiveEnding = lowerWord.ends_with(L"em") && lowerCorrection == lowerWord.substr(0, lowerWord.size() - 1) + L'n';
    bool likelySlip = !adjectiveEnding && (distance <= kSameLengthSlipCost + 0.001f ||
        (lowerCorrection.size() != lowerWord.size() && distance <= 1.001f));
    bool firstSlip = !likelySlip && distance <= kFirstSlipCost + 0.001f && lowerCorrection.size() == lowerWord.size() &&
        lowerCorrection[0] != lowerWord[0] && lowerCorrection.compare(1, std::wstring::npos, lowerWord, 1, std::wstring::npos) == 0;
    float ratio = correction.edits >= 2 ? kCountRatioForTwoChanges
        : likelySlip                    ? kCountRatioForSlip
        : firstSlip                     ? firstSlipRatio
                                        : kCountRatioForChange;
    return OccursAsOften(lowerWord, lowerCorrection, ratio);
}

bool SuggestionEngine::IsGuessOnShortWord(const std::wstring &lowerWord, const Autocorrector::Suggestion &correction) const
{
    if (lowerWord.size() != kShortWordLength)
        return false;
    // A learned word is always meant.
    std::wstring lowerCorrection = ToLower(correction.text);
    if (_learned.WordCount() > 0 && _learned.Contains(lowerCorrection))
        return false;
    // A word few people write is one of many the three letters could be,
    // and a key far from the right one is no slip.
    bool common = _predictor.GetDictionary().FrequencyOf(lowerCorrection) >= kShortWordMinFrequency;
    float distance = (1.0f - correction.confidence) *
        static_cast<float>((std::max)(lowerWord.size(), lowerCorrection.size()));
    // Two changes leave one letter standing: only two neighbouring keys
    // toward a common word are believed ("fpt" on a German keyboard).
    if (correction.edits >= 2)
        return !common || distance > 2.0f * kSameLengthSlipCost + 0.001f;
    // One change: only a letter exchanged for another is judged. Swapped
    // letters keep the letters typed, a letter left out or too many
    // changes the length, and a missing accent is no other key.
    if (lowerCorrection.size() != lowerWord.size())
        return false;
    size_t exchanged = 0;
    for (size_t i = 0; i < lowerWord.size(); ++i)
    {
        if (lowerWord[i] == lowerCorrection[i])
            continue;
        if (_plain(lowerWord[i]) == _plain(lowerCorrection[i]))
            return false;
        ++exchanged;
    }
    return exchanged == 1 && (!common || distance > kFirstSlipCost + 0.001f);
}

std::wstring SuggestionEngine::WithoutStrayLetter(const std::wstring &lowerWord, const Autocorrector::Suggestion &correction, bool nounMeant) const
{
    // Not down to a word of two letters.
    if (lowerWord.size() <= kShortWordLength || correction.edits != 1 || correction.text.size() != lowerWord.size())
        return {};
    // One letter exchanged for a key far from it: a neighbouring key costs
    // up to kFirstSlipCost and needs a far commoner word, and only where it
    // is the last letter; a missing accent is never a stray letter.
    float distance = (1.0f - correction.confidence) * static_cast<float>(lowerWord.size());
    std::wstring lowerCorrection = ToLower(correction.text);
    bool neighbouringKey = distance <= kFirstSlipCost + 0.001f;
    if (neighbouringKey && (lowerCorrection.compare(0, lowerWord.size() - 1, lowerWord, 0, lowerWord.size() - 1) != 0 ||
                            OnlyAccentsDiffer(lowerWord, lowerCorrection, _plain)))
    {
        return {};
    }
    // A learned word is always meant.
    if (_learned.WordCount() > 0 && _learned.Contains(lowerCorrection))
        return {};
    const Dictionary &dictionary = _predictor.GetDictionary();
    std::wstring stem = lowerWord.substr(0, lowerWord.size() - 1);
    int stemFrequency = dictionary.FrequencyOf(stem);
    int ratio = neighbouringKey ? kStrayNeighbourLetterRatio : kStrayLetterRatio;
    if (stemFrequency <= 0 || stemFrequency / ratio < dictionary.FrequencyOf(lowerCorrection))
        return {};
    // A capital typed mid-sentence asks for a noun.
    if (nounMeant && !dictionary.IsValidCasing(Capitalize(stem)))
        return {};
    return dictionary.CanonicalCasingOf(stem);
}

int SuggestionEngine::BestCompletionFrequency(const std::wstring &lowerWord) const
{
    for (const auto &[word, frequency] : _predictor.GetDictionary().FindCompletions(lowerWord, 2))
    {
        if (word != lowerWord)
            return frequency;
    }
    return 0;
}

bool SuggestionEngine::ExchangesMeantLetter(const std::wstring &lowerWord, const std::wstring &lowerCorrection) const
{
    if (lowerWord.size() < kShortWordLength || lowerWord.size() > kInnerLetterMaxTyped || lowerCorrection.size() != lowerWord.size())
        return false;
    size_t exchanged = 0, at = 0;
    for (size_t i = 0; i < lowerWord.size(); ++i)
    {
        if (_plain(lowerWord[i]) != _plain(lowerCorrection[i]))
        {
            ++exchanged;
            at = i;
        }
    }
    if (exchanged != 1)
        return false;
    // Twice in a row it is the slip: "dss" is "das".
    if ((at > 0 && lowerWord[at - 1] == lowerWord[at]) || (at + 1 < lowerWord.size() && lowerWord[at + 1] == lowerWord[at]))
        return false;
    return (at == 0 && lowerWord.size() == kShortWordLength) || std::count(lowerWord.begin(), lowerWord.end(), lowerWord[at]) > 1;
}

std::pair<std::wstring, int> SuggestionEngine::CommonestWithInnerLetter(const std::wstring &lowerWord) const
{
    // a-z and the umlauts and sharp s (0x00E4 0x00F6 0x00FC 0x00DF), for
    // every language; a letter the list doesn't have just finds nothing.
    // The Cyrillic or Greek ones for a word in those letters.
    static const std::wstring kCyrillic = []
    {
        std::wstring letters;
        for (wchar_t c = 0x0430; c <= 0x044F; ++c)
            letters += c;
        for (wchar_t c : { 0x0454, 0x0456, 0x0457, 0x0491 })
            letters += static_cast<wchar_t>(c);
        return letters;
    }();
    static const std::wstring kGreek = []
    {
        std::wstring letters(1, wchar_t(0x0390));
        for (wchar_t c = 0x03AC; c <= 0x03CE; ++c)
            letters += c;
        return letters;
    }();
    static const std::wstring kHebrew = []
    {
        std::wstring letters;
        for (wchar_t c = 0x05D0; c <= 0x05EA; ++c)
            letters += c;
        return letters;
    }();
    static const std::wstring kArabic = []
    {
        std::wstring letters;
        for (wchar_t c = 0x0621; c <= 0x064A; ++c)
        {
            if (CharClasses::IsLetter(c) && c != 0x0640)
                letters += c;
        }
        return letters;
    }();
    static const std::wstring kLatin = std::wstring(L"abcdefghijklmnopqrstuvwxyz") + wchar_t(0x00E4) + wchar_t(0x00F6) +
        wchar_t(0x00FC) + wchar_t(0x00DF);
    // Turkish: c and s with cedilla, g with breve, i without a dot.
    static const std::wstring kTurkish = kLatin + wchar_t(0x00E7) + wchar_t(0x011F) + wchar_t(0x0131) + wchar_t(0x015F);
    const Languages::Script script = Languages::ScriptOf(lowerWord[0]);
    const std::wstring &kLetters = script == Languages::Script::Cyrillic ? kCyrillic
        : script == Languages::Script::Greek ? kGreek
        : script == Languages::Script::Hebrew ? kHebrew
        : script == Languages::Script::Arabic ? kArabic
        : _dottedI ? kTurkish : kLatin;
    const Dictionary &dictionary = _predictor.GetDictionary();
    std::pair<std::wstring, int> best{ L"", 0 };
    for (size_t at = 1; at < lowerWord.size(); ++at)
    {
        for (wchar_t letter : kLetters)
        {
            std::wstring candidate = lowerWord.substr(0, at) + letter + lowerWord.substr(at);
            int frequency = dictionary.FrequencyOf(candidate);
            if (frequency > best.second)
                best = { candidate, frequency };
        }
    }
    return best;
}

bool SuggestionEngine::IsUnfinishedWord(const std::wstring &lowerWord, const std::wstring &word) const
{
    // Letters only, 2 to 4 of them.
    if (lowerWord.size() < 2 || lowerWord.size() > 4 ||
        !std::all_of(lowerWord.begin(), lowerWord.end(), [](wchar_t c) { return CharClasses::IsLetter(c); }))
    {
        return false;
    }
    const Dictionary &dictionary = _predictor.GetDictionary();
    // A word the list has only with its capital, typed with it ("Mac",
    // "Dan", "Ei"), is that noun or name. Typed small, or an entry the list
    // has small ("si", "hau"), it may still be a start.
    if (!dictionary.IsValidCasing(lowerWord) && word != lowerWord)
        return false;
    // The same for a word the list has both small and capitalized, typed
    // with the capital: "Al" is the name, "al" may be "als".
    if (word != lowerWord && dictionary.IsValidCasing(word))
        return false;
    int own = dictionary.FrequencyOf(lowerWord);
    int best = BestCompletionFrequency(lowerWord);
    if (own <= 0 || best <= 0)
        return false;
    int ratio = lowerWord.size() <= 3 ? kUnfinishedRatioShort : kUnfinishedRatioFour;
    // A word the other language uses all the time ("is", but also "we",
    // "do", "no"): only a clearly German one with a far commoner
    // continuation.
    if (_otherLanguage != nullptr && _otherLanguage->FrequencyOf(lowerWord) >= kUnfinishedOtherLanguageFrequency)
    {
        if (own < kUnfinishedMinOwnFrequency)
            return false;
        ratio = kUnfinishedRatioFour;
    }
    return static_cast<long long>(best) >= static_cast<long long>(own) * ratio;
}

bool SuggestionEngine::IsStartOfFarCommonerWord(const std::wstring &lowerWord, int otherFrequency) const
{
    if (lowerWord.size() < 2 || otherFrequency <= 0 ||
        !std::all_of(lowerWord.begin(), lowerWord.end(), [](wchar_t c) { return CharClasses::IsLetter(c); }))
    {
        return false;
    }
    return static_cast<long long>(BestCompletionFrequency(lowerWord)) >=
        static_cast<long long>(otherFrequency) * kSwapFrequencyRatio;
}

bool SuggestionEngine::LoadAbbreviations(const std::wstring &path)
{
    return ::LoadWordSet(path, _abbreviations);
}

std::optional<std::wstring> SuggestionEngine::SuggestCapitalization(const std::wstring &word) const
{
    // Names-only capitalization: if the word is a known name, returns it
    // capitalized; std::nullopt if it's not a recognized name, or if it's
    // already correctly capitalized as typed.
    //
    // Exact match only (word is already spelled right, just wrong case) -
    // unambiguous, so it's always safe to apply regardless of what
    // completions/autocorrect would otherwise say. A *typo'd* name is a
    // separate, riskier case (see Suggest: it's arbitrated against regular
    // autocorrect by confidence, not applied unconditionally - a rare
    // name-shaped edit distance can otherwise steal a correction that
    // should have gone to a common word, e.g. "teh" is not "Ted").
    std::wstring lower = ToLower(word);
    if (!_names.Contains(lower))
        return std::nullopt;

    std::wstring capitalized = Capitalize(lower);
    if (capitalized == word)
        return std::nullopt; // already correct as typed
    return capitalized;
}

std::optional<std::wstring> SuggestionEngine::ShiftHeldTooLong(const std::wstring &typed) const
{
    if (typed.size() < 3 || !CharClasses::IsUpper(typed[0]) || !CharClasses::IsUpper(typed[1]) || !CharClasses::IsLower(typed[2]))
        return std::nullopt;
    size_t smallLetters = 0;
    for (size_t i = 2; i < typed.size(); ++i)
    {
        if (CharClasses::IsLower(typed[i]))
            ++smallLetters;
        else if (!IsApostrophe(typed[i]))
            return std::nullopt;
    }
    std::wstring lower = ToLower(typed);
    for (auto &c : lower)
    {
        if (IsApostrophe(c))
            c = L'\'';
    }
    std::wstring plain = typed;
    for (auto &c : plain)
    {
        if (IsApostrophe(c))
            c = L'\'';
    }
    // Two capitals the language writes for one letter ("IJsland").
    if (_rules->CapitalLetters(lower) > 1 && CharClasses::IsUpper(typed[1]))
        return std::nullopt;
    const Dictionary &dictionary = _predictor.GetDictionary();
    // A casing a list knows ("MBit" if it were listed so) or the user taught.
    if (dictionary.IsValidCasing(plain) || (_learned.WordCount() > 0 && _learned.IsValidCasing(plain)))
        return std::nullopt;
    // One small letter: "ICh", "DAs", "VEr" are Shift held too long, "PCs",
    // "IDs", "USt", "KWh" are abbreviations. Taken for the former: a common
    // word here or in the other language ("ICh" in English text), or the
    // start of common words ("VEr" -> "Verdammt", "Vertrag"). Without a
    // final s ("PCs", "CDs" are listed rarely) any word of the list will do
    // ("ICh" in English text).
    bool pluralS = lower.back() == L's';
    if (smallLetters == 1 && dictionary.FrequencyOf(lower) < kCommonWordFrequencyThreshold &&
        !(!pluralS && dictionary.Contains(lower)) &&
        !(_otherLanguage != nullptr && _otherLanguage->FrequencyOf(lower) >= kCommonWordFrequencyThreshold) &&
        BestCompletionFrequency(lower) < kCommonWordFrequencyThreshold)
        return std::nullopt;
    if (_rules->IsEndingAfterAbbreviation(lower.substr(2)))
        return std::nullopt;
    std::wstring fixed = typed;
    for (size_t i = 1; i < fixed.size(); ++i)
        fixed[i] = static_cast<wchar_t>(Casing::Lower(fixed[i]));
    return fixed;
}

Suggestions SuggestionEngine::Suggest(std::wstring_view textBeforeCaret, bool atDocumentStart) const
{
    Suggestions here = SuggestHere(textBeforeCaret, atDocumentStart);
    if (_mainLanguage != nullptr)
    {
        if (auto main = MainLanguageCorrection(here, textBeforeCaret, atDocumentStart))
            return *main;
    }
    return here;
}

double SuggestionEngine::ShareOf(const std::wstring &lowerWord) const
{
    return static_cast<double>((std::max)(FrequencyOf(lowerWord), _names.FrequencyOf(lowerWord))) /
        static_cast<double>((std::max<int64_t>)(1, _predictor.GetDictionary().TotalFrequency()));
}

std::optional<Suggestions> SuggestionEngine::MainLanguageCorrection(const Suggestions &here,
    std::wstring_view textBeforeCaret, bool atDocumentStart) const
{
    if (here.word.size() < kMainLanguageMinLength || !IsUnknownWord(here.word) || !_mainLanguage->IsUnknownWord(here.word))
        return std::nullopt;
    // What is on offer here, but for a capital at a sentence start. One easy
    // slip from a common word, or the start of one: this language it is,
    // without a second search. An accent the word here lacks was no slip.
    std::wstring own = here.middleIsActive ? ToLower(here.middle) : std::wstring();
    bool offered = !own.empty() && own != ToLower(here.word) && !(HasAccent(here.word) && !HasAccent(own));
    double share = offered ? ShareOf(own) : 0.0;
    bool easySlip = here.middleOnlyAddsLetters || (here.slip > 0.0f && here.slip <= kMainLanguageEasySlip);
    if (offered && easySlip && share >= kMainLanguageCommonShare)
        return std::nullopt;

    Suggestions main = _mainLanguage->SuggestHere(textBeforeCaret, atDocumentStart);
    if (!main.middleIsActive || main.slip <= 0.0f || main.slip > kMainLanguageMaxSlip)
        return std::nullopt;
    std::wstring target = ToLower(main.middle);
    double there = _mainLanguage->ShareOf(target);
    if (there < kMainLanguageMinShare)
        return std::nullopt;
    // A rare word of this language that its list lacks is no typo.
    float count = _counts->CountOf(ToLower(here.word));
    if (count > 0.0f && count >= _mainLanguage->_counts->CountOf(target) * kMainLanguageCountRatio)
        return std::nullopt;
    // As near here and not far rarer, or one slip as well, if a less likely
    // one, and as common.
    bool asNear = here.middleOnlyAddsLetters || (here.slip > 0.0f && here.slip <= main.slip + kMainLanguageNearer);
    if (offered && ((asNear && share * kMainLanguageRatio >= there) || (here.slip > 0.0f && share >= there)))
        return std::nullopt;
    main.why = L"main language";
    // The losing candidate is a click or Ctrl away.
    if (offered)
        main.right = here.middle;
    return main;
}

Suggestions SuggestionEngine::SuggestHere(std::wstring_view textBeforeCaret, bool atDocumentStart) const
{
    Casing::DottedIScope dottedI(_dottedI);
    // Shift held a letter too long ("COndition", "UKraine", "DAs"): the
    // capital was meant, the second one wasn't. Whatever else happens to
    // the word - a correction, a casing of the list, nothing - it's decided
    // for the word with only its first capital, and if nothing else is on
    // offer, Space still fixes that capital.
    size_t wordStart = FindWordStart(textBeforeCaret);
    if (wordStart < textBeforeCaret.size())
    {
        std::wstring typed(textBeforeCaret.substr(wordStart));
        if (IsWrittenSpecially(typed))
        {
            Suggestions result;
            result.wordStart = wordStart;
            return result;
        }
        if (auto elided = SuggestElided(textBeforeCaret, wordStart, atDocumentStart))
            return *elided;
        // A name with one spelling ("tapcorrect", "Tapcorrect", "TApCorrect")
        // is written that way in every language, and keeping another casing
        // teaches nothing. All capitals stay: that is shouting, not a
        // spelling. Inside an address or a path ("tapcorrect.com/tapcorrect")
        // it is no name, see attachedToken below.
        bool attached = wordStart >= 2 && textBeforeCaret[wordStart - 2] != L' ' &&
            (textBeforeCaret[wordStart - 1] == L'.' || textBeforeCaret[wordStart - 1] == L'/' ||
             textBeforeCaret[wordStart - 1] == L'@' || textBeforeCaret[wordStart - 1] == L':');
        if (auto name = FixedSpellingOf(typed); name && !attached)
        {
            Suggestions result;
            result.wordStart = wordStart;
            result.word = typed;
            bool shouted = std::none_of(typed.begin(), typed.end(), [](wchar_t c) { return CharClasses::IsLower(c); });
            if (!shouted && typed != *name)
            {
                result.middle = *name;
                result.middleIsActive = true;
                result.why = L"fixed spelling";
            }
            return result;
        }
        if (auto fixed = ShiftHeldTooLong(typed))
        {
            std::wstring text(textBeforeCaret.substr(0, wordStart));
            text += *fixed;
            Suggestions result = SuggestAsTyped(text, atDocumentStart);
            if (result.word.empty())
                return SuggestAsTyped(textBeforeCaret, atDocumentStart);
            result.word = typed;
            if (!result.middleIsActive)
            {
                if (!result.middle.empty() && result.middle != *fixed)
                    result.right = result.middle;
                result.middle = *fixed;
                result.middleIsActive = true;
                result.why = L"shift held";
                result.middleOnlyAddsLetters = false;
            }
            result.learnIfKept = true;
            return result;
        }
    }
    return SuggestAsTyped(textBeforeCaret, atDocumentStart);
}

std::optional<Suggestions> SuggestionEngine::SuggestElided(std::wstring_view textBeforeCaret, size_t wordStart,
    bool atDocumentStart) const
{
    std::wstring typed(textBeforeCaret.substr(wordStart));
    std::wstring lower = ToLower(typed);
    std::replace_if(lower.begin(), lower.end(), IsApostrophe, L'\'');
    size_t length = _rules->ElidedLength(lower);
    if (length == 0)
        return std::nullopt;
    // A whole word something knows is that word ("c'e" in the contractions,
    // a taught one), and part of an address is none.
    bool attached = wordStart >= 2 && textBeforeCaret[wordStart - 2] != L' ' &&
        std::wstring_view(L"./@:").find(textBeforeCaret[wordStart - 1]) != std::wstring_view::npos;
    if (attached || _contractions.Lookup(lower) || _predictor.GetDictionary().Contains(lower) || _names.Contains(lower) ||
        _abbreviations.contains(lower) || (_learned.WordCount() > 0 && _learned.Contains(lower)))
    {
        return std::nullopt;
    }

    Suggestions result;
    std::wstring prefix = typed.substr(0, length);
    if (length < typed.size())
    {
        // The rest on its own, after a space: mid-sentence, with the elided
        // word as the word before it.
        std::wstring text(textBeforeCaret.substr(0, wordStart));
        text += prefix + L' ' + typed.substr(length);
        result = SuggestHere(text, atDocumentStart);
        if (!result.middle.empty())
            result.middle = prefix + result.middle;
        if (!result.right.empty())
            result.right = prefix + result.right;
        if (result.word.empty())
            typed.clear(); // digits: nothing to suggest for the whole either
    }
    result.wordStart = wordStart;
    result.word = typed;
    // The sentence starts at the elided word.
    if (_capitalizesSentenceStarts && !typed.empty() && CharClasses::IsLower(typed[0]) &&
        IsSentenceStart(textBeforeCaret, wordStart, atDocumentStart))
    {
        if (result.middleIsActive)
        {
            result.middle = Capitalize(std::move(result.middle));
        }
        else
        {
            result.right = std::move(result.middle);
            result.middle = Capitalize(typed);
            result.middleIsActive = true;
            result.why = L"sentence start";
        }
        result.right = Capitalize(std::move(result.right));
    }
    std::wstring lowerMiddle = ToLower(result.middle);
    result.middleOnlyAddsLetters = lowerMiddle.size() > typed.size() && lowerMiddle.starts_with(ToLower(typed));
    return result;
}

Suggestions SuggestionEngine::SuggestAsTyped(std::wstring_view textBeforeCaret, bool atDocumentStart) const
{
    Suggestions result = Decide(textBeforeCaret, atDocumentStart, false);
    return IsWrittenLanguageWord(result) ? Decide(textBeforeCaret, atDocumentStart, true) : result;
}

bool SuggestionEngine::IsWrittenLanguageWord(const Suggestions &suggestions) const
{
    // What Space leaves alone needs no protection, and a shortcut is the
    // user's own. Two letters are too short to tell the languages apart.
    if (_writtenLanguages.empty() || !suggestions.middleIsActive || suggestions.word.size() < 3 ||
        suggestions.why == std::wstring_view(L"shortcut"))
    {
        return false;
    }
    std::wstring typed = ToLower(suggestions.word);
    std::wstring target = ToLower(suggestions.middle);
    std::replace_if(typed.begin(), typed.end(), IsApostrophe, L'\'');
    std::replace_if(target.begin(), target.end(), IsApostrophe, L'\'');
    double there = 0.0;
    for (const Dictionary *list : _writtenLanguages)
    {
        // Only the casing would change: the other language has to write the
        // word the way it was typed.
        if (typed == target && !list->IsValidCasing(suggestions.word))
            continue;
        there = (std::max)(there, static_cast<double>(list->FrequencyOf(typed)) /
            static_cast<double>((std::max<int64_t>)(1, list->TotalFrequency())));
    }
    if (there < kWrittenLanguageMinShare)
        return false;
    if (HasAccent(typed) && !HasAccent(target))
        return true;
    // A contraction the list doesn't count ("geht's") says nothing about how
    // common it is.
    int frequency = (std::max)(FrequencyOf(target), _names.FrequencyOf(target));
    if (frequency == 0 && target.find(L'\'') != std::wstring::npos)
        return false;
    // A word this language has as well is judged by its own count, too.
    frequency = (std::max)(frequency, FrequencyOf(typed));
    double here = static_cast<double>(frequency) /
        static_cast<double>((std::max<int64_t>)(1, _predictor.GetDictionary().TotalFrequency()));
    if (there >= here * kWrittenLanguageRatio)
        return true;
    if (there < here * kWrittenLanguageRatioForChange)
        return false;
    // In between it depends on how easily a slip makes the typed word from
    // the other, as in IsRareWord: "habe" is "have", but "welchem" no "welcome".
    auto correction = _autocorrector.Suggest(typed);
    if (!correction || ToLower(correction->text) != target)
        return false;
    float distance = (1.0f - correction->confidence) * static_cast<float>(typed.size());
    return correction->edits >= 2 || (target.size() == typed.size() && distance > kFirstSlipCost + 0.001f);
}

Suggestions SuggestionEngine::Decide(std::wstring_view textBeforeCaret, bool atDocumentStart, bool leaveAsTyped) const
{
    Suggestions result;
    result.wordStart = FindWordStart(textBeforeCaret);
    if (result.wordStart >= textBeforeCaret.size())
        return result;
    result.word.assign(textBeforeCaret.substr(result.wordStart));
    // A digit anywhere: nothing to correct or complete, so no popup and Space
    // leaves it alone, as after Esc. The same with "3D" or
    // "iPhone15" and with anything else that has no letters.
    if (std::any_of(result.word.begin(), result.word.end(), [](wchar_t c) { return CharClasses::IsDigit(c); }) ||
        std::none_of(result.word.begin(), result.word.end(), [](wchar_t c) { return CharClasses::IsLetter(c); }))
    {
        result.word.clear();
        return result;
    }
    bool atSentenceStart = IsSentenceStart(textBeforeCaret, result.wordStart, atDocumentStart);
    // A word written with an apostrophe in front of it ("'s morgens"): it
    // stays as typed, and the word after it starts the sentence it is in.
    auto isClitic = [&](size_t start, size_t end)
    {
        return start >= 1 && IsApostrophe(textBeforeCaret[start - 1]) &&
            (start < 2 || !CharClasses::IsLetterOrDigit(textBeforeCaret[start - 2])) &&
            _rules->IsLeadingClitic(ToLower(std::wstring(textBeforeCaret.substr(start, end - start))));
    };
    if (isClitic(result.wordStart, textBeforeCaret.size()))
    {
        result.word.clear();
        return result;
    }
    {
        size_t end = result.wordStart;
        while (end > 0 && textBeforeCaret[end - 1] == L' ')
            --end;
        if (end < result.wordStart && end > 0)
        {
            size_t start = FindWordStart(textBeforeCaret.substr(0, end));
            if (start < end && isClitic(start, end))
                atSentenceStart = IsSentenceStart(textBeforeCaret, start - 1, atDocumentStart);
        }
    }

    // The dictionaries and contraction lists spell apostrophes plainly, so
    // look up "didn’t" as "didn't"; the suggestions go back out with a
    // typographic apostrophe at the end. result.word (the left slot) stays
    // exactly as typed.
    std::wstring word = result.word;
    wchar_t typographicApostrophe = 0; // the one the suggestions go out with
    for (auto &c : word)
    {
        if (IsApostrophe(c) && c != L'\'')
        {
            typographicApostrophe = c == kLetterApostrophe ? kLetterApostrophe : kTypographicApostrophe;
            c = L'\'';
        }
    }

    const Dictionary &dictionary = _predictor.GetDictionary();
    std::wstring lowerWord = ToLower(word);
    bool isCommonEnough = dictionary.FrequencyOf(lowerWord) >= kCommonWordFrequencyThreshold;
    // All capitals ("JETZT", at least two letters): the typist is shouting on
    // purpose, so everything on offer is too (see the end).
    bool allCapitals = static_cast<size_t>(std::count_if(word.begin(), word.end(), [](wchar_t c) { return CharClasses::IsUpper(c); })) >
            _rules->CapitalLetters(lowerWord) &&
        std::none_of(word.begin(), word.end(), [](wchar_t c) { return CharClasses::IsLower(c); });
    // Part of an address or a path, not a word: right after "." "/" "@" ":"
    // with no space in between ("example.de", "src/tip", "name@host").
    // Left as typed, like an abbreviation: "example.sho" must not become "who".
    bool attachedToken = result.wordStart >= 2 && textBeforeCaret[result.wordStart - 2] != L' ' &&
        (textBeforeCaret[result.wordStart - 1] == L'.' || textBeforeCaret[result.wordStart - 1] == L'/' ||
         textBeforeCaret[result.wordStart - 1] == L'@' || textBeforeCaret[result.wordStart - 1] == L':');

    // A shortcut the user turned on (SetShortcuts) wins over everything
    // below, abbreviations and learned words included ("mfg" is in the
    // abbreviation list) - unless it was taken back and kept often enough.
    // Written out as listed, whatever the typed casing ("MFG" isn't
    // shouting a greeting); at a sentence start its first letter becomes a
    // capital, unless its first word looks like an address ("name@host").
    // A single letter is a shortcut only where it stands alone and isn't
    // meant as that letter: not in "x-y" or "R&B", and not as a capital
    // inside a sentence ("Plan B"). See also AppliesOnPunctuation.
    bool letterItself = word.size() == 1 &&
        ((result.wordStart > 0 && !CharClasses::IsSpace(textBeforeCaret[result.wordStart - 1]) &&
          !IsQuoteOrBracket(textBeforeCaret[result.wordStart - 1])) ||
         (CharClasses::IsUpper(word[0]) && !atSentenceStart));
    if (_shortcutsOn && !attachedToken && !letterItself && !_keptShortcuts.contains(lowerWord))
    {
        if (const std::wstring *expansion = ShortcutFor(lowerWord))
        {
            std::wstring middle = *expansion;
            std::wstring_view firstWord = std::wstring_view(middle).substr(0, middle.find(L' '));
            bool addressLike = std::any_of(firstWord.begin(), firstWord.end(),
                [](wchar_t c) { return c == L'@' || c == L'/' || c == L':' || c == L'.' || CharClasses::IsDigit(c); });
            if (atSentenceStart && _capitalizesSentenceStarts && !addressLike && CharClasses::IsLower(middle[0]))
                middle = Capitalize(std::move(middle));
            result.middle = std::move(middle);
            result.middleIsActive = true;
            result.learnIfKept = true;
            result.why = L"shortcut";
            return result;
        }
    }

    // A word the user taught (SetLearnedWords). Typed the way it was
    // learned - or with just a capital first letter, as at a sentence
    // start - it's left exactly as it is: nothing below touches it.
    bool isLearned = _learned.WordCount() > 0 && _learned.Contains(lowerWord);
    bool isLearnedAsTyped = false;
    if (isLearned)
    {
        std::wstring firstLower = word;
        firstLower[0] = static_cast<wchar_t>(Casing::Lower(firstLower[0]));
        isLearnedAsTyped = _learned.IsValidCasing(word) || _learned.IsValidCasing(firstLower);
    }
    // A common abbreviation ("bzw", "evtl", "btw", "Tue" - see
    // <language>_abbreviations.txt), typed with or without its period, is
    // left exactly as typed too: it was "corrected" to whatever word was
    // closest ("bzw" -> "bse", "evtl" -> "egal", "Tue" -> "The").
    // An acronym's plural ("PCs", "TTLs") is as typed; it became "Pcs".
    bool acronymPlural = word.size() >= 3 && word.back() == L's' &&
        std::all_of(word.begin(), word.end() - 1, [](wchar_t c) { return CharClasses::IsUpper(c); });
    // An abbreviation with an ending is meant as typed: "ITler", "SPDler",
    // and two capitals with one small letter that Suggest didn't take for
    // Shift held too long ("USt", "KWh"). They became "Hitler", "Spieler",
    // "Ist". More capitals before a longer rest are Shift or Caps Lock
    // slips and still corrected ("EINstellungen", "NIRMAls", "WLAn").
    size_t capitalsInFront = 0;
    while (capitalsInFront < word.size() && CharClasses::IsUpper(word[capitalsInFront]))
        ++capitalsInFront;
    bool smallRest = capitalsInFront >= 2 && capitalsInFront < word.size() &&
        std::all_of(word.begin() + capitalsInFront, word.end(), [](wchar_t c) { return CharClasses::IsLower(c); });
    bool meantCapitals = smallRest &&
        ((capitalsInFront == 2 && word.size() == 3) || _rules->IsEndingAfterAbbreviation(lowerWord.substr(capitalsInFront)));
    bool isAbbreviation = _abbreviations.contains(lowerWord) || attachedToken || acronymPlural || meantCapitals;
    bool lettersOnly = std::all_of(lowerWord.begin(), lowerWord.end(), [](wchar_t c) { return CharClasses::IsLetter(c); });
    // "wenn's" typed as it should be isn't a typo either, nor is "Peter's".
    if (lowerWord.size() > 2 && lowerWord.ends_with(L"'s"))
    {
        std::wstring stem = lowerWord.substr(0, lowerWord.size() - 2);
        if (_rules->TakesSpokenS(stem, nullptr) || (_rules->HasSpokenS() && IsName(stem)))
            isAbbreviation = true;
    }
    // The spoken 's only where it fits the word: a
    // word that ends in s and is a word already ("Autos", "Haus", "alles")
    // is that word - the list check below. A capital typed in the middle of
    // a sentence makes it a noun or a name, never "bot's" ("Bots"). A name
    // ("Peters", "Annas") keeps its s, both spellings being German:
    // "Peter's" is offered on the right (nameGenitive).
    std::wstring sStem = lowerWord.size() > 2 && lowerWord.back() == L's' ? lowerWord.substr(0, lowerWord.size() - 1) : std::wstring();
    bool capitalMidSentence = CharClasses::IsUpper(word[0]) && !allCapitals && !atSentenceStart;
    bool nounMeant = capitalMidSentence && _rules->CapitalizesNouns();
    // The list may have the genitive ("Peters" 778), but only capitalized,
    // and it mustn't be a name of its own ("Andreas", "Jens", "Lukas").
    bool nameGenitive = _rules->HasSpokenS() && !sStem.empty() && lettersOnly && !allCapitals &&
        !dictionary.IsValidCasing(lowerWord) && !isLearned && IsName(sStem) && !IsName(lowerWord);
    // A common word of the other language that this list has only
    // capitalized, and far more rarely - "no", "go", "like" typed small
    // aren't German "No", "Go", "Like" (kOtherLanguageCasingRatio).
    if (!isAbbreviation && _otherLanguage != nullptr && word == lowerWord && dictionary.Contains(lowerWord) &&
        !dictionary.IsValidCasing(lowerWord) && _otherLanguage->IsValidCasing(lowerWord) &&
        static_cast<int64_t>(_otherLanguage->FrequencyOf(lowerWord)) >=
            static_cast<int64_t>(dictionary.FrequencyOf(lowerWord)) * kOtherLanguageCasingRatio)
    {
        isAbbreviation = true;
    }
    // A letter on its own that the list has only as a capital ("U") is typed
    // small on purpose: "how are u". A letter that is a very common word is
    // that word: English "i" is "I".
    if (word.size() == 1 && word == lowerWord && dictionary.Contains(lowerWord) && !dictionary.IsValidCasing(lowerWord) &&
        dictionary.FrequencyOf(lowerWord) < kCommonWordFrequencyThreshold)
    {
        isAbbreviation = true;
    }
    // A word of the other language ("nice" while German is detected) - the
    // same: left as typed, when it's common enough there to be meant.
    // ... unless it's rather the start of a far commoner word of this
    // language: "wi" is "wir", "kei" is "keine", not English. Nor when it's
    // a commoner word here missing its accents: English writes "nino" for
    // "ni\u00f1o", "television" for "t\u00e9l\u00e9vision". Nor when this
    // language's own list of contractions has it: French "jai" is "j'ai",
    // not the name.
    if (!isAbbreviation && _otherLanguage != nullptr && !dictionary.Contains(lowerWord) && !_contractions.Lookup(lowerWord) &&
        _otherLanguage->FrequencyOf(lowerWord) >= _otherLanguageMinFrequency &&
        !IsSwapOfFarCommonerWord(lowerWord) &&
        !IsStartOfFarCommonerWord(lowerWord, _otherLanguage->FrequencyOf(lowerWord)) &&
        static_cast<int64_t>(AccentTwinFrequency(lowerWord)) * kAccentTwinRatio < _otherLanguage->FrequencyOf(lowerWord) &&
        // ... nor one that stands in for this language's letters ("for").
        !(_rules->TypedWithoutMarks() && !_rules->StandardSpellingOf(lowerWord, false).empty()))
    {
        isAbbreviation = true;
    }
    // A foreign word typed with a capital I ("Instagram", "Island"): where
    // the language has two letters i, that I is the one without a dot, and
    // the word is unknown. Read with the dotted one the borrowed language
    // has it, so it is left alone - unless this language has that reading
    // too ("Internet"), which is then the dotted word typed without its dot.
    if (!isAbbreviation && _dottedI && _otherLanguage != nullptr && word.find(L'I') != std::wstring::npos &&
        !dictionary.Contains(lowerWord))
    {
        std::wstring foreign;
        {
            Casing::DottedIScope plain(false);
            foreign = ToLower(word);
        }
        foreign = foreign.substr(0, foreign.find(L'\''));
        if (!dictionary.Contains(foreign) && _otherLanguage->FrequencyOf(foreign) >= _otherLanguageMinFrequency)
            isAbbreviation = true;
    }
    // A word of another language the user writes (IsWrittenLanguageWord).
    if (leaveAsTyped)
        isAbbreviation = true;
    // Written in a way the language leaves alone (LanguageRules::StaysAsTyped).
    if (_rules->StaysAsTyped(word, allCapitals))
        isAbbreviation = true;
    // A word of a language written in between (SetKeptWords).
    if (_keptWords != nullptr && _keptWords->contains(lowerWord))
        isAbbreviation = true;
    // The word before this one, lowercase ("" at the start).
    std::wstring previousWord;
    {
        size_t end = result.wordStart;
        while (end > 0 && textBeforeCaret[end - 1] == L' ')
            --end;
        std::wstring_view before = textBeforeCaret.substr(0, end);
        if (end < result.wordStart)
            previousWord = ToLower(std::wstring(before.substr(FindWordStart(before))));
    }
    // A verb form typed small right after its subject ("ich buche", "du
    // buchst") is the verb: not the noun the list has ("Buche"), not a
    // longer word ("Buchstaben"), not a typo (LanguageRules).
    // So is a word the list has only with a capital that could as well be a
    // verb form ("durchstreichen", "durchgestrichen"): while it can't be
    // told whether the noun or the verb is meant, the casing typed decides.
    // A word that goes before nouns makes it the noun ("beim Durchstreichen").
    auto verbStaysSmall = [&](const std::wstring &lower)
    {
        return _rules->IsVerbAfterSubject(previousWord, lower) ||
            (!_rules->IsNounMarker(previousWord) && _rules->CouldBeVerbForm(lower));
    };
    bool verbAfterSubject = word == lowerWord && !dictionary.IsValidCasing(lowerWord) && verbStaysSmall(lowerWord);
    // Below, both mean: a word the list doesn't have that's left alone.
    bool isExtraWord = isLearned || isAbbreviation || nameGenitive || verbAfterSubject;
    bool isExtraAsTyped = isLearnedAsTyped || isAbbreviation || nameGenitive || verbAfterSubject;

    // A hand-curated exact-match override (see contraction_map.h) for
    // an apostrophe-less spelling that's itself a valid dictionary
    // word (e.g. "im", German "gehts") - neither a casing difference
    // nor really a "typo", so nothing below this would ever produce
    // it. Checked first: it's a specific, unambiguous, deliberately
    // curated fix, stronger than any of the general-purpose checks
    // that follow.
    auto contraction = isExtraAsTyped ? std::nullopt : _contractions.Lookup(lowerWord);
    // The same as a rule (German, see LanguageRules::TakesSpokenS): "wenns"
    // -> "wenn's", "siehts" -> "sieht's".
    // Not on a stem ending in e when a t is all that's missing: "solltes" is
    // "solltest" (the du form), not "sollte's". ("kanns", "gabs", "obs"
    // stay "kann's", "gab's", "ob's".)
    // Nor on two swapped letters of a far commoner word when the stem is a
    // rare one: "its" is "ist", but "hats" stays "hat's".
    if (!contraction && !isExtraAsTyped && !dictionary.Contains(lowerWord) && !sStem.empty() && !capitalMidSentence &&
        !(_otherLanguage != nullptr && _otherLanguage->FrequencyOf(lowerWord) >= _otherLanguageMinFrequency &&
          dictionary.FrequencyOf(sStem) < kCommonWordFrequencyThreshold && IsSwapOfFarCommonerWord(lowerWord)) &&
        !(sStem.back() == L'e' && dictionary.Contains(lowerWord + L"t")) && _rules->TakesSpokenS(sStem, _otherLanguage))
    {
        contraction = sStem + L"'s";
    }
    // "gross", "strasse" typed with ss for the sharp s
    // (LanguageRules::StandardSpellingOf). Not in capitals, where ss is
    // right, nor for a learned word.
    auto standardSpelling = [&](const std::wstring &text)
    {
        std::wstring spelling = (_writesSharpS || _rules->TypedWithoutMarks()) && !allCapitals
            ? _rules->StandardSpellingOf(ToLower(text), CharClasses::IsUpper(text[0])) : std::wstring();
        return spelling.empty() ? spelling : MatchLeadingCase(text, dictionary.CanonicalCasingOf(spelling));
    };
    bool sharpS = false;
    if (!contraction && !isLearned && !isExtraAsTyped)
    {
        if (std::wstring spelling = standardSpelling(word); !spelling.empty())
        {
            contraction = spelling;
            sharpS = true;
        }
    }

    // "gehn" is "gehen" (LanguageRules::WrittenFormOf).
    bool spokenForm = false;
    if (!contraction && !isLearned && !isExtraAsTyped && !HasInnerCapital(word))
    {
        if (std::wstring written = _rules->WrittenFormOf(lowerWord); !written.empty())
        {
            contraction = MatchLeadingCase(word, written);
            spokenForm = true;
        }
    }

    // "genua" is "genau" with two letters swapped, not the city
    // (SwapOfRareCapitalWord). With a capital too ("Genua" is "Genau"): the
    // slip is far likelier than the rare word, which can still be kept
    // and learned. Not in capitals or with a capital inside.
    bool swappedLetters = false;
    if (!contraction && !isExtraAsTyped && !allCapitals && !HasInnerCapital(word))
    {
        if (std::wstring meant = SwapOfRareCapitalWord(lowerWord); !meant.empty())
        {
            contraction = MatchLeadingCase(word, meant);
            swappedLetters = true;
        }
    }

    // Middle is whatever Space will do. Priority, highest first:
    // 0. The contraction override above, if any.
    // 1. An exact (just-wrong-case) name match - unambiguous, skipped
    //    entirely for a word that's already confidently a plain word
    //    (isCommonEnough) so e.g. "mark" is left alone.
    // 2. Whichever of {regular autocorrect, typo'd-name correction} is
    //    the more confident match - see below; typo'd-name is only
    //    even considered when !isCommonEnough, for the same reason as
    //    (1). Checked before completions: a confident correction is a
    //    stronger signal of intent than a same-prefix completion to a
    //    much longer, unrelated word - "hos" -> "how" (one adjacent-key
    //    substitution, same length) beats "hos" -> "hospital" (a
    //    distant completion) even though a completion technically
    //    exists too.
    // 3. A real dictionary completion (no confident correction found) -
    //    active (Space fills it in, highlighted) only when the word
    //    typed so far ISN'T already a complete, valid word on its own.
    //    Typing "hel" isn't a real word, so Space confidently finishing
    //    it to "hello" is exactly what a phone keyboard does. Typing
    //    "mark" (or "I") already IS a complete word - Space swapping it
    //    for "marked"/"in" just because a longer word happens to share
    //    that prefix is the opposite of confident, so those stay a
    //    passive, click-only suggestion instead (same distinction (1)
    //    uses; also why "mark" never even reaches this branch's
    //    correction check above - Autocorrector::Suggest already
    //    refuses to "correct" a word that's already valid).
    // Never more than one of these at once.
    // Only for words the main list doesn't have: since both lists take
    // their casing from real sentences (Tatoeba), the main list already
    // knows "Lucas" is a name and "sunny" a word; the names list would turn
    // "sunny" into "Sunny".
    bool isDictionaryEntry = dictionary.Contains(lowerWord);
    // "is" is in the German list (6,607 times, "das is mir egal"), but "ist"
    // 458 times as often: typed, it's an unfinished "ist", and Space
    // finishes it as for a word the list lacks. Not for a capital typed on
    // purpose, an abbreviation, a learned word - and never all capitals.
    // Only for a language whose rules say so (LanguageRules::
    // FinishesShortWords): English would take "ha", "ma", "yo" for the
    // starts of "have", "make", "you".
    bool unfinished = isDictionaryEntry && !isExtraAsTyped && !allCapitals && !contraction &&
        _rules->FinishesShortWords() && IsUnfinishedWord(lowerWord, word);
    auto capitalized = (!contraction && !isCommonEnough && !isDictionaryEntry && !isExtraWord)
        ? SuggestCapitalization(word)
        : std::nullopt;

    // Same idea as SuggestCapitalization, but against the MAIN
    // dictionary itself: a word that's already a valid spelling but
    // typed in the wrong case (e.g. German "haus", canonical "Haus")
    // needs this checked BEFORE completions, not left to compete
    // against whatever ranks #1 by frequency among same-prefix
    // completions. It can lose that ranking to a real but
    // unrelated word - "haus" -> "Haus" would lose to "hause" (a
    // legitimate but different dictionary entry, "at home" - German
    // dative case - that happens to be even more frequent) even though
    // "Haus" is exactly the word that was typed, just cased wrong.
    // Not for an unfinished word ("Si" isn't fixed to "si", it becomes
    // "Sie"), and not when the fix would leave the word as typed anyway
    // (the casing no-op: "Hau" -> "hau" -> "Hau").
    if (!contraction && !capitalized && isDictionaryEntry && !isExtraAsTyped && !unfinished)
    {
        std::wstring canonical = dictionary.CanonicalCasingOf(lowerWord);
        if (canonical != word && !dictionary.IsValidCasing(word) && !HasInnerCapital(word) &&
            CompleteCapital(*_rules, MatchLeadingCase(word, canonical)) != word)
        {
            capitalized = canonical;
        }
    }
    // A word the list has both small and capitalized ("versehen", "essen")
    // right after a word that goes before nouns ("aus", "beim") is the
    // noun - only then: alone, "versehen" stays the verb it may well be.
    if (!contraction && !capitalized && isDictionaryEntry && !isExtraAsTyped &&
        word == lowerWord && dictionary.IsValidCasing(Capitalize(word)))
    {
        if (_rules->IsNounMarker(previousWord))
            capitalized = Capitalize(word);
    }
    // The same for a learned word typed in another casing: "iphone" ->
    // the learned "iPhone" (unless the list has it that way too).
    if (!contraction && !capitalized && isLearned && !isExtraAsTyped && !dictionary.IsValidCasing(word))
        capitalized = _learned.CanonicalCasingOf(lowerWord);
    // Caps Lock left on, Shift held for the first letter: "vLT" is "Vlt",
    // "hALLO" "Hallo". Only for a
    // word the lists know, and not one they know in that very casing ("iOS").
    bool capsLockSlip = word.size() >= kCapsLockSlipMinLength && CharClasses::IsLower(word[0]) &&
        std::all_of(word.begin() + 1, word.end(), [](wchar_t c) { return CharClasses::IsUpper(c); });
    if (!contraction && !capitalized && capsLockSlip && (isDictionaryEntry || isExtraWord || isLearned) &&
        !dictionary.IsValidCasing(word))
    {
        capitalized = Capitalize(lowerWord);
    }

    auto wordCorrection = (contraction || capitalized || isExtraWord) ? std::nullopt : SuggestCorrection(word, nounMeant);
    // A typo of such a verb form gets the verb, small: "ich bche" is "ich
    // buche", not "ich Buche".
    if (wordCorrection && word == lowerWord && CharClasses::IsUpper(wordCorrection->text[0]))
    {
        std::wstring lowerCorrection = ToLower(wordCorrection->text);
        if (!dictionary.IsValidCasing(lowerCorrection) && verbStaysSmall(lowerCorrection))
            wordCorrection->text = lowerCorrection;
    }
    // isDictionaryEntry guards this the same way Autocorrector::Suggest
    // already refuses to "correct" a word against its OWN dictionary -
    // but _nameCorrector only ever looks at the names dictionary, so a
    // word that's already valid in the MAIN dictionary (e.g. German
    // "gehts") never shows up as "already valid" from its point of view
    // and would otherwise get "corrected" to an unrelated,
    // edit-distance-close name (e.g. "gehts" -> "Greta").
    auto nameCorrection = (contraction || capitalized || isCommonEnough || isDictionaryEntry || isExtraWord)
        ? std::nullopt : _nameCorrector.Suggest(word);

    // A word the list lacks needn't be a typo: "Kassel" isn't "Kapsel",
    // "einträgt" isn't "Einträge". If the counts say it's common enough for
    // what the correction would be, it's that word (IsRareWord). What's left
    // of a correction here is one a word list can't answer for.
    bool notInLists = !contraction && !capitalized && !isExtraWord && !isDictionaryEntry;
    // "MEZ", "VPS": capitals the lists don't know are an abbreviation, left
    // alone - the iPhone does the same - unless one slip from a common word
    // ("JEZT" is "JETZT"; "GPS" at 798 and the name "Meg" don't count).
    // The same for an abbreviation's plural ("TTLs", "APIs" - "TTLs" was
    // "Tals"). Capitals the counts know well are an abbreviation of any
    // length, even one slip from a common word ("AGB" was "GAB").
    size_t leadingCapitals = 0;
    while (leadingCapitals < word.size() && CharClasses::IsUpper(word[leadingCapitals]))
        ++leadingCapitals;
    bool restSmall = leadingCapitals < word.size() &&
        std::all_of(word.begin() + leadingCapitals, word.end(), [](wchar_t c) { return CharClasses::IsLower(c); });
    bool capsPlural = leadingCapitals >= 2 && restSmall && word.size() == leadingCapitals + 1 && word.back() == L's';
    std::wstring capsStem = capsPlural ? sStem : lowerWord;
    // ... and not a rarity next to the word it is one slip from ("TEH" is in
    // the counts too, but the is 260,000 times as common; "AGB" against
    // "gab" 1 in 720).
    float capsCount = _counts->CountOf(capsStem);
    bool capsKnown = capsCount >= kCapsKnownCount &&
        (!wordCorrection || capsCount >= _counts->CountOf(ToLower(wordCorrection->text)) * kCapsKnownRatio);
    bool isCapsAbbreviation = (allCapitals || capsPlural) && notInLists && lettersOnly &&
        (capsStem.size() <= kCapsAbbreviationMaxLength || capsKnown);
    if (isCapsAbbreviation && !capsKnown && wordCorrection && IsSlipFromCommonWord(*wordCorrection))
        isCapsAbbreviation = false;
    // Caps Lock's pattern on a word no list knows ("vLT" in English, "mRNA")
    // isn't corrected to some other word ("blt"): unknown casing, unknown
    // word - left as typed.
    if (isCapsAbbreviation || (capsLockSlip && notInLists))
    {
        wordCorrection.reset();
        nameCorrection.reset();
    }
    bool isRareWord = false;
    // A word the other language's list has that the counts here call a
    // word against its correction ("Bots", not "Bote"): not completed
    // either ("Botschaft").
    bool isRareOtherWord = false;
    // A common word of the other language or one this language builds
    // ("Freifach" isn't "Dreifach") is no slip in the first letter.
    bool knownElsewhere = notInLists && wordCorrection &&
        ((_otherLanguage != nullptr && _otherLanguage->FrequencyOf(lowerWord) >= _otherLanguageMinFrequency) ||
         _rules->IsCompound(lowerWord) || _rules->CouldBeBuilt(lowerWord));
    float firstSlipRatio = knownElsewhere ? kCountRatioForChange
        : !capitalMidSentence ? kCountRatioForFirstSlip
        : nounMeant && wordCorrection && dictionary.IsValidCasing(Capitalize(ToLower(wordCorrection->text)))
        ? kCountRatioForFirstSlipCapital
        : kCountRatioForChange;
    // The word typed without its marks is that word, not a rare one of its
    // own (MarksAreLeftOut).
    bool restoresMarks = _rules->MarksAreLeftOut() && wordCorrection &&
        RestoresMarks(lowerWord, ToLower(wordCorrection->text), _rules->TypedWithoutMarks());
    if (notInLists && wordCorrection && !restoresMarks && IsRareWord(lowerWord, *wordCorrection, firstSlipRatio))
    {
        isRareOtherWord = _otherLanguage != nullptr && _otherLanguage->Contains(lowerWord);
        wordCorrection.reset();
        isRareWord = true;
    }
    if (notInLists && nameCorrection && IsRareWord(lowerWord, *nameCorrection, kCountRatioForChange))
    {
        nameCorrection.reset();
        isRareWord = true;
    }
    // Two changes or more, to a word hardly anyone writes: rather a word of
    // its own ("teamviewe" isn't "Teamgeist", "turso" isn't "turek", "swipey"
    // isn't "smiley") - most such corrections get taken back, and none of the
    // ones kept went to so rare a word.
    // Not for the start of a longer word: there the completion decides
    // ("capta" is "captain" either way, but without its weak correction a
    // name would win).
    // Not a long word typed small with a very sure correction: swapped
    // letters twice ("screenshtos", "stichpuntken") are slips, not words of
    // their own; the short or unsure ones ("turso", "swipey") are.
    bool surelyASlip = wordCorrection && lowerWord.size() >= kSureSlipMinLength &&
        wordCorrection->confidence >= kSureSlipMinConfidence && word == lowerWord;
    if (notInLists && wordCorrection && wordCorrection->edits >= 2 && !surelyASlip && _counts->IsLoaded() && BestCompletionFrequency(lowerWord) == 0)
    {
        std::wstring target = ToLower(wordCorrection->text);
        if (_counts->CountOf(target) < kTwoChangesMinCount && dictionary.FrequencyOf(target) < kTwoChangesMinFrequency)
        {
            wordCorrection.reset();
            isRareWord = true;
        }
    }
    // A correction to a word the counts never saw and the list has only
    // rarely: such entries are mostly noise of the list's sources, not words
    // anyone means ("kigf" isn't "migf"). Not for the start of a longer
    // word, as above: without its correction a name would beat the
    // completion ("Brud" became "Bernd", not "Bruder").
    if (notInLists && wordCorrection && _counts->IsLoaded() && BestCompletionFrequency(lowerWord) == 0)
    {
        std::wstring target = ToLower(wordCorrection->text);
        // FrequencyOf: a learned word is always meant. IsDerived: what the
        // language's rules can make is a word, however little written text
        // has it ("klicke", "weggemacht", "Gehaltsabrechnungen").
        if (_counts->CountOf(target) == 0.0f && FrequencyOf(target) < kUnseenTargetMaxFrequency && !_rules->IsDerived(target))
        {
            wordCorrection.reset();
            isRareWord = true;
        }
    }
    // More than one slip away from its correction, and a word the language
    // may well have built: "rausgemacht" isn't "ausgemacht", "Zahlart" isn't
    // "Zahnarzt". One slip still corrects it, as with a compound, and so
    // does one letter left out, wherever it costs more than a slip
    // ("ausfinden" for "rausfinden").
    if (notInLists && wordCorrection &&
        (1.0f - wordCorrection->confidence) * static_cast<float>(lowerWord.size()) > kCompoundMaxSlip &&
        !(wordCorrection->edits == 1 && wordCorrection->text.size() > lowerWord.size()) &&
        _rules->CouldBeBuilt(lowerWord))
    {
        wordCorrection.reset();
        isRareWord = true;
    }
    // A word of the other language, or its stem with a German ending:
    // "Footer", "nested", "switchen", "gemerged", "scanst" (IsOtherLanguageWord).
    bool isOtherLanguageWord = false;
    if (notInLists && !isCapsAbbreviation && (wordCorrection || nameCorrection) &&
        IsOtherLanguageWord(lowerWord, wordCorrection ? *wordCorrection : *nameCorrection))
    {
        wordCorrection.reset();
        nameCorrection.reset();
        isOtherLanguageWord = true;
    }

    // A language that builds words from words (German, LanguageRules) has
    // far more than any list holds: "Gruppenchat", "Bildschirmfoto". One
    // made of two nouns stays, and gets its capital - unless a word is one
    // slip away: then it's most likely that word's typo ("kopfscherzen").
    // Real compounds rarely have one. The same for a regular form of a word
    // the list has: "interagiere", "Lotion". Here a correction to another
    // form of the same word doesn't count: "interagieren" is one slip from
    // "interagiere" too.
    bool mayDerive = notInLists;
    bool slipAway = wordCorrection && (1.0f - wordCorrection->confidence) * static_cast<float>(lowerWord.size()) <= kCompoundMaxSlip;
    WordForm form = mayDerive ? _rules->FormOf(lowerWord) : WordForm{};
    // A verb form typed with a capital mid-sentence isn't certain when a noun
    // is one slip away: "das Angebt" is "Angebot", not the verb's "angebt".
    bool nounAway = nounMeant && !form.noun && slipAway && dictionary.IsValidCasing(Capitalize(ToLower(wordCorrection->text)));
    bool isForm = form.stem > 0 && !nounAway && (form.certain || !slipAway ||
        ToLower(wordCorrection->text).starts_with(lowerWord.substr(0, form.stem)));
    bool isCompound = mayDerive && !isForm && !slipAway && _rules->IsCompound(lowerWord);
    if (isForm || isCompound)
    {
        wordCorrection.reset();
        nameCorrection.reset();
        if (((isCompound && _rules->CapitalizesNouns()) || form.noun) && CharClasses::IsLower(word[0]))
            capitalized = Capitalize(word);
    }
    else if (isRareWord && CharClasses::IsLower(word[0]) && _rules->IsNounByEnding(lowerWord))
    {
        capitalized = Capitalize(word);
    }

    // A short word with one letter left out of a very common one: "ih" is
    // "ich", "bem" "beim", "alo" "also". Without this, two letters are never
    // corrected and a completion wins ("ihr"), and on three a key next to the
    // last letter costs less than any missing letter ("Ben", "all"). Only
    // when the word with the letter is far more common than both of those -
    // a phone keyboard reads it the same way - and the typed word isn't one
    // of its own (a word the counts know about as well, a compound, a form,
    // a word of the other language, an abbreviation).
    bool innerLetterWins = false;
    bool firstCapitalOnly = CharClasses::IsUpper(word[0]) && word.substr(1) == lowerWord.substr(1);
    if (notInLists && lettersOnly && (word == lowerWord || firstCapitalOnly) && lowerWord.size() >= 2 &&
        lowerWord.size() <= kInnerLetterMaxTyped && !isCapsAbbreviation && !isRareWord && !isOtherLanguageWord &&
        !isForm && !isCompound)
    {
        auto [inner, innerFrequency] = CommonestWithInnerLetter(lowerWord);
        int rival = BestCompletionFrequency(lowerWord);
        // (a correction Space wouldn't apply anyway is no rival)
        if (wordCorrection && !IsGuessOnShortWord(lowerWord, *wordCorrection))
        {
            // The word with the letter need not be the more common one then:
            // "eie" is "eine", not "Sie".
            std::wstring lowerCorrection = ToLower(wordCorrection->text);
            bool letterMeant = ExchangesMeantLetter(lowerWord, lowerCorrection);
            int frequency = FrequencyOf(lowerCorrection);
            rival = (std::max)(rival, letterMeant ? frequency / kInnerLetterMeantShare : frequency);
        }
        if (nameCorrection && !IsGuessOnShortWord(lowerWord, *nameCorrection))
            rival = (std::max)(rival, FrequencyOf(ToLower(nameCorrection->text)));
        if (innerFrequency >= kInnerLetterMinFrequency &&
            static_cast<int64_t>(innerFrequency) >=
                static_cast<int64_t>(rival) * (lowerWord.size() == 2 ? kInnerLetterRatioTwoLetters : kInnerLetterRatio) &&
            !OccursAsOften(lowerWord, inner, kCountRatioForCompletion))
        {
            wordCorrection = Autocorrector::Suggestion{ MatchLeadingCase(word, dictionary.CanonicalCasingOf(inner)),
                1.0f - 1.0f / static_cast<float>(inner.size()), 1 };
            nameCorrection.reset();
            innerLetterWins = true;
        }
    }

    // Ties are only broken toward the name when both sides actually
    // agree on the same underlying word (e.g. "luckas" vs a language
    // where both dictionaries' closest match is the same word, just
    // cased differently) - the more specific, more actionable
    // correction in that case. A tie between two genuinely different
    // words (e.g. "arw" equidistant from "are" and the name "Ara")
    // instead favors the word - UNLESS the word candidate itself is
    // suspiciously rare (below kCommonWordFrequencyThreshold, the same
    // signal used above to decide a word is confidently "just a plain
    // word"). "lucas" sitting in the German dictionary at frequency
    // 3015 (evidently the same kind of corpus-leaked name contamination
    // as "marc" in English) isn't "clearly
    // the real word" the way "are" (frequency in the millions) is, so a
    // typo like "luckas" defers to the name "lukas" there instead.
    bool sameTarget = wordCorrection.has_value() && nameCorrection.has_value() &&
        ToLower(wordCorrection->text) == ToLower(nameCorrection->text);
    bool wordCandidateIsRare = wordCorrection.has_value() &&
        dictionary.FrequencyOf(ToLower(wordCorrection->text)) < kCommonWordFrequencyThreshold;
    // "gere" is "gerne", not "Gerd", see ExchangesMeantLetter.
    bool nameTakesMeantLetter = wordCorrection.has_value() && nameCorrection.has_value() && wordCorrection->edits == 1 &&
        wordCorrection->text.size() == lowerWord.size() + 1 && ExchangesMeantLetter(lowerWord, ToLower(nameCorrection->text));
    // Nor a completion then ("gerettet"), unless the word only adds a letter.
    if (nameTakesMeantLetter && !ToLower(wordCorrection->text).starts_with(lowerWord))
        innerLetterWins = true;
    bool nameWins = nameCorrection.has_value() && !nameTakesMeantLetter &&
        (!wordCorrection.has_value() ||
         nameCorrection->confidence > wordCorrection->confidence ||
         (nameCorrection->confidence == wordCorrection->confidence && (sameTarget || wordCandidateIsRare)));

    // Always computed (a few microseconds), the typed word itself left out:
    // whatever wins the middle, the right slot shows the best other
    // candidate.
    auto completions = SuggestCompletions(word);
    // Offered in the standard spelling too, once.
    for (Candidate &c : completions)
    {
        if (std::wstring spelling = standardSpelling(c.text); !spelling.empty())
            c.text = spelling;
        // What the word would be if typed in full: a verb form stays small,
        // though the list has it only with a capital ("ausspionieren").
        std::wstring lowerCompletion = ToLower(c.text);
        if (word == lowerWord && c.text != lowerCompletion && !dictionary.IsValidCasing(lowerCompletion) &&
            verbStaysSmall(lowerCompletion))
        {
            c.text = lowerCompletion;
        }
    }
    if (completions.size() == 2 && ToLower(completions[0].text) == ToLower(completions[1].text))
        completions.pop_back();
    if (wordCorrection)
    {
        if (std::wstring spelling = standardSpelling(wordCorrection->text); !spelling.empty())
            wordCorrection->text = spelling;
    }
    std::vector<Candidate> alternatives = completions;
    if (contraction || capitalized || nameWins)
        completions.clear();

    // A correction and a completion both on offer (the typed text isn't a
    // word - autocorrect never touches one - but starts some): they get one
    // common score, confidence plus the same frequency term autocorrect
    // ranks its own candidates by, where a completion's missing letters
    // cost kUntypedLetterCost each - less than a typo, since every letter
    // typed so far is right. "hos" stays "how" (one adjacent-key slip)
    // rather than "hospital" (5 letters missing); "wonderf" becomes
    // "wonderful" (2 missing) rather than "wonders" (one wrong letter). A
    // "correction" that only adds letters at the end is really a
    // completion, and the most frequent completion wins it: "we'" ->
    // "we're", not "we'd".
    if (wordCorrection && !completions.empty())
    {
        std::wstring corrected = ToLower(wordCorrection->text);
        bool onlyAddsLetters = corrected.size() > lowerWord.size() &&
            corrected.compare(0, lowerWord.size(), lowerWord) == 0;
        auto frequencyTerm = [&](const std::wstring &text)
        {
            return Autocorrector::kFrequencyWeight *
                std::log10(static_cast<float>((std::max)(1, FrequencyOf(ToLower(text)))));
        };
        const std::wstring &completion = completions[0].text;
        float missing = static_cast<float>(completion.size() - word.size());
        float completionScore = 1.0f - kUntypedLetterCost * missing / static_cast<float>(completion.size()) +
            frequencyTerm(completion);
        float correctionScore = wordCorrection->confidence + frequencyTerm(wordCorrection->text);
        // One letter wrong or one letter missing? A correction with the
        // typed word's letter count that fixes one likely slip - a
        // neighbouring key, two letters swapped - wins over a completion
        // that only adds one letter: "dor" is "dir", not "dort" (a phone
        // keyboard picks the word with the right number of letters). Not
        // over longer completions: Space in the middle of a longer word
        // ("beauti") still finishes it ("beautiful", not "beauty") - for
        // every completion, the typed start survived only 82% / 74% (de /
        // en) instead of 94.5% / 91.4%. Its distance is (1 - confidence) x
        // length.
        // ... and only if that word is at least as common as the completion
        // it beats: "nic" is "nice" (405,497), not "Inc" (1,983), "Zei" is
        // "Zeit", not "Zek" (91). In a survey of the 400 commonest words
        // typed short, 57 of 73 German and 136 of 153 English same-length
        // corrections went to a rarer word than the one being typed;
        // "dor" -> "dir" (554,802 against
        // "dort" 79,951) survives.
        bool sameLengthSlip = corrected.size() == lowerWord.size() && missing <= 1.0f &&
            (1.0f - wordCorrection->confidence) * static_cast<float>(lowerWord.size()) <= kSameLengthSlipCost + 0.001f &&
            FrequencyOf(corrected) >= FrequencyOf(ToLower(completion));
        // A completion too rare for so short a start (CompletionMinFrequency),
        // or far rarer than the correction, is no more than a guess: it
        // doesn't push that correction aside - "meie" is "meine" (420,280),
        // not "Meier" (204).
        int minFrequency = CompletionMinFrequency(lowerWord.size());
        int completionFrequency = FrequencyOf(ToLower(completion));
        int correctionFrequency = FrequencyOf(corrected);
        bool guessOnly = correctionFrequency >= minFrequency &&
            (completionFrequency < minFrequency ||
             (completionFrequency < kGuessMaxFrequency && lowerWord.size() <= kGuessMaxTypedLength &&
              static_cast<int64_t>(correctionFrequency) >= static_cast<int64_t>(completionFrequency) * kCorrectionOverGuessRatio));
        // One letter left out, or a longer word not finished? "Portl" is
        // "Portal", not "Portland", when the correction is as common.
        int leftOutRatio = lowerWord.size() >= kLeftOutLetterMinTyped ? kLeftOutLetterRatio : kLeftOutLetterRatioShort;
        bool leftOutLetter = wordCorrection->edits == 1 && corrected.size() == lowerWord.size() + 1 && missing >= 2.0f &&
            static_cast<int64_t>(correctionFrequency) >= static_cast<int64_t>(completionFrequency) * leftOutRatio;
        // A missing mark is no unfinished word ("pokoj" isn't "pokoju").
        bool marksMissing = _rules->MarksAreLeftOut() && RestoresMarks(lowerWord, corrected, _rules->TypedWithoutMarks());
        if (!innerLetterWins && !sameLengthSlip && !guessOnly && !leftOutLetter && !marksMissing &&
            (onlyAddsLetters || completionScore > correctionScore))
            wordCorrection.reset();
    }
    if (wordCorrection)
        completions.clear();
    // A finished word offers another word in gray only if that one isn't far
    // rarer: "dann" (429,424) offered "danny" (8,723), "mich" "michael", "tun"
    // "tunnel" - names the subtitles have in lowercase, and unrelated longer
    // words nobody typing the short one is after. "das" still offers "dass";
    // the word with an apostrophe ending always ("it" "it'll", 2.8%).
    if (isDictionaryEntry && !unfinished)
    {
        float typedFrequency = static_cast<float>(FrequencyOf(lowerWord));
        std::erase_if(completions, [&](const Candidate &c)
        {
            bool apostropheEnding = c.text.size() > word.size() && IsApostrophe(c.text[word.size()]);
            return !apostropheEnding &&
                static_cast<float>(FrequencyOf(ToLower(c.text))) < typedFrequency * kFinishedWordCompletionShare;
        });
    }

    std::wstring &middle = result.middle;
    std::wstring &right = result.right;
    bool &middleIsActive = result.middleIsActive;
    const wchar_t *&why = result.why;
    // The best completion that isn't what the middle shows.
    auto otherThan = [&](const std::wstring &shown)
    {
        std::wstring lowerShown = ToLower(shown);
        for (const Candidate &c : alternatives)
        {
            if (ToLower(c.text) != lowerShown)
                return c.text;
        }
        return std::wstring();
    };
    // Suggestions::slip of a correction.
    auto slipTo = [&](const auto &correction)
    {
        return correction.edits != 1 ? 0.0f : (1.0f - correction.confidence) *
            static_cast<float>((std::max)(lowerWord.size(), correction.text.size()));
    };
    if (contraction)
    {
        middle = *contraction;
        middleIsActive = true;
        why = sharpS ? L"sharp s" : spokenForm ? L"spoken form" : swappedLetters ? L"swapped letters" : L"contraction";
        right = otherThan(middle);
    }
    else if (capitalized)
    {
        middle = *capitalized;
        middleIsActive = true;
        why = L"casing";
        right = otherThan(middle);
    }
    else if (nameWins)
    {
        // A guess at a three-letter word (IsGuessOnShortWord) is shown for
        // a click, but Space leaves the word, and nothing else moves up in
        // its place.
        middle = Capitalize(nameCorrection->text);
        middleIsActive = !IsGuessOnShortWord(lowerWord, *nameCorrection);
        why = middleIsActive ? L"name" : L"short word";
        if (middleIsActive)
            result.slip = slipTo(*nameCorrection);
        // The losing candidate: the word correction, else a completion.
        right = wordCorrection && ToLower(wordCorrection->text) != ToLower(middle) ? wordCorrection->text : otherThan(middle);
    }
    else if (wordCorrection)
    {
        middle = wordCorrection->text;
        middleIsActive = innerLetterWins || !IsGuessOnShortWord(lowerWord, *wordCorrection);
        why = innerLetterWins ? L"inner letter" : middleIsActive ? L"correction" : L"short word";
        if (middleIsActive)
            result.slip = slipTo(*wordCorrection);
        // "dor" -> dir / dort: the lost start is one click or Ctrl away.
        right = otherThan(middle);
        // "dannd" is "dann", and "Danny" the one a click away.
        std::wstring withoutLast = WithoutStrayLetter(lowerWord, *wordCorrection, nounMeant);
        if (!withoutLast.empty())
        {
            right = middle;
            middle = withoutLast;
            why = L"stray letter";
        }
    }
    else if (!completions.empty())
    {
        // "Already complete" means the typed word, AS TYPED (casing
        // included), already exactly matches its dictionary form - not
        // just that the spelling exists. A German noun typed lowercase
        // (e.g. "haus") IS a complete, valid spelling, but its
        // canonical form is "Haus" - Space SHOULD still apply that fix,
        // the same as any other correction. Only when the typed casing
        // already matches the canonical form exactly (or the word
        // isn't a dictionary entry at all) is there truly nothing to
        // confidently fix.
        // An unfinished word ("is") isn't complete, whatever its casing; an
        // abbreviation in capitals ("MEZ") is, whatever starts with it.
        bool aWordAsTyped = (isDictionaryEntry && !unfinished && (dictionary.IsValidCasing(word) || HasInnerCapital(word))) ||
            (isDictionaryEntry && !unfinished && MatchLeadingCase(word, dictionary.CanonicalCasingOf(lowerWord)) == word);
        bool rareWordAsTyped = isRareOtherWord && completions[0].text.size() > word.size() + kRareWordMaxMissing;
        bool typedAsOften = notInLists && OccursAsOften(lowerWord, ToLower(completions[0].text), kCountRatioForCompletion);
        bool wordAlreadyComplete = aWordAsTyped || isExtraAsTyped || isCompound || isForm || isCapsAbbreviation ||
            isOtherLanguageWord || rareWordAsTyped || typedAsOften;
        // Only a common enough word for so short a start (bl -> bleiben).
        bool sureEnough = FrequencyOf(ToLower(completions[0].text)) >= CompletionMinFrequency(lowerWord.size());
        middle = completions[0].text;
        middleIsActive = !wordAlreadyComplete && sureEnough;
        right = completions.size() > 1 ? completions[1].text : L"";
        // The first reason that holds, in the order above.
        if (middleIsActive)
            why = L"completion";
        else if (aWordAsTyped)
            why = L"already a word";
        else if (isExtraAsTyped)
            why = L"listed as typed";
        else if (isCompound)
            why = L"compound";
        else if (isForm)
            why = L"word form";
        else if (isCapsAbbreviation)
            why = L"abbreviation";
        else if (isOtherLanguageWord)
            why = L"other language";
        else if (rareWordAsTyped)
            why = L"rare word";
        else if (typedAsOften)
            why = L"typed as often";
        else
        {
            why = L"too rare";
            result.whyFrequency = FrequencyOf(ToLower(completions[0].text));
            result.whyNeeded = CompletionMinFrequency(lowerWord.size());
        }
    }
    // "Peters": the name's s stays in the middle (capitalized if typed
    // small), "Peter's" is on offer on the right.
    if (nameGenitive)
    {
        middle = CharClasses::IsLower(word[0]) ? Capitalize(word) : word;
        middleIsActive = middle != word;
        why = L"name genitive";
        right = Capitalize(sStem) + L"'s";
    }

    // The preferred spelling (SetSpelling). Done last: what is offered was
    // decided by the list's counts, only its spelling changes here.
    std::wstring middleBeforeSpelling;
    if (_spellingPairs != nullptr && !nameGenitive)
    {
        auto typedPair = _spellingPairs->find(lowerWord);
        std::wstring typedTwin = typedPair == _spellingPairs->end() ? std::wstring() : typedPair->second.twin;
        // Empties what mustn't be offered: the twin of a word typed in full.
        auto respell = [&](std::wstring &text)
        {
            std::wstring lower = ToLower(text);
            if (text.empty() || lower == lowerWord)
                return;
            std::wstring twin = PreferredSpellingOf(text);
            if (lower == typedTwin || (!twin.empty() && ToLower(twin) == typedTwin))
                text.clear();
            else if (!twin.empty())
                text = std::move(twin);
        };
        std::wstring middleOffered = middle;
        bool hadRight = !right.empty();
        // A name stays as the names list has it.
        if (!nameWins)
            respell(middle);
        respell(right);
        if (middleIsActive && !middle.empty() && middle != middleOffered)
            middleBeforeSpelling = ToLower(middleOffered);
        if (middle.empty() && !middleOffered.empty())
        {
            middle = std::move(right);
            right.clear();
            middleIsActive = false;
            why = L"";
        }
        if (ToLower(right) == ToLower(middle))
            right.clear();
        // "colour" and "color" both on offer are one word now: the next
        // completion takes the free place.
        if (hadRight && right.empty() && !middle.empty())
        {
            float typedFrequency = static_cast<float>(FrequencyOf(lowerWord));
            for (const Candidate &c : _predictor.Complete(word, 8))
            {
                std::wstring next = c.text;
                respell(next);
                if (next.empty() || ToLower(next) == lowerWord || ToLower(next) == ToLower(middle) ||
                    (isDictionaryEntry && !unfinished &&
                     static_cast<float>(FrequencyOf(ToLower(c.text))) < typedFrequency * kFinishedWordCompletionShare))
                {
                    continue;
                }
                right = std::move(next);
                break;
            }
        }
    }

    // Shouting (allCapitals, above): everything on offer is too - "JEZT" ->
    // "JETZT", and the right word in capitals isn't "fixed" to "jetzt".
    if (allCapitals)
    {
        auto toUpper = [](std::wstring text)
        {
            std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return static_cast<wchar_t>(Casing::Upper(c)); });
            return text;
        };
        middle = toUpper(std::move(middle));
        right = toUpper(std::move(right));
        if (ToLower(middle) == lowerWord)
        {
            middle.clear();
            middleIsActive = false;
            why = L"";
        }
    }
    else
    {
        middle = MatchLeadingCase(word, std::move(middle));
        right = MatchLeadingCase(word, std::move(right));
    }

    // Decided before the sentence-start capital below: reverting just that
    // ("hallo" at the start of a field) is about that one place, not the
    // word.
    result.learnIfKept = middleIsActive;

    // Sentence-start capitalization, shown proactively like every other
    // correction (Space applies it, an immediate Backspace undoes it). A
    // live correction just gets its
    // first letter capitalized ("teh" -> "The"). Otherwise - nothing on
    // offer, or only a passive completion of an already-complete word
    // - the capitalized word itself becomes the live correction, and
    // that completion moves to the right slot.
    if (atSentenceStart && _capitalizesSentenceStarts && CharClasses::IsLower(word[0]) && !HasInnerCapital(middleIsActive ? middle : word))
    {
        if (middleIsActive)
        {
            middle = Capitalize(std::move(middle));
        }
        else
        {
            right = std::move(middle);
            middle = Capitalize(word);
            middleIsActive = true;
            why = L"sentence start";
        }
        right = Capitalize(std::move(right));
    }

    // "IJ" is written with both letters as capitals, in what is offered and
    // in a word typed "Ij..." that nothing else is on offer for.
    if (!allCapitals)
    {
        middle = CompleteCapital(*_rules, std::move(middle));
        right = CompleteCapital(*_rules, std::move(right));
        if (std::wstring whole = CompleteCapital(*_rules, word); whole != word && !middleIsActive && !attachedToken)
        {
            right = std::move(middle);
            middle = std::move(whole);
            middleIsActive = true;
            why = L"capitals";
        }
        if (ToLower(right) == ToLower(middle))
            right.clear();
    }

    // Punctuation right after the word applies the middle too, like on a
    // phone - a completion only on the marks that don't follow abbreviations
    // (CompletesOnPunctuation).
    // By the word before it was respelled: "centr" -> "centre" is the
    // correction "center" was, not a completion.
    std::wstring lowerMiddle = !middleBeforeSpelling.empty() && middleIsActive ? middleBeforeSpelling : ToLower(middle);
    result.middleOnlyAddsLetters = lowerMiddle.size() > lowerWord.size() && lowerMiddle.starts_with(lowerWord);

    if (typographicApostrophe)
    {
        std::replace(middle.begin(), middle.end(), L'\'', typographicApostrophe);
        std::replace(right.begin(), right.end(), L'\'', typographicApostrophe);
    }
    return result;
}

void SuggestionEngine::SetKeyboardLayout(const KeyboardLayout &keyboard)
{
    _writesSharpS = keyboard.WritesSharpS();
    _autocorrector.SetKeyboardLayout(keyboard);
    _nameCorrector.SetKeyboardLayout(keyboard);
    _learnedCorrector.SetKeyboardLayout(keyboard);
}
