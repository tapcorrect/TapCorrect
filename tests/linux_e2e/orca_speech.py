#!/usr/bin/env python3
# What a blind person hears on Linux while typing with TapCorrect: types into
# a GTK window with Orca running, first without corrections, then with them,
# and shows what Orca said at each step. Run by gnome_bar.sh (TC_ORCA=1).
#
#   orca_speech.py <folder with orca.log>
import os
import re
import subprocess
import sys

import gnome_bar
from gnome_bar import Gdk, GLib, Gtk, Helper, check, pump


def said(path, start):
    """Orca's speech in its log from this place on."""
    with open(path, encoding='utf-8', errors='replace') as file:
        file.seek(start)
        return [line.strip() for line in file if re.search(r'SPEECH OUTPUT|SPEECH: Speak', line)]


def show_window(state):
    """A text field; what it holds goes to the file, from the focus on.
    F5 empties it."""
    window = Gtk.Window(title='Writing')
    window.set_default_size(760, 260)
    view = Gtk.TextView()
    view.set_top_margin(100)
    window.add(view)
    buffer = view.get_buffer()

    def write(*_):
        if window.is_active():
            with open(state + '.new', 'w', encoding='utf-8') as file:
                file.write(buffer.get_property('text'))
            os.replace(state + '.new', state)

    def key(_, event):
        if event.keyval == Gdk.KEY_F5:
            buffer.set_text('')
        return event.keyval == Gdk.KEY_F5

    buffer.connect('changed', write)
    window.connect('notify::is-active', write)
    window.connect('key-press-event', key)
    window.show_all()
    window.present()
    view.grab_focus()
    Gtk.main()


def main():
    out = sys.argv[1]
    log = os.path.join(out, 'orca.log')
    check('Orca runs', os.path.exists(log) and os.path.getsize(log) > 0)

    # The window is a program of its own: Orca asks it things while this one
    # types, and waits for the answers.
    state = os.path.join(out, 'text.txt')
    app = subprocess.Popen([sys.executable, __file__, '--window', state])
    helper = Helper()
    windows = ''
    for _ in range(40):
        pump(0.5)
        if os.path.exists(state):
            break
        windows = helper.call('Front', GLib.Variant('(s)', ('Writing',))).unpack()[0]
    check('the test window has the focus', os.path.exists(state), f'windows: {windows}')
    if not os.path.exists(state):
        app.kill()
        return 1
    pump(2)

    def text():
        with open(state, encoding='utf-8') as file:
            return file.read()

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
        lines = said(log, start)
        for line in lines:
            print('      ' + line, flush=True)
        heard = [match.group(1) for line in lines if (match := re.search(r"SPEECH OUTPUT: '(.*?)\.?' \{", line))]
        # The bar comes and goes without a word.
        check(f'{what}: nothing of the window or the bar', not any('Writing' in word or 'panel' in word for word in heard), heard)
        return heard

    for on in (0, 1):
        with open(settings, encoding='utf-8') as file:
            lines = re.sub(r'enabled=.', f'enabled={on}', file.read())
        with open(settings, 'w', encoding='utf-8') as file:
            file.write(lines)
        helper.key(Gdk.KEY_F5)
        pump(2)
        name = 'on' if on else 'off'
        step(f'{name}: types: I saw teh', lambda: helper.type('I saw teh'))
        if on:
            check('the bar is shown', helper.bar()['visible'])
        heard = step(f'{name}: Space', lambda: helper.type(' '))
        if on:
            check("'the' is heard, once", heard.count('the') == 1, heard)
            check('Space corrects with a screen reader running', text() == 'I saw the ', text())
        heard = step(f'{name}: Backspace', lambda: helper.key(Gdk.KEY_BackSpace))
        if on:
            check("'teh' is heard, once", heard.count('teh') == 1, heard)
            check('Backspace brings the word back', text() == 'I saw teh', text())
        step(f'{name}: types: a cat and a dog', lambda: helper.type(' a cat and a dog'))
        step(f'{name}: Left', lambda: helper.key(Gdk.KEY_Left))
    app.kill()
    return 1 if gnome_bar.failures else 0


if __name__ == '__main__':
    sys.exit(show_window(sys.argv[2]) if sys.argv[1] == '--window' else main())
