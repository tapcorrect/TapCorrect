// The typing logic every front end shares (src/typing): TypingSession and
// KeyHandler, driven key by key through a text field kept in memory - what
// an input method on Linux or the Mac does, and the same decisions the
// Windows text service makes through TSF. Portable, like the rest of
// prediction_tests.
#include "typing_checks.h"

#include "test_support.h"

#include "../src/prediction/utf8.h"
#include "../src/typing/key_handler.h"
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
        void ShowBar(const TypingSession::Bar &shown) override { bar = shown; barShown = true; }
        void HideBar() override { bar = TypingSession::Bar{}; barShown = false; }

        bool active = true;
        bool hidesTrailingBlanks = false;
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
            if (eaten)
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
            std::optional<Languages::Language> language = fields.empty() ? std::nullopt
                : Languages::FromShortCode(fields[0].substr(0, fields[0].find(L'/')));
            if (fields.size() < 3 || !language)
                continue;
            std::wstring keyboard = fields[0].find(L'/') == std::wstring::npos ? L"qwerty" : fields[0].substr(fields[0].find(L'/') + 1);
            std::wstring typed = Unescape(fields[1]);
            std::wstring expected = Unescape(fields[2]) + L" ";

            t.Language(*language, keyboard);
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
    Check(L"scripts: Cyrillic, Greek, Arabic and CJK letters are not",
        Languages::ScriptOf(0x0436) == Languages::Script::Other && Languages::ScriptOf(0x03B1) == Languages::Script::Other &&
        Languages::ScriptOf(0x0628) == Languages::Script::Other && Languages::ScriptOf(0x4E2D) == Languages::Script::Other);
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

    RunCasesThroughKeys(t, casesPath);
}
