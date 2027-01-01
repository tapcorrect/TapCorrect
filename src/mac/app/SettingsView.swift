// The settings window: the pages in a sidebar, as in System Settings.
import SwiftUI

struct SettingsView: View {
    @EnvironmentObject private var model: SettingsModel

    var body: some View {
        NavigationSplitView {
            List(Page.allCases, selection: Binding(get: { model.page }, set: { if let page = $0 { model.page = page } })) { page in
                Label {
                    Text(page.name)
                } icon: {
                    Image(systemName: page.symbol)
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundStyle(.white)
                        .frame(width: 21, height: 21)
                        .background(page.color, in: RoundedRectangle(cornerRadius: 5.5))
                }
                .tag(page)
            }
            .navigationSplitViewColumnWidth(230)
            .safeAreaInset(edge: .bottom) { SupportButtons() }
        } detail: {
            Group {
                switch model.page {
                case .general: GeneralPage()
                case .language: LanguagePage()
                case .appearance: AppearancePage()
                case .apps: AppsPage()
                case .shortcuts: ShortcutsPage()
                case .words: WordsPage()
                case .updates: UpdatesPage()
                }
            }
            .formStyle(.grouped)
            .navigationTitle(model.page.name)
        }
        .frame(minWidth: 740, minHeight: 520)
    }
}

// The two ways to help, always there.
private struct SupportButtons: View {
    @EnvironmentObject private var model: SettingsModel
    @Environment(\.openURL) private var openURL

    var body: some View {
        VStack(spacing: 8) {
            Button { openURL(model.settings.coffeeAddress) } label: {
                Label(T("Buy me a coffee", "Kaffee spendieren"), systemImage: "cup.and.saucer.fill")
                    .foregroundStyle(Color(red: 0.06, green: 0.14, blue: 0.25))
                    .supportButton(Color(red: 1, green: 0.88, blue: 0.3))
            }
            Button { openURL(model.settings.starAddress()) } label: {
                Label { Text(T("Star on GitHub", "Stern auf GitHub")) } icon: {
                    Image(systemName: "star.fill").foregroundStyle(Color(red: 0.94, green: 0.68, blue: 0))
                }
                .supportButton(Color(nsColor: .controlBackgroundColor))
            }
        }
        .buttonStyle(.plain)
        .padding(12)
    }
}

private extension View {
    func supportButton(_ color: Color) -> some View {
        font(.body.weight(.semibold))
            .frame(maxWidth: .infinity)
            .padding(.vertical, 7)
            .background(color, in: RoundedRectangle(cornerRadius: 8))
            .overlay(RoundedRectangle(cornerRadius: 8).strokeBorder(.primary.opacity(0.1)))
            .contentShape(Rectangle())
    }
}

// A gray line that changes says nothing to somebody who doesn't look at it:
// VoiceOver reads this text out, without it nothing happens.
func sayAloud(_ text: String) {
    guard !text.isEmpty, let window = NSApp.mainWindow else { return }
    NSAccessibility.post(element: window, notification: .announcementRequested,
                         userInfo: [.announcement: text, .priority: NSAccessibilityPriorityLevel.high.rawValue])
}

struct SearchField: View {
    @Binding var text: String

    var body: some View {
        HStack(spacing: 6) {
            Image(systemName: "magnifyingglass").foregroundStyle(.secondary).accessibilityHidden(true)
            TextField(T("Search", "Suchen"), text: $text, prompt: Text(T("Search", "Suchen")))
                .labelsHidden()
                .textFieldStyle(.plain)
            if !text.isEmpty {
                Button { text = "" } label: { Image(systemName: "xmark.circle.fill").foregroundStyle(.secondary) }
                    .buttonStyle(.plain)
                    .accessibilityLabel(T("Clear the search", "Suche leeren"))
            }
        }
    }
}

// A title with a line of explanation below it.
struct Explained: View {
    let title: String
    let explanation: String

    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            Text(title)
            Text(explanation).font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        }
    }
}

struct NoneFound: View {
    let text: String
    var body: some View { Text(text).foregroundStyle(.secondary) }
}
