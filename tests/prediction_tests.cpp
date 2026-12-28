// Unit tests for src/prediction - no TSF, no keystrokes, about a second to
// run. scripts\build.ps1 runs them after every build. Two parts:
//
// 1. tests/suggestion_cases.txt: one line per "type this, press Space, get
//    that" case, run through SuggestionEngine - the same code the text
//    service runs on every keystroke. Every behavior or bug fix worth
//    keeping gets a line there.
// 2. Checks on the word lists themselves that don't fit that shape (data
//    that was removed must stay gone, frequency relationships).
//
// Everything here builds and runs on Linux too; the checks of the Windows
// helpers the text service and the tray use are in windows_checks.cpp.
//
// Exit code: the number of failures, 0 if everything passed.
#include "test_support.h"
#include "bar_checks.h"
#include "typing_checks.h"

#include "../src/prediction/casing.h"
#include "../src/prediction/char_classes.h"
#include "../src/prediction/file_path.h"
#include "../src/prediction/language_detector.h"
#include "../src/prediction/list_search.h"
#include "../src/prediction/suggestion_engine.h"
#include "../src/prediction/utf8.h"
#include "../src/prediction/word_counts.h"
#include "../src/prediction/word_set.h"
#ifdef _WIN32
#include "windows_checks.h"
#endif

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace
{
    // A number from the command line or the environment, 0 if it isn't one.
    int ToInt(const std::wstring &text)
    {
        return static_cast<int>(std::wcstol(text.c_str(), nullptr, 10));
    }

    double ToFloat(const std::wstring &text)
    {
        return std::wcstod(text.c_str(), nullptr);
    }

    // What the text is after pressing Space: the word replaced by the
    // middle suggestion if Space applies it, then the space itself.
    std::wstring AfterSpace(const std::wstring &text, const Suggestions &s)
    {
        if (s.word.empty())
            return text + L" ";
        return text.substr(0, s.wordStart) + (s.middleIsActive ? s.middle : s.word) + L" ";
    }

    // The Spanish engine, for the audits' keyboard (AuditKeyboard).
    const SuggestionEngine *g_spanishEngine = nullptr;

    // The keyboard the audits type on: German QWERTZ, Spanish for Spanish.
    KeyboardLayout AuditKeyboard(const SuggestionEngine &engine);

    void RunCaseFile(const std::string &path, std::array<SuggestionEngine, Languages::kCount> &engines)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
        {
            Check(L"can't open " + Utf8ToWide(path), false);
            return;
        }

        std::string rawLine;
        int lineNumber = 0;
        while (std::getline(file, rawLine))
        {
            ++lineNumber;
            if (!rawLine.empty() && rawLine.back() == '\r')
                rawLine.pop_back();
            if (lineNumber == 1 && rawLine.rfind("\xEF\xBB\xBF", 0) == 0)
                rawLine.erase(0, 3); // UTF-8 BOM
            std::wstring line = Utf8ToWide(rawLine);
            if (line.empty() || line[0] == L'#')
                continue;

            std::wstring where = L"suggestion_cases.txt:" + std::to_wstring(lineNumber) + L": ";
            auto fields = Split(line, L" | ");
            // A short code from languages.h ("en", "de", "es"), or with the
            // keyboard: "de/qwertz", "de/swiss", "es/es" (default: US QWERTY).
            std::optional<Languages::Language> language = fields.empty() ? std::nullopt
                : Languages::FromShortCode(fields[0].substr(0, fields[0].find(L'/')));
            std::wstring keyboard = fields.empty() || fields[0].find(L'/') == std::wstring::npos
                ? L"qwerty" : fields[0].substr(fields[0].find(L'/') + 1);
            if (fields.size() < 3 || fields.size() > 4 || !language ||
                (keyboard != L"qwerty" && keyboard != L"qwertz" && keyboard != L"es" && keyboard != L"swiss"))
            {
                Check(where + L"malformed line", false);
                continue;
            }

            SuggestionEngine &engine = engines[static_cast<int>(*language)];
            engine.SetKeyboardLayout(KeyboardNamed(keyboard));
            std::wstring typed = Unescape(fields[1]);
            std::wstring expected = Unescape(fields[2]) + L" ";
            Suggestions s = engine.Suggest(typed, true);

            std::wstring actual = AfterSpace(typed, s);
            Check(where + L"[" + fields[0] + L"] \"" + typed + L"\" + Space -> \"" + actual +
                L"\", expected \"" + expected + L"\"", actual == expected);

            if (fields.size() == 4)
            {
                // "middle / right", "-" for an empty slot.
                auto bar = Split(fields[3], L" / ");
                if (bar.size() != 2)
                {
                    Check(where + L"malformed bar column", false);
                    continue;
                }
                std::wstring middle = bar[0] == L"-" ? L"" : bar[0];
                std::wstring right = bar[1] == L"-" ? L"" : bar[1];
                Check(where + L"[" + fields[0] + L"] \"" + typed + L"\" shows \"" + s.middle + L" / " + s.right +
                    L"\", expected \"" + middle + L" / " + right + L"\"", s.middle == middle && s.right == right);
            }
        }
        for (SuggestionEngine &engine : engines)
            engine.SetKeyboardLayout(KeyboardLayout::Qwerty());
    }

    bool CompletionsContain(const Predictor &p, const wchar_t *prefix, const wchar_t *expected)
    {
        for (const auto &c : p.Complete(prefix, 2))
        {
            if (c.text == expected)
                return true;
        }
        return false;
    }

    bool TopCompletionIs(const Predictor &p, const wchar_t *prefix, const wchar_t *expected)
    {
        auto results = p.Complete(prefix, 1);
        return !results.empty() && results[0].text == expected;
    }

    void RunWordListChecks(const SuggestionEngine &english, const SuggestionEngine &german)
    {
        const Predictor &en = english.GetPredictor();
        const Predictor &de = german.GetPredictor();
        const Dictionary &enWords = en.GetDictionary();
        const Dictionary &deWords = de.GetDictionary();

        // Dictionary cleanup: subtitle-corpus noise that was removed must stay
        // gone. OCR noise ("I" read as "l" and vice versa) is NOT autocorrected to the real
        // word: Autocorrector only considers candidates with the same first
        // letter, and l-for-I is a scanning error, not a typing one.
        Check(L"de: \"lch\" is no longer a word", !deWords.Contains(L"lch"));
        Check(L"de: the OCR \"lh...\" words (lhr, lhre, lhnen, lhren, lhrem, lhrer) stay gone",
            !deWords.Contains(L"lhr") && !deWords.Contains(L"lhre") && !deWords.Contains(L"lhnen") &&
            !deWords.Contains(L"lhren") && !deWords.Contains(L"lhrem") && !deWords.Contains(L"lhrer"));
        Check(L"de: real words with the same shapes kept (los, ios)", deWords.Contains(L"los") && deWords.Contains(L"ios"));
        Check(L"en: \"lt\" is no longer a word", !enWords.Contains(L"lt"));
        Check(L"en: \"iike\" is no longer a word", !enWords.Contains(L"iike"));
        Check(L"en: \"ian\" (a name) kept", enWords.Contains(L"ian"));
        Check(L"en: \"th\" is no longer a word", !enWords.Contains(L"th"));
        Check(L"en: \"ty\" is still a word (chat slang, kept on purpose)", enWords.Contains(L"ty"));

        // Contractions.
        Check(L"en: \"didn\" is no longer a word, \"didn't\" is", !enWords.Contains(L"didn") && enWords.Contains(L"didn't"));
        Check(L"en: \"did\" suggests \"didn't\"", CompletionsContain(en, L"did", L"didn't"));
        Check(L"en: \"do\" suggests \"don't\"", CompletionsContain(en, L"do", L"don't"));
        Check(L"en: \"can\" suggests \"can't\"", CompletionsContain(en, L"can", L"can't"));
        Check(L"en: \"won\" suggests \"won't\"", CompletionsContain(en, L"won", L"won't"));
        Check(L"en: \"don\", \"haven\", \"won\", \"can\" kept",
            enWords.Contains(L"don") && enWords.Contains(L"haven") && enWords.Contains(L"won") && enWords.Contains(L"can"));
        // At or above the name-capitalization threshold in
        // suggestion_engine.cpp (20000), so "don" + Space is left alone.
        Check(L"en: \"don\" frequency >= 20000", enWords.FrequencyOf(L"don") >= 20000);
        Check(L"en: \"it\" suggests \"it's\"", CompletionsContain(en, L"it", L"it's"));
        Check(L"en: \"let\" suggests \"let's\"", CompletionsContain(en, L"let", L"let's"));
        // Not after just "i": "it", "is", "in" are all more frequent.
        Check(L"en: \"i'\" completes to \"I'm\"", TopCompletionIs(en, L"i'", L"I'm"));
        Check(L"en: \"we'\" completes to \"we're\"", TopCompletionIs(en, L"we'", L"we're"));
        Check(L"en: \"we\", \"it\", \"i\" still complete to themselves first (\"i\" as \"I\")",
            TopCompletionIs(en, L"we", L"we") && TopCompletionIs(en, L"it", L"it") && TopCompletionIs(en, L"i", L"I"));
        const ContractionMap &contractions = english.GetContractions();
        Check(L"en: real words \"don\", \"its\", \"lets\", \"well\", \"shed\" aren't contractions",
            !contractions.Lookup(L"don") && !contractions.Lookup(L"its") && !contractions.Lookup(L"lets") &&
            !contractions.Lookup(L"well") && !contractions.Lookup(L"shed"));

        // A contraction typed correctly is never "corrected" to the
        // apostrophe-less word, even one the dictionary doesn't have.
        for (const wchar_t *typed : { L"didn't", L"can't", L"it's", L"we're", L"he'll", L"she'd", L"y'all", L"o'clock", L"ma'am" })
        {
            auto result = english.GetAutocorrector().Suggest(typed);
            Check(std::wstring(L"en: autocorrect leaves \"") + typed + L"\" alone" +
                (result ? L" (got \"" + result->text + L"\")" : L""),
                !result || result->text.find(L'\'') != std::wstring::npos);
        }
        for (const wchar_t *typed : { L"geht's", L"gibt's", L"war's", L"macht's", L"hab's" })
        {
            auto result = german.GetAutocorrector().Suggest(typed);
            Check(std::wstring(L"de: autocorrect leaves \"") + typed + L"\" alone" +
                (result ? L" (got \"" + result->text + L"\")" : L""),
                !result || result->text.find(L'\'') != std::wstring::npos);
        }
    }
}

namespace
{
    // Learned words: what keeping
    // a word teaches, and what that changes. Each check sets its own learned
    // words; both engines are back to none at the end, so the case file
    // isn't affected.
    // Shortcuts written out on Space (text_shortcuts.h): off by default,
    // the shipped list and the user's own once on, left as typed after
    // being kept kTimesToKeepShortcut times.
    void RunShortcutChecks(SuggestionEngine &english, SuggestionEngine &german, const std::wstring &dictionaryDir)
    {
        // No shipped shortcut is two swapped letters away from a word or an
        // abbreviation of its language: typed fast, that word would be
        // written out as a greeting ("vgl" -> "vlg", "tab" -> "atb").
        for (auto [engine, language] : { std::pair{ &german, L"de_DE" }, std::pair{ &english, L"en_US" } })
        {
            std::unordered_set<std::wstring> abbreviations;
            std::ifstream file(FilePath(dictionaryDir + language + L"_abbreviations.txt"), std::ios::binary);
            for (std::string line; std::getline(file, line);)
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                abbreviations.insert(Utf8ToWide(line));
            }
            const Dictionary &words = engine->GetPredictor().GetDictionary();
            for (const TextShortcut &shortcut : engine->ShippedShortcuts())
            {
                std::wstring clash;
                for (size_t i = 0; i + 1 < shortcut.typed.size() && clash.empty(); ++i)
                {
                    std::wstring swapped = shortcut.typed;
                    std::swap(swapped[i], swapped[i + 1]);
                    if (swapped != shortcut.typed && (words.Contains(swapped) || abbreviations.contains(swapped)))
                        clash = swapped;
                }
                Check(std::wstring(L"shortcuts: shipped \"") + shortcut.typed + L"\" isn't a swap of \"" + clash + L"\"",
                    clash.empty());
            }
        }

        auto space = [](SuggestionEngine &engine, const std::wstring &typed)
        {
            std::wstring after = AfterSpace(typed, engine.Suggest(typed, true));
            after.pop_back(); // the space itself
            return after;
        };
        const std::wstring greeting = L"Mit freundlichen Gr\x00FC\x00DF" L"en";
        UserShortcuts none;
        Check(L"shortcuts: off by default, \"1 mfg\" stays", space(german, L"1 mfg") == L"1 mfg");

        german.SetShortcuts(true, none);
        english.SetShortcuts(true, none);
        Check(L"shortcuts: \"1 mfg\" -> " + greeting, space(german, L"1 mfg") == L"1 " + greeting);
        Check(L"shortcuts: \"1 MFG\" -> " + greeting + L" (not shouted)", space(german, L"1 MFG") == L"1 " + greeting);
        Check(L"shortcuts: \"1 sgdh\" -> Sehr geehrte Damen und Herren", space(german, L"1 sgdh") == L"1 Sehr geehrte Damen und Herren");
        Check(L"shortcuts: \"1 mfg\" is active, learnIfKept, why shortcut",
            german.Suggest(L"1 mfg", true).middleIsActive && german.Suggest(L"1 mfg", true).learnIfKept &&
            std::wstring(german.Suggest(L"1 mfg", true).why) == L"shortcut");
        Check(L"shortcuts: German list only in German, not \"1 mfg\" in English", space(english, L"1 mfg") != L"1 " + greeting);
        Check(L"shortcuts: \"brgds\" at the start -> Best regards", space(english, L"brgds") == L"Best regards");
        Check(L"shortcuts: not inside an address, \"x.mfg\"", space(german, L"1 x.mfg") == L"1 x.mfg");
        Check(L"shortcuts: \"mfgx\" isn't one", space(german, L"1 mfgx") != L"1 " + greeting);

        UserShortcuts user;
        Check(L"shortcuts: own \"adr\" accepted", user.Set(L"Adr", L"Musterstra\x00DF" L"e 1, 12345 Musterstadt"));
        Check(L"shortcuts: own \"mail\" accepted", user.Set(L"mail", L"name@example.com"));
        Check(L"shortcuts: \"a1\" refused (digit)", !user.Set(L"a1", L"x"));
        Check(L"shortcuts: \"x\" refused (one letter)", !user.Set(L"x", L"y"));
        Check(L"shortcuts: an empty expansion refused", !user.Set(L"leer", L"  "));
        user.Remove(L"mfg", true);
        german.SetShortcuts(true, user);
        english.SetShortcuts(true, user);
        Check(L"shortcuts: own in German", space(german, L"1 adr") == L"1 Musterstra\x00DF" L"e 1, 12345 Musterstadt");
        Check(L"shortcuts: own in English too", space(english, L"1 adr") == L"1 Musterstra\x00DF" L"e 1, 12345 Musterstadt");
        Check(L"shortcuts: an address at the start keeps its small letter", space(german, L"mail") == L"name@example.com");
        Check(L"shortcuts: removed \"mfg\" stays", space(german, L"1 mfg") == L"1 mfg");
        Check(L"shortcuts: \"lg\" still there", space(german, L"1 lg") == L"1 Liebe Gr\x00FC\x00DF" L"e");

        UserShortcuts reread;
        reread.Parse(user.Serialize());
        Check(L"shortcuts: the user's file reads back the same", reread.Serialize() == user.Serialize() &&
            reread.own.size() == 2 && reread.removed.size() == 1);

        // Taken back and kept: still written out four times, left as typed
        // from the fifth.
        LearnedWords learned;
        for (int i = 0; i < SuggestionEngine::kTimesToKeepShortcut - 1; ++i)
            learned.Add(L"lg");
        german.SetLearnedWords(learned);
        Check(L"shortcuts: \"lg\" kept 4 times still written out", space(german, L"1 lg") == L"1 Liebe Gr\x00FC\x00DF" L"e");
        learned.Add(L"LG");
        german.SetLearnedWords(learned);
        Check(L"shortcuts: \"lg\" kept 5 times (any casing) left as typed", space(german, L"1 lg") == L"1 lg");

        german.SetLearnedWords(LearnedWords());
        german.SetShortcuts(false, none);
        english.SetShortcuts(false, none);
    }

    void RunLearningChecks(SuggestionEngine &english, SuggestionEngine &german)
    {
        auto space = [](SuggestionEngine &engine, const std::wstring &typed)
        {
            return AfterSpace(typed, engine.Suggest(typed, true));
        };
        // Each word kept this often (learn: as often as it takes).
        auto keep = [&](std::initializer_list<const wchar_t *> words, int times)
        {
            LearnedWords learned;
            for (const wchar_t *word : words)
            {
                for (int i = 0; i < times; ++i)
                    learned.Add(word);
            }
            english.SetLearnedWords(learned);
            german.SetLearnedWords(learned);
        };
        auto learn = [&](std::initializer_list<const wchar_t *> words) { keep(words, LearnedWords::kTimesToLearn); };

        // The product's name has one spelling: keeping another one teaches
        // nothing, and a file that has one learned changes nothing.
        Check(L"fixed spelling: keeping \"tapcorrect\" teaches nothing", !german.Suggest(L"1 tapcorrect", true).learnIfKept &&
            !english.Suggest(L"1 Tapcorrect", true).learnIfKept);
        Check(L"fixed spelling: \"tapcorrect\" typed again and again is never learned from use",
            !german.IsUnknownWord(L"tapcorrect") && !english.IsUnknownWord(L"Tapcorrects"));
        learn({ L"tapcorrect", L"Tapcorrect", L"tapcorrects" });
        Check(L"fixed spelling: a learned \"tapcorrect\" still becomes \"TapCorrect\"", space(german, L"1 tapcorrect") == L"1 TapCorrect " &&
            space(english, L"1 Tapcorrect") == L"1 TapCorrect " && space(english, L"1 tapcorrects") == L"1 TapCorrects ");
        Check(L"fixed spelling: all capitals stay with it learned", space(german, L"1 TAPCORRECT") == L"1 TAPCORRECT ");
        Check(L"fixed spelling: it is no learned word", !german.GetLearnedWords().Contains(L"tapcorrect"));
        keep({}, 0);

        // What counts as rejecting a suggestion: Space would change the word,
        // and not just to a sentence-start capital.
        Check(L"learnIfKept: \"1 teh\" (a correction)", english.Suggest(L"1 teh", true).learnIfKept);
        Check(L"learnIfKept: \"teh\" at the field start (a correction there too)", english.Suggest(L"teh", true).learnIfKept);
        Check(L"learnIfKept: not for \"hallo\" at the field start (only the capital)", !german.Suggest(L"hallo", true).learnIfKept);
        Check(L"learnIfKept: not for \"1 hallo\" (nothing to change)", !german.Suggest(L"1 hallo", true).learnIfKept);
        Check(L"learnIfKept: \"1 haus\" (a casing fix)", german.Suggest(L"1 haus", true).learnIfKept);

        // Suggestions::why, for the diagnostics file: the rule behind the
        // middle, or why Space leaves a gray one.
        auto why = [](const SuggestionEngine &engine, const wchar_t *text)
        {
            return std::wstring(engine.Suggest(text, true).why);
        };
        Check(L"why: \"1 teh\" is a correction", why(english, L"1 teh") == L"correction");
        Check(L"why: \"1 haus\" is casing", why(german, L"1 haus") == L"casing");
        Check(L"why: \"1 ih\" is an inner letter", why(german, L"1 ih") == L"inner letter");
        Check(L"why: \"1 hel\" is a completion", why(english, L"1 hel") == L"completion");
        Suggestions bl = german.Suggest(L"1 bl", true);
        Check(L"why: \"1 bl\" (bleiben) stays gray, too rare (" + std::wstring(bl.why) + L")",
            std::wstring(bl.why) == L"too rare" && !bl.middleIsActive && bl.whyFrequency < bl.whyNeeded);
        Suggestions word = german.Suggest(L"1 Haus", true);
        Check(L"why: \"1 Haus\" with a gray middle is already a word (" + std::wstring(word.why) + L")",
            word.middle.empty() || word.middleIsActive || std::wstring(word.why) == L"already a word");
        Check(L"why: \"hallo\" at the field start is the sentence start", why(german, L"hallo") == L"sentence start");

        // Before: "gehr" (a surname) is in no list, one slip from "geht", and
        // the counts don't know it, so it's corrected. ("hehr" was the
        // example until the counts kept it: a real word, two slips from any
        // correction.)
        Check(L"de: \"gehr\" is corrected while unknown", space(german, L"1 gehr") != L"1 gehr ");
        // Kept once or twice: not learned yet (it is learned the third time).
        keep({ L"gehr" }, 1);
        Check(L"de: \"gehr\" kept once: still corrected", space(german, L"1 gehr") != L"1 gehr ");
        keep({ L"gehr" }, 2);
        Check(L"de: \"gehr\" kept twice: still corrected", space(german, L"1 gehr") != L"1 gehr ");
        learn({ L"gehr" });
        Check(L"de: learned \"gehr\" stays", space(german, L"1 gehr") == L"1 gehr ");
        Check(L"de: learned \"gehr\" still gets a sentence-start capital", space(german, L"gehr") == L"Gehr ");
        Check(L"de: learned \"gehr\" typed \"Gehr\" stays", space(german, L"1 Gehr") == L"1 Gehr ");
        Check(L"de: a typo of the learned word is corrected to it: \"gejr\" -> \"gehr\"", space(german, L"1 gejr") == L"1 gehr ");
        Check(L"de: \"geht\" (a real word) isn't corrected to it", space(german, L"1 geht") == L"1 geht ");
        Check(L"en: learned words count in both languages", space(english, L"1 gehr") == L"1 gehr ");

        // Completed, and corrected to, with its own casing.
        learn({ L"PredictiveInput" });
        Check(L"en: \"predictiv\" completes to the learned \"PredictiveInput\"",
            space(english, L"1 predictiv") == L"1 PredictiveInput ");
        Check(L"en: \"predictiveinput\" -> \"PredictiveInput\"", space(english, L"1 predictiveinput") == L"1 PredictiveInput ");
        Check(L"en: \"predictive\" (a real word) stays", space(english, L"1 predictive") == L"1 predictive ");
        Check(L"en: \"PredictiveInptu\" -> \"PredictiveInput\"", space(english, L"1 PredictiveInptu") == L"1 PredictiveInput ");
        learn({ L"iPredict" });
        Check(L"en: learned \"iPredict\" at a sentence start stays \"iPredict\"", space(english, L"iPredict") == L"iPredict ");
        Check(L"en: \"ipredict\" at a sentence start -> \"iPredict\"", space(english, L"ipredict") == L"iPredict ");

        // Overruling the word list: the same, kept three times.
        keep({ L"haus" }, 1);
        Check(L"de: \"haus\" kept once: still \"Haus\"", space(german, L"1 haus") == L"1 Haus ");
        learn({ L"haus" });
        Check(L"de: \"haus\" kept three times: stays \"haus\"", space(german, L"1 haus") == L"1 haus ");
        Check(L"de: ... and \"Haus\" is still fine", space(german, L"1 Haus") == L"1 Haus ");
        Check(L"de: ... and \"hau\" completes to the learned casing", german.Suggest(L"1 hau", true).middle != L"Haus");
        keep({ L"im" }, 1);
        Check(L"en: \"im\" kept once: still \"I'm\"", space(english, L"1 im") == L"1 I'm ");
        learn({ L"im" });
        Check(L"en: \"im\" kept three times: stays \"im\"", space(english, L"1 im") == L"1 im ");
        Check(L"de: ... German \"im\" unaffected", space(german, L"1 im") == L"1 im ");
        // Words learned when two keeps were enough stay learned
        // (KeepLearnedFrom, run once by the tray); a word kept once stays
        // kept once.
        {
            LearnedWords before;
            before.Add(L"gehr");
            before.Add(L"gehr");
            before.Add(L"Kowalski");
            before.Add(L"Kowalski");
            before.Add(L"Kowalski");
            before.Add(L"once");
            Check(L"learned: raising the count keeps the words kept twice", before.KeepLearnedFrom(LearnedWords::kTimesToLearnBefore) == 1);
            LearnedWords after;
            after.Parse(before.Serialize());
            Check(L"learned: ... \"gehr\" learned", after.TimesKept(L"gehr") == LearnedWords::kTimesToLearn);
            Check(L"learned: ... \"Kowalski\" unchanged", after.TimesKept(L"Kowalski") == 3);
            Check(L"learned: ... \"once\" still once", after.TimesKept(L"once") == 1);
            Check(L"learned: ... a second run changes nothing", after.KeepLearnedFrom(LearnedWords::kTimesToLearnBefore) == 0);
            english.SetLearnedWords(after);
            german.SetLearnedWords(after);
            Check(L"de: ... and \"gehr\" stays", space(german, L"1 gehr") == L"1 gehr ");
        }
        // A word the list already has as typed teaches nothing.
        learn({ L"the" });
        Check(L"en: learning a known word adds nothing", english.GetLearnedWords().WordCount() == 0);

        // Punctuation right after a word applies a correction as Space does.
        learn({});
        // What the text service does with punctuation typed right after a
        // word.
        auto punctuation = [](SuggestionEngine &engine, const std::wstring &typed, wchar_t mark)
        {
            Suggestions s = engine.Suggest(typed, true);
            if (s.word.empty() || !SuggestionEngine::AppliesOnPunctuation(s, mark))
                return typed + mark;
            return typed.substr(0, s.wordStart) + s.middle + mark;
        };
        Check(L"punctuation: \"1 teh,\" -> \"1 the,\"", punctuation(english, L"1 teh", L',') == L"1 the,");
        Check(L"punctuation: \"1 wnat?\" -> \"1 want?\"", punctuation(english, L"1 wnat", L'?') == L"1 want?");
        Check(L"punctuation: \"1 im,\" -> \"1 I'm,\"", punctuation(english, L"1 im", L',') == L"1 I'm,");
        Check(L"punctuation: \"teh!\" at the start -> \"The!\"", punctuation(english, L"teh", L'!') == L"The!");
        Check(L"punctuation: \"hallo!\" at the start -> \"Hallo!\"", punctuation(german, L"hallo", L'!') == L"Hallo!");
        Check(L"punctuation: \"1 haus:\" -> \"1 Haus:\"", punctuation(german, L"1 haus", L':') == L"1 Haus:");
        Check(L"punctuation: \"1 vieleicht;\" -> \"1 vielleicht;\"", punctuation(german, L"1 vieleicht", L';') == L"1 vielleicht;");
        // A completion as with Space, but not where an
        // abbreviation may be meant.
        Check(L"punctuation: a comma completes: \"1 hel,\" -> \"1 help,\"", punctuation(english, L"1 hel", L',') == L"1 help,");
        Check(L"punctuation: quotes, \"!\" \"?\" \";\" \")\" complete", punctuation(english, L"1 hel", L'"') == L"1 help\"" &&
            punctuation(english, L"1 hel", L'!') == L"1 help!" && punctuation(english, L"1 hel", L'?') == L"1 help?" &&
            punctuation(english, L"1 hel", L';') == L"1 help;" && punctuation(english, L"1 hel", L')') == L"1 help)");
        Check(L"punctuation: \".\" and \":\" don't complete", punctuation(english, L"1 hel", L'.') == L"1 hel." &&
            punctuation(english, L"1 hel", L':') == L"1 hel:");
        Check(L"punctuation: a correct word stays: \"1 the,\"", punctuation(english, L"1 the", L',') == L"1 the,");
        Check(L"punctuation: the period too: \"1 teh.\" -> \"1 the.\"", punctuation(english, L"1 teh", L'.') == L"1 the.");
        Check(L"punctuation: \"1 vieleicht.\" -> \"1 vielleicht.\"", punctuation(german, L"1 vieleicht", L'.') == L"1 vielleicht.");
        Check(L"punctuation: \"1 haus.\" -> \"1 Haus.\"", punctuation(german, L"1 haus", L'.') == L"1 Haus.");
        // What closes something too: quotes and ")".
        Check(L"punctuation: a closing quote: \"1 teh\"\" -> \"1 the\"\"", punctuation(english, L"1 teh", L'"') == L"1 the\"");
        Check(L"punctuation: a closing parenthesis", punctuation(german, L"1 vieleicht", L')') == L"1 vielleicht)");
        Check(L"punctuation: typographic closing quotes", punctuation(german, L"1 haus", wchar_t(0x201C)) == std::wstring(L"1 Haus") + wchar_t(0x201C) &&
            punctuation(german, L"1 haus", wchar_t(0x00AB)) == std::wstring(L"1 Haus") + wchar_t(0x00AB));
        // Not what stands inside paths, addresses and words.
        Check(L"punctuation: \"/\" \"-\" \"_\" \"@\" \"'\" don't correct", !SuggestionEngine::IsCorrectingPunctuation(L'/') &&
            !SuggestionEngine::IsCorrectingPunctuation(L'-') && !SuggestionEngine::IsCorrectingPunctuation(L'_') &&
            !SuggestionEngine::IsCorrectingPunctuation(L'@') && !SuggestionEngine::IsCorrectingPunctuation(L'\''));
        // After the space of a correction a quote opens something; the rest
        // sticks to the word.
        Check(L"punctuation: a mark takes the space's place, a quote doesn't", SuggestionEngine::ReplacesSpaceAfterCorrection(L',') &&
            SuggestionEngine::ReplacesSpaceAfterCorrection(L')') && !SuggestionEngine::ReplacesSpaceAfterCorrection(L'"') &&
            !SuggestionEngine::ReplacesSpaceAfterCorrection(0));
        // A listed abbreviation with its period stays.
        for (const wchar_t *abbreviation : { L"bzw", L"evtl", L"Std", L"Ziff", L"Lfd", L"Hrsg", L"Tel", L"Dr" })
        {
            std::wstring typed = std::wstring(L"1 ") + abbreviation;
            Check(L"punctuation: \"" + typed + L".\" stays (got \"" + punctuation(german, typed, L'.') + L"\")",
                punctuation(german, typed, L'.') == typed + L".");
        }
        for (const wchar_t *abbreviation : { L"Tue", L"Corp", L"govt", L"Blvd", L"approx" })
        {
            std::wstring typed = std::wstring(L"1 ") + abbreviation;
            Check(L"punctuation: \"" + typed + L".\" stays (got \"" + punctuation(english, typed, L'.') + L"\")",
                punctuation(english, typed, L'.') == typed + L".");
        }

        // Common abbreviations (<language>_abbreviations.txt) are left as
        // typed - also without their period, which is how chat writes them
        // ("bzw" was "corrected" to "bse").
        for (const wchar_t *abbreviation : { L"bzw", L"ca", L"ggf", L"usw", L"etc", L"evtl", L"inkl", L"zzgl", L"bspw",
                 L"bzgl", L"vgl", L"Nr", L"Str", L"Tel", L"Std", L"Min", L"Sek", L"Mio", L"Mrd", L"Dr", L"Prof", L"Dipl",
                 L"Ing", L"Hr", L"Fr", L"Mo", L"Di", L"Mi", L"Do", L"Sa", L"So", L"Jan", L"Feb", L"Apr", L"Jun", L"Jul",
                 L"Aug", L"Sep", L"Sept", L"Okt", L"Nov", L"Dez", L"Abs", L"Abb", L"Anm", L"Aufl", L"Bd", L"Bsp", L"geb",
                 L"gest", L"gez", L"Hrsg", L"lt", L"max", L"min", L"mtl", L"Pkt", L"St", L"allg", L"betr", L"dt", L"engl",
                 L"ehem", L"einschl", L"entspr", L"gem", L"insb", L"Jh", L"Jhd", L"sog", L"Tsd", L"urspr", L"vorm",
                 L"nachm", L"zzt", L"zus", L"Kap", L"Ziff", L"Lfd", L"Mwst", L"Ggf", L"Bzw", L"Evtl",
                 L"vllt", L"lg", L"mfg", L"btw" })
        {
            std::wstring typed = std::wstring(L"1 ") + abbreviation;
            std::wstring after = space(german, typed);
            Check(L"de abbreviation \"" + typed + L"\" + Space stays (got \"" + after + L"\")", after == typed + L" ");
        }
        for (const wchar_t *abbreviation : { L"etc", L"vs", L"Mr", L"Mrs", L"Ms", L"Dr", L"Prof", L"Jr", L"Sr", L"St",
                 L"Ave", L"Rd", L"Blvd", L"Inc", L"Ltd", L"Co", L"Corp", L"Dept", L"Gov", L"approx", L"min", L"max",
                 L"No", L"vol", L"pp", L"fig", L"ch", L"Jan", L"Feb", L"Mar", L"Apr", L"Jun", L"Jul", L"Aug", L"Sep",
                 L"Sept", L"Oct", L"Nov", L"Dec", L"Mon", L"Tue", L"Tues", L"Wed", L"Thu", L"Thurs", L"Fri", L"Sat",
                 L"Sun", L"misc", L"ref", L"attn", L"incl", L"govt", L"intl", L"natl", L"univ", L"assoc", L"dept",
                 L"btw", L"idk", L"tbh", L"imo", L"thx", L"pls" })
        {
            std::wstring typed = std::wstring(L"1 ") + abbreviation;
            std::wstring after = space(english, typed);
            Check(L"en abbreviation \"" + typed + L"\" + Space stays (got \"" + after + L"\")", after == typed + L" ");
        }
        Check(L"IsUnknownWord: an abbreviation isn't", !german.IsUnknownWord(L"vllt"));

        // Automatic language detection: the text
        // before the caret decides; the tray's language is the starting point.
        {
            using Language = LanguageDetector::Language;
            LanguageDetector detector(english.GetPredictor().GetDictionary(), german.GetPredictor().GetDictionary());
            auto withDetection = [&](const std::wstring &typed, Language tray)
            {
                Language language = detector.Detect(typed, tray);
                SuggestionEngine &engine = language == Language::German ? german : english;
                return AfterSpace(typed, engine.Suggest(typed, true));
            };
            Check(L"detect: \"Ich glaube, das ist\" with the tray on English -> German",
                detector.Detect(L"Ich glaube, das ist", Language::English) == Language::German);
            Check(L"detect: \"I think this is\" with the tray on German -> English",
                detector.Detect(L"I think this is", Language::German) == Language::English);
            // Only typed words count (never decided by Ctrl+V).
            // German being typed after pasted English: the pasted words say
            // nothing, so "und" is German - before, it became "understand".
            {
                const wchar_t *pasted = L"Please check the build output and tell me what failed und";
                TypedWords none;
                Check(L"detect: pasted English, nothing typed -> the tray's language (German)",
                    detector.Detect(pasted, Language::German, &none, true) == Language::German);
                Check(L"detect: the same text counted whole -> English (what it was)",
                    detector.Detect(pasted, Language::German) == Language::English);
                TypedWords english;
                for (const wchar_t *w : { L"please", L"check", L"the", L"build", L"output" })
                    english.Add(w);
                Check(L"detect: the same words typed -> English",
                    detector.Detect(L"Please check the build output", Language::German, &english, true) == Language::English);
                Check(L"detect: a pasted word at the caret says nothing",
                    detector.Detect(L"hello", Language::German, &none, false) == Language::German);
                TypedWords ring;
                for (size_t i = 0; i < TypedWords::kCapacity + 5; ++i)
                    ring.Add(L"w" + std::to_wstring(i) + L" ");
                Check(L"typed words: the oldest go, the space after a word is left off",
                    ring.Size() == TypedWords::kCapacity && !ring.Contains(L"w0") && ring.Contains(L"w36"));
            }
            // Three clear words before the language leaves the tray's.
            Check(L"detect: one English word doesn't switch a German tray",
                detector.Detect(L"the", Language::German) == Language::German);
            Check(L"detect: two English words don't either",
                detector.Detect(L"I think", Language::German) == Language::German);
            Check(L"detect: three do",
                detector.Detect(L"I think this", Language::German) == Language::English);
            Check(L"detect: two German words don't switch an English tray",
                detector.Detect(L"ich glaube", Language::English) == Language::English);
            // Pasted text with words typed some time before: only
            // the stretch that matches what was typed, in order, counts.
            {
                TypedWords typed;
                for (const wchar_t *w : { L"the", L"and", L"you", L"ich", L"habe", L"das" })
                    typed.Add(w);
                Check(L"detect: pasted English with words typed before doesn't count",
                    detector.Evidence(L"you and the build is broken ich habe das", &typed, false) > 0.0f &&
                    detector.Detect(L"please and you the", Language::German, &typed, false) == Language::German);
            }
            Check(L"detect: no text -> the tray's language",
                detector.Detect(L"", Language::German) == Language::German &&
                detector.Detect(L"", Language::English) == Language::English);
            Check(L"detect: a name alone says nothing -> the tray's language",
                detector.Detect(L"Zorblax", Language::German) == Language::German);
            Check(L"detect: \"didn\" (a fragment only English uses) with the tray on English -> English",
                detector.Detect(L"1 didn", Language::English) == Language::English);
            Check(L"de: the English apostrophe fragments aren't German words (didn, doesn, re, ve)",
                !german.GetPredictor().GetDictionary().Contains(L"didn") && !german.GetPredictor().GetDictionary().Contains(L"doesn") &&
                !german.GetPredictor().GetDictionary().Contains(L"re") && !german.GetPredictor().GetDictionary().Contains(L"ve"));
            Check(L"detect: an English word in a German sentence -> still German",
                detector.Detect(L"Das Meeting war", Language::German) == Language::German);
            Check(L"detect: a new sentence in the other language wins",
                detector.Detect(L"Das war gut. I think this is", Language::German) == Language::English);
            std::wstring after = withDetection(L"I think this is teh", Language::German);
            Check(L"detect: German tray, \"I think this is teh\" + Space -> \"the\" (got \"" + after + L"\")",
                after == L"I think this is the ");
            after = withDetection(L"ich glaube das ist vieleicht", Language::English);
            Check(L"detect: English tray, \"ich glaube das ist vieleicht\" + Space -> \"vielleicht\" (got \"" + after + L"\")",
                after == L"ich glaube das ist vielleicht ");
            after = withDetection(L"Das war echt nice", Language::German);
            Check(L"detect: \"Das war echt nice\" + Space stays (got \"" + after + L"\")", after == L"Das war echt nice ");
            after = withDetection(L"Hallo", Language::English);
            Check(L"detect: \"Hallo\" alone, English tray, stays (got \"" + after + L"\")", after == L"Hallo ");
        }

        // Learning from use: which words typed and left alone count.
        learn({});
        Check(L"IsUnknownWord: a made-up word", english.IsUnknownWord(L"Zorblax") && german.IsUnknownWord(L"zorblax"));
        Check(L"IsUnknownWord: not a known word, in any casing", !english.IsUnknownWord(L"the") && !english.IsUnknownWord(L"THE") &&
            !german.IsUnknownWord(L"haus"));
        Check(L"IsUnknownWord: not a known name", !english.IsUnknownWord(L"lucas"));
        Check(L"IsUnknownWord: not with digits, not under 3 letters",
            !english.IsUnknownWord(L"abc123") && !english.IsUnknownWord(L"zq"));
        Check(L"IsUnknownWord: an apostrophe inside is fine, around it isn't",
            english.IsUnknownWord(L"zorb'n") && !english.IsUnknownWord(L"zorbn'"));
        keep({ L"Zorblax" }, 1);
        Check(L"IsUnknownWord: still, when kept only once (keeping it again teaches it)", english.IsUnknownWord(L"zorblax"));
        learn({ L"Zorblax" });
        Check(L"IsUnknownWord: not once learned", !english.IsUnknownWord(L"zorblax"));

        // The file format: one line per time kept, round trip, removal in
        // every casing, nothing that isn't a plausible word.
        LearnedWords file;
        file.Parse("hehr\r\nhaus\nhehr\nHaus\n\nnot a word\nx\n" + WideToUtf8(L"didn\x2019t") + "\n");
        Check(L"LearnedWords: counts lines", file.TimesKept(L"hehr") == 2 && file.TimesKept(L"haus") == 1 && file.TimesKept(L"Haus") == 1);
        Check(L"LearnedWords: skips blanks, spaces, single letters", file.Entries().size() == 4);
        Check(L"LearnedWords: typographic apostrophe stored plainly", file.TimesKept(L"didn't") == 1);
        LearnedWords again;
        again.Parse(file.Serialize());
        Check(L"LearnedWords: round trip", again.Serialize() == file.Serialize() && again.TimesKept(L"hehr") == 2);
        file.Remove(L"HAUS");
        Check(L"LearnedWords: Remove takes every casing", file.TimesKept(L"haus") == 0 && file.TimesKept(L"Haus") == 0 &&
            file.TimesKept(L"hehr") == 2);
        Check(L"LearnedWords: IsLearnable", LearnedWords::IsLearnable(L"hehr") && LearnedWords::IsLearnable(L"don't") &&
            !LearnedWords::IsLearnable(L"a") && !LearnedWords::IsLearnable(L"123") && !LearnedWords::IsLearnable(L"a b") &&
            !LearnedWords::IsLearnable(L"-hehr"));

        // Ctrl+Z right after learning appends "-word": one keep less, only
        // that exact word, and the word is gone once none are left.
        LearnedWords taken;
        taken.Parse("hehr\nhehr\nteh\nTeh\n" + LearnedWords::TakeBackLine(L"hehr") + LearnedWords::TakeBackLine(L"teh") +
            "-nothing\n-x\n");
        Check(L"LearnedWords: a take-back line removes one keep", taken.TimesKept(L"hehr") == 1);
        Check(L"LearnedWords: the last keep taken back forgets the word",
            taken.TimesKept(L"teh") == 0 && taken.TimesKept(L"Teh") == 1 && taken.Entries().size() == 2);
        Check(L"LearnedWords: Serialize leaves out what was taken back", taken.Serialize() == "hehr\nTeh\n");

        learn({});
    }
}

namespace
{
    // prediction_tests.exe --audit <en|de> <text file>: every word of a
    // correctly written UTF-8 text that Space would change - i.e. a false
    // correction. Not a pass/fail test: a tool for finding what to fix.
    int Audit(SuggestionEngine &engine, const std::wstring &path)
    {
        engine.SetKeyboardLayout(AuditKeyboard(engine));
        std::ifstream file(FilePath(path), std::ios::binary);
        if (!file.is_open())
        {
            wprintf(L"can't open %ls\n", path.c_str());
            return 1;
        }
        std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::wstring text = Utf8ToWide(bytes);

        int words = 0, changed = 0;
        double micros = 0;
        std::wstring word;
        auto check = [&]()
        {
            // Trim punctuation the way typing would leave it outside the
            // word (FindWordStart only takes letters, digits, apostrophes).
            while (!word.empty() && !CharClasses::IsLetterOrDigit(word.back()))
                word.pop_back();
            size_t start = 0;
            while (start < word.size() && !CharClasses::IsLetterOrDigit(word[start]))
                ++start;
            word.erase(0, start);
            bool hasDigit = false;
            for (wchar_t c : word)
                hasDigit = hasDigit || CharClasses::IsDigit(c);
            if (word.empty() || hasDigit)
            {
                word.clear();
                return;
            }
            ++words;
            // Mid-sentence, so sentence-start capitalization stays out of it.
            auto started = std::chrono::steady_clock::now();
            Suggestions s = engine.Suggest(L"1 " + word, true);
            micros += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count();
            if (s.middleIsActive && s.middle != word)
            {
                ++changed;
                wprintf(L"  %ls -> %ls\n", Show(word).c_str(), Show(s.middle).c_str());
            }
            word.clear();
        };
        for (wchar_t c : text)
        {
            if (CharClasses::IsSpace(c) || c == L'-' || c == L'/')
                check();
            else
                word += c;
        }
        check();
        wprintf(L"%d of %d words would be changed (%.0f us per word)\n", changed, words,
            words > 0 ? micros / words : 0.0);
        return 0;
    }
}

namespace
{
    // prediction_tests.exe --detect <en|de|es> <text file> <en|de|es> [contextWords
    // maxWordEvidence selectedBias [wordsToSwitch]]: automatic language detection on
    // correctly written sentences of a known language (the first argument),
    // with the tray set to the second. Typing each sentence word by word:
    // how often the detector picks the right language (by the word's
    // position in the sentence), and how many correct words Space would
    // change with detection versus with the tray's language alone.
    // PI_DETECT_LANGUAGES: the languages taking part, e.g. "en,de,es"
    // (default "en,de", as before Spanish).
    int DetectAudit(SuggestionEngine *const engines[LanguageDetector::kLanguageCount], LanguageDetector::Language truth,
        const std::wstring &path, LanguageDetector::Language selected, int argc, wchar_t **argv)
    {
        using Language = LanguageDetector::Language;
        LanguageDetector detector;
        for (int i = 0; i < LanguageDetector::kLanguageCount; ++i)
        {
            detector.SetDictionary(static_cast<Language>(i), &engines[i]->GetPredictor().GetDictionary());
            engines[i]->SetKeyboardLayout(AuditKeyboard(*engines[i]));
        }
        if (argc >= 8)
        {
            detector.settings.contextWords = ToInt(argv[5]);
            detector.settings.maxWordEvidence = static_cast<float>(ToFloat(argv[6]));
            detector.settings.selectedBias = static_cast<float>(ToFloat(argv[7]));
            if (argc > 8)
                detector.settings.wordsToSwitch = ToInt(argv[8]);
        }
        std::wstring taking = Env(L"PI_DETECT_LANGUAGES").value_or(L"en,de");
        unsigned allowed = 0;
        for (const Languages::Info &info : Languages::kTable)
        {
            if (taking.find(info.shortCode) != std::wstring::npos)
                allowed |= Languages::Bit(info.language);
        }

        std::ifstream file(FilePath(path), std::ios::binary);
        if (!file.is_open())
        {
            wprintf(L"can't open %ls\n", path.c_str());
            return 1;
        }
        int right[3] = {}, total[3] = {};
        int detectedAs[LanguageDetector::kLanguageCount] = {};
        int changedDetected = 0, changedSelected = 0, words = 0;
        std::string rawLine;
        while (std::getline(file, rawLine))
        {
            if (!rawLine.empty() && rawLine.back() == '\r')
                rawLine.pop_back();
            std::wstring line = Utf8ToWide(rawLine);
            int position = 0;
            for (size_t i = 0; i < line.size();)
            {
                if (!CharClasses::IsLetterOrDigit(line[i]))
                {
                    ++i;
                    continue;
                }
                size_t end = i;
                bool hasDigit = false;
                while (end < line.size() && (CharClasses::IsLetterOrDigit(line[end]) ||
                    (line[end] == L'\'' && end + 1 < line.size() && CharClasses::IsLetterOrDigit(line[end + 1]))))
                {
                    hasDigit = hasDigit || CharClasses::IsDigit(line[end]);
                    ++end;
                }
                i = end;
                if (hasDigit)
                    continue;
                std::wstring typed = line.substr(0, end);
                Language detected = detector.Detect(typed, selected, nullptr, true, allowed);
                int bucket = (std::min)(position, 2);
                ++total[bucket];
                right[bucket] += detected == truth ? 1 : 0;
                ++detectedAs[static_cast<int>(detected)];
                ++position;
                ++words;

                Suggestions withDetection = engines[static_cast<int>(detected)]->Suggest(typed, true);
                Suggestions withSelected = engines[static_cast<int>(selected)]->Suggest(typed, true);
                changedDetected += withDetection.middleIsActive && withDetection.middle != withDetection.word ? 1 : 0;
                changedSelected += withSelected.middleIsActive && withSelected.middle != withSelected.word ? 1 : 0;
            }
        }
        auto percent = [](int a, int b) { return b > 0 ? 100.0 * a / b : 0.0; };
        wprintf(L"detected right: 1st word %.1f%%, 2nd %.1f%%, 3rd+ %.1f%%, all %.1f%% (%d words)\n",
            percent(right[0], total[0]), percent(right[1], total[1]), percent(right[2], total[2]),
            percent(right[0] + right[1] + right[2], words), words);
        wprintf(L"detected as: English %d, German %d, Spanish %d\n", detectedAs[0], detectedAs[1], detectedAs[2]);
        wprintf(L"false corrections: %d with detection, %d with the tray's language alone\n", changedDetected, changedSelected);
        return 0;
    }

    // prediction_tests.exe --typos <en|de> <text file>: the other side of
    // --audit. Puts one realistic typo into every word of 4+ letters (by
    // default its middle letter replaced by a key next to it on QWERTZ) and
    // counts how often Space turns it back into the word. A larger word
    // list avoids false corrections, but a typo that happens to be some
    // rare word in it no longer gets fixed - this measures that cost.
    // PI_TYPO_KIND picks the slip: a neighbouring key (default), "swap"
    // (the letter and the one before it swapped), "drop" (the letter
    // missing), "double" (the letter twice); PI_TYPO_AT where: "middle"
    // (default), "last", "first" (PI_TYPO_KIND=last still means the last
    // letter). Prints the time Suggest takes per typo too - a typo is the
    // expensive path (every letter of a word not yet finished is one).
    int TypoAudit(SuggestionEngine &engine, const std::wstring &path, const std::wstring &referencePath)
    {
        // Optional: only words in this list count, so lists of different
        // sizes are compared on the same words.
        Dictionary reference;
        bool haveReference = !referencePath.empty() && reference.LoadFromFile(referencePath);
        const KeyboardLayout keyboard = AuditKeyboard(engine);
        engine.SetKeyboardLayout(keyboard);
        std::ifstream file(FilePath(path), std::ios::binary);
        if (!file.is_open())
        {
            wprintf(L"can't open %ls\n", path.c_str());
            return 1;
        }
        std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::wstring text = Utf8ToWide(bytes);
        const std::wstring letters = std::wstring(L"abcdefghijklmnopqrstuvwxyz") + wchar_t(0x00E4) + wchar_t(0x00F6) + wchar_t(0x00FC) +
            wchar_t(0x00F1);

        int typos = 0, fixed = 0, realWords = 0;
        double micros = 0;
        std::wstring kind = Env(L"PI_TYPO_KIND").value_or(L"");
        std::wstring where = Env(L"PI_TYPO_AT").value_or(kind == L"last" ? L"last" : L"middle");
        std::wstring word;
        auto check = [&]()
        {
            bool allLetters = word.size() >= 4;
            for (wchar_t c : word)
                allLetters = allLetters && CharClasses::IsLetter(c);
            if (allLetters)
            {
                std::wstring lowerWord = word;
                for (auto &c : lowerWord)
                    c = static_cast<wchar_t>(Casing::Lower(c));
                size_t at = where == L"first" ? 0 : where == L"last" ? word.size() - 1 : word.size() / 2;
                wchar_t replacement = 0;
                for (wchar_t c : letters)
                {
                    if (c != lowerWord[at] && keyboard.AreAdjacent(lowerWord[at], c))
                    {
                        replacement = c;
                        break;
                    }
                }
                std::wstring typo = word;
                if (kind == L"accent")
                {
                    // Every accent left out ("tambien", "nino"), as typed on
                    // a keyboard without dead keys; words without one don't
                    // count.
                    for (auto &c : typo)
                        c = Casing::Base(c);
                }
                else if (kind == L"swap")
                    std::swap(typo[at == 0 ? 1 : at - 1], typo[at]);
                else if (kind == L"drop")
                    typo.erase(at, 1);
                else if (kind == L"double")
                    typo.insert(at, 1, typo[at]);
                else if (replacement != 0)
                    typo[at] = replacement;
                if (typo != word && engine.GetPredictor().GetDictionary().Contains(lowerWord) &&
                    (!haveReference || reference.Contains(lowerWord)))
                {
                    if (engine.GetPredictor().GetDictionary().Contains(typo))
                    {
                        ++realWords; // the typo is itself a word - nothing to fix
                    }
                    else
                    {
                        ++typos;
                        auto started = std::chrono::steady_clock::now();
                        Suggestions s = engine.Suggest(L"1 " + typo, true);
                        micros += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count();
                        std::wstring result = s.middleIsActive ? s.middle : typo;
                        for (auto &c : result)
                            c = static_cast<wchar_t>(Casing::Lower(c));
                        if (result == lowerWord)
                            ++fixed;
                        else if (Env(L"PI_VERBOSE"))
                            wprintf(L"  %ls -> %ls (meant %ls)\n", Show(typo).c_str(), Show(result).c_str(), Show(lowerWord).c_str());
                    }
                }
            }
            word.clear();
        };
        for (wchar_t c : text)
        {
            if (CharClasses::IsLetter(c))
                word += c;
            else
                check();
        }
        check();
        wprintf(L"%d of %d typos fixed (%.1f%%); %d more typos were real words (%.0f us per typo)\n", fixed, typos,
            typos > 0 ? 100.0 * fixed / typos : 0.0, realWords, typos > 0 ? micros / typos : 0.0);
        return 0;
    }

    // prediction_tests.exe --suggest <en|de>[/qwertz] "<text before the caret>":
    // what the bar shows for the word at the end of that text and what Space
    // does with it - to look at a report without typing it. Times the call
    // too (the fastest of a few).
    int ShowSuggestion(SuggestionEngine &engine, const std::wstring &keyboard, const std::wstring &text)
    {
        engine.SetKeyboardLayout(KeyboardNamed(keyboard));
        Suggestions s = engine.Suggest(text, true);
        double fastest = 1e9;
        for (int i = 0; i < 20; ++i)
        {
            auto started = std::chrono::steady_clock::now();
            engine.Suggest(text, true);
            fastest = (std::min)(fastest, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count());
        }
        wprintf(L"word:        \"%ls\"\n", Show(s.word).c_str());
        wprintf(L"middle:      \"%ls\"%ls\n", Show(s.middle).c_str(),
            s.middle.empty() ? L"" : s.middleIsActive ? L" (Space applies it)" : L" (click only)");
        if (*s.why != 0)
        {
            std::wstring numbers = s.whyNeeded > 0
                ? L" (" + std::to_wstring(s.whyFrequency) + L", needs " + std::to_wstring(s.whyNeeded) + L")" : L"";
            wprintf(L"why:         %ls%ls\n", s.why, numbers.c_str());
        }
        wprintf(L"right:       \"%ls\"\n", Show(s.right).c_str());
        wprintf(L"after Space: \"%ls\"\n", Show(AfterSpace(text, s)).c_str());
        // What autocorrect alone would say, before the engine's own rules
        // (rare words, forms, compounds, completions) have their say.
        auto raw = engine.GetAutocorrector().Suggest(s.word);
        if (raw)
            wprintf(L"autocorrect: \"%ls\" (confidence %.2f, distance %.2f, %d edit%ls)\n", Show(raw->text).c_str(), raw->confidence,
                (1.0f - raw->confidence) * static_cast<float>((std::max)(s.word.size(), raw->text.size())), raw->edits,
                raw->edits == 1 ? L"" : L"s");
        else
            wprintf(L"autocorrect: nothing within reach\n");
        // How common Wikipedia has the typed word and autocorrect's pick
        // (WordCounts, IsRareWord), when the language has counts.
        auto lower = [](std::wstring text)
        {
            for (auto &c : text)
                c = static_cast<wchar_t>(std::towlower(c));
            return text;
        };
        if (engine.GetCounts().IsLoaded())
            wprintf(L"counts:      \"%ls\" %.0f, \"%ls\" %.0f\n", Show(s.word).c_str(), engine.GetCounts().CountOf(lower(s.word)),
                raw ? Show(raw->text).c_str() : L"-", raw ? engine.GetCounts().CountOf(lower(raw->text)) : 0.0f);
        const Autocorrector::Stats &stats = engine.GetAutocorrector().LastStats();
        wprintf(L"%.0f us (autocorrect looked at %u words, ruled out %u cheaply, measured %u)\n", fastest,
            stats.considered, stats.boundedOut, stats.computed);
        return 0;
    }

    // --suggest <language> @<file>: the same for every line of a UTF-8 file,
    // one block each, separated by a blank line.
    int ShowSuggestions(SuggestionEngine &engine, const std::wstring &keyboard, const std::wstring &path)
    {
        std::ifstream file(FilePath(path), std::ios::binary);
        if (!file.is_open())
        {
            wprintf(L"can't open %ls\n", path.c_str());
            return 1;
        }
        std::string rawLine;
        while (std::getline(file, rawLine))
        {
            std::wstring line = Utf8ToWide(rawLine);
            while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n'))
                line.pop_back();
            if (!line.empty() && line.front() == 0xFEFF)
                line.erase(0, 1);
            if (line.empty())
                continue;
            ShowSuggestion(engine, keyboard, line);
            wprintf(L"\n");
        }
        return 0;
    }
}

namespace
{
    // prediction_tests.exe --prefixes <en|de> <text file> [reference list]:
    // Space pressed two letters before the end of a word (6+ letters, not
    // itself a word once cut). Counts how often the start that was typed
    // survives - completed, not "corrected" into some other word - and how
    // often it's completed to exactly the word that was cut.
    int PrefixAudit(SuggestionEngine &engine, const std::wstring &path, const std::wstring &referencePath)
    {
        engine.SetKeyboardLayout(AuditKeyboard(engine));
        Dictionary reference;
        bool haveReference = !referencePath.empty() && reference.LoadFromFile(referencePath);
        std::ifstream file(FilePath(path), std::ios::binary);
        if (!file.is_open())
        {
            wprintf(L"can't open %ls\n", path.c_str());
            return 1;
        }
        std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::wstring text = Utf8ToWide(bytes);
        const Dictionary &dictionary = engine.GetPredictor().GetDictionary();

        int cut = 0, kept = 0, exact = 0;
        std::wstring word;
        auto lower = [](std::wstring s)
        {
            for (auto &c : s)
                c = static_cast<wchar_t>(std::towlower(c));
            return s;
        };
        auto check = [&]()
        {
            std::wstring lowerWord = lower(word);
            if (word.size() >= 6 && dictionary.Contains(lowerWord) && (!haveReference || reference.Contains(lowerWord)))
            {
                std::wstring prefix = word.substr(0, word.size() - 2);
                if (!dictionary.Contains(prefix))
                {
                    ++cut;
                    Suggestions s = engine.Suggest(L"1 " + prefix, true);
                    std::wstring result = lower(s.middleIsActive ? s.middle : prefix);
                    if (result.compare(0, prefix.size(), lower(prefix)) == 0)
                        ++kept;
                    if (result == lowerWord)
                        ++exact;
                    else if (Env(L"PI_VERBOSE"))
                        wprintf(L"  %ls -> %ls (cut from %ls)\n", Show(prefix).c_str(), Show(result).c_str(), Show(lowerWord).c_str());
                }
            }
            word.clear();
        };
        for (wchar_t c : text)
        {
            if (CharClasses::IsLetter(c))
                word += c;
            else
                check();
        }
        check();
        wprintf(L"%d cut words: typed start kept %.1f%%, the exact word %.1f%%\n", cut,
            cut > 0 ? 100.0 * kept / cut : 0.0, cut > 0 ? 100.0 * exact / cut : 0.0);
        return 0;
    }
}


namespace
{
    // Spanish: three-way language detection, and what the engine itself
    // does that the case file can't say (the case file covers the words).
    void RunSpanishChecks(SuggestionEngine &english, SuggestionEngine &german, SuggestionEngine &spanish)
    {
        using Language = LanguageDetector::Language;
        LanguageDetector detector(english.GetPredictor().GetDictionary(), german.GetPredictor().GetDictionary());
        detector.SetDictionary(Language::Spanish, &spanish.GetPredictor().GetDictionary());
        const unsigned all = LanguageDetector::kAllLanguages;
        const unsigned noSpanish = LanguageDetector::Bit(Language::English) | LanguageDetector::Bit(Language::German);
        Check(L"detect: Spanish with the tray on German, Spanish ticked",
            detector.Detect(L"Creo que esto es", Language::German, nullptr, true, all) == Language::Spanish);
        Check(L"detect: Spanish with the tray on English, Spanish ticked",
            detector.Detect(L"No s\x00E9 lo que quieres decir", Language::English, nullptr, true, all) == Language::Spanish);
        Check(L"detect: Spanish not ticked: never Spanish",
            detector.Detect(L"Creo que esto es", Language::German, nullptr, true, noSpanish) != Language::Spanish);
        Check(L"detect: German with the tray on Spanish",
            detector.Detect(L"Ich glaube, das ist", Language::Spanish, nullptr, true, all) == Language::German);
        Check(L"detect: English with the tray on Spanish",
            detector.Detect(L"I think this is", Language::Spanish, nullptr, true, all) == Language::English);
        Check(L"detect: German stays German with Spanish ticked",
            detector.Detect(L"Ich habe das nicht gewusst", Language::German, nullptr, true, all) == Language::German);
        Check(L"detect: English stays English with Spanish ticked",
            detector.Detect(L"I did not know that", Language::English, nullptr, true, all) == Language::English);
        Check(L"detect: two Spanish words don't switch from German",
            detector.Detect(L"Das ist muy bien", Language::German, nullptr, true, all) == Language::German);
        Check(L"detect: a Spanish name alone stays", detector.Detect(L"Madrid", Language::German, nullptr, true, all) == Language::German);
        // The selected language always takes part, ticked or not.
        Check(L"detect: Spanish selected though not ticked stays",
            detector.Detect(L"Creo que esto es", Language::Spanish, nullptr, true, noSpanish) == Language::Spanish);

        // An accent typed where the list has the word without one is left
        // alone: the list has both "esta" and "est\x00E1".
        Check(L"es: \"esta\" and \"est\x00E1\" both stay",
            AfterSpace(L"1 esta", spanish.Suggest(L"1 esta", true)) == L"1 esta " &&
            AfterSpace(L"1 est\x00E1", spanish.Suggest(L"1 est\x00E1", true)) == L"1 est\x00E1 ");
        // Accents don't change German or English: "fur" isn't "f\x00FCr" by an accent.
        Check(L"accents: an umlaut isn't an accent", Casing::Base(0x00FC) == 0x00FC && Casing::Base(0x00E9) == L'e' &&
            Casing::Base(0x00F1) == L'n');
    }

    KeyboardLayout AuditKeyboard(const SuggestionEngine &engine)
    {
        return &engine == g_spanishEngine ? SpanishKeyboard() : KeyboardLayout::Qwertz();
    }
}

// A damaged counts file is refused, not loaded at whatever size it claims.
static void TestListSearch()
{
    using ListSearch::Matches;
    Check(L"search: empty finds everything", Matches(L"", L"mfg") && Matches(L"  ", L"mfg"));
    Check(L"search: the start of a word", Matches(L"tail", L"Tailscale"));
    Check(L"search: inside a word", Matches(L"SCALE", L"Tailscale"));
    Check(L"search: not another word", !Matches(L"tale", L"Tailscale"));
    Check(L"search: longer than the word", !Matches(L"mfgs", L"mfg"));
    Check(L"search: spaces around it don't count", Matches(L" mfg ", L"mfg"));
    Check(L"search: a space inside does", Matches(L"freundlichen gr", L"Mit freundlichen Gr\u00FC\u00DFen"));
    Check(L"search: an umlaut without its dots", Matches(L"ubel", L"\u00DCbelst"));
    Check(L"search: an umlaut as ue", Matches(L"uebel", L"\u00DCbelst"));
    Check(L"search: an umlaut as itself", Matches(L"\u00FCbel", L"\u00DCbelst"));
    Check(L"search: ue in the word", Matches(L"neue", L"Neuestes"));
    Check(L"search: sharp s as ss", Matches(L"gruss", L"Gru\u00DF") && Matches(L"gru\u00DF", L"Gruss"));
    Check(L"search: an accent left out", Matches(L"tambien", L"Tambi\u00E9n") && Matches(L"nino", L"ni\u00F1o"));
}

static void TestDamagedWordCounts()
{
    std::wstring path = TempFolder() + L"pi-counts-test-" + std::to_wstring(ProcessId()) + L".bin";
    {
        std::ofstream out(FilePath(path), std::ios::binary);
        const char header[8] = { 'P', 'I', 'W', 'C', '\xFF', '\xFF', '\xFF', '\x7F' };
        out.write(header, sizeof(header));
        out.write("0123456789", 10);
    }
    WordCounts counts;
    bool loaded = true;
    try
    {
        loaded = counts.LoadFromFile(path);
    }
    catch (...)
    {
    }
    Check(L"word counts: a damaged file is refused", !loaded);
    std::error_code ignored;
    std::filesystem::remove(FilePath(path), ignored);
}

static int Run(int argc, wchar_t **argv)
{
    std::wstring dictionaryDir = ExecutableFolder() + L"dictionaries" + PathSeparator();

    // One engine per language of languages.h, by its number.
    std::array<SuggestionEngine, Languages::kCount> engines;
    SuggestionEngine &english = engines[static_cast<int>(Languages::Language::English)];
    SuggestionEngine &german = engines[static_cast<int>(Languages::Language::German)];
    SuggestionEngine &spanish = engines[static_cast<int>(Languages::Language::Spanish)];
    g_spanishEngine = &spanish;
    auto loadStarted = std::chrono::steady_clock::now();
    // A language not loaded at start only where it's used, as in the text
    // service for someone who doesn't write it: the --audit line below is
    // what the others cost alone.
    std::array<bool, Languages::kCount> loaded = {};
    for (const Languages::Info &info : Languages::kTable)
    {
        loaded[static_cast<int>(info.language)] = info.loadedAtStart || argc < 3 ||
            std::wstring(argv[2]).starts_with(info.shortCode) || (argc >= 5 && std::wstring(argv[1]) == L"--detect");
        if (loaded[static_cast<int>(info.language)] && !engines[static_cast<int>(info.language)].Load(dictionaryDir, info.code))
        {
            wprintf(L"Failed to load the word lists from %ls\n", dictionaryDir.c_str());
            return 1;
        }
    }
    double loadMillis = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - loadStarted).count();

    // As in the text service: a common English word in German text is left
    // alone (not the other way round - see SuggestionEngine::SetOtherLanguage).
    // PI_OTHER_LANGUAGE_MIN overrides the frequency it takes (a measuring
    // aid; 0 turns it off).
    int otherMin = SuggestionEngine::kOtherLanguageMinFrequency;
    if (auto value = Env(L"PI_OTHER_LANGUAGE_MIN"))
        otherMin = ToInt(value->c_str());
    // PI_SPANISH_NO_ENGLISH: Spanish without its borrowed English words.
    for (const Languages::Info &info : Languages::kTable)
    {
        if (!info.borrowsFrom || !loaded[static_cast<int>(info.language)] ||
            (info.language == Languages::Language::Spanish && Env(L"PI_SPANISH_NO_ENGLISH")))
        {
            continue;
        }
        engines[static_cast<int>(info.language)].SetOtherLanguage(
            otherMin > 0 ? &engines[static_cast<int>(*info.borrowsFrom)].GetPredictor().GetDictionary() : nullptr, otherMin);
    }
    // PI_HINGLISH: with the words of Hindi in Latin letters left alone
    // (the setting in the app), for measuring.
    if (Env(L"PI_HINGLISH"))
    {
        auto words = std::make_shared<std::unordered_set<std::wstring>>();
        if (!LoadWordSet(dictionaryDir + L"hi_Latn.txt", *words))
            return 1;
        for (SuggestionEngine &engine : engines)
            engine.SetKeptWords(words);
    }
    // "de", "de/qwertz", "es": the language of a short code, else English.
    auto languageFor = [](const std::wstring &language)
    {
        for (const Languages::Info &info : Languages::kTable)
        {
            if (language.starts_with(info.shortCode))
                return info.language;
        }
        return Languages::Language::English;
    };
    auto engineFor = [&](const std::wstring &language) -> SuggestionEngine &
    {
        return engines[static_cast<int>(languageFor(language))];
    };

    if (argc == 4 && std::wstring(argv[1]) == L"--suggest")
    {
        std::wstring language = argv[2];
        std::wstring keyboard = language.find(L'/') != std::wstring::npos ? language.substr(language.find(L'/') + 1) : L"qwerty";
        SuggestionEngine &engine = engineFor(language);
        std::wstring text = argv[3];
        if (text.starts_with(L"@"))
            return ShowSuggestions(engine, keyboard, text.substr(1));
        return ShowSuggestion(engine, keyboard, text);
    }

#ifdef _WIN32
    if (argc == 2 && std::wstring(argv[1]) == L"--char-classes")
        return CompareCharClasses();
#endif

    if ((argc == 4 || argc == 5) && std::wstring(argv[1]) == L"--prefixes")
        return PrefixAudit(engineFor(argv[2]), argv[3], argc == 5 ? argv[4] : L"");

    if (argc >= 5 && std::wstring(argv[1]) == L"--detect")
    {
        SuggestionEngine *all[] = { &english, &german, &spanish };
        return DetectAudit(all, languageFor(argv[2]), argv[3], languageFor(argv[4]), argc, argv);
    }

    if ((argc == 4 || argc == 5) && std::wstring(argv[1]) == L"--typos")
        return TypoAudit(engineFor(argv[2]), argv[3], argc == 5 ? argv[4] : L"");

    if (argc == 4 && std::wstring(argv[1]) == L"--audit")
    {
        int result = Audit(engineFor(argv[2]), argv[3]);
        // What every app the text service types in pays for both word
        // lists (it loads them on first use).
        MemoryUse memory = ProcessMemory();
        wprintf(L"word lists: loaded in %.0f ms, working set %.0f MB (peak while loading %.0f MB)\n", loadMillis,
            memory.now, memory.peak);
        return result;
    }

    RunCaseFile(PI_TESTS_DIR "suggestion_cases.txt", engines);
    RunTypingChecks(dictionaryDir, PI_TESTS_DIR "suggestion_cases.txt");
    RunBarChecks();
#ifdef _WIN32
    RunWindowsChecks();
#endif
    TestDamagedWordCounts();
    TestListSearch();
    RunWordListChecks(english, german);
    RunLearningChecks(english, german);
    RunShortcutChecks(english, german, dictionaryDir);
    RunSpanishChecks(english, german, spanish);

    wprintf(L"%d passed, %d failed\n", PassedChecks(), FailedChecks());
    return FailedChecks();
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
{
    return Run(argc, argv);
}
#else
// The arguments as UTF-8, as everywhere outside Windows.
int main(int argc, char **argv)
{
    std::vector<std::wstring> arguments;
    for (int i = 0; i < argc; ++i)
        arguments.push_back(Utf8ToWide(argv[i]));
    std::vector<wchar_t *> pointers;
    for (std::wstring &argument : arguments)
        pointers.push_back(argument.data());
    pointers.push_back(nullptr);
    return Run(argc, pointers.data());
}
#endif
