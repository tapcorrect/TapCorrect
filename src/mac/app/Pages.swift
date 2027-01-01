// The pages of the settings window, with the words of the Windows and Linux
// ones.
import SwiftUI

struct GeneralPage: View {
    @EnvironmentObject private var model: SettingsModel
    @Environment(\.openURL) private var openURL

    var body: some View {
        Form {
            Section {
                Toggle(isOn: model.binding(\.enabled)) {
                    Explained(title: T("Enabled", "Aktiviert"),
                              explanation: T("Corrects as you type in every app.", "Korrigiert beim Tippen in jeder App."))
                }
                Toggle(isOn: model.binding(\.bar)) {
                    Explained(title: T("Show the bar", "Leiste anzeigen"),
                              explanation: T("The three words above the cursor. Without it, Space still corrects.",
                                             "Die drei W\u{f6}rter \u{fc}ber dem Cursor. Ohne Leiste korrigiert die Leertaste trotzdem."))
                }
                Toggle(isOn: model.binding(\.sentenceStarts)) {
                    Explained(title: T("Capitalize sentence starts", "Satzanf\u{e4}nge gro\u{df}schreiben"),
                              explanation: T("Off: only names still get a capital letter.",
                                             "Aus: Nur Nomen und Namen bekommen noch einen Gro\u{df}buchstaben."))
                }
            }
            Section {
                Button(T("Open the quick guide", "Kurzanleitung \u{f6}ffnen")) { openURL(model.settings.guideAddress) }
            }
            // Quiet: hardly anybody needs it.
            Section {
            } footer: {
                Button(T("Open the setup again", "Einrichtung noch einmal \u{f6}ffnen")) { model.settingUp = true }
                    .buttonStyle(.link)
                    .font(.callout)
            }
        }
    }
}

// Which languages: on the page of the settings and in the set-up.
struct LanguageList: View {
    @EnvironmentObject private var model: SettingsModel
    @State private var search = ""

    var body: some View {
        let found = model.settings.languages(matching: search)
        Section(T("I write in", "Ich schreibe auf")) {
            SearchField(text: $search)
            ForEach(found, id: \.number) { language in
                HStack {
                    Toggle(language.name, isOn: Binding(get: { language.ticked },
                                                        set: { on in model.change { $0.setLanguage(language.number, ticked: on) } }))
                        .toggleStyle(.checkbox)
                    Spacer()
                    if language.hasSpellings {
                        Picker(T("Spelling", "Schreibweise"), selection: model.binding(\.spelling)) {
                            Text(T("Both spellings", "Beide Schreibweisen")).tag(0)
                            Text(T("American (color)", "Amerikanisch (color)")).tag(1)
                            Text(T("British (colour)", "Britisch (colour)")).tag(2)
                        }
                        .labelsHidden()
                        .fixedSize()
                        .disabled(!language.ticked)
                    }
                }
            }
            if found.isEmpty { NoneFound(text: T("No language found.", "Keine Sprache gefunden.")) }
        }
        .onAppear { model.change { $0.orderLanguages() } }
    }
}

struct LanguagePage: View {
    @EnvironmentObject private var model: SettingsModel

    var body: some View {
        Form {
            Section {
                Toggle(isOn: model.binding(\.autoDetect)) {
                    Explained(title: T("Detect the language", "Sprache automatisch erkennen"),
                              explanation: T("From the last words you typed, among the ticked languages.",
                                             "An den zuletzt getippten W\u{f6}rtern, unter den angekreuzten Sprachen."))
                }
                Picker(selection: model.binding(\.language)) {
                    ForEach(model.settings.tickedLanguages(), id: \.number) { Text($0.name).tag($0.number) }
                } label: {
                    Explained(title: T("Language", "Sprache"), explanation: model.settings.autoDetect
                        ? T("Where it starts, until three words you type say otherwise.",
                            "Damit f\u{e4}ngt es an, bis drei getippte W\u{f6}rter etwas anderes zeigen.")
                        : T("Always this one.", "Gilt immer."))
                }
                Toggle(isOn: model.binding(\.hinglish)) {
                    Explained(title: T("Hinglish", "Hinglisch"),
                              explanation: T("Words of Hindi in Latin letters stay as typed.",
                                             "Hindi in lateinischer Schrift: diese W\u{f6}rter bleiben wie getippt."))
                }
            }
            LanguageList()
        }
    }
}

struct AppsPage: View {
    @EnvironmentObject private var model: SettingsModel
    @State private var search = ""
    @State private var showsMissing = false
    @State private var looking = true

    var body: some View {
        let found = model.settings.apps(matching: search)
        let here = found.filter { $0.path != nil }
        let missing = found.filter { $0.path == nil }
        Form {
            Section {
                SearchField(text: $search)
            } header: {
                Text(T("TapCorrect does nothing in checked apps. Terminals and password fields are always left out.",
                       "In abgehakten Apps macht TapCorrect nichts. Terminals und Passwortfelder sind immer ausgenommen."))
                    .font(.callout).fontWeight(.regular).foregroundStyle(.secondary)
            }
            Section {
                ForEach(here, id: \.identifiers) { AppRow(app: $0) }
                if !missing.isEmpty {
                    DisclosureGroup(T("Not installed", "Nicht installiert") + " (\(missing.count))",
                                    isExpanded: Binding(get: { showsMissing || !search.isEmpty }, set: { showsMissing = $0 })) {
                        ForEach(missing, id: \.identifiers) { AppRow(app: $0) }
                    }
                }
                if looking {
                    HStack(spacing: 8) {
                        ProgressView().controlSize(.small)
                        NoneFound(text: T("Looking for your apps...", "Suche deine Apps..."))
                    }
                } else if found.isEmpty {
                    NoneFound(text: T("No app found.", "Keine App gefunden."))
                }
            }
        }
        .onAppear {
            model.settings.findApps {
                looking = false
                model.objectWillChange.send()
            }
        }
    }
}

private struct AppRow: View {
    @EnvironmentObject private var model: SettingsModel
    let app: TCApp

    var body: some View {
        Toggle(isOn: Binding(get: { app.excluded }, set: { on in model.change { $0.setApp(app, excluded: on) } })) {
            HStack(spacing: 8) {
                if let path = app.path {
                    Image(nsImage: NSWorkspace.shared.icon(forFile: path)).resizable().frame(width: 24, height: 24)
                }
                Text(app.name)
            }
        }
        .toggleStyle(.checkbox)
    }
}

struct ShortcutsPage: View {
    @EnvironmentObject private var model: SettingsModel
    @State private var typed = ""
    @State private var expansion = ""
    @State private var problem: String?
    @State private var search = ""

    var body: some View {
        let found = model.settings.shortcuts(matching: search)
        Form {
            Section {
                Toggle(isOn: model.binding(\.writesShortcuts)) {
                    Explained(title: T("Write out shortcuts", "K\u{fc}rzel ausschreiben"),
                              explanation: T("Space turns \"mfg\" into \"Mit freundlichen Gr\u{fc}\u{df}en\". Backspace right after brings the shortcut back.",
                                             "Leertaste macht aus \u{201e}mfg\u{201c} \u{201e}Mit freundlichen Gr\u{fc}\u{df}en\u{201c}. R\u{fc}cktaste direkt danach holt das K\u{fc}rzel zur\u{fc}ck."))
                }
            }
            Section(T("New shortcut", "Neues K\u{fc}rzel")) {
                TextField(T("Shortcut", "K\u{fc}rzel"), text: $typed)
                TextField(T("becomes", "wird zu"), text: $expansion).onSubmit(add)
                HStack {
                    if let problem { Text(problem).foregroundStyle(.secondary) }
                    Spacer()
                    Button(T("Add", "Hinzuf\u{fc}gen"), action: add).disabled(typed.isEmpty)
                }
            }
            Section {
                SearchField(text: $search)
                ForEach(found, id: \.typed) { shortcut in
                    HStack {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(shortcut.typed)
                            Text(shortcut.expansion).font(.callout).foregroundStyle(.secondary)
                        }
                        .accessibilityElement(children: .combine)
                        Spacer()
                        Text(shortcut.note).foregroundStyle(.tertiary)
                        TrashButton(help: T("Remove", "Entfernen"), what: shortcut.typed) { model.change { $0.removeShortcut(shortcut) } }
                    }
                }
                if found.isEmpty, !search.isEmpty { NoneFound(text: T("No shortcut found.", "Kein K\u{fc}rzel gefunden.")) }
            } header: {
                HStack {
                    Text(T("Shortcuts", "K\u{fc}rzel"))
                    Spacer()
                    if model.settings.hasRemovedShortcuts {
                        Button(T("Restore the shipped ones", "Mitgelieferte zur\u{fc}ckholen")) {
                            model.change { $0.restoreShippedShortcuts() }
                        }
                        .buttonStyle(.link)
                    }
                }
            }
        }
    }

    private func add() {
        model.change { problem = $0.addShortcut(typed, expansion: expansion) }
        if let problem {
            sayAloud(problem)
            return
        }
        sayAloud(T("\(typed) added", "\(typed) hinzugef\u{fc}gt"))
        typed = ""
        expansion = ""
        search = "" // so the new one shows
    }
}

struct WordsPage: View {
    @EnvironmentObject private var model: SettingsModel
    @State private var search = ""
    @State private var alphabetical = false
    @State private var asksForgetAll = false

    var body: some View {
        let count = model.settings.learnedCount
        let found = model.settings.learnedWords(matching: search, alphabetical: alphabetical)
        Form {
            Section {
                HStack {
                    SearchField(text: $search)
                    Picker(T("Order", "Reihenfolge"), selection: $alphabetical) {
                        Text(T("Newest first", "Neueste zuerst")).tag(false)
                        Text(T("A to Z", "A bis Z")).tag(true)
                    }
                    .labelsHidden()
                    .fixedSize()
                }
            } header: {
                Text(T("Words you kept (Backspace right after a correction) or typed three times. Forgotten words are corrected again.",
                       "W\u{f6}rter, die du dreimal behalten (R\u{fc}cktaste direkt nach einer Korrektur) oder dreimal getippt hast. Vergessene W\u{f6}rter werden wieder korrigiert."))
                    .font(.callout).fontWeight(.regular).foregroundStyle(.secondary)
            }
            Section {
                ForEach(found, id: \.self) { word in
                    HStack {
                        Text(word)
                        Spacer()
                        TrashButton(help: T("Forget", "Vergessen"), what: word) { model.change { $0.forget(word) } }
                    }
                }
                if found.isEmpty {
                    NoneFound(text: count > 0 ? T("No learned word found.", "Kein gelerntes Wort gefunden.")
                                              : T("No learned words yet.", "Noch keine gelernten W\u{f6}rter."))
                }
            }
            Section {
                Button(T("Forget all...", "Alle vergessen..."), role: .destructive) { asksForgetAll = true }.disabled(count == 0)
            }
        }
        .confirmationDialog(T(count == 1 ? "Forget the learned word?" : "Forget all \(count) learned words?",
                              count == 1 ? "Das gelernte Wort vergessen?" : "Alle \(count) gelernten W\u{f6}rter vergessen?"),
                            isPresented: $asksForgetAll) {
            Button(T("Forget all", "Alle vergessen"), role: .destructive) { model.change { $0.forgetAll() } }
            Button(T("Cancel", "Abbrechen"), role: .cancel) {}
        } message: {
            Text(T("They'll be corrected again like any word the dictionary doesn't know.",
                   "Sie werden dann wieder korrigiert wie jedes Wort, das das W\u{f6}rterbuch nicht kennt."))
        }
    }
}

struct UpdatesPage: View {
    @EnvironmentObject private var model: SettingsModel

    var body: some View {
        Form {
            if TCUpdates.available {
                Section {
                    Toggle(isOn: Binding(get: { TCUpdates.automatic }, set: { value in model.change { _ in TCUpdates.automatic = value } })) {
                        Explained(title: T("Update automatically", "Automatisch aktualisieren"),
                                  explanation: T("In the background, without notifications.", "Im Hintergrund, ohne Meldung."))
                    }
                }
                Section {
                    HStack {
                        Button(T("Update now", "Jetzt aktualisieren")) { model.updateNow() }.disabled(model.updateState == .checking)
                        Text(found).foregroundStyle(.secondary).onChange(of: model.updateState) { _ in sayAloud(found) }
                    }
                } footer: {
                    VStack(alignment: .leading, spacing: 4) {
                        Text(T("Installed: version \(TCUpdates.installedVersion)", "Installiert: Version \(TCUpdates.installedVersion)"))
                        Text(TCUpdates.lastChecked)
                    }
                    .font(.callout)
                    .foregroundStyle(.secondary)
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
            } else {
                NoneFound(text: T("Development build", "Entwicklungsversion"))
            }
        }
    }

    // What "Update now" found: a gray line, never a notification.
    private var found: String {
        switch model.updateState {
        case .checking: return T("Checking...", "Suche...")
        case .upToDate: return T("Up to date.", "Ist aktuell.")
        case .checkFailed: return T("Couldn't check. Is the Mac online?", "Suche hat nicht geklappt. Ist der Mac online?")
        case .cantInstall: return T("Couldn't install. Tried again later.", "Installieren hat nicht geklappt. Neuer Versuch sp\u{e4}ter.")
        default: return ""
        }
    }
}

private struct TrashButton: View {
    let help: String
    let what: String
    let action: () -> Void

    var body: some View {
        Button(action: action) { Image(systemName: "trash") }
            .buttonStyle(.borderless)
            .help(help)
            // Read without the row around it: "Remove mfg", "mfg entfernen".
            .accessibilityLabel(T("\(help) \(what)", "\(what) \(help.lowercased())"))
    }
}
