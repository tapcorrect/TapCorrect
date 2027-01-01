// The set-up of a new user in three steps: the system's question about the
// input method, the languages, the look.
import SwiftUI

struct SetupView: View {
    @EnvironmentObject private var model: SettingsModel
    @Environment(\.openURL) private var openURL
    @State private var step = 1
    @State private var asked = false
    @State private var opensGuide = true

    // The answer comes from another program: looked for while waiting.
    private let clock = Timer.publish(every: 0.5, on: .main, in: .common).autoconnect()

    var body: some View {
        VStack(spacing: 0) {
            VStack(spacing: 6) {
                Text(title).font(.title.weight(.semibold))
                Text(explanation).font(.title3).foregroundStyle(.secondary)
            }
            .multilineTextAlignment(.center)
            .padding(.top, 14)
            .padding(.horizontal, 40)
            Group {
                switch step {
                case 1: AllowStep(waiting: asked)
                case 2: Form { LanguageList() }.formStyle(.grouped)
                default: Form { LookChoice() }.formStyle(.grouped)
                }
            }
            .frame(maxHeight: .infinity)
            Divider()
            HStack {
                Text(T("Step \(step) of 3", "Schritt \(step) von 3")).foregroundStyle(.secondary)
                Spacer()
                if step == 3 {
                    Toggle(T("Then open the quick guide (one page)", "Danach die Kurzanleitung \u{f6}ffnen (eine Seite)"), isOn: $opensGuide)
                        .toggleStyle(.checkbox)
                }
                if step > 1 { Button(T("Back", "Zur\u{fc}ck")) { step -= 1 } }
                Button(step == 3 ? T("Done", "Fertig") : T("Next", "Weiter"), action: next).keyboardShortcut(.defaultAction)
            }
            .controlSize(.large)
            .padding(.horizontal, 24)
            .padding(.vertical, 16)
        }
        .frame(minWidth: 700, minHeight: 600)
        .navigationTitle(T("Set up TapCorrect", "TapCorrect einrichten"))
        .onChange(of: step) { _ in sayAloud(title + ". " + explanation) }
        .onReceive(clock) { _ in
            if step == 1, asked, TCInputSource.allowed { allowed() }
        }
    }

    private var title: String {
        switch step {
        case 1: return T("One click on \u{201c}Allow\u{201d}", "Ein Klick auf \u{201e}Erlauben\u{201c}")
        case 2: return T("Which languages do you write in?", "In welchen Sprachen schreibst du?")
        default: return T("How should the bar look?", "Wie soll die Leiste aussehen?")
        }
    }

    private var explanation: String {
        switch step {
        case 1: return T("macOS will ask whether TapCorrect may help you type.",
                         "macOS fragt gleich, ob TapCorrect dir beim Tippen helfen darf.")
        case 2: return T("Recognized from your Mac. You can choose several.", "Erkannt aus deinem Mac. Mehrere sind m\u{f6}glich.")
        default: return T("You can change this at any time in the settings.", "Du kannst das jederzeit in den Einstellungen \u{e4}ndern.")
        }
    }

    private func next() {
        switch step {
        case 1:
            TCInputSource.install()
            if TCInputSource.allowed {
                allowed()
            } else if asked {
                // The question was answered with no, or closed.
                TCInputSource.openSystemSettings()
            } else {
                asked = true
                TCInputSource.ask()
            }
        case 2:
            step = 3
        default:
            if opensGuide { openURL(model.settings.guideAddress) }
            model.settingUp = false
        }
    }

    private func allowed() {
        TCInputSource.choose()
        step = 2
        // System Settings came forward with its question.
        NSApp.activate(ignoringOtherApps: true)
    }
}

private struct AllowStep: View {
    let waiting: Bool

    var body: some View {
        VStack(spacing: 22) {
            VStack(alignment: .leading, spacing: 8) {
                Text(T("Allow \u{201c}TapCorrect\u{201d}?", "\u{201e}TapCorrect\u{201c} erlauben?")).fontWeight(.bold)
                Text(T("The developer of the input source will be able to access anything you type \u{2026}",
                       "Der Entwickler der Eingabequelle kann auf alles zugreifen, was du damit tippst \u{2026}"))
                    .font(.callout).fixedSize(horizontal: false, vertical: true)
                HStack(spacing: 8) {
                    button(T("Don\u{2019}t Allow", "Nicht erlauben"), Color.primary.opacity(0.1), .primary)
                    button(T("Allow", "Erlauben"), .accentColor, .white)
                }
                .padding(.top, 4)
            }
            .padding(20)
            .frame(width: 270)
            .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 20))
            .shadow(color: .black.opacity(0.2), radius: 12, y: 5)
            .accessibilityHidden(true) // a picture of the question

            VStack(alignment: .leading, spacing: 0) {
                reason("lock.fill", T("Everything stays on your Mac", "Alles bleibt auf deinem Mac"),
                       T("macOS shows this note for every input source it didn\u{2019}t come with. TapCorrect never sends what you type to the internet.",
                         "Den Hinweis zeigt macOS bei jeder Eingabequelle, die nicht von Apple ist. TapCorrect schickt nichts, was du tippst, ins Internet."))
                Divider().padding(.leading, 46)
                reason("magnifyingglass", T("The source code is open", "Der Quellcode ist offen"),
                       T("Anyone can look at what TapCorrect does.", "Jeder kann nachsehen, was TapCorrect tut."))
            }
            .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 11))
            .frame(maxWidth: 580)

            Text(T("Not asked, or not allowed? Click Next: it opens the keyboard settings, where you add TapCorrect under Input Sources.",
                   "Keine Frage gesehen oder abgelehnt? Klick auf Weiter: Dann \u{f6}ffnen sich die Tastatureinstellungen, dort f\u{fc}gst du TapCorrect bei den Eingabequellen hinzu."))
                .font(.callout).foregroundStyle(.secondary).multilineTextAlignment(.center)
                .fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: 520)
                .opacity(waiting ? 1 : 0)
                .accessibilityHidden(!waiting)
        }
        .padding(.horizontal, 40)
    }

    private func button(_ text: String, _ color: Color, _ textColor: Color) -> some View {
        Text(text).font(.callout.weight(.medium)).foregroundStyle(textColor)
            .frame(maxWidth: .infinity).padding(.vertical, 5)
            .background(color, in: Capsule())
    }

    private func reason(_ symbol: String, _ title: String, _ text: String) -> some View {
        HStack(alignment: .top, spacing: 12) {
            Image(systemName: symbol).font(.title3).foregroundStyle(Color.accentColor).frame(width: 22)
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 2) {
                Text(title).fontWeight(.semibold)
                Text(text).font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
            Spacer(minLength: 0)
        }
        .padding(12)
    }
}
