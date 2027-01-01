// The settings as the window's views see them: TCSettings, which tells them
// about each change.
import SwiftUI

enum Page: String, CaseIterable, Identifiable {
    case general, language, appearance, apps, shortcuts, words, updates

    var id: String { rawValue }

    var name: String {
        switch self {
        case .general: return T("General", "Allgemein")
        case .language: return T("Language", "Sprache")
        case .appearance: return T("Appearance", "Aussehen")
        case .apps: return T("Excluded apps", "Ausgeschlossene Apps")
        case .shortcuts: return T("Shortcuts", "K\u{fc}rzel")
        case .words: return T("Learned words", "Gelernte W\u{f6}rter")
        case .updates: return T("Updates", "Updates")
        }
    }

    var symbol: String {
        switch self {
        case .general: return "gearshape.fill"
        case .language: return "character"
        case .appearance: return "circle.lefthalf.filled"
        case .apps: return "nosign"
        case .shortcuts: return "command"
        case .words: return "checkmark"
        case .updates: return "arrow.triangle.2.circlepath"
        }
    }

    var color: Color {
        switch self {
        case .general: return .gray
        case .language: return .blue
        case .appearance: return Color(white: 0.12)
        case .apps: return .red
        case .shortcuts: return .green
        case .words: return .orange
        case .updates: return .indigo
        }
    }
}

@MainActor
final class SettingsModel: ObservableObject {
    let settings = TCSettings()
    @Published var page = Page.general
    @Published var settingUp: Bool
    @Published var updateState = TCUpdateState.idle

    init() {
        let arguments = CommandLine.arguments
        settingUp = arguments.contains("--welcome") || !TCInputSource.allowed
        if let at = arguments.firstIndex(of: "--page"), at + 1 < arguments.count, let page = Page(rawValue: arguments[at + 1]) {
            self.page = page
            settingUp = false
        }
        settings.startNewUser()
        // A newer app brings a newer input method.
        if !settingUp, TCInputSource.allowed { TCInputSource.install() }
    }

    func reload() {
        objectWillChange.send()
        settings.reload()
    }

    func change(_ how: (TCSettings) -> Void) {
        objectWillChange.send()
        how(settings)
    }

    func binding<Value>(_ path: ReferenceWritableKeyPath<TCSettings, Value>) -> Binding<Value> {
        Binding(get: { self.settings[keyPath: path] }, set: { value in self.change { $0[keyPath: path] = value } })
    }

    func updateNow() {
        updateState = .checking
        TCUpdates.check { state in
            self.updateState = state
            if state == .installed {
                TCUpdates.reopen(at: Page.updates.rawValue)
                exit(0)
            }
        }
    }

    func color(_ part: TCPart) -> Binding<Color> {
        Binding(get: { Color(nsColor: self.settings.color(of: part)) },
                set: { value in self.change { $0.setColor(NSColor(value), of: part) } })
    }
}
