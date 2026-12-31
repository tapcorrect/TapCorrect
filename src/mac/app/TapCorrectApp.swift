// The TapCorrect app on the Mac: its settings window, and for a new user the
// set-up that puts the input method in its place (setup_view). The input
// method does the typing; this only writes the files it reads.
//
// Arguments, for the tests: --welcome (the set-up first), --page <name>.
import SwiftUI

func T(_ english: String, _ german: String) -> String { TCSettings.german ? german : english }

@main
struct TapCorrectApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @StateObject private var model = SettingsModel()

    var body: some Scene {
        Window("TapCorrect", id: "main") {
            Group {
                if model.settingUp { SetupView() } else { SettingsView() }
            }
            .environmentObject(model)
            .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
                model.reload()
            }
        }
        .windowResizability(.contentMinSize)
        .defaultSize(width: 800, height: 600)
    }
}

final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationWillFinishLaunching(_ notification: Notification) {
        if TCUpdates.moveToApplications() { exit(0) }
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}
