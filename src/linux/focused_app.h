// Which app has the keyboard, by the names ExcludedApps knows apps by.
// IBus doesn't tell an engine that. In GNOME the shell extension
// (packaging/linux) calls this process at every change, over the session
// bus: only the engine learns it, nothing is broadcast. In other X11
// sessions the X server is asked when a field gets the focus. Elsewhere
// (Wayland outside GNOME) nobody says, and no app is left out.
#pragma once

#include <memory>
#include <string>
#include <vector>

class FocusedApp
{
public:
    // The engine on the session bus.
    static constexpr const char *kName = "com.tapcorrect.Engine";
    static constexpr const char *kPath = "/com/tapcorrect/Engine";

    FocusedApp();
    ~FocusedApp();
    FocusedApp(const FocusedApp &) = delete;
    FocusedApp &operator=(const FocusedApp &) = delete;

    // A text field got the focus.
    void FieldFocused();
    // The app's names; empty when unknown.
    const std::vector<std::string> &Ids() const;
    // Changes with Ids().
    unsigned Version() const;

    struct State;

private:
    std::unique_ptr<State> _state;
};
