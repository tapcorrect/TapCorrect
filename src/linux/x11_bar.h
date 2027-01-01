// The suggestion bar drawn by the engine itself, on X11 desktops whose
// IBus panel would draw the candidates as a plain list (Xfce, MATE, KDE on
// X11, Cinnamon, ...). Looks, sizes and sits as the Windows bar
// (src/ui/bar_geometry.h): centered above the caret, rounded, the middle
// highlighted when Space takes it, hover and click. GNOME draws it with its
// shell extension instead, and Wayland sessions keep the panel.
//
// One window for the whole process, on the GLib main loop; it never takes
// the keyboard focus.
#pragma once

#include "bar_geometry.h"
#include "bar_look.h"

#include <array>
#include <functional>
#include <memory>
#include <string>

class X11Bar
{
public:
    // The bar when this session wants it drawn here (see WantedHere), else
    // nullptr: then the IBus panel draws the candidates.
    static std::unique_ptr<X11Bar> OpenIfWanted();
    // TAPCORRECT_BAR=window or panel decides; otherwise drawn here on X11
    // outside GNOME, never in a Wayland session.
    static bool WantedHere();
    ~X11Bar();

    X11Bar(const X11Bar &) = delete;
    X11Bar &operator=(const X11Bar &) = delete;

    // A click on segment 0 to 2.
    void SetClickHandler(std::function<void(int index)> handler);
    struct Style
    {
        BarLook::Look look;
        bool compact = false;
        // The background's, in percent; solid where nothing blends windows.
        BarLook::Opacity opacity;
        bool highlightMargin = false;
    };
    // Slots in UTF-8, in the bar's order; caret in root window coordinates.
    // mirrored: the first slot on the right.
    void Show(const std::array<std::string, 3> &slots, bool middleActive, const Style &style, const Bar::Rect &caret,
        bool mirrored);
    // The caret moved while the bar shows.
    void MoveTo(const Bar::Rect &caret);
    void Hide();
    bool Visible() const;

    struct State;

private:
    explicit X11Bar(std::unique_ptr<State> state);
    std::unique_ptr<State> _state;
};
