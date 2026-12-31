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
        .background(Color(nsColor: look.background).opacity(background), in: RoundedRectangle(cornerRadius: 10))
        .overlay(RoundedRectangle(cornerRadius: 10).strokeBorder(Color(nsColor: look.border).opacity(background)))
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
            .background(active ? Color(nsColor: look.fill) : .clear, in: RoundedRectangle(cornerRadius: 6))
            .padding(4)
            .opacity(words)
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
                    SampleBar(look: settings.look, compact: settings.compact,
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
                    DesignTile(design: design, picked: design.number == settings.design) { model.change { $0.design = design.number } }
                }
            }
            .padding(.vertical, 2)
        }
        Section(T("Own colors", "Eigene Farben")) {
            ColorPicker(T("Background", "Hintergrund"), selection: model.color(.background), supportsOpacity: false)
            ColorPicker(T("Text", "Schrift"), selection: model.color(.text), supportsOpacity: false)
            HStack {
                Text(T("Highlighted word", "Hervorgehobenes Wort"))
                Spacer()
                Button(T("System accent", "Systemakzent")) { model.change { $0.setColor(nil, of: .highlight) } }
                    .buttonStyle(.link)
                ColorPicker(T("Highlighted word", "Hervorgehobenes Wort"), selection: model.color(.highlight), supportsOpacity: false)
                    .labelsHidden()
            }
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
}

private struct DesignTile: View {
    let design: TCDesign
    let picked: Bool
    let pick: () -> Void

    var body: some View {
        Button(action: pick) {
            VStack(spacing: 5) {
                HStack(spacing: 2) {
                    Text("Aa").foregroundStyle(Color(nsColor: design.look.text)).padding(.horizontal, 6).padding(.vertical, 2)
                    Text("Aa").foregroundStyle(Color(nsColor: design.look.activeText)).padding(.horizontal, 6).padding(.vertical, 2)
                        .background(Color(nsColor: design.look.fill), in: RoundedRectangle(cornerRadius: 4))
                }
                .font(.system(size: 12))
                .padding(3)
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
