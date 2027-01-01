#pragma once

#include "shortcuts.h"
#include "../prediction/languages.h"
#include "../ui/bar_look.h"

// Cross-process language selection, shared between PredictiveInputTray.exe
// (the only writer - owns the shared-memory section for its whole
// lifetime) and every PredictiveInputTIP.dll instance (readers - one per
// host process with a focused text field; there can be many at once).
//
// Deliberately NOT tied to which TSF language profile/keyboard layout is
// active (Win+Space): the language is an independent choice
// controlled from a tray icon, since someone bilingual doesn't
// necessarily switch OS keyboard layout when switching which language
// they're typing in.
namespace LanguageState
{
    // The languages and their numbers: prediction/languages.h.
    using Language = Languages::Language;
    constexpr int kLanguageCount = Languages::kCount;
    constexpr unsigned Bit(Language language) { return Languages::Bit(language); }

    // The currently selected language. Cheap: a shared-memory read when
    // the tray app is running (the common case), a registry read as a
    // fallback if it isn't (e.g. not started yet). Defaults to English if
    // neither is available (first run, nothing configured yet).
    Language Read();

    // The languages the user writes in (Bit per language, ticked in the
    // settings): only these are detected and cycled through. Shared memory,
    // registry fallback; English and German under a tray built before the
    // field. The selected language is always among them.
    unsigned ReadLanguages();
    // Tray-app-only: the saved choice, by default the languages ticked for
    // everyone and the Windows language (Languages::DefaultTicked).
    unsigned LanguagesSetting();
    void WriteLanguages(unsigned languages);
    // Tray-app-only: whether this user never had a tray running. Before the
    // first of these settings is written.
    bool IsNewUser();
    // Tray-app-only: the languages a new user starts with (Languages::DetectedOn).
    unsigned DetectedLanguages();

    // Whether words of Hindi in Latin letters are left as typed
    // (Languages::KeepsHinglishByDefault). Shared memory; off without the
    // tray or under one built before the field.
    bool IsHinglishOn();
    bool IsHinglishSetting();
    void WriteHinglish(bool on);

    // American or British spelling (Languages::Spelling), by default the
    // region's. Shared memory; both without the tray or under one built
    // before the field.
    Languages::Spelling ReadSpelling();
    Languages::Spelling SpellingSetting();
    void WriteSpelling(Languages::Spelling spelling);

    // Tray-app-only: persists (registry, for next launch) and publishes
    // (shared memory, for every already-running TIP instance to pick up
    // immediately) a language change. Creates the shared-memory section on
    // first call and keeps it open for the rest of the process's lifetime.
    void Write(Language language);

    // "Start with Windows" for this user, tray-app-only: their own entry
    // (HKCU Run key) or, when TapCorrect was installed for every user of
    // the PC, the entry for all (HKLM Run key), which only administrators
    // can change. Switching it off then is a setting of this user: Windows
    // still starts the tray, with "--autostart", and it exits at once.
    bool IsAutoStartEnabled();
    void SetAutoStartEnabled(bool enabled);
    // Tray start: with an entry for all, this user's own one is removed, so
    // Windows doesn't start the tray twice (the second start would open the
    // settings window).
    void RemoveDoubleAutoStart();

    // True only when the tray app is currently running AND its "Enabled"
    // setting is on AND this process isn't on the user's exclusion list
    // (see app_exclusions.h). Deliberately has NO registry fallback (unlike
    // Read()): if the tray isn't running, this is always false, and the TIP
    // treats that as "act as if not installed" - no popup, no key
    // interception.
    bool IsActive();

    // Tray-app-only: tells every TIP instance that the exclusion list
    // changed, so each re-checks its own process on its next IsActive().
    // Called by AppExclusions::Publish, after it published the new list.
    void PublishExclusionsChanged();
    // Another number after each such change, and after the tray was started
    // or switched on; 0 while no tray runs.
    long ExclusionsVersion();

    // A number that changes whenever the learned-words file changed
    // (learned_words_file.h) - the text service re-reads the file only
    // then. The tray watches the file (it sees the real one; a packaged app
    // like Notepad might not) and calls
    // PublishLearnedWordsChanged. 0 if the tray isn't running.
    long LearnedWordsVersion();
    void PublishLearnedWordsChanged();

    // The persisted enabled/disabled setting (registry, survives tray
    // restarts). Tray-app-only, used to initialize the menu checkbox.
    // Defaults to true (enabled) on first run.
    bool IsEnabledSetting();

    // Tray-app-only: persists and publishes the enabled/disabled setting,
    // same pattern as Write(). Reuses the same shared-memory section.
    void WriteEnabled(bool enabled);

    // Whether the candidate popup should actually be drawn. Distinct from
    // IsActive(): a user can want the correction/completion FUNCTIONALITY
    // (Space still inserts whatever the engine picked) without the
    // visual bar ever appearing. Same shared-memory + registry-fallback
    // pattern as Read() (not IsActive() - there's no "act as if not
    // installed" requirement here, just a display preference), so it keeps
    // working with whatever was last set even before the tray app starts.
    // Defaults to true (visible) on first run.
    bool IsPopupVisible();
    bool IsShowPopupSetting();
    void WriteShowPopup(bool visible);

    // Whether the language is detected from the words typed (language_detector.h),
    // with the selected one as the starting point - or always the selected
    // one. Same pattern as IsPopupVisible; default on. On under a tray built
    // before the field existed.
    bool IsAutoDetectOn();
    bool IsAutoDetectSetting();
    void WriteAutoDetect(bool on);

    // Whether a word typed small at the start of a sentence gets a capital.
    // Same pattern; default on, also under a tray built before the field.
    bool IsSentenceStartsOn();
    bool IsSentenceStartsSetting();
    void WriteSentenceStarts(bool on);

    // Whether shortcuts are written out on Space ("mfg" -> "Mit
    // freundlichen Gruessen", text_shortcuts.h). Shared memory only; off
    // without the tray (nothing works then anyway) and by default. The
    // installer's task writes the registry value the tray starts from.
    bool IsShortcutsOn();
    bool IsShortcutsSetting();
    void WriteShortcuts(bool on);

    // How the suggestion bar looks: its colors (src/ui/bar_look.h), its size
    // and how much of it is seen.
    struct BarStyle
    {
        BarLook::Choice colors;
        bool compact = false;
        // The highlight keeps off its segment's edges.
        bool highlightMargin = false;
        BarLook::Opacity opacity;
    };
    BarStyle BarStyleSetting();
    void WriteBarStyle(const BarStyle &style);
    // The same for the text service: from shared memory, all at once.
    BarStyle ReadBarStyle();

    // Whether the text service records what it did to the local diagnostics
    // file (common/diagnostics.h). Shared memory only, no registry fallback:
    // nothing is recorded without the tray running - only it creates the
    // file. False too under a tray built before the field existed.
    bool IsDiagnosticsOn();
    bool IsDiagnosticsSetting();
    // Tray-app-only: publishes the setting (persisted by Diagnostics::SetEnabled).
    void WriteDiagnostics(bool on);
    // Tray-app-only, the build without diagnostics: publishes -1, so a test
    // (scripts\e2e_typing.ps1) can tell "not in this build" from "off".
    void MarkDiagnosticsUnavailable();

    // The bar's two keys (shortcuts.h). Shared memory only; the defaults
    // (Ctrl tapped, Esc) without the tray or under one built before the
    // fields.
    struct BarKeys
    {
        Shortcuts::Key takeRight = Shortcuts::Default(Shortcuts::Action::TakeRight);
        Shortcuts::Key keep = Shortcuts::Default(Shortcuts::Action::Keep);
    };
    BarKeys ReadBarKeys();
    // Tray-app-only: publishes the saved bar keys.
    void PublishBarKeys();

    // Which text service is installed (ModuleVersion::Number); 0 without the
    // tray or under one built before the field. The tray publishes its own:
    // both are installed together.
    long TextServiceNumber();
    void PublishTextServiceNumber(long number);
}
