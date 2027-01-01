#!/usr/bin/env python3
# What a blind person hears on Linux while typing with TapCorrect: types into
# a GTK window with Orca running, first without corrections, then with them,
# and shows what Orca said at each step. Run by gnome_bar.sh (TC_ORCA=1).
#
#   orca_speech.py <folder with orca.log>
import os
import re
import sys

import gnome_bar
from gnome_bar import Gdk, GLib, Gtk, Helper, check, pump


def said(path, start):
    """Orca's speech in its log from this place on."""
    with open(path, encoding='utf-8', errors='replace') as file:
        file.seek(start)
        return [line.strip() for line in file if re.search(r'SPEECH OUTPUT|SPEECH: Speak', line)]


def main():
    out = sys.argv[1]
    log = os.path.join(out, 'orca.log')
    check('Orca runs', os.path.exists(log) and os.path.getsize(log) > 0)

    window = Gtk.Window(title='Writing')
    window.set_default_size(760, 260)
    view = Gtk.TextView()
    view.set_top_margin(100)
    window.add(view)
    window.show_all()
    window.present()
    for _ in range(300):
        pump(0.02)
        if window.is_active():
            break
    check('the test window has the focus', window.is_active())
    view.grab_focus()
    pump(1)
    text = lambda: view.get_buffer().get_property('text')  # noqa: E731

    helper = Helper()
    for _ in range(100):
        helper.call('Source', GLib.Variant('(s)', ('tapcorrect',)))
        pump(0.1)
        if helper.bar()['source'] == 'tapcorrect':
            break
    check('TapCorrect is the input source', helper.bar()['source'] == 'tapcorrect')
    settings = os.path.join(os.environ['XDG_CONFIG_HOME'], 'tapcorrect', 'settings.conf')

    def step(what, act):
        start = os.path.getsize(log)
        act()
        pump(2)
        print(what, flush=True)
        for line in said(log, start):
            print('      ' + line, flush=True)

    for on in (0, 1):
        with open(settings, encoding='utf-8') as file:
            lines = re.sub(r'enabled=.', f'enabled={on}', file.read())
        with open(settings, 'w', encoding='utf-8') as file:
            file.write(lines)
        view.get_buffer().set_text('')
        pump(2)
        name = 'on' if on else 'off'
        step(f'{name}: types: I saw teh', lambda: helper.type('I saw teh'))
        if on:
            check('the bar is shown', helper.bar()['visible'])
        step(f'{name}: Space', lambda: helper.type(' '))
        if on:
            check('Space corrects with a screen reader running', text() == 'I saw the ', text())
        step(f'{name}: Backspace', lambda: helper.key(Gdk.KEY_BackSpace))
        if on:
            check('Backspace brings the word back', text() == 'I saw teh', text())
        step(f'{name}: types: a cat and a dog', lambda: helper.type(' a cat and a dog'))
        step(f'{name}: Left', lambda: helper.key(Gdk.KEY_Left))
    return 1 if gnome_bar.failures else 0


if __name__ == '__main__':
    sys.exit(main())
