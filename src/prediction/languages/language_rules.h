#pragma once

#include "../dictionary.h"
#include "../languages.h"
#include "../word_counts.h"

#include <cstddef>
#include <memory>
#include <string>

// What a language does differently from the rest, asked by SuggestionEngine
// through this one interface; the engine itself never checks which language
// it is. Each language with rules of its own has a module in this folder
// (german.cpp, spanish.cpp); the defaults here mean "no such rule", which is
// all English needs. Shared by every language and so not here: the
// autocorrect cost model, keyboards, casing and accents, names,
// abbreviations, contractions, learned words, shortcuts, borrowed words
// (Languages::Info::borrowsFrom).
//
// Rules read the language's own word list and counts, given when they're
// made, and may load data files of their own (<code>_<kind>.txt).

// A regular form of a word the list has. stem: how much of the word is
// shared with its other forms, 0 if it isn't one; noun: it's a noun, so it
// gets a capital; certain: regular for sure, so not even a slip to another
// word beats it.
struct WordForm
{
    size_t stem = 0;
    bool noun = false;
    bool certain = false;
};

class LanguageRules
{
public:
    virtual ~LanguageRules() = default;

    // The rules' own data files, next to the word list.
    virtual void Load(const std::wstring &directory, const std::wstring &code)
    {
        (void)directory;
        (void)code;
    }

    // A word the list lacks that is a regular form of one it has: German
    // "Lotion" from "Lotionen", "interagiere" from "interagieren".
    virtual WordForm FormOf(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return {};
    }
    // A word built from words of the list: German "Gruppenchat".
    virtual bool IsCompound(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return false;
    }
    // A word the language may well have built from words of the list,
    // though neither the list nor a rule above vouches for it: German
    // "rausgemacht" (a verb prefix on a participle; the list has no
    // "rausmachen"), "Zahlart". Too loose to call the word right, enough to
    // doubt a correction that needs more than one slip.
    virtual bool CouldBeBuilt(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return false;
    }
    // A short word written onto the next one with an apostrophe (Italian
    // "l'amico", "c'\u00e8"): how many characters of lowerWord it takes,
    // apostrophe included, 0 if it starts with none. lowerWord has plain
    // apostrophes. The engine checks and corrects what follows as a word of
    // its own.
    virtual size_t ElidedLength(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return 0;
    }
    // Whether the language writes a space before this mark ("vraiment ?").
    virtual bool SpaceBeforeMark(wchar_t mark) const
    {
        (void)mark;
        return false;
    }
    // A word written with an apostrophe in front of it, on its own (Dutch
    // "'s morgens", "'t", "'n"): it is left as typed, and after one at the
    // start of a sentence the next word starts the sentence.
    virtual bool IsLeadingClitic(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return false;
    }
    // How many letters at the start of this word are written as capitals
    // where it gets a capital: Dutch "ij" is one letter and gets two ("IJs").
    virtual size_t CapitalLetters(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return 1;
    }
    // Whether people often type without the language's marks at all (Polish
    // without AltGr): a word that only lacks them is typed that way, however
    // many are missing and however rare the plain spelling looks.
    virtual bool MarksAreLeftOut() const { return false; }
    // A word left as typed by the way it is written: in Greek one all in
    // capitals (written without accents, so there is nothing to restore) or
    // with the older polytonic accents.
    virtual bool StaysAsTyped(const std::wstring &word, bool allCapitals) const
    {
        (void)word;
        (void)allCapitals;
        return false;
    }
    // Whether nouns are written with a capital, so that a capital typed
    // mid-sentence says the word is meant as one (or as a name).
    virtual bool CapitalizesNouns() const { return false; }
    // Whether the rules can make this word from words of the list, be it in
    // the list itself or not: a regular form, a compound. Tells a rare real
    // entry of the list from its noise.
    virtual bool IsDerived(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return false;
    }
    // A rare word whose ending makes it a noun, so it gets a capital:
    // German "-ung", "-heit".
    virtual bool IsNounByEnding(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return false;
    }
    // Whether the language has a spoken 's at all (German "wenn's"; a
    // name's genitive "Peters" then keeps its s too).
    virtual bool HasSpokenS() const { return false; }
    // Whether a spoken 's can hang on this word: "wenn's", "macht's",
    // "trag's", "weil's" - not on a noun, not on a word before nouns.
    // `other`: the language this one borrows from, when the word was typed
    // without the apostrophe and may be its plural ("bots"); else null.
    virtual bool TakesSpokenS(const std::wstring &lowerStem, const Dictionary *other) const
    {
        (void)lowerStem;
        (void)other;
        return false;
    }
    // A word that goes before nouns ("aus", "beim"): a word the list has
    // both small and capitalized right after it is the noun.
    virtual bool IsNounMarker(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return false;
    }
    // A word typed small right after a subject ("ich", "du", "er") that is
    // the regular verb form for it: German "ich buche", "er bucht" are the
    // verb, not the nouns "Buche", "Bucht" the list has.
    virtual bool IsVerbAfterSubject(const std::wstring &lowerBefore, const std::wstring &lowerWord) const
    {
        (void)lowerBefore;
        (void)lowerWord;
        return false;
    }
    // Whether a word the list has only with a capital could as well be a
    // verb form by its shape (an infinitive, a participle, either after a
    // verb prefix): German "durchstreichen", "durchgestrichen", "rauchen".
    // Without knowing whether a noun or a verb is meant, the casing typed
    // decides for such a word.
    virtual bool CouldBeVerbForm(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return false;
    }
    // Whether a short list entry far more often the start of a longer word
    // than a word of its own is finished on Space as if it weren't a word:
    // German "is" for "ist", "au" for "auf". Not where short fragments are
    // words people mean ("ha", "ma", "yo" in English).
    virtual bool FinishesShortWords() const { return false; }
    // Whether lowercase letters right after two capitals make a word of an
    // abbreviation and an ending of this language, so the capitals are
    // meant: German "ITler", "PCler". Otherwise two capitals in front of
    // small letters are Shift held a letter too long ("COndition").
    virtual bool IsEndingAfterAbbreviation(const std::wstring &lowerRest) const
    {
        (void)lowerRest;
        return false;
    }
    // The right spelling of a word typed with letters that stand in for one
    // the keyboard may lack, empty if it's fine: German "gross", with ss
    // for the sharp s. Lowercase; capitalized: typed with a capital, so
    // it may be a name.
    virtual std::wstring StandardSpellingOf(const std::wstring &lowerWord, bool capitalized) const
    {
        (void)lowerWord;
        (void)capitalized;
        return {};
    }
    // Whether letters with marks of their own (Swedish a ring, a and o
    // umlaut) are typed without them often enough, on a keyboard without
    // their keys, that leaving them out is as cheap a slip as an accent, and
    // StandardSpellingOf beats a word of the borrowed language.
    virtual bool TypedWithoutMarks() const { return false; }
    // The written form of a spoken one the list also has: German "gehn" is
    // "gehen". Lowercase, empty if there is none.
    virtual std::wstring WrittenFormOf(const std::wstring &lowerWord) const
    {
        (void)lowerWord;
        return {};
    }
    // A borrowed word with this language's ending: the best count the
    // borrowed language has for a stem of the word (German "switch-en",
    // "ge-merged"), 0 if the language doesn't put its endings on borrowed
    // stems.
    virtual float BorrowedStemCount(const std::wstring &lowerWord, const Dictionary &other, const WordCounts &otherCounts) const
    {
        (void)lowerWord;
        (void)other;
        (void)otherCounts;
        return 0.0f;
    }
};

// The rules of a language, reading its own list and counts (both must
// outlive them).
std::unique_ptr<LanguageRules> MakeLanguageRules(Languages::Language language, const Dictionary &words,
    std::shared_ptr<const WordCounts> counts);
