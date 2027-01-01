// TapCorrect as an IBus input method engine: the bar, Space, marks,
// Backspace and Esc in every app that uses IBus (GNOME, KDE with IBus,
// Xfce; X11 and Wayland). What happens is decided by KeyHandler and
// TypingSession (src/typing), the same as on Windows; this file only
// connects them to IBus: keys in, the text before the caret, replacing it,
// and the bar: IBus' candidate list where a GNOME Shell extension draws it
// like the Windows bar (see packaging/linux), the engine's own window on
// other X11 desktops (x11_bar.h).
//
// One process for every app: IBus makes one engine object per text field
// that has used it, and they all share one TypingSession, so the word lists
// are in memory once.
//
// Usage: ibus-engine-tapcorrect --ibus   (started by ibus-daemon)
//        ibus-engine-tapcorrect          (registers itself; for tests)
//        ibus-engine-tapcorrect --xml    (prints its IBus component)
//        ibus-engine-tapcorrect --setup  (once per user at login, see
//                                         desktop_setup.h; --setup-again
//                                         ignores that it has run)
#include <ibus.h>

#include <array>
#include <cstring>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>

#include "desktop_setup.h"
#include "excluded_apps.h"
#include "focused_app.h"
#include "spoken_word.h"
#include "key_handler.h"
#include "keyboard_rows.h"
#include "linux_settings.h"
#include "../common/star_hint.h"
#include "star_hint_file.h"
#include "system_accent.h"
#include "pending_text.h"
#include "typed_keys.h"
#include "typing_session.h"
#include "utf8.h"
#include "x11_bar.h"

class Engine;

namespace
{
    constexpr const char *kEngineName = "tapcorrect";
    constexpr const char *kBusName = "org.freedesktop.IBus.TapCorrect";
    // Ctrl tapped on its own (pressed and released within this time, no
    // other key between) takes the right word.
    constexpr gint64 kTapMaxMicroseconds = 300 * 1000;
    // How long a key that decides something waits for the app to report
    // the keys before it (see PendingText); then it goes on the text as
    // reported, as without waiting.
    constexpr guint kReportWaitMilliseconds = 150;
    constexpr size_t kTypedTailMax = 32;
    constexpr gint64 kSettledMicroseconds = 1000000;
    constexpr gint64 kLateMicroseconds = 2000000;
    // A reset this soon after a key is taken as the app's answer to that
    // key (see Engine::Reset); a later one as the caret moved.
    constexpr gint64 kResetAfterKeyMicroseconds = 250 * 1000;

    // What TypingSession asks of Linux: the settings file, the files in
    // the data folder.
    class LinuxHost : public TypingHost
    {
    public:
        const LinuxSettings &Settings()
        {
            // A stat per call: cheap, and the settings menu or another
            // program may have changed the file.
            long long stamp = FileStamp(LinuxPaths::SettingsFile());
            if (!_loaded || stamp != _settingsStamp)
            {
                _settings = LinuxSettings::Load(LinuxPaths::SettingsFile());
                _settingsStamp = stamp;
                _loaded = true;
            }
            return _settings;
        }

        LanguageChoice ReadLanguageChoice() override
        {
            const LinuxSettings &settings = Settings();
            LanguageChoice choice;
            choice.chosen = settings.language;
            choice.languages = settings.languages;
            choice.autoDetect = settings.autoDetect;
            choice.sentenceStarts = settings.sentenceStarts;
            choice.hinglish = settings.hinglish;
            choice.spelling = settings.spelling;
            return choice;
        }
        long LearnedWordsVersion() override
        {
            return static_cast<long>(FileStamp(LinuxPaths::LearnedWordsFile()) * 31 + FileStamp(LinuxPaths::ShortcutsFile()));
        }
        bool ShortcutsOn() override { return Settings().shortcuts; }
        std::wstring DictionaryFolder() override
        {
            std::string folder = LinuxPaths::DictionaryFolder().string() + "/";
            return Utf8ToWide(folder);
        }
        std::string ReadLearnedWords() override { return ReadWholeFile(LinuxPaths::LearnedWordsFile()); }
        std::string ReadShortcuts() override { return ReadWholeFile(LinuxPaths::ShortcutsFile()); }
        void SaveLearnedLines(std::string lines) override { AppendToFile(LinuxPaths::LearnedWordsFile(), lines); }
        void SaveTakeBack(std::wstring word) override
        {
            AppendToFile(LinuxPaths::LearnedWordsFile(), LearnedWords::TakeBackLine(word));
        }

    private:
        LinuxSettings _settings;
        long long _settingsStamp = 0;
        bool _loaded = false;
    };

    void ClickOnFocused(int index);

    // The one session of this process.
    struct Shared
    {
        Shared()
        {
            keyboard.Start([this] { session.SetKeyboardLayout(keyboard.Layout()); });
            if (window)
                window->SetClickHandler(ClickOnFocused);
            session.SetKeyboardLayout(keyboard.Layout());
        }
        LinuxHost host;
        TypingSession session{ host };
        KeyboardRows keyboard;
        FocusedApp app;
        // The bar drawn here (nullptr: the panel draws it), and the engine
        // whose field has the focus, which owns it.
        std::unique_ptr<X11Bar> window = X11Bar::OpenIfWanted();
        Engine *focused = nullptr;

        // Whether the app with the keyboard is one TapCorrect does nothing
        // in. Asked at every key, so the answer is kept until the app or
        // the list changes.
        bool AppExcluded()
        {
            long long stamp = FileStamp(LinuxPaths::ExcludedAppsFile());
            if (!_listLoaded || stamp != _listStamp)
            {
                _list = ExcludedApps::Load(LinuxPaths::ExcludedAppsFile());
                _listStamp = stamp;
            }
            else if (app.Version() == _appVersion)
                return _excluded;
            _listLoaded = true;
            _appVersion = app.Version();
            _excluded = _list.Excludes(app.Ids());
            return _excluded;
        }

    private:
        ExcludedApps _list;
        long long _listStamp = 0;
        bool _listLoaded = false;
        unsigned _appVersion = 0;
        bool _excluded = false;
    };
    Shared &TheShared()
    {
        static Shared *shared = new Shared();
        return *shared;
    }

    bool GermanTexts()
    {
        const char *lang = std::getenv("LANG");
        return lang != nullptr && std::strncmp(lang, "de", 2) == 0;
    }
}

// The engine object IBus makes per text field.

struct TapCorrectEngine
{
    IBusEngineSimple parent;
    Engine *engine;
};

struct TapCorrectEngineClass
{
    IBusEngineSimpleClass parent;
};

G_DEFINE_TYPE(TapCorrectEngine, tapcorrect_engine, IBUS_TYPE_ENGINE_SIMPLE)

class Engine : public TextField
{
public:
    explicit Engine(IBusEngine *ibus)
        : _ibus(ibus)
        , _keys(TheShared().session, *this)
    {
        _table = ibus_lookup_table_new(3, 0, TRUE, FALSE);
        g_object_ref_sink(_table);
        ibus_lookup_table_set_orientation(_table, IBUS_ORIENTATION_HORIZONTAL);
    }
    ~Engine() override
    {
        StopWaiting();
        if (TheShared().focused == this)
        {
            TheShared().focused = nullptr;
            if (TheShared().window)
                TheShared().window->Hide();
        }
        g_object_unref(_table);
        if (_properties != nullptr)
            g_object_unref(_properties);
    }

    // TextField
    bool Active() override
    {
        return _proseField && TheShared().host.Settings().enabled && !TheShared().AppExcluded();
    }

    bool TextBeforeCaret(size_t chars, std::wstring &text, bool &reachesStart) override
    {
        if ((_ibus->client_capabilities & IBUS_CAP_SURROUNDING_TEXT) == 0)
            return false;
        IBusText *surrounding = nullptr;
        guint cursor = 0;
        guint anchor = 0;
        ibus_engine_get_surrounding_text(_ibus, &surrounding, &cursor, &anchor);
        std::wstring before;
        std::wstring afterLine;
        if (!BeforeCaret(surrounding, cursor, anchor, before, _nothingAfter, &afterLine))
            return false;
        _lineEndsAtCaret = afterLine.empty();
        reachesStart = before.size() <= chars;
        text = reachesStart ? before : before.substr(before.size() - chars);
        _lastBefore = text;
        return true;
    }

    bool ReplaceBeforeCaret(size_t count, const std::wstring &text, size_t hidden) override
    {
        // A field that may overwrite would take characters after the caret
        // over with the commit (see PendingText::MayOverwrite); at the end
        // of a line there are none.
        if (_pending.MayOverwrite() && !_lineEndsAtCaret)
            return false;
        // IBus counts characters: a pair of surrogates is one.
        if (count > _lastBefore.size())
            return false;
        // An app that answers later than a key waits: the deletion would
        // take what was typed since. The word stays as typed.
        if (!TextHasTypedKeys(_lastBefore, _typedTail.substr(0, _typedTail.size() - std::min(hidden, _typedTail.size()))))
            return false;
        guint characters = 0;
        for (size_t i = _lastBefore.size() - count; i < _lastBefore.size(); ++i)
        {
            if ((_lastBefore[i] & 0xFC00) != 0xDC00)
                ++characters;
        }
        // Never past the text the app reported: GNOME Shell on Wayland
        // aborts on a deletion outside it (and takes the session along).
        if (characters > 0)
            ibus_engine_delete_surrounding_text(_ibus, -static_cast<gint>(characters), characters);
        if (!text.empty())
            ibus_engine_commit_text(_ibus, ibus_text_new_from_string(WideToUtf8(text).c_str()));
        // Characters right after the caret that the app leaves out of the
        // text it reports go by the app's own Delete key, after the text
        // above (forwarded keys reach the app after the commit and don't
        // come back to the engine).
        if (_nothingAfter)
        {
            for (size_t i = 0; i < hidden; ++i)
            {
                ibus_engine_forward_key_event(_ibus, IBUS_KEY_Delete, kDeleteKeycode, 0);
                ibus_engine_forward_key_event(_ibus, IBUS_KEY_Delete, kDeleteKeycode, IBUS_RELEASE_MASK);
            }
        }
        _lastBefore.resize(_lastBefore.size() - count);
        _lastBefore += text;
        _typedTail.resize(_typedTail.size() - std::min(count + hidden, _typedTail.size()));
        Typed(text);
        // The app may report the text between the deletion and the commit.
        _pending.Passed(count, {});
        if (!text.empty())
            _pending.Passed(0, text);
        SpokenWord::Say(text);
        return true;
    }

    void ShowBar(const TypingSession::Bar &bar) override
    {
        const LinuxSettings &settings = TheShared().host.Settings();
        if (!settings.bar)
        {
            HideBar();
            return;
        }
        // Always three slots, in the bar's order: the typed word in quotes,
        // the middle (highlighted when Space takes it), the right word.
        std::wstring slots[3] = { L"\"" + bar.word + L"\"", bar.middle, bar.right };
        const BarLook::Look look = LookNow(settings.look);
        if (X11Bar *window = TheShared().window.get())
        {
            TheShared().focused = this;
            window->Show({ WideToUtf8(slots[0]), WideToUtf8(slots[1]), WideToUtf8(slots[2]) }, bar.middleActive,
                { look, settings.compact, settings.opacity, settings.highlightMargin }, Caret(), bar.RightToLeft());
            return;
        }
        ibus_lookup_table_clear(_table);
        // The panel lays its candidates out in the direction of the system's
        // language: turned round where the word's is the other one.
        _reversed = bar.RightToLeft() != SystemIsRightToLeft();
        auto value = [](Bar::Color c) { return static_cast<guint>(BarLook::ToNumber(c)); };
        for (int i = 0; i < 3; ++i)
        {
            const std::wstring &slot = slots[_reversed ? 2 - i : i];
            IBusText *text = ibus_text_new_from_string(WideToUtf8(slot).c_str());
            // The highlight's colors go along as text attributes, for any
            // panel that shows them.
            if (&slot == &slots[1] && bar.middleActive)
            {
                ibus_text_append_attribute(text, IBUS_ATTR_TYPE_BACKGROUND, value(look.active.fill), 0, -1);
                ibus_text_append_attribute(text, IBUS_ATTR_TYPE_FOREGROUND, value(look.active.text), 0, -1);
            }
            ibus_lookup_table_append_candidate(_table, text);
            // The rest of the look for the GNOME extension, in the order it
            // reads them (extension.js), on an empty label: other panels
            // show nothing of it.
            IBusText *label = ibus_text_new_from_static_string("");
            if (i == 0)
            {
                const BarLook::Palette &p = look.palette;
                // Appended one by one ibus_text_append_attribute would drop
                // them: they cover no letter.
                IBusAttrList *colors = ibus_attr_list_new();
                for (guint number : { value(p.background), value(p.border), value(p.divider), value(p.hover), value(p.text),
                         static_cast<guint>(settings.compact), static_cast<guint>(settings.opacity.background),
                         static_cast<guint>(settings.opacity.words), static_cast<guint>(settings.highlightMargin) })
                    ibus_attr_list_append(colors, ibus_attribute_new(IBUS_ATTR_TYPE_FOREGROUND, number, 0, 0));
                ibus_text_set_attributes(label, colors);
            }
            // In its place: clearing the table leaves the labels.
            ibus_lookup_table_set_label(_table, static_cast<guint>(i), label);
        }
        ibus_lookup_table_set_cursor_pos(_table, 1);
        ibus_lookup_table_set_cursor_visible(_table, bar.middleActive);
        ibus_engine_update_lookup_table(_ibus, _table, TRUE);
    }

    void HideBar() override
    {
        if (X11Bar *window = TheShared().window.get())
        {
            if (TheShared().focused == this)
                window->Hide();
            return;
        }
        ibus_engine_hide_lookup_table(_ibus);
    }

    // The app tells where its caret is, after the keys that moved it.
    void CursorMoved()
    {
        X11Bar *window = TheShared().window.get();
        if (window != nullptr && TheShared().focused == this && window->Visible())
            window->MoveTo(Caret());
    }

    // IBus
    gboolean ProcessKey(guint keyval, guint keycode, guint state)
    {
        // Keys after one that waits for the app's report wait behind it, in
        // order. Modifiers on their own go on: the app keeps their state.
        if (!_held.empty() && !IsModifier(keyval))
        {
            if ((state & IBUS_RELEASE_MASK) == 0)
                _tap = {};
            _held.push_back({ false, keyval, keycode, state });
            return TRUE;
        }
        return Handle(keyval, keycode, state, false);
    }

    // The app reported the text around the caret.
    void Reported(IBusText *text, guint cursor, guint anchor)
    {
        std::wstring before;
        bool nothingAfter = true;
        bool expected = false;
        std::wstring afterLine;
        bool settled = _pending.Tracking() && !_pending.Due();
        if ((_ibus->client_capabilities & IBUS_CAP_SURROUNDING_TEXT) != 0 && BeforeCaret(text, cursor, anchor, before, nothingAfter, &afterLine))
            expected = _pending.Reported(std::move(before), std::move(afterLine));
        else
            _pending.Clear();
        if (!expected)
            _reportsExpected = false;
        if (!expected && settled)
            ForgetTyped();
        // A reset waits for this report: the text as the keys left it means
        // nothing moved the caret.
        if (_resetPending)
        {
            _resetPending = false;
            if (!expected)
            {
                CaretMoved();
                return;
            }
        }
        if (_pending.Due())
            return;
        // The bar follows the text as reported now, before a held key asks
        // it whether Space or a mark corrects.
        if (_staleBar)
        {
            _staleBar = false;
            _keys.OnTextCaughtUp();
        }
        if (!_held.empty())
            Replay(false);
    }

private:
    // A key, now or when it stops waiting (replay: it was held, the app
    // hasn't seen it, and it goes to the app forwarded unless eaten here).
    // True: the app doesn't get it.
    gboolean Handle(guint keyval, guint keycode, guint state, bool replay)
    {
        bool release = (state & IBUS_RELEASE_MASK) != 0;
        if (release)
        {
            // The release of a key whose press was eaten is eaten too.
            if (_eatenKeyval != 0 && keyval == _eatenKeyval)
            {
                _eatenKeyval = 0;
                return TRUE;
            }
            if (IsControl(keyval) && _tap.down && g_get_monotonic_time() - _tap.since <= kTapMaxMicroseconds)
            {
                _tap = {};
                KeyEvent take;
                take.kind = KeyEvent::Kind::TakeRight;
                // The release stays the app's: a modifier it never sees
                // released would stick. The right word itself waits like a
                // key when the app's report is due.
                if (!replay)
                    SettleReset();
                if (!_held.empty() || (!replay && Active() && _pending.Due()))
                    Hold({ true, keyval, keycode, state });
                else
                    _keys.OnKey(take);
            }
            else if (IsControl(keyval))
                _tap = {};
            return Parent(keyval, keycode, state);
        }

        KeyEvent key = Map(keyval, state);
        if (!replay && key.kind != KeyEvent::Kind::Modifier)
            SettleReset();
        if (key.kind != KeyEvent::Kind::Modifier)
        {
            // Nothing typed this long ago is still on its way; the app may
            // have changed it itself since, or the caret stands elsewhere.
            if (g_get_monotonic_time() - _lastKeyAt > kSettledMicroseconds && !_pending.Due())
                ForgetTyped();
            _lastKeyAt = g_get_monotonic_time();
        }
        // Insert switches GTK's text widgets and LibreOffice to overwriting.
        if ((keyval == IBUS_KEY_Insert || keyval == IBUS_KEY_KP_Insert) &&
            (state & (IBUS_SHIFT_MASK | IBUS_CONTROL_MASK | IBUS_MOD1_MASK | IBUS_MOD4_MASK | IBUS_SUPER_MASK)) == 0)
            _pending.InsertKey();
        if (key.kind == KeyEvent::Kind::Text && (state & IBUS_SHIFT_MASK) == 0 && TheShared().keyboard.See(keycode, key.ch))
            TheShared().session.SetKeyboardLayout(TheShared().keyboard.Layout());
        // Ctrl alone, with nothing else held: maybe a tap.
        if (IsControl(keyval) && (state & (IBUS_SHIFT_MASK | IBUS_MOD1_MASK | IBUS_MOD4_MASK | IBUS_SUPER_MASK)) == 0)
        {
            if (!_tap.down)
                _tap = { true, g_get_monotonic_time() };
        }
        else if (key.kind != KeyEvent::Kind::Modifier || !IsControl(keyval))
            _tap = {};

        // A key that decides on the text waits until the app has reported
        // the keys before it.
        if (!replay && Active() && _pending.Due() && _keys.DecidesOnText(key))
        {
            Hold({ false, keyval, keycode, state });
            return TRUE;
        }
        if (WriteLigature(key, keycode, replay))
        {
            _eatenKeyval = keyval;
            return TRUE;
        }
        // The bar for a letter typed now comes from a report without the
        // last keys: it follows the report once that catches up.
        if (key.kind != KeyEvent::Kind::Modifier)
            _staleBar = key.kind == KeyEvent::Kind::Text && key.ch != 0 && _pending.Due();
        if (_keys.OnKey(key))
        {
            _eatenKeyval = keyval;
            _staleBar = false;
            return TRUE;
        }
        gboolean handled = PassOn(key, keyval, keycode, state);
        NotePassed(key, handled);
        return handled;
    }

    // An Arabic keyboard has a key for lam and alef together. X11 names it
    // after the one character that shows the two joined, which no word is
    // written with, and the app would write just that. So the key becomes the
    // two letters it stands for: written here, or, behind keys that were held
    // and forwarded (a commit would overtake them), forwarded as two keys.
    bool WriteLigature(const KeyEvent &key, guint keycode, bool replay)
    {
        if (key.kind != KeyEvent::Kind::Text || _composing)
            return false;
        guint alef = 0;
        switch (key.ch)
        {
        case 0xFEF5: alef = IBUS_KEY_Arabic_maddaonalef; break;
        case 0xFEF7: alef = IBUS_KEY_Arabic_hamzaonalef; break;
        case 0xFEF9: alef = IBUS_KEY_Arabic_hamzaunderalef; break;
        case 0xFEFB: alef = IBUS_KEY_Arabic_alef; break;
        default: return false;
        }
        std::wstring letters;
        for (guint keyval : { static_cast<guint>(IBUS_KEY_Arabic_lam), alef })
        {
            KeyEvent letter;
            letter.kind = KeyEvent::Kind::Text;
            letter.ch = static_cast<wchar_t>(ibus_keyval_to_unicode(keyval));
            letters += letter.ch;
            _staleBar = _pending.Due();
            _keys.OnKey(letter);
            NotePassed(letter, FALSE);
            if (replay)
            {
                ibus_engine_forward_key_event(_ibus, keyval, keycode, 0);
                ibus_engine_forward_key_event(_ibus, keyval, keycode, IBUS_RELEASE_MASK);
            }
        }
        if (!replay)
            ibus_engine_commit_text(_ibus, ibus_text_new_from_string(WideToUtf8(letters).c_str()));
        return true;
    }

    // IBusEngineSimple commits every character above ASCII itself. Such a
    // commit overtakes keys forwarded just before it, and nothing says what
    // the app's text will be. So a letter with a key of its own goes to the
    // app as any other, unless a dead key or Compose came before it.
    gboolean PassOn(const KeyEvent &key, guint keyval, guint keycode, guint state)
    {
        if (key.kind == KeyEvent::Kind::Text && key.ch > 0x7F && !_composing)
            return FALSE;
        gboolean handled = Parent(keyval, keycode, state);
        if (key.kind != KeyEvent::Kind::Modifier)
            _composing = handled != FALSE;
        return handled;
    }

    // The text changed or the caret moved without a key. Not believed right
    // after a report came too late: then it is more likely an old state.
    void ForgetTyped()
    {
        if (g_get_monotonic_time() - _lastLateAt > kLateMicroseconds)
            _typedTail.clear();
    }

    void Typed(std::wstring_view text)
    {
        _typedTail += text;
        if (_typedTail.size() > kTypedTailMax)
            _typedTail.erase(0, _typedTail.size() - kTypedTailMax);
    }

    // What a key that went to the app will do to the text before the caret
    // there, for PendingText; what only the app knows clears it.
    void NotePassed(const KeyEvent &key, gboolean handled)
    {
        if (handled)
        {
            // IBusEngineSimple took it (a dead key, compose).
            _pending.Clear();
            _typedTail.clear();
            return;
        }
        switch (key.kind)
        {
        case KeyEvent::Kind::Modifier:
        case KeyEvent::Kind::Keep:
            return;
        case KeyEvent::Kind::Space:
            _pending.Passed(0, L" ");
            Typed(L" ");
            return;
        case KeyEvent::Kind::Backspace:
            _pending.PassedBackspace();
            if (!_typedTail.empty())
                _typedTail.pop_back();
            return;
        case KeyEvent::Kind::Text:
            // A tab may move to the next field; a dead key types nothing yet.
            if (key.ch != 0 && key.ch != L'\t')
            {
                _pending.Passed(0, std::wstring_view(&key.ch, 1));
                Typed(std::wstring_view(&key.ch, 1));
                return;
            }
            _pending.Clear();
            _typedTail.clear();
            return;
        default:
            _pending.Clear();
            _typedTail.clear();
            return;
        }
    }

    struct Held
    {
        bool takeRight;
        guint keyval;
        guint keycode;
        guint state;
    };

    void Hold(const Held &held)
    {
        _held.push_back(held);
        if (_waitSource == 0)
        {
            _waitSource = StartWait();
            AskForReport();
        }
    }

    // GTK on Wayland sends the field's text to the compositor only together
    // with an input-method change: after the app has taken a key, a
    // replacement of ours, or Delete, the report waits for the next one,
    // which is the key held here. An empty commit is such a change and
    // types nothing (GTK inserts nothing; Firefox drops an empty commit
    // outside a composition), so the app reports the text it has now.
    // GTK's text widgets delete a selection before inserting a commit, and
    // in overwrite mode the character after the caret: a selection can't be
    // there (its report ends the wait, and the held key would replace it
    // anyway), overwrite mode can, so then the wait goes without asking.
    void AskForReport()
    {
        if (_pending.MayOverwrite())
            return;
        ibus_engine_commit_text(_ibus, ibus_text_new_from_static_string(""));
    }

    // Below the bus messages: a report that is already here (the engine was
    // busy, loading the word lists) is read before the wait counts as over.
    guint StartWait()
    {
        return g_timeout_add_full(G_PRIORITY_DEFAULT_IDLE, kReportWaitMilliseconds, OnWaitOver, this, nullptr);
    }

    void StopWaiting()
    {
        if (_waitSource != 0)
            g_source_remove(_waitSource);
        _waitSource = 0;
    }

    static gboolean OnWaitOver(gpointer data)
    {
        Engine *self = static_cast<Engine *>(data);
        self->_waitSource = 0;
        // The report didn't come in time: the keys go on the text as
        // reported, as without waiting, and no report is awaited until the
        // app sends the next one (an app that reports seldom isn't slowed
        // down on every key).
        self->_pending.Clear();
        self->_lastLateAt = g_get_monotonic_time();
        self->Replay(true);
        return G_SOURCE_REMOVE;
    }

    // The held keys, in order; one that decides waits again while the app's
    // report is still due (not the first after a wait that is over).
    void Replay(bool forceFirst)
    {
        StopWaiting();
        bool force = forceFirst;
        while (!_held.empty())
        {
            Held held = _held.front();
            if (!force && Active() && _pending.Due() && Decides(held))
            {
                _waitSource = StartWait();
                return;
            }
            force = false;
            _held.pop_front();
            if (held.takeRight)
            {
                KeyEvent take;
                take.kind = KeyEvent::Kind::TakeRight;
                _keys.OnKey(take);
                continue;
            }
            if (!Handle(held.keyval, held.keycode, held.state, true))
                ibus_engine_forward_key_event(_ibus, held.keyval, held.keycode, held.state);
        }
    }

    bool Decides(const Held &held)
    {
        if (held.takeRight)
            return true;
        if ((held.state & IBUS_RELEASE_MASK) != 0)
            return false;
        return _keys.DecidesOnText(Map(held.keyval, held.state));
    }

    // A key comes while a reset still waits for the app's report: nothing
    // tells it was harmless, so it counts as before. Then the reports from
    // here on are compared with this key's effect.
    void SettleReset()
    {
        if (_resetPending)
        {
            _resetPending = false;
            CaretMoved();
        }
        _reportsExpected = true;
    }

    // The caret moved without a key of ours, or nothing says it didn't.
    void CaretMoved()
    {
        Flush();
        ForgetTyped();
        _keys.OnCaretMoved();
    }

    // The field changes, loses the focus or moves its caret: held keys go
    // to the app as they are, decided on nothing (the text read now may be
    // another field's), and what the app will report is unknown from here.
    void Flush()
    {
        StopWaiting();
        while (!_held.empty())
        {
            Held held = _held.front();
            _held.pop_front();
            if (held.takeRight)
                continue;
            if ((held.state & IBUS_RELEASE_MASK) != 0 && _eatenKeyval != 0 && held.keyval == _eatenKeyval)
            {
                _eatenKeyval = 0;
                continue;
            }
            ibus_engine_forward_key_event(_ibus, held.keyval, held.keycode, held.state);
        }
        _pending.Clear();
        _staleBar = false;
    }

public:

    void FocusIn()
    {
        _resetPending = false;
        Flush();
        _pending.NewField();
        _typedTail.clear();
        TheShared().focused = this;
        TheShared().app.FieldFocused();
        _keys.OnFocusChanged();
        // The coffee's and the star's lines come after a week, the star's
        // goes once clicked (common/star_hint.h).
        const long long now = StarHintFile::Now();
        const bool coffee = StarHintFile::IsWeekOver(now), star = StarHintFile::IsDue(now);
        if (_properties == nullptr || coffee != _coffeeInMenu || star != _starInMenu)
        {
            _coffeeInMenu = coffee;
            _starInMenu = star;
            BuildProperties();
        }
        ibus_engine_register_properties(_ibus, _properties);
        // Ask the app for the text around the caret from now on.
        ibus_engine_get_surrounding_text(_ibus, nullptr, nullptr, nullptr);
    }
    void FocusOut()
    {
        _resetPending = false;
        Flush();
        _keys.OnFocusChanged();
        HideBar();
    }
    // The app resets the input method when its caret moved, and some apps
    // after every key (Firefox, once the engine has asked for the text, on
    // any selection change it didn't make through the input method). So a
    // reset right after a key is decided by the text: when every report
    // since that key is what the keys and edits passed on explain, it waits
    // for the next report and counts only if that one isn't explained
    // either. A reset with no key just before it (a click) counts at once,
    // so the bar doesn't stay behind.
    void Reset()
    {
        if (_pending.Tracking() && _reportsExpected && g_get_monotonic_time() - _lastKeyAt <= kResetAfterKeyMicroseconds)
        {
            _resetPending = true;
            return;
        }
        _resetPending = false;
        CaretMoved();
    }
    // index: the segment, not its place in the panel.
    void CandidateClicked(guint index) { _keys.OnBarClick(static_cast<int>(index)); }
    void PanelClicked(guint place) { CandidateClicked(_reversed && place < 3 ? 2 - place : place); }

    static bool SystemIsRightToLeft()
    {
        static const bool rightToLeft = []
        {
            const std::string language = std::string(g_get_language_names()[0]).substr(0, 2);
            return language == "ar" || language == "he" || language == "fa" || language == "ur";
        }();
        return rightToLeft;
    }

    // Only fields for prose: not passwords, PINs, numbers, URLs, e-mail
    // addresses, names or terminals - phone keyboards switch off there too.
    void ContentType(guint purpose, guint hints)
    {
        // A field the app marks private (an incognito window, a secret
        // that isn't a password field) is left alone like a password
        // field: nothing shown, corrected or learned.
        bool prose = (purpose == IBUS_INPUT_PURPOSE_FREE_FORM || purpose == IBUS_INPUT_PURPOSE_ALPHA) &&
                     (hints & IBUS_INPUT_HINT_PRIVATE) == 0;
        if (!prose)
            Flush();
        _proseField = prose;
        if (!_proseField)
            _keys.OnCaretMoved();
    }

    void PropertyActivate(const gchar *name, guint state)
    {
        LinuxSettings settings = TheShared().host.Settings();
        std::string prop = name;
        bool on = state == PROP_STATE_CHECKED;
        if (prop == "enabled")
            settings.enabled = on;
        else if (prop == "autodetect")
            settings.autoDetect = on;
        else if (prop == "settings")
        {
            OpenSettingsWindow();
            return;
        }
        else if (prop == "coffee")
        {
            g_app_info_launch_default_for_uri_async(StarHint::CoffeeUrl(GermanTexts()), nullptr, nullptr, nullptr, nullptr);
            return;
        }
        else if (prop == "star")
        {
            StarHintFile::SetAnswered();
            g_app_info_launch_default_for_uri_async(StarHint::kUrl, nullptr, nullptr, nullptr, nullptr);
            return;
        }
        else if (prop.rfind("language.", 0) == 0 && on)
        {
            if (auto language = Languages::FromShortCode(Utf8ToWide(prop.substr(9))))
            {
                settings.language = *language;
                settings.languages |= Languages::Bit(*language);
            }
        }
        else
            return;
        settings.Save(LinuxPaths::SettingsFile());
        if (!settings.enabled)
            _keys.OnCaretMoved();
    }

private:
    static bool IsControl(guint keyval) { return keyval == IBUS_KEY_Control_L || keyval == IBUS_KEY_Control_R; }
    static bool IsModifier(guint keyval) { return Map(keyval, 0).kind == KeyEvent::Kind::Modifier; }

    // The text before the caret in a report (the caret counted in
    // characters, not bytes), and the rest of the caret's line after it;
    // false for a selection or a caret past the end.
    static bool BeforeCaret(IBusText *text, guint cursor, guint anchor, std::wstring &before, bool &nothingAfter,
                            std::wstring *afterLine = nullptr)
    {
        if (text == nullptr || cursor != anchor)
            return false;
        const gchar *all = ibus_text_get_text(text);
        if (all == nullptr)
            return false;
        glong length = g_utf8_strlen(all, -1);
        if (static_cast<glong>(cursor) > length)
            return false;
        const gchar *caret = g_utf8_offset_to_pointer(all, cursor);
        before = Utf8ToWide(std::string(all, caret - all));
        nothingAfter = static_cast<glong>(cursor) == length;
        if (afterLine != nullptr)
        {
            const gchar *end = std::strchr(caret, '\n');
            *afterLine = Utf8ToWide(end != nullptr ? std::string(caret, end - caret) : std::string(caret));
        }
        return true;
    }

    gboolean Parent(guint keyval, guint keycode, guint state)
    {
        IBusEngineClass *parent = IBUS_ENGINE_CLASS(tapcorrect_engine_parent_class);
        return parent->process_key_event(_ibus, keyval, keycode, state);
    }

    // A key as KeyHandler sees it.
    static KeyEvent Map(guint keyval, guint state)
    {
        KeyEvent key;
        bool ctrl = (state & IBUS_CONTROL_MASK) != 0;
        bool alt = (state & IBUS_MOD1_MASK) != 0;
        bool shift = (state & IBUS_SHIFT_MASK) != 0;
        bool super = (state & (IBUS_MOD4_MASK | IBUS_SUPER_MASK)) != 0;
        switch (keyval)
        {
        case IBUS_KEY_Shift_L: case IBUS_KEY_Shift_R: case IBUS_KEY_Control_L: case IBUS_KEY_Control_R:
        case IBUS_KEY_Alt_L: case IBUS_KEY_Alt_R: case IBUS_KEY_Meta_L: case IBUS_KEY_Meta_R:
        case IBUS_KEY_Super_L: case IBUS_KEY_Super_R: case IBUS_KEY_Hyper_L: case IBUS_KEY_Hyper_R:
        case IBUS_KEY_Caps_Lock: case IBUS_KEY_ISO_Level3_Shift: case IBUS_KEY_ISO_Level5_Shift:
        case IBUS_KEY_Num_Lock:
            key.kind = KeyEvent::Kind::Modifier;
            return key;
        default:
            break;
        }
        if ((keyval == IBUS_KEY_z || keyval == IBUS_KEY_Z) && ctrl && !alt && !shift)
        {
            key.kind = KeyEvent::Kind::Undo;
            return key;
        }
        if (((keyval == IBUS_KEY_v || keyval == IBUS_KEY_V) && ctrl && !alt) ||
            (keyval == IBUS_KEY_Insert && shift && !ctrl && !alt))
        {
            key.kind = KeyEvent::Kind::Paste;
            return key;
        }
        if (ctrl || alt || super)
        {
            key.kind = KeyEvent::Kind::Shortcut;
            return key;
        }
        switch (keyval)
        {
        case IBUS_KEY_space: case IBUS_KEY_KP_Space:
            key.kind = KeyEvent::Kind::Space;
            return key;
        case IBUS_KEY_BackSpace:
            key.kind = KeyEvent::Kind::Backspace;
            return key;
        case IBUS_KEY_Return: case IBUS_KEY_KP_Enter: case IBUS_KEY_ISO_Enter:
            key.kind = KeyEvent::Kind::Enter;
            return key;
        case IBUS_KEY_Escape:
            key.kind = KeyEvent::Kind::Keep;
            return key;
        case IBUS_KEY_Tab: case IBUS_KEY_ISO_Left_Tab:
            key.kind = KeyEvent::Kind::Text;
            key.ch = L'\t';
            return key;
        default:
            break;
        }
        // Dead keys (an accent typed first) type nothing yet.
        if (keyval >= 0xfe50 && keyval <= 0xfe93)
        {
            key.kind = KeyEvent::Kind::Text;
            key.ch = 0;
            return key;
        }
        gunichar ch = ibus_keyval_to_unicode(keyval);
        if (ch != 0 && ch <= 0xFFFF && ch >= 0x20 && ch != 0x7F)
        {
            key.kind = KeyEvent::Kind::Text;
            key.ch = static_cast<wchar_t>(ch);
            return key;
        }
        // Arrows, Home, End, Page Up, Delete, F-keys: the caret or the
        // text after it changes in a way only the app knows.
        key.kind = KeyEvent::Kind::Move;
        return key;
    }

    // The settings window, installed beside the engine; empty if it isn't.
    static std::string SettingsProgram()
    {
        std::error_code error;
        std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", error);
        if (error)
            return {};
        std::filesystem::path program = self.parent_path() / "tapcorrect-settings";
        return std::filesystem::exists(program, error) ? program.string() : std::string();
    }

    static void OpenSettingsWindow()
    {
        std::string program = SettingsProgram();
        if (program.empty())
            return;
        // It is a single instance: a second start shows the open window.
        gchar *argv[] = { const_cast<gchar *>(program.c_str()), nullptr };
        GError *error = nullptr;
        if (!g_spawn_async(nullptr, argv, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, &error))
        {
            g_warning("tapcorrect: the settings window didn't start: %s", error->message);
            g_error_free(error);
        }
    }

    // The engine's menu in the desktop's input source indicator: on/off,
    // the language, language detection, and the settings window.
    void BuildProperties()
    {
        bool german = GermanTexts();
        const LinuxSettings &settings = TheShared().host.Settings();
        if (_properties != nullptr)
            g_object_unref(_properties);
        _properties = ibus_prop_list_new();
        g_object_ref_sink(_properties);
        // First, as on Windows. The menu shows only text: the cup (U+2615)
        // and the star (U+2B50) are characters.
        auto line = [&](const char *name, const char *text) {
            ibus_prop_list_append(_properties, ibus_property_new(name, PROP_TYPE_NORMAL, ibus_text_new_from_static_string(text),
                nullptr, nullptr, TRUE, TRUE, PROP_STATE_UNCHECKED, nullptr));
        };
        if (_coffeeInMenu)
            line("coffee", german ? "\xE2\x98\x95 Kaffee spendieren" : "\xE2\x98\x95 Buy me a coffee");
        if (_starInMenu)
            line("star", german ? "\xE2\xAD\x90 Stern auf GitHub geben" : "\xE2\xAD\x90 Give a star on GitHub");
        ibus_prop_list_append(_properties, ibus_property_new("enabled", PROP_TYPE_TOGGLE,
            ibus_text_new_from_static_string(german ? "TapCorrect an" : "TapCorrect on"), nullptr, nullptr, TRUE, TRUE,
            settings.enabled ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED, nullptr));
        IBusPropList *languages = ibus_prop_list_new();
        for (const Languages::Info &info : Languages::kTable)
        {
            std::string name = "language." + WideToUtf8(info.shortCode);
            std::string label = WideToUtf8(german ? info.germanName : info.englishName);
            ibus_prop_list_append(languages, ibus_property_new(name.c_str(), PROP_TYPE_RADIO,
                ibus_text_new_from_string(label.c_str()), nullptr, nullptr, TRUE, TRUE,
                settings.language == info.language ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED, nullptr));
        }
        ibus_prop_list_append(_properties, ibus_property_new("language", PROP_TYPE_MENU,
            ibus_text_new_from_static_string(german ? "Sprache" : "Language"), nullptr, nullptr, TRUE, TRUE,
            PROP_STATE_UNCHECKED, languages));
        ibus_prop_list_append(_properties, ibus_property_new("autodetect", PROP_TYPE_TOGGLE,
            ibus_text_new_from_static_string(german ? "Sprache automatisch erkennen" : "Detect the language"), nullptr, nullptr,
            TRUE, TRUE, settings.autoDetect ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED, nullptr));
        if (!SettingsProgram().empty())
            ibus_prop_list_append(_properties, ibus_property_new("settings", PROP_TYPE_NORMAL,
                ibus_text_new_from_static_string(german ? "Einstellungen..." : "Settings..."), nullptr, nullptr, TRUE, TRUE,
                PROP_STATE_UNCHECKED, nullptr));
    }

    struct Tap
    {
        bool down = false;
        gint64 since = 0;
    };

    // The caret as the app last told it, in root window coordinates.
    Bar::Rect Caret() const
    {
        const IBusRectangle &area = _ibus->cursor_area;
        return { area.x, area.y, area.x + area.width, area.y + area.height };
    }

    IBusEngine *_ibus;
    KeyHandler _keys;
    IBusLookupTable *_table = nullptr;
    bool _reversed = false; // the panel has the slots the other way round
    IBusPropList *_properties = nullptr;
    bool _coffeeInMenu = false;
    bool _starInMenu = false;
    std::wstring _lastBefore;
    // Nothing reported after the caret at the last read.
    bool _nothingAfter = true;
    // IBus key codes are the kernel's (evdev): Delete.
    static constexpr guint kDeleteKeycode = 111;
    bool _proseField = true;
    guint _eatenKeyval = 0;
    Tap _tap;
    // What the app will report once it has the keys passed on, keys held
    // until it has, the wait's timer, and whether the bar was shown from a
    // report without the last letters.
    PendingText _pending;
    std::deque<Held> _held;
    guint _waitSource = 0;
    bool _staleBar = false;
    // Every report since the last key was explained by what was passed on,
    // and a reset waits for the next report to tell whether it counts.
    bool _reportsExpected = false;
    bool _resetPending = false;
    // IBusEngineSimple took the last key: a dead key or Compose.
    bool _composing = false;
    // The last characters typed in a row, our corrections included: a
    // correction needs the reported text to end in them.
    std::wstring _typedTail;
    // When a report last came later than a key waits (never yet: long ago).
    gint64 _lastLateAt = -kLateMicroseconds;
    gint64 _lastKeyAt = 0;
    // The caret's line ends at the caret, at the last read.
    bool _lineEndsAtCaret = true;
};

namespace
{
    Engine *Of(IBusEngine *engine) { return reinterpret_cast<TapCorrectEngine *>(engine)->engine; }

    gboolean OnProcessKeyEvent(IBusEngine *engine, guint keyval, guint keycode, guint state)
    {
        return Of(engine)->ProcessKey(keyval, keycode, state);
    }
    void OnFocusIn(IBusEngine *engine) { Of(engine)->FocusIn(); }
    void OnFocusOut(IBusEngine *engine) { Of(engine)->FocusOut(); }
    void OnReset(IBusEngine *engine) { Of(engine)->Reset(); }
    void OnDisable(IBusEngine *engine) { Of(engine)->FocusOut(); }
    void OnCandidateClicked(IBusEngine *engine, guint index, guint, guint) { Of(engine)->PanelClicked(index); }
    void OnSetCursorLocation(IBusEngine *engine, gint x, gint y, gint w, gint h)
    {
        // IBus keeps the rectangle in cursor_area before this is called.
        IBusEngineClass *parent = IBUS_ENGINE_CLASS(tapcorrect_engine_parent_class);
        if (parent->set_cursor_location != nullptr)
            parent->set_cursor_location(engine, x, y, w, h);
        Of(engine)->CursorMoved();
    }
    void OnSetContentType(IBusEngine *engine, guint purpose, guint hints) { Of(engine)->ContentType(purpose, hints); }
    void OnPropertyActivate(IBusEngine *engine, const gchar *name, guint state) { Of(engine)->PropertyActivate(name, state); }
    void OnSetSurroundingText(IBusEngine *engine, IBusText *text, guint cursor, guint anchor)
    {
        // Kept by IBus itself (ibus_engine_get_surrounding_text); the bar
        // follows the keys, the caret moving is told by reset. The report
        // also says whether the keys passed on have reached the app.
        IBusEngineClass *parent = IBUS_ENGINE_CLASS(tapcorrect_engine_parent_class);
        if (parent->set_surrounding_text != nullptr)
            parent->set_surrounding_text(engine, text, cursor, anchor);
        Of(engine)->Reported(text, cursor, anchor);
    }
}

namespace
{
    // A click on the bar drawn here goes to the field that has the focus.
    void ClickOnFocused(int index)
    {
        if (TheShared().focused != nullptr)
            TheShared().focused->CandidateClicked(static_cast<guint>(index));
    }
}

static void tapcorrect_engine_init(TapCorrectEngine *self)
{
    self->engine = new Engine(IBUS_ENGINE(self));
}

static void tapcorrect_engine_destroy(IBusObject *object)
{
    TapCorrectEngine *self = reinterpret_cast<TapCorrectEngine *>(object);
    delete self->engine;
    self->engine = nullptr;
    IBUS_OBJECT_CLASS(tapcorrect_engine_parent_class)->destroy(object);
}

static void tapcorrect_engine_class_init(TapCorrectEngineClass *klass)
{
    IBusObjectClass *objectClass = IBUS_OBJECT_CLASS(klass);
    objectClass->destroy = tapcorrect_engine_destroy;
    IBusEngineClass *engineClass = IBUS_ENGINE_CLASS(klass);
    engineClass->process_key_event = OnProcessKeyEvent;
    engineClass->focus_in = OnFocusIn;
    engineClass->focus_out = OnFocusOut;
    engineClass->reset = OnReset;
    engineClass->disable = OnDisable;
    engineClass->candidate_clicked = OnCandidateClicked;
    engineClass->set_cursor_location = OnSetCursorLocation;
    engineClass->set_content_type = OnSetContentType;
    engineClass->property_activate = OnPropertyActivate;
    engineClass->set_surrounding_text = OnSetSurroundingText;
}

namespace
{
    IBusComponent *MakeComponent(const char *exec)
    {
        IBusComponent *component = ibus_component_new(kBusName, "TapCorrect", "1.0", "GPL-3.0", "TapCorrect",
            "https://tapcorrect.com", exec, "tapcorrect");
        IBusEngineDesc *engine = ibus_engine_desc_new_varargs(
            "name", kEngineName,
            "longname", "TapCorrect",
            "description", "Autocorrect and word suggestions",
            "language", "other",
            "license", "GPL-3.0",
            "author", "TapCorrect",
            "icon", "tapcorrect",
            "layout", "default",
            "symbol", "TC",
            "rank", 0,
            nullptr);
        ibus_component_add_engine(component, engine);
        return component;
    }

    void OnDisconnected(IBusBus *, gpointer) { ibus_quit(); }
}

int main(int argc, char **argv)
{
    bool byDaemon = false;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--ibus") == 0)
            byDaemon = true;
        else if (std::strcmp(argv[i], "--setup") == 0 || std::strcmp(argv[i], "--setup-again") == 0)
        {
            SetUpDesktop(std::strcmp(argv[i], "--setup-again") == 0);
            return 0;
        }
        else if (std::strcmp(argv[i], "--xml") == 0)
        {
            IBusComponent *component = MakeComponent("/usr/lib/tapcorrect/ibus-engine-tapcorrect --ibus");
            GString *xml = g_string_new(nullptr);
            ibus_component_output(component, xml, 0);
            std::fputs(xml->str, stdout);
            g_string_free(xml, TRUE);
            return 0;
        }
    }

    ibus_init();
    IBusBus *bus = ibus_bus_new();
    if (!ibus_bus_is_connected(bus))
    {
        std::fputs("ibus-engine-tapcorrect: no IBus daemon to connect to\n", stderr);
        return 1;
    }
    g_signal_connect(bus, "disconnected", G_CALLBACK(OnDisconnected), nullptr);
    // The word lists before the first key: loading them takes longer than a
    // key waits for the app, and the first word would stay as typed.
    TheShared().session.EnsureDictionariesLoaded();
    StarHintFile::NoteStart(StarHintFile::Now());
    TheShared().session.Read({}, true);
    IBusFactory *factory = ibus_factory_new(ibus_bus_get_connection(bus));
    ibus_factory_add_engine(factory, kEngineName, tapcorrect_engine_get_type());
    if (byDaemon)
        ibus_bus_request_name(bus, kBusName, 0);
    else
    {
        std::string self = argv[0];
        ibus_bus_register_component(bus, MakeComponent(self.c_str()));
    }
    ibus_main();
    return 0;
}
