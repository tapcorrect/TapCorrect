// The typing logic every front end shares (src/typing): TypingSession and
// KeyHandler, driven key by key through a text field kept in memory - what
// an input method on Linux or the Mac does, and the same decisions the
// Windows text service makes through TSF. Portable, like the rest of
// prediction_tests.
#include "typing_checks.h"

#include "test_support.h"

#include "../src/prediction/utf8.h"
#include "../src/typing/app_lag.h"
#include "../src/typing/key_handler.h"
#include "../src/typing/late_changes.h"
#include "../src/typing/pending_text.h"
#include "../src/typing/typing_session.h"

#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    // The settings and files, all in memory. Learned words start empty;
    // bumping the version forgets them again.
    class FakeHost : public TypingHost
    {
    public:
        explicit FakeHost(std::wstring folder) : _folder(std::move(folder)) {}

        LanguageChoice ReadLanguageChoice() override { return choice; }
        long LearnedWordsVersion() override { return version; }
        bool ShortcutsOn() override { return shortcutsOn; }
        std::wstring DictionaryFolder() override { return _folder; }
        std::string ReadLearnedWords() override { return learned; }
        std::string ReadShortcuts() override { return {}; }
        void SaveLearnedLines(std::string lines) override { learned += lines; }
        void SaveTakeBack(std::wstring word) override { learned += LearnedWords::TakeBackLine(word); }

        LanguageChoice choice;
        long version = 0;
        bool shortcutsOn = false;
        std::string learned;

    private:
        std::wstring _folder;
    };

    // A text field with the caret at its end.
    class FakeField : public TextField
    {
    public:
        bool Active() override { return active; }
        bool TextBeforeCaret(size_t chars, std::wstring &before, bool &reachesStart) override
        {
            // As LibreOffice: the blanks at the end left out.
            std::wstring reported = text;
            while (hidesTrailingBlanks && !reported.empty() && reported.back() == L' ')
                reported.pop_back();
            reachesStart = reported.size() <= chars;
            before = reachesStart ? reported : reported.substr(reported.size() - chars);
            return true;
        }
        bool ReplaceBeforeCaret(size_t count, const std::wstring &with, size_t hidden) override
        {
            size_t blanks = 0;
            while (hidesTrailingBlanks && blanks < text.size() && text[text.size() - 1 - blanks] == L' ')
                ++blanks;
            if (hidden > blanks || count + blanks > text.size())
                return false;
            // The caret stands before the hidden blanks; those after it
            // that aren't replaced stay after the new text.
            std::wstring rest(blanks - hidden, L' ');
            text.resize(text.size() - count - blanks);
            text += with + rest;
            return true;
        }
        bool BackspaceReachesApp() override { return backspaceReachesApp; }
        void ShowBar(const TypingSession::Bar &shown) override { bar = shown; barShown = true; }
        void HideBar() override { bar = TypingSession::Bar{}; barShown = false; }

        bool active = true;
        bool hidesTrailingBlanks = false;
        bool backspaceReachesApp = false;
        std::wstring text;
        TypingSession::Bar bar;
        bool barShown = false;
    };

    // Someone typing: a key goes to the handler first, and what it doesn't
    // eat the app types, as an app would.
    struct Typist
    {
        explicit Typist(const std::wstring &folder) : host(folder), session(host), keys(session, field) {}

        bool Press(KeyEvent key)
        {
            bool eaten = keys.OnKey(key);
            if (eaten && !(field.backspaceReachesApp && key.kind == KeyEvent::Kind::Backspace))
                return true;
            switch (key.kind)
            {
            case KeyEvent::Kind::Text:
                if (key.ch != 0)
                    field.text += key.ch;
                break;
            case KeyEvent::Kind::Space:
                field.text += L' ';
                break;
            case KeyEvent::Kind::Enter:
                field.text += L'\n';
                break;
            case KeyEvent::Kind::Backspace:
                if (!field.text.empty())
                    field.text.pop_back();
                break;
            default:
                break;
            }
            return false;
        }

        // Characters as keys: ' ' Space, '\b' Backspace, '\n' Enter, 0x1B
        // the keep key (Esc), 0x01 the right-word key.
        void Type(std::wstring_view text)
        {
            for (wchar_t c : text)
            {
                KeyEvent key;
                switch (c)
                {
                case L' ': key.kind = KeyEvent::Kind::Space; break;
                case L'\b': key.kind = KeyEvent::Kind::Backspace; break;
                case L'\n': key.kind = KeyEvent::Kind::Enter; break;
                case 0x1B: key.kind = KeyEvent::Kind::Keep; break;
                case 0x01: key.kind = KeyEvent::Kind::TakeRight; break;
                default: key.kind = KeyEvent::Kind::Text; key.ch = c; break;
                }
                Press(key);
            }
        }

        // Text already in the field, not typed; the caret put after it.
        void Start(std::wstring text)
        {
            keys.OnFocusChanged();
            field.text = std::move(text);
            keys.OnCaretMoved();
        }

        void Language(Languages::Language language, const std::wstring &keyboard = L"qwerty")
        {
            host.choice.chosen = language;
            host.choice.languages = Languages::Bit(language);
            host.choice.autoDetect = false;
            session.SetKeyboardLayout(KeyboardNamed(keyboard));
        }

        FakeHost host;
        TypingSession session;
        FakeField field;
        KeyHandler keys;
    };

    std::wstring Visible(const std::wstring &text)
    {
        std::wstring out;
        for (wchar_t c : text)
            out += c == L'\n' ? std::wstring(L"\\n") : std::wstring(1, c);
        return out;
    }

    void CheckText(const wchar_t *what, const Typist &t, const std::wstring &expected)
    {
        Check(std::wstring(L"keys: ") + what + L" -> \"" + Visible(t.field.text) + L"\", expected \"" + Visible(expected) + L"\"",
            t.field.text == expected);
    }

    // Every "type this, press Space" case, typed key by key: the text before
    // the last word is put in as it is, the word typed letter by letter,
    // then Space. The same result as the engine's answer for the whole text
    // (prediction_tests' case run), now through the keys.
    void RunCasesThroughKeys(Typist &t, const std::string &path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
        {
            Check(L"keys: can't open " + Utf8ToWide(path), false);
            return;
        }
        std::string rawLine;
        int lineNumber = 0;
        int cases = 0;
        int differ = 0;
        while (std::getline(file, rawLine))
        {
            ++lineNumber;
            if (!rawLine.empty() && rawLine.back() == '\r')
                rawLine.pop_back();
            if (lineNumber == 1 && rawLine.rfind("\xEF\xBB\xBF", 0) == 0)
                rawLine.erase(0, 3);
            std::wstring line = Utf8ToWide(rawLine);
            if (line.empty() || line[0] == L'#')
                continue;
            auto fields = Split(line, L" | ");
            std::optional<CaseLanguage> language = fields.empty() ? std::nullopt : ParseCaseLanguage(fields[0]);
            if (fields.size() < 3 || !language)
                continue;
            // A detected language needs the words before it (tested below).
            if (language->main)
                continue;
            std::wstring typed = Unescape(fields[1]);
            std::wstring expected = Unescape(fields[2]) + L" ";

            t.Language(language->language, language->keyboard);
            t.host.choice.languages = language->written;
            // Nothing learned from the cases before.
            ++t.host.version;
            t.host.learned.clear();
            t.session.EnsureDictionariesLoaded();
            Suggestions whole = t.session.Read(typed, true).suggestions;
            size_t wordStart = whole.word.empty() ? typed.size() : whole.wordStart;
            t.Start(typed.substr(0, wordStart));
            t.Type(typed.substr(wordStart));
            TypingSession::Bar bar = t.field.bar;
            t.Type(L" ");
            ++cases;
            std::wstring where = L"suggestion_cases.txt:" + std::to_wstring(lineNumber) + L": ";
            bool same = t.field.text == expected;
            if (fields.size() == 4)
            {
                auto slots = Split(fields[3], L" / ");
                if (slots.size() == 2)
                {
                    std::wstring middle = slots[0] == L"-" ? L"" : slots[0];
                    std::wstring right = slots[1] == L"-" ? L"" : slots[1];
                    same = same && bar.middle == middle && bar.right == right;
                }
            }
            if (!same)
            {
                ++differ;
                Check(where + L"typed key by key: \"" + Visible(t.field.text) + L"\" (bar " + bar.middle + L" / " + bar.right +
                    L"), expected \"" + Visible(expected) + L"\"", false);
            }
        }
        Check(L"keys: all " + std::to_wstring(cases) + L" cases typed key by key give the engine's answer (" +
            std::to_wstring(differ) + L" differ)", cases > 500 && differ == 0);
    }
}

void RunTypingChecks(const std::wstring &dictionaryFolder, const std::string &casesPath)
{
    auto typist = std::make_unique<Typist>(dictionaryFolder);
    Typist &t = *typist;
    t.Language(Languages::Language::English);

    // Space applies a correction; Backspace right after gives the word back,
    // and Space then leaves it alone.
    t.Start(L"1 ");
    t.Type(L"teh ");
    CheckText(L"\"teh\" + Space", t, L"1 the ");
    t.Type(L"\b");
    CheckText(L"Backspace right after a correction", t, L"1 teh");
    t.Type(L" ");
    CheckText(L"Space after the undo keeps the word", t, L"1 teh ");

    // A mark applies the correction too, and a mark right after a
    // correction's space takes its place.
    t.Start(L"1 ");
    t.Type(L"teh,");
    CheckText(L"\"teh\" + comma", t, L"1 the,");
    t.Start(L"1 ");
    t.Type(L"teh ,");
    CheckText(L"\"teh\" + Space + comma", t, L"1 the,");
    t.Type(L"\b");
    CheckText(L"Backspace after the comma gives back the typed word", t, L"1 teh");

    // A field that leaves a trailing blank out of the text it reports
    // (LibreOffice): Backspace and a mark after a correction still find the
    // space Space wrote.
    t.field.hidesTrailingBlanks = true;
    t.Start(L"1 ");
    t.Type(L"teh ");
    CheckText(L"blanks not reported: \"teh\" + Space", t, L"1 the ");
    t.Type(L"\b");
    CheckText(L"blanks not reported: Backspace right after a correction", t, L"1 teh");
    t.Start(L"1 ");
    t.Type(L"teh ,");
    CheckText(L"blanks not reported: \"teh\" + Space + comma", t, L"1 the,");
    t.field.hidesTrailingBlanks = false;

    // An app that deletes on Backspace whatever we say (Chromium on the
    // Mac): the word comes back whole, after a space and after a mark.
    {
        auto fresh = std::make_unique<Typist>(dictionaryFolder);
        Typist &own = *fresh;
        own.Language(Languages::Language::English);
        own.field.backspaceReachesApp = true;
        own.Start(L"1 ");
        own.Type(L"teh \b");
        CheckText(L"Backspace reaches the app: right after a correction", own, L"1 teh");
        own.Type(L" ");
        CheckText(L"Backspace reaches the app: Space after the undo keeps the word", own, L"1 teh ");
        own.Start(L"1 ");
        own.Type(L"teh,\b");
        CheckText(L"Backspace reaches the app: after a comma", own, L"1 teh");
        own.Type(L"\b");
        CheckText(L"Backspace reaches the app: a plain one deletes once", own, L"1 te");
    }

    // The plan for a Space on a text that lags behind the keys: fewer
    // letters at the caret than typed in a row, or a text the front end
    // knows as an earlier state of what was typed. The word stays.
    {
        t.Start(L"1 teh");
        TypingSession::WordAtCaret at = t.session.Read(L"1 teh", true);
        Check(L"keys: a Space on the word just typed corrects it",
            t.session.PlanKey(TypingSession::KeyAction::Space, L' ', 3, at).apply);
        Check(L"keys: a longer word was typed since - left alone",
            !t.session.PlanKey(TypingSession::KeyAction::Space, L' ', 6, at).apply);
        Check(L"keys: the text is an earlier state of the typed one - left alone",
            !t.session.PlanKey(TypingSession::KeyAction::Space, L' ', 3, at, true).apply);
        Check(L"keys: the same for a mark",
            !t.session.PlanKey(TypingSession::KeyAction::Punctuation, L',', 3, at, true).apply);
    }

    // Esc: the bar goes, and Space leaves the word as typed.
    t.Start(L"1 ");
    t.Type(L"teh");
    Check(L"keys: the bar shows \"the\" for \"teh\", active", t.field.barShown && t.field.bar.middle == L"the" && t.field.bar.middleActive);
    t.Type(L"\x1b");
    Check(L"keys: Esc hides the bar", !t.field.barShown);
    t.Type(L" ");
    CheckText(L"Space after Esc keeps the word", t, L"1 teh ");

    // Any other key in between locks the correction in.
    t.Start(L"1 ");
    t.Type(L"teh a\b\b");
    CheckText(L"Backspace after another key only deletes", t, L"1 the");

    // A sentence start.
    t.Start(L"");
    t.Type(L"teh ");
    CheckText(L"\"teh\" at the start", t, L"The ");

    // A click on the bar: the typed word stays (and nothing is undone by a
    // Backspace after it), the middle goes in.
    t.Start(L"1 ");
    t.Type(L"teh");
    Check(L"keys: a click on the typed word", t.keys.OnBarClick(0) && t.field.text == L"1 teh ");
    t.Start(L"1 ");
    t.Type(L"teh");
    Check(L"keys: a click on the middle", t.keys.OnBarClick(1) && t.field.text == L"1 the ");

    // The right-word key takes the right word, when there is one.
    t.Start(L"1 ");
    t.Type(L"hou");
    std::wstring right = t.field.bar.right;
    t.Type(L"\x01");
    Check(L"keys: the right-word key takes \"" + right + L"\"", !right.empty() && t.field.text == L"1 " + right + L" ");

    // Off: every key is the app's.
    t.Start(L"1 ");
    t.field.active = false;
    t.Type(L"teh ");
    t.field.active = true;
    CheckText(L"off, \"teh\" + Space", t, L"1 teh ");

    // A word no list knows, typed and finished three times, is learned.
    ++t.host.version;
    t.host.learned.clear();
    for (int i = 0; i < 3; ++i)
    {
        t.Start(L"1 ");
        t.Type(L"Qwzxvy ");
    }
    Check(L"keys: an unknown word typed three times is learned", Utf8ToWide(t.host.learned).find(L"Qwzxvy") != std::wstring::npos);

    // A word in an alphabet none of the languages written uses (Cyrillic
    // here): no bar, Space leaves it, never learned, also when it is mixed
    // with Latin letters. Accented Latin letters are Latin.
    Check(L"scripts: accented and extended letters are Latin",
        Languages::ScriptOf(0x00DF) == Languages::Script::Latin && Languages::ScriptOf(0x00F1) == Languages::Script::Latin &&
        Languages::ScriptOf(0x1E9E) == Languages::Script::Latin && Languages::ScriptOf(0x0153) == Languages::Script::Latin);
    Check(L"scripts: Cyrillic, Greek, Hebrew and Arabic are their own, Thai and CJK letters are other ones",
        Languages::ScriptOf(0x0436) == Languages::Script::Cyrillic && Languages::ScriptOf(0x0457) == Languages::Script::Cyrillic && Languages::ScriptOf(0x03B1) == Languages::Script::Greek &&
        Languages::ScriptOf(0x1F00) == Languages::Script::Greek &&
        Languages::ScriptOf(0x0628) == Languages::Script::Arabic && Languages::ScriptOf(0x05D0) == Languages::Script::Hebrew &&
        Languages::ScriptOf(0x0E01) == Languages::Script::Other && Languages::ScriptOf(0x4E2D) == Languages::Script::Other);
    ++t.host.version;
    t.host.learned.clear();
    const std::wstring cyrillic = { 0x043F, 0x0440, 0x0438, 0x0432, 0x0435, 0x0442 };
    bool cyrillicBar = false;
    for (int i = 0; i < 3; ++i)
    {
        t.Start(L"1 ");
        t.Type(cyrillic.substr(0, 3));
        cyrillicBar = cyrillicBar || t.field.barShown;
        t.Type(cyrillic.substr(3) + L" ");
    }
    Check(L"keys: a Cyrillic word gets no bar", !cyrillicBar);
    CheckText(L"a Cyrillic word + Space", t, L"1 " + cyrillic + L" ");
    Check(L"keys: a Cyrillic word typed three times isn't learned", Utf8ToWide(t.host.learned).find(cyrillic) == std::wstring::npos);
    const std::wstring mixed = { L'h', 0x0430, L'u', L's' };
    t.Start(L"Das ist ein ");
    t.Type(mixed + L" ");
    CheckText(L"a word with a Cyrillic letter + Space", t, L"Das ist ein " + mixed + L" ");

    // English in the tray, Russian and Ukrainian ticked too: the alphabet
    // picks from the first word on, and between those two the letters only
    // one of them has.
    {
        using Languages::Language;
        t.Language(Language::English, L"ru");
        t.host.choice.languages = Languages::Bit(Language::English) | Languages::Bit(Language::Russian) | Languages::Bit(Language::Ukrainian);
        t.host.choice.autoDetect = true;
        ++t.host.version;
        t.host.learned.clear();
        // "chto privte" for "chto privet"
        t.Start(L"");
        t.Type(L"1 \x0447\x0442\x043E \x043F\x0440\x0438\x0432\x0442\x0435 ");
        CheckText(L"Russian from the first word on", t, L"1 \x0447\x0442\x043E \x043F\x0440\x0438\x0432\x0435\x0442 ");
        // "ya ne znayu shcho tse", then "ty": Ukrainian, then a Russian word
        const std::wstring ukrainian = L"\x042F \x043D\x0435 \x0437\x043D\x0430\x044E, \x0449\x043E \x0446\x0435 \x0457\x0457 ";
        t.Start(L"");
        t.Type(ukrainian + L"\x0442\x044B ");
        CheckText(L"a Russian word in Ukrainian text stays", t, ukrainian + L"\x0442\x044B ");
        t.Start(L"");
        t.Type(L"1 teh ");
        CheckText(L"Latin letters: still English", t, L"1 the ");
    }

    // German with an English name in it: detection is on English for the
    // last words, which stay as typed. Only while German is ticked.
    {
        using Languages::Language;
        const std::wstring sentence = L"Ich finde dass wir das mit dem Buy me a coffee etwas mehr prominent zeigen ";
        t.Language(Language::German, L"qwertz");
        t.host.choice.languages |= Languages::Bit(Language::English);
        t.host.choice.autoDetect = true;
        t.Start(L"");
        t.Type(sentence);
        CheckText(L"German around an English name", t, sentence);
        Check(L"keys: ... whose last word was judged as English", t.session.TypingLanguage() == Language::English);
        // Back to German after English: the first words are still judged as
        // English, and typos in them are fixed in German, which counts as
        // German for the words after.
        t.Start(L"");
        t.Type(L"I think we should do this together tomorrow ");
        Check(L"keys: English text is judged as English", t.session.TypingLanguage() == Language::English);
        t.Type(L"becuase eigentlcih ");
        CheckText(L"a typo of each language in English text", t,
            L"I think we should do this together tomorrow because eigentlich ");
        Check(L"keys: ... one German word isn't German yet", t.session.TypingLanguage() == Language::English);
        t.Type(L"vieleicht nciht wihctig schreibne zeigne nciht ");
        CheckText(L"German typos after English text", t,
            L"I think we should do this together tomorrow because eigentlich vielleicht nicht wichtig schreiben zeigen nicht ");
        t.Type(L"ihc");
        Check(L"keys: ... corrected, they bring German back", t.session.TypingLanguage() == Language::German);
        t.Language(Language::English, L"qwertz");
        t.Start(L"1 ");
        t.Type(L"eigentlcih zeigen ");
        CheckText(L"only German of the tray corrects in English text", t, L"1 eigentlcih teigen ");
        // English in the tray, back to it after German.
        t.host.choice.languages |= Languages::Bit(Language::German);
        t.host.choice.autoDetect = true;
        ++t.host.version;
        t.Start(L"");
        t.Type(L"Ich glaube wir sollten das morgen zusammen machen ");
        Check(L"keys: German text is judged as German", t.session.TypingLanguage() == Language::German);
        t.Type(L"becuase ");
        CheckText(L"an English typo after German text, English in the tray", t,
            L"Ich glaube wir sollten das morgen zusammen machen because ");
        t.Language(Language::English, L"qwertz");
        t.Start(L"1 ");
        t.Type(L"zeigen ");
        CheckText(L"a German word where only English is written", t, L"1 teigen ");
    }

    // French puts a space before ? ! : ; and after a word typed right it
    // stays.
    t.Language(Languages::Language::French, L"fr");
    for (const wchar_t *mark : { L"?", L"!", L":", L";" })
    {
        t.Start(L"1 ");
        t.Type(std::wstring(L"bonjour ") + mark);
        CheckText(L"French: a space before a mark stays", t, std::wstring(L"1 bonjour ") + mark);
        t.Start(L"1 ");
        t.Type(std::wstring(L"bonjuor ") + mark);
        CheckText(L"French: a space before a mark stays after a correction", t, std::wstring(L"1 bonjour ") + mark);
    }

    t.Start(L"1 ");
    t.Type(L"bonjuor ,");
    CheckText(L"French: a comma takes the space after a correction", t, L"1 bonjour,");

    // German, on the German keyboard.
    t.Language(Languages::Language::German, L"qwertz");
    t.Start(L"Das ist ein ");
    t.Type(L"haus ");
    CheckText(L"German \"haus\" + Space", t, L"Das ist ein Haus ");

    // A field that reports late (GTK on Wayland): whether a report is still
    // due for the keys passed on, and which keys wait for it.
    {
        PendingText pending;
        pending.Passed(0, L"h");
        Check(L"pending: nothing awaited before the first report", !pending.Due());
        pending.Reported(L"1 te");
        pending.Passed(0, L"h");
        Check(L"pending: a letter passed on is awaited", pending.Due());
        pending.Reported(L"1 te");
        Check(L"pending: the same report again is still old", pending.Due());
        pending.Reported(L"1 teh");
        Check(L"pending: the report with the letter is up to date", !pending.Due());
        pending.Passed(0, L"x");
        pending.Passed(0, L"y");
        pending.Reported(L"1 tehx");
        Check(L"pending: a report with the first of two letters still awaits the second", pending.Due());
        pending.Reported(L"1 tehxy");
        Check(L"pending: then the second", !pending.Due());
        pending.Passed(3, L"the ");
        Check(L"pending: an edit sent is awaited", pending.Due());
        pending.Reported(L"1 tehxy");
        pending.Reported(L"1 te");
        Check(L"pending: a report that matches nothing is taken as it is", !pending.Due());
        pending.Passed(0, L"a");
        pending.PassedBackspace();
        pending.Reported(L"1 te");
        Check(L"pending: a letter and its Backspace both done", !pending.Due());
        const std::wstring pair = { L'a', static_cast<wchar_t>(0xD83D), static_cast<wchar_t>(0xDE00) };
        pending.Reported(pair);
        pending.PassedBackspace();
        pending.Reported(L"a");
        Check(L"pending: Backspace takes a surrogate pair as one character", !pending.Due());
        pending.Reported(L"1 teh");
        pending.Passed(3, {});
        pending.Passed(0, L"the ");
        pending.Reported(L"1 ");
        Check(L"pending: a report between a replacement's deletion and its text still awaits the text", pending.Due());
        pending.Reported(L"1 the ");
        Check(L"pending: then the replacement is done", !pending.Due());
        pending.Passed(0, L"b");
        pending.Clear();
        Check(L"pending: nothing awaited after Clear", !pending.Due());
        // Whether a report is explained by what was passed on: a reset that
        // comes with it moved nothing.
        Check(L"pending: after Clear nothing is tracked", !pending.Tracking());
        Check(L"pending: a first report starts over", !pending.Reported(L"1 te"));
        pending.Passed(0, L"h");
        Check(L"pending: a report with the letter passed on is explained", pending.Reported(L"1 teh"));
        Check(L"pending: the same report again is explained", pending.Reported(L"1 teh"));
        pending.Passed(3, {});
        pending.Passed(0, L"the ");
        Check(L"pending: a report with our replacement is explained", pending.Reported(L"1 the "));
        Check(L"pending: text the keys don't explain (a click elsewhere) starts over", !pending.Reported(L"Hallo"));
        // Inserting or overwriting: told by the text after the caret on the
        // line once characters went in, and by the Insert key.
        PendingText field;
        Check(L"overwrite: a field inserts until something says otherwise", !field.MayOverwrite());
        field.InsertKey();
        Check(L"overwrite: after Insert it may overwrite", field.MayOverwrite());
        field.Reported(L"1 ", std::wstring(L"abcdef"));
        field.Passed(0, L"t");
        field.Reported(L"1 t", std::wstring(L"abcdef"));
        Check(L"overwrite: a letter that left the rest of the line alone was inserted", !field.MayOverwrite());
        field.InsertKey();
        field.Passed(0, L"e");
        field.Reported(L"1 te", std::wstring(L"bcdef"));
        Check(L"overwrite: a letter that took the next character was written over it", field.MayOverwrite());
        field.Passed(0, L"h");
        field.Reported(L"1 teh", std::wstring(L"bcdef"));
        Check(L"overwrite: then inserting again", !field.MayOverwrite());
        field.Passed(0, L"x");
        field.Reported(L"1 tehx", std::wstring(L"cdef"));
        Check(L"overwrite: switched by a menu, seen without the Insert key", field.MayOverwrite());
        field.NewField();
        Check(L"overwrite: another field after one that overwrote isn't known", field.MayOverwrite());
        field.Reported(L"x", std::wstring());
        field.Passed(0, L"y");
        field.Reported(L"xy", std::wstring());
        Check(L"overwrite: at the end of a line nothing tells", field.MayOverwrite());
        field.Reported(L"xy", std::wstring(L" z"));
        field.Passed(0, L"!");
        field.Reported(L"xy!", std::wstring(L" z"));
        Check(L"overwrite: text after the caret left alone tells it inserts", !field.MayOverwrite());
        field.NewField();
        Check(L"overwrite: another field after an inserting one inserts", !field.MayOverwrite());
        // GTK's two reports for each character typed over, the second key
        // passed on before the first one's reports.
        field.InsertKey();
        field.Reported(L"1 ", std::wstring(L"abcdef"));
        field.Passed(0, L"t");
        field.Passed(0, L"e");
        field.Reported(L"1 ", std::wstring(L"bcdef"));
        field.Reported(L"1 t", std::wstring(L"bcdef"));
        Check(L"overwrite: the old character gone first, then the new one there", field.MayOverwrite());
        field.Reported(L"1 t", std::wstring(L"cdef"));
        field.Reported(L"1 te", std::wstring(L"cdef"));
        Check(L"overwrite: still so once both letters are in", field.MayOverwrite());
        field.Passed(0, L"h");
        field.Reported(L"1 te", std::wstring(L"def"));
        field.Reported(L"1 teh", std::wstring(L"def"));
        Check(L"overwrite: and after the next one", field.MayOverwrite());
        field.Passed(0, L"x");
        field.Reported(L"1 tehx", std::wstring(L"def"));
        Check(L"overwrite: until a letter leaves the rest alone", !field.MayOverwrite());
    }
    {
        KeyEvent space;
        space.kind = KeyEvent::Kind::Space;
        KeyEvent letter;
        letter.kind = KeyEvent::Kind::Text;
        letter.ch = L'e';
        KeyEvent comma = letter;
        comma.ch = L',';
        KeyEvent backspace;
        backspace.kind = KeyEvent::Kind::Backspace;
        KeyEvent take;
        take.kind = KeyEvent::Kind::TakeRight;
        t.Language(Languages::Language::English);
        t.Start(L"1 ");
        t.Type(L"w");
        Check(L"decides: Space, a correcting mark and the right-word key wait for the text",
            t.keys.DecidesOnText(space) && t.keys.DecidesOnText(comma) && t.keys.DecidesOnText(take));
        Check(L"decides: a letter and a plain Backspace don't",
            !t.keys.DecidesOnText(letter) && !t.keys.DecidesOnText(backspace));
        t.Type(L"\b");
        t.Type(L"teh ");
        Check(L"decides: Backspace right after a correction does", t.keys.DecidesOnText(backspace));
        t.Type(L"\b");
        CheckText(L"Backspace right after a correction, asked first", t, L"1 teh");
    }

    // Words decided late: typed again from the first changed word on.
    {
        using LateChanges::Change;
        // "teh " 20 characters before the caret, "weahter " 12: both, the
        // nearer one alone, or none, by the keys allowed.
        std::wstring before = L"1 I think teh weahter is nice ";
        std::vector<Change> changes{ { 16, 3, L"the", false }, { 8, 7, L"weather", false } };
        LateChanges::Typing both = LateChanges::Plan(before, changes, 96);
        Check(L"late: every word changed where the keys allow it",
            both.first == 0 && both.backspaces == 19 && both.text == L"he weather is nice ");
        LateChanges::Typing nearer = LateChanges::Plan(before, changes, 32);
        Check(L"late: too many keys - the word nearer the caret alone",
            nearer.first == 1 && nearer.backspaces == 13 && nearer.text == L"ther is nice ");
        LateChanges::Typing none = LateChanges::Plan(before, changes, 20);
        Check(L"late: no word within the keys allowed", none.first == changes.size() && none.text.empty());
        Check(L"late: nothing to change", LateChanges::Plan(before, {}, 96).first == 0);

        // A word that grows, the caret right behind its key.
        LateChanges::Typing grows = LateChanges::Plan(L"1 dont ", { { 0, 4, L"don't", false } }, 96);
        Check(L"late: a word that grows", grows.first == 0 && grows.backspaces == 2 && grows.text == L"'t ");
        // A mark typed after the space takes the space's place.
        std::wstring withMark = L"1 teh ,";
        LateChanges::Apply(withMark, { 1, 3, L"the", true });
        Check(L"late: a mark after the space takes its place", withMark == L"1 the,");
        // A change that doesn't fit the text is left out.
        std::wstring tooShort = L"teh ";
        LateChanges::Apply(tooShort, { 9, 3, L"the", false });
        LateChanges::Apply(tooShort, { 0, 9, L"the", false });
        Check(L"late: a change outside the text is left out", tooShort == L"teh ");
    }

    // The app's waits, for the diagnostics file.
    {
        AppLag::Unreported unreported;
        int keys = -1;
        Check(L"lag: no key typed, no wait", unreported.Reported(1000, keys) == 0 && keys == 0);
        unreported.KeyTyped(1000);
        unreported.KeyTyped(1060);
        unreported.KeyTyped(1120);
        Check(L"lag: from the first key typed since the last report", unreported.Reported(4000, keys) == 3000 && keys == 3);
        Check(L"lag: a report starts over", unreported.Reported(4100, keys) == 0 && keys == 0);
        unreported.KeyTyped(5000);
        unreported.Forget();
        Check(L"lag: the caret went elsewhere", unreported.Reported(9000, keys) == 0);

        AppLag::Sparse lines;
        Check(L"lag: a short wait is no line", !lines.Worth(1000, AppLag::kFeltMs - 1));
        Check(L"lag: a wait that is felt is one", lines.Worth(2000, 600));
        Check(L"lag: the keys behind it waited for the same", !lines.Worth(2010, 540));
        Check(L"lag: a longer wait soon after is a line", lines.Worth(3000, 4400));
        Check(L"lag: and a shorter one again later", lines.Worth(20000, 600));
        Check(L"lag: minutes are no wait for the app", !lines.Worth(900000, AppLag::kNoWaitMs + 1));
    }

    // How fast the app shows keys, and how many it is sent for words decided
    // late.
    {
        AppLag::Pace pace;
        Check(L"pace: unknown before anything was shown", pace.Ms() < 0.0);
        Check(L"pace: unknown gets the careful number of keys", LateChanges::KeysFor(pace.Ms()) == 32);

        // Keeping up: each key shown right after it.
        pace.KeyTyped(1000);
        pace.Reported(1004, 0);
        pace.KeyTyped(1060);
        pace.Reported(1066, 0);
        Check(L"pace: a key shown right away", pace.Ms() == 6.0);
        Check(L"pace: a quick app gets every key", LateChanges::KeysFor(pace.Ms()) == 96);

        // A hang: nothing for three seconds, then eleven keys at once. It
        // says nothing about how fast the app takes keys.
        for (int key = 0; key < 11; ++key)
            pace.KeyTyped(1200 + 60 * key);
        pace.Reported(4200, 0);
        Check(L"pace: a hang is no evidence", pace.Ms() == 6.0);
        // One key typed into a hang looks like a slow app, for that key.
        pace.KeyTyped(5000);
        pace.Reported(8000, 0);
        Check(L"pace: one key typed into a hang changes nothing", pace.Ms() == 6.0);
        pace.KeyTyped(8100);
        pace.Reported(8105, 0);
        pace.KeyTyped(9000);
        pace.Reported(11000, 0);
        Check(L"pace: nor do two of four keys", pace.Ms() == 6.0);
        pace.KeyTyped(12000);
        pace.Reported(14000, 0);
        Check(L"pace: three of the last five keys slow is slow", pace.Ms() == 2000.0);

        // A page that takes 150 ms for every key falls behind and shows them
        // one by one.
        AppLag::Pace slow;
        for (int key = 0; key < 8; ++key)
            slow.KeyTyped(1000 + 60 * key);
        slow.Reported(1450, 5);
        Check(L"pace: the first report while behind is no evidence", slow.Ms() < 0.0);
        slow.Reported(1600, 4);
        Check(L"pace: behind, one key a report", slow.Ms() == 150.0);
        slow.Reported(1900, 2);
        Check(L"pace: behind, two keys in one report", slow.Ms() == 150.0);
        Check(L"pace: a slow page gets the keys of a second and a half", LateChanges::KeysFor(slow.Ms()) == 10);
        slow.Reported(2050, 1);
        slow.Reported(2200, 0);
        Check(L"pace: the last key while catching up counts too", slow.Ms() == 150.0);

        // The text is no earlier state of the keys: the next report starts
        // over, what is known stays.
        slow.KeyTyped(3000);
        slow.Reported(3600, -1);
        slow.KeyTyped(3700);
        slow.Reported(3710, 0);
        Check(L"pace: nothing from a text the app changed itself", slow.Ms() == 150.0);
        slow.KeyTyped(3800);
        slow.Reported(3820, 0);
        slow.KeyTyped(3900);
        slow.Reported(3915, 0);
        Check(L"pace: two quick keys on a slow page change nothing", slow.Ms() == 150.0);
        slow.KeyTyped(4000);
        slow.Reported(4010, 0);
        Check(L"pace: three of the last five do", slow.Ms() == 20.0);
        slow.Forget();
        slow.KeyTyped(5000);
        slow.Reported(9000, 0);
        Check(L"pace: the caret went elsewhere, the next report starts over", slow.Ms() == 20.0);

        // A quick page turns slow, and the browser reports several keys at
        // once: one such report is enough.
        AppLag::Pace turned;
        for (int key = 0; key < 6; ++key)
        {
            turned.KeyTyped(1000 + 60 * key);
            turned.Reported(1003 + 60 * key, 0);
        }
        Check(L"pace: quick at first", turned.Ms() == 3.0);
        turned.Forget();
        for (int key = 0; key < 23; ++key)
            turned.KeyTyped(2000 + 62 * key);
        turned.Reported(4000, 8);
        Check(L"pace: the first report after the caret was elsewhere says nothing", turned.Ms() == 3.0);
        turned.Reported(5200, 0);
        Check(L"pace: eight keys in one report at 150 ms each", turned.Ms() == 150.0 && LateChanges::KeysFor(turned.Ms()) == 10);

        // Our own keys: that many, shown after that long.
        AppLag::Pace own;
        own.OwnKeys(7, 1050);
        Check(L"pace: from our own keys", own.Ms() == 150.0);
        own.OwnKeys(0, 500);
        Check(L"pace: no keys, no evidence", own.Ms() == 150.0);
        own.OwnKeys(2, 1);
        Check(L"pace: two quick ones of five change nothing", own.Ms() == 150.0);
        own.OwnKeys(38, 19);
        Check(L"pace: the last keys count", own.Ms() == 0.5);

        Check(L"keys: 16 ms a key is every key", LateChanges::KeysFor(15.0) == 96 && LateChanges::KeysFor(16.0) == 93);
        Check(L"keys: a very slow page gets a few", LateChanges::KeysFor(500.0) == 3);
        Check(L"keys: a page slower than the time allowed gets none", LateChanges::KeysFor(2000.0) == 0);

        // The slow page of the typing tests: three words to change, keys for
        // the last one only.
        std::vector<LateChanges::Change> changes = {
            { 17, 3, L"the", false }, { 12, 4, L"want", false }, { 0, 4, L"some", false } };
        LateChanges::Typing typing = LateChanges::Plan(L"1 teh wnat didn't sone ", changes, LateChanges::KeysFor(150.0));
        Check(L"keys: on a slow page only the last word is typed again",
            typing.first == 2 && typing.backspaces == 3 && typing.text == L"me ");
        typing = LateChanges::Plan(L"1 teh wnat didn't sone ", changes, LateChanges::KeysFor(6.0));
        Check(L"keys: on a quick page all three", typing.first == 0 && typing.backspaces == 20 && typing.text == L"he want didn't some ");
    }

    // Hindi in Latin letters: left alone while it's ticked, from the next
    // word on, in a language loaded later too, and no longer after.
    {
        Typist hindi(dictionaryFolder);
        auto typed = [&](const wchar_t *text)
        {
            hindi.Start(L"1 ");
            hindi.Type(text);
            return hindi.field.text;
        };
        Check(L"hinglish off: aur becomes air", typed(L"aur ") == L"1 air ");
        hindi.host.choice.hinglish = true;
        std::wstring sentence = typed(L"yaar kya hai aur teh office ");
        Check(L"hinglish: its words stay, English typos are fixed", sentence == L"1 yaar kya hai aur the office ");
        hindi.Start(L"");
        hindi.Type(L"kya ");
        CheckText(L"hinglish: a sentence starts with a capital", hindi, L"Kya ");
        hindi.host.choice.languages |= Languages::Bit(Languages::Language::Spanish);
        hindi.host.choice.chosen = Languages::Language::Spanish;
        hindi.host.choice.autoDetect = false;
        Check(L"hinglish: in a language loaded later too", typed(L"raha ") == L"1 raha ");
        hindi.host.choice.chosen = Languages::Language::English;
        hindi.host.choice.hinglish = false;
        Check(L"hinglish off again: aur becomes air", typed(L"aur ") == L"1 air ");
        Check(L"hinglish: by default in India only", Languages::KeepsHinglishByDefault(L"IN") &&
            !Languages::KeepsHinglishByDefault(L"DE") && !Languages::KeepsHinglishByDefault(L""));
    }

    // Sentence starts left as typed: nouns, names and "I" keep their capital,
    // a capital typed stays, and it counts in a language loaded later too.
    {
        Typist small(dictionaryFolder);
        auto typed = [&](const wchar_t *text)
        {
            small.Start(L"");
            small.Type(text);
            return small.field.text;
        };
        Check(L"sentence starts on: hello becomes Hello", typed(L"hello ") == L"Hello ");
        small.host.choice.sentenceStarts = false;
        Check(L"sentence starts off: they stay small", typed(L"hello there. u ") == L"hello there. u ");
        Check(L"sentence starts off: corrections come small", typed(L"teh ") == L"the ");
        Check(L"sentence starts off: a capital typed stays", typed(L"Teh ") == L"The ");
        Check(L"sentence starts off: the pronoun and names keep theirs", typed(L"i know peter ") == L"I know Peter ");
        small.host.choice.languages |= Languages::Bit(Languages::Language::German);
        small.host.choice.chosen = Languages::Language::German;
        small.host.choice.autoDetect = false;
        Check(L"sentence starts off: in a language loaded later, nouns keep theirs",
            typed(L"das haus ") == L"das Haus " && typed(L"haus ") == L"Haus ");
        small.host.choice.sentenceStarts = true;
        Check(L"sentence starts on again", typed(L"das haus ") == L"Das Haus ");
    }

    // The preferred spelling: from the next word on, both ways, and in an
    // engine loaded only after it was picked.
    {
        using Languages::Spelling;
        Typist spelling(dictionaryFolder);
        auto typed = [&](const wchar_t *text)
        {
            spelling.Start(L"1 ");
            spelling.Type(text);
            return spelling.field.text;
        };
        Check(L"spelling, both: as the list ranks them", typed(L"centr ") == L"1 center ");
        spelling.host.choice.spelling = Spelling::British;
        Check(L"spelling, British: centre", typed(L"centr ") == L"1 centre ");
        Check(L"spelling, British: center typed in full stays", typed(L"center ") == L"1 center ");
        spelling.host.choice.spelling = Spelling::American;
        Check(L"spelling, American: color", typed(L"colur ") == L"1 color ");
        spelling.host.choice.spelling = Spelling::Both;
        Check(L"spelling, both again: colour", typed(L"colur ") == L"1 colour ");
        Typist later(dictionaryFolder);
        later.host.choice.spelling = Spelling::British;
        later.Start(L"1 ");
        later.Type(L"centr ");
        CheckText(L"spelling: picked before the first word", later, L"1 centre ");
        Check(L"spelling: by the region", Languages::DefaultSpelling(L"US") == Spelling::American &&
            Languages::DefaultSpelling(L"IN") == Spelling::British && Languages::DefaultSpelling(L"GB") == Spelling::British &&
            Languages::DefaultSpelling(L"DE") == Spelling::Both && Languages::DefaultSpelling(L"CA") == Spelling::Both);
    }

    RunCasesThroughKeys(t, casesPath);
}
