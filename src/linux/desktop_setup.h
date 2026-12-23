// What the user would otherwise have to click after installing: run once
// per user at the first login (an autostart entry calls
// "ibus-engine-tapcorrect --setup"), so TapCorrect works after install the
// way it does on Windows.
//
// On GNOME: TapCorrect as an input source next to the user's keyboard
// layout (the layout added first when the list is empty, since an engine
// with the "default" layout keeps the layout used before it) and made the
// current one; its GNOME extension switched on. A running IBus daemon that
// doesn't know the engine yet (installed during the session) is restarted.
// A marker file keeps it from running again: what the user changes
// afterwards stays changed.
#pragma once

// force: run even when the marker says it has run.
void SetUpDesktop(bool force);
