#pragma once

#include "autocorrect.h"
#include "casing.h"
#include "contraction_map.h"
#include "dictionary.h"
#include "languages.h"
#include "learned_words.h"
#include "predictor.h"
#include "spelling_pairs.h"
#include "text_shortcuts.h"
#include "word_counts.h"
#include "languages/language_rules.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// What the candidate bar shows for the word right before the caret, and
// what Space does with it.
struct Suggestions
{
    // Where the current word starts in the text passed to Suggest, and the
    // word exactly as typed. word is empty when the caret isn't right after
    // a word - nothing to suggest.
    size_t wordStart = 0;
    std::wstring word;

    // middle is what Space inserts when middleIsActive (shown highlighted);
    // otherwise it's a passive, click-only suggestion like right.
    std::wstring middle;
    bool middleIsActive = false;
    std::wstring right;

    // Whether keeping the word as typed instead - a click on it, or Backspace
    // right after Space applied the middle - teaches it (LearnedWords): Space
    // would change it, and not just to a sentence-start capital.
    bool learnIfKept = false;

    // Whether the middle only adds letters at the end, so it's a completion:
    // punctuation applies one only if CompletesOnPunctuation says so.
    bool middleOnlyAddsLetters = false;

    // For the diagnostics file: the rule that put the middle there
    // ("correction", "completion", "casing", ...), or, when it's passive,
    // why Space leaves it ("already a word", "too rare", ...). Empty when
    // there's no middle. For "too rare": how common the completion is and
    // how common it has to be for so short a start.
    const wchar_t *why = L"";
    int whyFrequency = 0;
    int whyNeeded = 0;

    // How far the typed word is from the middle when that corrects a single
    // slip (Autocorrector's distance); 0 for everything else.
    float slip = 0.0f;
};

// Every decision the text service makes about a typed word - contractions,
// name/noun casing, autocorrect, completion, sentence-start capitals,
// typographic apostrophes - for one language, with no Windows/TSF
// dependency, so tests/ can check it directly instead of through real
// keystrokes. src/tip/text_service.cpp owns one per language and only does
// the TSF part: reading the text before the caret, the popup, and replacing
// the word.
class SuggestionEngine
{
public:
    SuggestionEngine();
    // The autocorrectors keep references into this object's own
    // dictionaries, so it can't be copied or moved.
    SuggestionEngine(const SuggestionEngine &) = delete;
    SuggestionEngine &operator=(const SuggestionEngine &) = delete;

    // Loads <directory><language>.txt, <language>_names.txt,
    // <language>_contractions.txt and <language>_abbreviations.txt (language
    // e.g. L"en_US"). Returns false if
    // any of them couldn't be loaded; the others are still used. Also what
    // only some languages have, <language>_counts.bin among them.
    bool Load(const std::wstring &directory, const std::wstring &language);

    // textBeforeCaret: the text right before the caret (the text service
    // passes up to 64 characters). atDocumentStart: whether that reaches
    // back to the very start of the document, so "nothing before the word"
    // means the start of the field rather than the edge of the window.
    Suggestions Suggest(std::wstring_view textBeforeCaret, bool atDocumentStart) const;

    // The physical keyboard typos are judged against (default US QWERTY) -
    // the text service passes the active Windows layout.
    void SetKeyboardLayout(const KeyboardLayout &keyboard);

    // The words the user taught (see LearnedWords), shared by both
    // languages; this language counts the ones it doesn't know already
    // (also in another casing, or as a contraction: "haus" for "Haus", "im"
    // for "I'm"), once they were kept LearnedWords::kTimesToLearn times -
    // once may have been about that one place. Learned words are left
    // alone, completed and corrected to like any other word. Call again
    // whenever they change.
    void SetLearnedWords(const LearnedWords &learned);

    // Whether a word typed small at the start of a sentence gets a capital
    // there. On by default. Off, it is treated as anywhere else: nouns,
    // names and the English "I" keep theirs.
    void SetSentenceStarts(bool capitalize) { _capitalizesSentenceStarts = capitalize; }

    // Shortcuts written out on Space ("mfg" -> "Mit freundlichen Gruessen",
    // see text_shortcuts.h): on or off, and the user's own and removed
    // ones. Off by default. This language's shipped list is loaded by Load.
    // A shortcut taken back (Backspace right after Space) and kept
    // kTimesToKeepShortcut times is left as typed from then on - fewer
    // than for a word (LearnedWords::kTimesToLearn): the user turned
    // shortcuts on, so one taken back is more likely about that one place.
    void SetShortcuts(bool on, const UserShortcuts &user);
    static constexpr int kTimesToKeepShortcut = 5;
    // The expansion Space would write for this word if shortcuts were on,
    // ignoring how often it was kept; nullptr if none.
    const std::wstring *ShortcutFor(const std::wstring &lowerWord) const;
    const std::vector<TextShortcut> &ShippedShortcuts() const { return _shippedShortcuts; }

    // The other language's word list: a word it has at least minFrequency
    // times is left as typed here too - "nice" in a German sentence isn't
    // "corrected" to "Nico". nullptr turns it off. The list must outlive this engine.
    // Set for the languages that borrow (Languages::Info::borrowsFrom):
    // German text borrows English words all the time, Spanish too,
    // English text hardly any German ones - and there German words are
    // mostly typos ("habe" for "have", "offen" for "often": English typos
    // fixed would drop 97.8% -> 95.8%). Measured: German typos fixed
    // 10,686 -> 10,682, false corrections in German text 147 -> 128.
    void SetOtherLanguage(const Dictionary *other, int minFrequency = kOtherLanguageMinFrequency);
    static constexpr int kOtherLanguageMinFrequency = 1000;

    // The word lists of the other languages the user writes, but not the
    // one borrowed from (SetOtherLanguage goes further there): a word common
    // in one of them isn't changed to a word far rarer here. The language is
    // only detected, and the first words after a switch are judged by the
    // language before it: "zeigen" is no English "teigen". The lists must
    // outlive this engine; they are the ones those languages' own engines use.
    void SetWrittenLanguages(std::vector<const Dictionary *> others) { _writtenLanguages = std::move(others); }

    // The engine of the language picked in the tray, while this one's was
    // detected: a word neither knows that is one slip from a common word
    // there and not as near to one here is corrected to that word
    // ("eigentlcih" in English text: the typist is back to German). nullptr:
    // none, as for the engine of the tray's language itself. Must outlive
    // this engine.
    void SetMainLanguage(const SuggestionEngine *main) { _mainLanguage = main; }

    // Words of a language written in between that has no engine of its own
    // (Hindi in Latin letters, hi_Latn.txt), lowercase: left as typed, whatever they
    // look like here ("aur" isn't "air"). A shortcut still wins, and a
    // sentence still starts with a capital. nullptr: none.
    using KeptWords = std::shared_ptr<const std::unordered_set<std::wstring>>;
    void SetKeptWords(KeptWords words) { _keptWords = std::move(words); }

    // Which spelling to offer where the two sides of the language differ
    // (spelling_pairs.h). Both, the default: whatever ranks first. Otherwise
    // a correction or completion that is the other side's word is offered as
    // its twin. Only what is offered changes: a word typed in full in either
    // spelling stays and is never offered its twin, and learned words and
    // shortcuts win. For engines whose language has such pairs
    // (Languages::Info::hasSpellings); nullptr: none.
    using Spelling = Languages::Spelling;
    using SpellingPairs = std::shared_ptr<const SpellingTwins>;
    void SetSpelling(Spelling spelling, SpellingPairs pairs)
    {
        _spelling = spelling;
        _spellingPairs = spelling == Spelling::Both ? nullptr : std::move(pairs);
    }

    // Whether typing this word and leaving it as it is counts toward
    // learning it from use (the text service learns it after
    // kTimesTypedToLearn), and whether a click on it teaches it even with no
    // correction on offer: letters only, at least 3 of them, and neither
    // the word list, the names nor the learned words know it in any casing.
    bool IsUnknownWord(const std::wstring &word) const;
    static constexpr int kTimesTypedToLearn = 3;

    // The punctuation that applies a correction right after a word, as
    // Space does (AppliesOnPunctuation). The period too; common
    // abbreviations are protected by the abbreviation lists, and one the
    // lists don't know ("Ziff.") is kept for good with one Backspace (it's
    // learned).
    // Also what closes something: ")" and quotes, the typographic ones too.
    // Not "/" "-" "_" "@" or "'": those stand inside paths, addresses and
    // words ("src/tip", "E-Mail", "didn't"), where nothing has ended.
    static constexpr bool IsCorrectingPunctuation(wchar_t c)
    {
        return c == L'.' || c == L',' || c == L'!' || c == L'?' || c == L';' || c == L':' || c == L')' || IsQuote(c) ||
            c == 0x060C || c == 0x061B || c == 0x061F; // the Arabic comma, semicolon and question mark
    }

    // Whether such a mark completes a word too, as Space does: "hel," ->
    // "help,". Not the period
    // and the colon: they follow abbreviations the lists may lack, "Dipl."
    // and "Bsp:" aren't "Diplom." and "Beispiel:".
    static constexpr bool CompletesOnPunctuation(wchar_t c)
    {
        return IsCorrectingPunctuation(c) && c != L'.' && c != L':';
    }

    // Whether typing this mark right after the word applies the middle.
    static bool AppliesOnPunctuation(const Suggestions &s, wchar_t mark)
    {
        // A quote after a Hebrew letter is as likely the one inside an
        // abbreviation: nothing has ended yet.
        if (IsQuote(mark) && !s.word.empty() && s.word.back() >= 0x05D0 && s.word.back() <= 0x05EA)
            return false;
        // A single letter in front of these is that letter, not a shortcut
        // for a word: "z.B.", "a) first", "B: second".
        if (s.word.size() == 1 && s.middle.size() > 1 && (mark == L'.' || mark == L':' || mark == L')' || IsQuote(mark)))
            return false;
        return s.middleIsActive && IsCorrectingPunctuation(mark) &&
            (!s.middleOnlyAddsLetters || CompletesOnPunctuation(mark));
    }

    // Whether such a mark, typed right after the space of a correction,
    // takes that space's place ("the " + "," -> "the,"). Not a quote: after
    // a space it opens something ('the "house"').
    static constexpr bool ReplacesSpaceAfterCorrection(wchar_t c)
    {
        return IsCorrectingPunctuation(c) && !IsQuote(c);
    }
    // The same in this engine's language: French writes a space before some
    // marks (LanguageRules::SpaceBeforeMark), and there it stays.
    bool TakesSpaceAfterCorrection(wchar_t c) const;

    // A double quote that can close something: straight, the German closing
    // one, the English one, and guillemets.
    static constexpr bool IsQuote(wchar_t c)
    {
        return c == L'"' || c == 0x201C || c == 0x201D || c == 0x00AB || c == 0x00BB;
    }

    const Predictor &GetPredictor() const { return _predictor; }
    const Autocorrector &GetAutocorrector() const { return _autocorrector; }
    const ContractionMap &GetContractions() const { return _contractions; }
    const Dictionary &GetLearnedWords() const { return _learned; }
    const WordCounts &GetCounts() const { return *_counts; }

private:
    std::optional<std::wstring> SuggestCapitalization(const std::wstring &word) const;
    std::optional<Autocorrector::Suggestion> SuggestCorrection(const std::wstring &word, bool nounMeant) const;
    std::vector<Candidate> SuggestCompletions(const std::wstring &word) const;
    void PreferShorterCompletion(std::vector<Candidate> &completions) const;
    int FrequencyOf(const std::wstring &lowerWord) const;
    bool LoadAbbreviations(const std::wstring &path);
    // The most frequent longer list entry starting with this word, 0 if
    // none - how much a word typed so far looks like the start of another.
    int BestCompletionFrequency(const std::wstring &lowerWord) const;
    // The most frequent list entry that is this word with one letter added
    // between two of its letters ("ih" -> "ich", "bem" -> "beim"), with its
    // frequency; empty and 0 if there is none.
    std::pair<std::wstring, int> CommonestWithInnerLetter(const std::wstring &lowerWord) const;
    // A short word one left-out letter from a very common one: that word wins
    // over a neighbouring key at the end and over a completion, when it is
    // this many times as common as either, and at least this common.
    static constexpr size_t kInnerLetterMaxTyped = 4;
    static constexpr int kInnerLetterMinFrequency = 20000;
    static constexpr int kInnerLetterRatio = 4;
    // Two typed letters say less: "ot" stays "other" (out is 4.3 times as
    // common), "ih" is "ich" (9 times "ihr").
    static constexpr int kInnerLetterRatioTwoLetters = 6;
    // Whether a correction exchanges a letter of a short word that was
    // probably meant, so that another one is missing: the first of three, or
    // one typed twice with another key in between ("beib" is "bleib", not
    // "Bein"). Not in longer words: there such a slip is common
    // ("kontingekt").
    bool ExchangesMeantLetter(const std::wstring &lowerWord, const std::wstring &lowerCorrection) const;
    // Such a correction counts this many times less, so with the ratio above
    // the word with the letter needs 20% of its frequency ("eie" is "eine",
    // not "Sie").
    static constexpr int kInnerLetterMeantShare = 20;
    // A list entry of 2-4 letters that is far more often the start of a
    // longer word than a word of its own ("is" for "ist", "au" for "auf",
    // "nich" for "nicht"): Space finishes it, as if it weren't a word.
    bool IsUnfinishedWord(const std::wstring &lowerWord, const std::wstring &word) const;
    static constexpr int kUnfinishedRatioShort = 50;  // 2-3 letters
    static constexpr int kUnfinishedRatioFour = 300;  // 4 letters ("wies" stays)
    // A word the other language uses this often ("is", "we", "do") must
    // also be common here, and the ratio higher, before it counts as
    // unfinished: "is" (6,607 in German) passes, "we" and "do" don't.
    static constexpr int kUnfinishedOtherLanguageFrequency = 100000;
    static constexpr int kUnfinishedMinOwnFrequency = 1000;
    // Whether a word of the other language is rather the start of a far
    // commoner word of this one ("wi" is "wir", not English).
    bool IsStartOfFarCommonerWord(const std::wstring &lowerWord, int otherFrequency) const;
    // All capitals, 2 to this many letters, in no list: an abbreviation
    // ("MEZ", "VPS"), left alone unless one slip from a common word ("JEZT").
    static constexpr size_t kCapsAbbreviationMaxLength = 4;
    // Capitals the counts have at least this often are an abbreviation of
    // any length, even one slip from a common word ("AGB" isn't "GAB",
    // "DSGVO" stays). A shouted typo is hardly ever in them ("DRI": 91).
    static constexpr float kCapsKnownCount = 300.0f;
    static constexpr float kCapsKnownRatio = 0.0005f;
    // Whether a correction counts as one slip from a common word, which
    // capitals the counts don't know still get.
    bool IsSlipFromCommonWord(const Autocorrector::Suggestion &correction) const;

    // A word of the other language, or one of its stems with this
    // language's ending ("switchen", "gescannt", "gemerged";
    // LanguageRules::BorrowedStemCount), that the other language's counts
    // know well enough against the correction (needs SetOtherLanguage and
    // the borrowed language's counts).
    bool IsOtherLanguageWord(const std::wstring &lowerWord, const Autocorrector::Suggestion &correction) const;
    // Against the correction's count here: a likely slip needs this share
    // ("nested" 4,467 against "Nester" 4,096; "Footer" 395 against "Folter"
    // 6,317 isn't enough - neither is "sontag" against "Sonntag"), any other
    // single change far less, two or more changes a sliver ("cmd" against
    // "come", but not "fpt" against "für").
    static constexpr float kOtherRatioForSlip = 1.0f;
    static constexpr float kOtherRatioForChange = 0.002f;
    static constexpr float kOtherMinCountForTwoChanges = 50.0f;
    static constexpr float kOtherRatioForTwoChanges = 0.001f;
    // A stem's count counts this much less than the word's own: "slide"
    // for "sliden" against "soliden" passes, "tang" for "tangen" against
    // "tanzen" doesn't.
    static constexpr float kOtherStemFactor = 5.0f;
    static constexpr float kOtherRatioForCompletion = 0.3f;

    // Two or more changes to reach a correction the counts hardly know
    // ("teamviewe" -> "Teamgeist", "turso" -> "turek"): more likely a word
    // of its own than two slips toward a rare one.
    static constexpr float kTwoChangesMinCount = 1000.0f;
    // A word of the other language's list that the counts call a word
    // ("Bots") is finished unless only this many letters are missing
    // ("Profess" is still "Professor", "Bots" isn't "Botschaft").
    static constexpr size_t kRareWordMaxMissing = 2;
    static constexpr int kTwoChangesMinFrequency = 1000;
    // A correction target the counts don't know at all needs at least this
    // frequency in the list (entries below are mostly noise: "migf").
    static constexpr int kUnseenTargetMaxFrequency = 50;
    // ... unless the typed word is this long and the correction this sure.
    static constexpr size_t kSureSlipMinLength = 9;
    static constexpr float kSureSlipMinConfidence = 0.84f;

    // How common a completion has to be for Space to apply it, by how many
    // letters were typed: the shorter the start, the more words it could
    // be, so only a very common one is a safe guess ("bl" isn't "bleiben",
    // "zb" isn't "zbigniew", "meie" isn't "Meier"). 5 letters and more: any.
    static int CompletionMinFrequency(size_t typedLength);
    // A correction this many times as common as a completion of the same
    // start wins over it, whatever the scores say ("meie": "meine", not "Meier").
    // Only against a rare completion: "mitt" still becomes "mitten", not
    // "mit".
    static constexpr int kCorrectionOverGuessRatio = 100;
    static constexpr int kGuessMaxFrequency = 1000;
    // ... and a short start: from 5 letters on the completion is specific
    // enough ("Gutacht" is "Gutachten", not "gemacht").
    static constexpr size_t kGuessMaxTypedLength = 4;

    // A name the lists know ("Peter": the names list, or capitalized only
    // in both languages' lists).
    bool IsName(const std::wstring &lowerWord) const;

    // A word of the other language that this one has only capitalized, far
    // more rarely ("No" 3,720 here, "no" 4.4 million in English): typed
    // small it's that word, not this one's capital.
    static constexpr int kOtherLanguageCasingRatio = 1000;
    // Whether the counts have this word at least ratio times as often as the
    // other one.
    bool OccursAsOften(const std::wstring &lowerWord, const std::wstring &lowerOther, float ratio) const;
    // Whether a word the list lacks is meant rather than this correction of
    // it: a real word's count against how easily a typo makes it.
    bool IsRareWord(const std::wstring &lowerWord, const Autocorrector::Suggestion &correction, float firstSlipRatio) const;
    // Whether a correction only guesses at a word of kShortWordLength
    // letters: one letter exchanged for another says little there, since
    // nearly every such string is one key from some word ("env" isn't
    // "eng", "rst" isn't "Rat"), and two changes say nothing. Believed for
    // a key next to the right one (up to what that costs in front,
    // autocorrect.cpp), toward a word at least this common ("unf" is
    // "und"). A guess is shown, but Space leaves the word as typed.
    bool IsGuessOnShortWord(const std::wstring &lowerWord, const Autocorrector::Suggestion &correction) const;
    static constexpr size_t kShortWordLength = 3;
    static constexpr int kShortWordMinFrequency = 20000;
    static constexpr float kFirstSlipCost = 0.5f;
    // The typed word without its last letter, when that is what was meant
    // and not the correction: one letter too many at the end is often the
    // next word's first letter, typed before the Space ("dannd as").
    // Dropping a letter costs the autocorrector more than any other change,
    // so a word with another letter in that place always won, however rare
    // and however far the key: "dannd" was "danny", "sichd" "Sicht",
    // "gleichi" "gleiche". Only against a correction that exchanges one
    // letter, and only for a word at least kStrayLetterRatio times as common
    // as the correction ("sagek" stays "sagen"); against a neighbouring key,
    // a likely slip itself, see kStrayNeighbourLetterRatio. Empty otherwise. Asked once the
    // correction has won, so whether the word is changed at all is decided
    // as before.
    std::wstring WithoutStrayLetter(const std::wstring &lowerWord, const Autocorrector::Suggestion &correction, bool nounMeant) const;
    static constexpr int kStrayLetterRatio = 2;
    // Against a neighbouring key in that place ("iche" is "ich", not
    // "Ichs"): a slip to it is likely too, so only for a word this many
    // times as common.
    static constexpr int kStrayNeighbourLetterRatio = 100;
    // Whether a word of the other language is rather two swapped letters of
    // a far commoner word of this one.
    bool IsSwapOfFarCommonerWord(const std::wstring &lowerWord) const;
    // The highest frequency of a word in this list with the same letters
    // but for accents ("ni\u00f1o" for "nino"), 0 for none.
    int AccentTwinFrequency(const std::wstring &lowerWord) const;
    static constexpr int kSwapFrequencyRatio = 10;
    // How many times as common a word of the other language has to be there as
    // the word here that it is with its accents, to be meant.
    static constexpr int kAccentTwinRatio = 10;
    // A word that the list has only with a capital, and rarely:
    // two swapped letters of a word this many times as common, when there
    // is one ("genua" is "genau", "mienen" is "meinen"); "" else. The typed
    // word is a real one here, so the bar is far higher than for a word of
    // another language: "lied" stays "Lied" against "leid" (18 times).
    std::wstring SwapOfRareCapitalWord(const std::wstring &lowerWord) const;
    static constexpr int kSwapOfOwnWordRatio = 100;
    // ... and, by the counts, this many times as common too: the list
    // underrates nouns of written text ("genre" stays "Genre", not "gerne";
    // "eliten", "elbe" keep their capital).
    static constexpr int kSwapOfOwnWordCountRatio = 5;
    // The twin to offer instead of offered, in its casing; empty if offered
    // stays. Needs _spellingPairs.
    std::wstring PreferredSpellingOf(const std::wstring &offered) const;
    // Suggest for a word written onto an elided one ("l'amcio"): what
    // follows the apostrophe is a word of its own (LanguageRules::
    // ElidedLength), the elided one is put back in front. nullopt if the
    // word is none such.
    std::optional<Suggestions> SuggestElided(std::wstring_view textBeforeCaret, size_t wordStart, bool atDocumentStart) const;
    // Suggest by this language alone, and what the main language makes of
    // the word instead (SetMainLanguage), nullopt if this one's stands.
    Suggestions SuggestHere(std::wstring_view textBeforeCaret, bool atDocumentStart) const;
    std::optional<Suggestions> MainLanguageCorrection(const Suggestions &here, std::wstring_view textBeforeCaret,
        bool atDocumentStart) const;
    double ShareOf(const std::wstring &lowerWord) const;
    // For MainLanguageCorrection. Shorter words are near to something in
    // any language.
    static constexpr size_t kMainLanguageMinLength = 4;
    // One slip of any kind; an easy one (neighbouring key, swapped or
    // doubled letter); and by how much one has to be nearer than another.
    static constexpr float kMainLanguageMaxSlip = 1.001f;
    static constexpr float kMainLanguageEasySlip = 0.81f;
    static constexpr float kMainLanguageNearer = 0.31f;
    // Shares of all words: what the main language's word needs, and from
    // where a word of this language is common enough to be meant.
    static constexpr double kMainLanguageMinShare = 5e-6;
    static constexpr double kMainLanguageCommonShare = 1e-5;
    // How much more common there the word has to be when both are as near.
    static constexpr double kMainLanguageRatio = 30.0;
    // The typed word itself, counted here at this part of the correction's
    // count there, is a word its list lacks.
    static constexpr float kMainLanguageCountRatio = 0.01f;
    // Suggest for the word exactly as passed (Suggest first undoes Shift
    // held a letter too long).
    // A change to a word of another written language is taken back here
    // (IsWrittenLanguageWord): decided again, with the word left as typed.
    Suggestions SuggestAsTyped(std::wstring_view textBeforeCaret, bool atDocumentStart) const;
    Suggestions Decide(std::wstring_view textBeforeCaret, bool atDocumentStart, bool leaveAsTyped) const;
    // Whether the typed word is rather a word of another written language
    // than what Space would make of it here: common there, and at least
    // kWrittenLanguageRatio as common as the other is here. Shares of the
    // lists' totals: the lists differ in size. An accent settles it: no slip
    // of a word without one puts it there ("m\u00fcde" is no "made").
    // Measured: a ratio of 3 still changes common words of the other language
    // ("unser" to "under"); 0.1 leaves real slips uncorrected ("habe" for
    // "have", "ihm" for "him").
    bool IsWrittenLanguageWord(const Suggestions &suggestions) const;
    static constexpr double kWrittenLanguageMinShare = 2e-6;
    static constexpr double kWrittenLanguageRatio = 1.0;
    // ... and when no easy slip leads from one to the other.
    static constexpr double kWrittenLanguageRatioForChange = 0.1;
    // "COndition" -> "Condition": two capitals in front of small letters,
    // the second one Shift held too long. Empty when the capitals are
    // meant (a casing a list knows, an abbreviation's plural or ending) or
    // the word has some other shape.
    std::optional<std::wstring> ShiftHeldTooLong(const std::wstring &typed) const;
    static constexpr size_t kMinCountedLength = 4;
    static constexpr float kCountRatioForSlip = 0.1f;
    static constexpr float kCountRatioForChange = 0.002f;
    // A neighbouring key in the first letter ("bogel", "Vogel"), between
    // the two. Typed with a capital in the middle of a sentence it may be a
    // name: then only against a far commoner noun, and against any other
    // word as if no slip ("Jing" isn't "king").
    static constexpr float kCountRatioForFirstSlip = 0.05f;
    static constexpr float kCountRatioForFirstSlipCapital = 0.005f;
    // Two edits or more away from the correction: any word the counts know
    // at all is meant.
    static constexpr float kCountRatioForTwoChanges = 0.0f;
    static constexpr float kCountRatioForCompletion = 0.3f;
    // Two completions about as common: the one adding fewer letters comes
    // first ("vie" -> "viel", not "vielleicht"; SuggestCompletions).
    static constexpr float kShorterCompletionRatio = 0.6f;
    // A word already finished offers a completion only this common relative
    // to it ("dann" not "danny"; Suggest).
    static constexpr float kFinishedWordCompletionShare = 0.03f;
    // "vLT", "hALLO": Caps Lock on, Shift for the first letter (Suggest).
    static constexpr size_t kCapsLockSlipMinLength = 3;
    // A word built from words or a regular form (LanguageRules) one slip
    // from a list word is that word's typo instead, up to this distance.
    static constexpr float kCompoundMaxSlip = 1.01f;

    // See SetShortcuts. _shortcuts: the shipped list minus the removed
    // ones, plus the user's own (which win), by lowercase typed form.
    // _keptShortcuts: words kept at least kTimesToKeepShortcut times.
    std::vector<TextShortcut> _shippedShortcuts;
    std::unordered_map<std::wstring, std::wstring> _shortcuts;
    std::unordered_set<std::wstring> _keptShortcuts;
    bool _shortcutsOn = false;

    Predictor _predictor;
    Autocorrector _autocorrector; // wraps _predictor's dictionary; must be declared after it
    Dictionary _names;
    Autocorrector _nameCorrector; // wraps _names; must be declared after it
    ContractionMap _contractions;
    Dictionary _learned;
    Autocorrector _learnedCorrector; // wraps _learned; must be declared after it
    // Common abbreviations, lowercase, without the period - left as typed.
    std::unordered_set<std::wstring> _abbreviations;
    // What this language does differently (languages/language_rules.h);
    // none until Load.
    bool _dottedI = false; // Languages::Info::dottedI
    bool _writesSharpS = true; // KeyboardLayout::WritesSharpS
    // A letter without its mark, the dots included for a language typed
    // without them (LanguageRules::TypedWithoutMarks).
    wchar_t (*_plain)(wchar_t) = &Casing::Base;
    std::unique_ptr<LanguageRules> _rules = std::make_unique<LanguageRules>();
    // Optional, see WordCounts; shared with every engine of the process that
    // loads the same file (WordCounts::Shared).
    std::shared_ptr<const WordCounts> _counts;
    // The borrowed language's counts, see IsOtherLanguageWord.
    std::shared_ptr<const WordCounts> _otherCounts;
    const Dictionary *_otherLanguage = nullptr;
    std::vector<const Dictionary *> _writtenLanguages; // SetWrittenLanguages
    const SuggestionEngine *_mainLanguage = nullptr;   // SetMainLanguage
    int _otherLanguageMinFrequency = kOtherLanguageMinFrequency;
    KeptWords _keptWords;
    bool _capitalizesSentenceStarts = true;
    // See SetSpelling. _taughtWords: every learned word, lowercase, also
    // those the list has (which _learned leaves out).
    Spelling _spelling = Spelling::Both;
    SpellingPairs _spellingPairs;
    std::unordered_set<std::wstring> _taughtWords;
};

// Where the word right before the end of text starts: letters and digits,
// plus apostrophes (plain or typographic) that follow one ("don't", "didn'"
// while still typing). An apostrophe in front of a word is an opening quote
// ('hello), not part of it. Returns text.size() if there's no word.
size_t FindWordStart(std::wstring_view text);
