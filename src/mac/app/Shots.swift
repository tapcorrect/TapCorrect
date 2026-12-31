// Pictures of every page, for the tests and the website: --shots <folder>.
import SwiftUI

enum Shots {
    @MainActor
    static func takeIfAsked(_ model: SettingsModel) async {
        let arguments = CommandLine.arguments
        guard let at = arguments.firstIndex(of: "--shots"), at + 1 < arguments.count else { return }
        let folder = URL(fileURLWithPath: arguments[at + 1])
        for page in Page.allCases {
            model.page = page
            await take(folder.appendingPathComponent("settings-\(page.rawValue).png"))
        }
        model.settingUp = true
        await take(folder.appendingPathComponent("setup-1.png"))
        NSApp.terminate(nil)
    }

    @MainActor
    private static func take(_ file: URL) async {
        try? await Task.sleep(nanoseconds: 1_200_000_000)
        guard let window = NSApp.windows.first(where: { $0.isVisible }), let view = window.contentView?.superview,
              let picture = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(view.bounds.width) * 2,
                                             pixelsHigh: Int(view.bounds.height) * 2, bitsPerSample: 8, samplesPerPixel: 4,
                                             hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)
        else { return }
        picture.size = view.bounds.size
        view.cacheDisplay(in: view.bounds, to: picture)
        try? picture.representation(using: .png, properties: [:])?.write(to: file)
    }
}
