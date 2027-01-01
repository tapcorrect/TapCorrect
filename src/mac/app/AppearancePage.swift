// How the bar looks: a preview on a light and a dark page, the ready-made
// designs, the three colors, opacity and size.
import SwiftUI

struct AppearancePage: View {
    var body: some View {
        Form {
            LookChoice()
            LookDetails()
        }
    }
}

// The bar as it will look. The numbers are those of src/ui/bar_geometry.
private struct SampleBar: View {
    let look: TCLook
    let compact: Bool
    let margin: Bool
    let background: Double
    let words: Double

    var body: some View {
        HStack(spacing: 0) {
            word(T("\"teh\"", "\"sch\u{f6}m\""), active: false)
            divider
            word(T("the", "sch\u{f6}n"), active: true)
            divider
            word(T("tech", "sch\u{f6}ne"), active: false)
        }
        .fixedSize()
        .background {
            RoundedRectangle(cornerRadius: 10).fill(Color(nsColor: look.background).opacity(background))
                .overlay(RoundedRectangle(cornerRadius: 10).strokeBorder(Color(nsColor: look.border).opacity(background)))
        }
    }

    private var divider: some View {
        Rectangle().fill(Color(nsColor: look.divider).opacity(background)).frame(width: 1).padding(.vertical, 8)
    }

    private func word(_ text: String, active: Bool) -> some View {
        Text(text)
            .font(.system(size: compact ? 13 : 15))
            .foregroundStyle(Color(nsColor: active ? look.activeText : look.text))
            .padding(.horizontal, compact ? 6 : 10)
            .padding(.vertical, compact ? 3 : 6)
            .padding(margin ? 0 : 4)
            // Filled: over the border and the lines on both sides too.
            .background(active ? Color(nsColor: look.fill) : .clear, in: RoundedRectangle(cornerRadius: margin ? 6 : 0))
            .background { if active && !margin { Color(nsColor: look.fill).padding(.horizontal, -1) } }
            .padding(margin ? 4 : 0)
            .opacity(words)
            .zIndex(active ? 1 : 0)
    }
}

// The preview, the designs and the colors: also the set-up's last step.
struct LookChoice: View {
    @EnvironmentObject private var model: SettingsModel

    var body: some View {
        let settings = model.settings
        Section {
            HStack(spacing: 0) {
                ForEach([Color.white, Color(red: 0.125, green: 0.125, blue: 0.14)], id: \.self) { page in
                    SampleBar(look: settings.look, compact: settings.compact, margin: settings.highlightMargin,
                              background: Double(settings.backgroundOpacity) / 100, words: Double(settings.wordsOpacity) / 100)
                        .frame(maxWidth: .infinity)
                        .padding(.vertical, 16)
                        .background(page)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: 9))
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(T("Preview of the bar", "Vorschau der Leiste"))
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 8), count: 5), spacing: 8) {
                ForEach(settings.designs, id: \.number) { design in
                    DesignTile(design: design, picked: design.number == settings.design, margin: settings.highlightMargin) { model.change { $0.design = design.number } }
                }
            }
            .padding(.vertical, 2)
        }
        Section(T("Own colors", "Eigene Farben")) {
            colorRow(T("Background", "Hintergrund"), .background)
            colorRow(T("Text", "Schrift"), .text)
            colorRow(T("Highlighted word", "Hervorgehobenes Wort"), .highlight)
            if settings.problem != .none {
                HStack {
                    Label(settings.problem == .text
                        ? T("The text is hard to read on this background.", "Die Schrift ist auf diesem Hintergrund schwer zu lesen.")
                        : T("The highlighted word hardly stands out.", "Das hervorgehobene Wort f\u{e4}llt kaum auf."),
                          systemImage: "exclamationmark.triangle.fill")
                        .foregroundStyle(.orange)
                    Spacer()
                    if settings.problem == .text {
                        Button(T("Make it readable", "Lesbar machen")) { model.change { $0.makeReadable() } }
                    }
                }
            }
        }
    }

    private func colorRow(_ title: String, _ part: TCPart) -> some View {
        HStack {
            Text(title)
            Spacer()
            if part == .highlight {
                Button(T("System accent", "Systemakzent")) { model.change { $0.setColor(nil, of: .highlight) } }
                    .buttonStyle(.link)
            }
            ColorPicker(title, selection: model.color(part), supportsOpacity: false).labelsHidden()
        }
    }
}

private struct DesignTile: View {
    let design: TCDesign
    let picked: Bool
    let margin: Bool
    let pick: () -> Void

    var body: some View {
        Button(action: pick) {
            VStack(spacing: 5) {
                HStack(spacing: margin ? 2 : 0) {
                    Text("Aa").foregroundStyle(Color(nsColor: design.look.text))
                        .padding(.horizontal, margin ? 6 : 10).padding(.vertical, margin ? 2 : 5)
                    Text("Aa").foregroundStyle(Color(nsColor: design.look.activeText))
                        .padding(.horizontal, margin ? 6 : 10).padding(.vertical, margin ? 2 : 5)
                        .background(Color(nsColor: design.look.fill), in: UnevenRoundedRectangle(
                            topLeadingRadius: margin ? 4 : 0, bottomLeadingRadius: margin ? 4 : 0,
                            bottomTrailingRadius: margin ? 4 : 6, topTrailingRadius: margin ? 4 : 6))
                }
                .font(.system(size: 12))
                .padding(margin ? 3 : 0)
                .background(Color(nsColor: design.look.background), in: RoundedRectangle(cornerRadius: 6))
                .overlay(RoundedRectangle(cornerRadius: 6).strokeBorder(Color(nsColor: design.look.border)))
                Text(design.name).font(.system(size: 11)).lineLimit(1).minimumScaleFactor(0.8)
            }
            .frame(maxWidth: .infinity)
            .padding(.vertical, 8)
            .background(picked ? Color.accentColor.opacity(0.12) : Color.primary.opacity(0.04), in: RoundedRectangle(cornerRadius: 9))
            .overlay(RoundedRectangle(cornerRadius: 9).strokeBorder(picked ? Color.accentColor : .clear, lineWidth: 2))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(design.name)
        .accessibilityAddTraits(picked ? .isSelected : [])
    }
}

private struct LookDetails: View {
    @EnvironmentObject private var model: SettingsModel

    var body: some View {
        Section {
            opacity(T("Opacity of the background", "Deckkraft des Hintergrunds"), \.backgroundOpacity, from: 0)
            opacity(T("Opacity of the words", "Deckkraft der W\u{f6}rter"), \.wordsOpacity, from: TCSettings.leastWordsOpacity)
            Toggle(isOn: model.binding(\.compact)) {
                Explained(title: T("Compact bar", "Kompakte Leiste"),
                          explanation: T("Smaller letters, less space around the words.",
                                         "Kleinere Schrift, weniger Platz um die W\u{f6}rter."))
            }
            Toggle(isOn: model.binding(\.highlightMargin)) {
                Explained(title: T("Space around the highlighted word", "Abstand um das hervorgehobene Wort"),
                          explanation: T("Off: its color fills the whole field.",
                                         "Aus: Die Farbe f\u{fc}llt das ganze Feld."))
            }
        }
    }

    private func opacity(_ title: String, _ path: ReferenceWritableKeyPath<TCSettings, Int>, from least: Int) -> some View {
        let value = model.binding(path)
        return HStack {
            Text(title)
            Spacer()
            Slider(value: Binding(get: { Double(value.wrappedValue) },
                                  set: { new in if Int(new.rounded()) != value.wrappedValue { value.wrappedValue = Int(new.rounded()) } }),
                   in: Double(least)...100)
                .frame(width: 200)
                .accessibilityLabel(title)
            Text("\(value.wrappedValue) %").monospacedDigit().foregroundStyle(.secondary).frame(width: 48, alignment: .trailing)
        }
    }
}
