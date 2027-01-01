#!/usr/bin/env python3
# The bar in GNOME Shell, typed into a GTK window through GNOME's own input
# method path, checked where it stands and saved as pictures. Run by
# gnome_bar.sh inside a headless GNOME Shell.
#
#   gnome_bar.py <folder for the pictures>
import json
import os
import sys
import time

import gi
gi.require_version('Gtk', '3.0')
gi.require_version('Gdk', '3.0')
from gi.repository import Gdk, GdkPixbuf, Gio, GLib, Gtk, Pango  # noqa: E402

failures = 0


def check(name, ok, detail=''):
    global failures
    print(('PASS  ' if ok else 'FAIL  ') + name + ('' if ok else f': {detail}'), flush=True)
    if not ok:
        failures += 1


def pump(seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        while GLib.MainContext.default().iteration(False):
            pass
        time.sleep(0.01)


class Helper:
    def __init__(self):
        self.proxy = Gio.DBusProxy.new_for_bus_sync(
            Gio.BusType.SESSION, Gio.DBusProxyFlags.DO_NOT_AUTO_START, None,
            'com.tapcorrect.Test', '/com/tapcorrect/Test', 'com.tapcorrect.Test', None)

    def call(self, method, args=None):
        return self.proxy.call_sync(method, args, Gio.DBusCallFlags.NONE, 10000, None)

    def key(self, keyval):
        self.call('Key', GLib.Variant('(u)', (keyval,)))
        pump(0.08)

    def type(self, text):
        for ch in text:
            self.key(Gdk.unicode_to_keyval(ord(ch)))

    def bar(self):
        return json.loads(self.call('Bar').unpack()[0])

    def shot(self, area, path):
        self.call('Shot', GLib.Variant('(iiiis)', (*[int(v) for v in area], path)))


def around(bar, margin=36):
    boxes = [bar['popup'], bar['cursor']]
    left = min(b['x'] for b in boxes) - margin
    top = min(b['y'] for b in boxes) - margin
    right = max(b['x'] + b['width'] for b in boxes) + margin
    bottom = max(b['y'] + b['height'] for b in boxes) + margin
    return max(0, left), max(0, top), right - max(0, left), bottom - max(0, top)


def fill_edges(bar, path, fill):
    """Where in the picture a color is: the bar's upper and lower border and
    the lines left and right of the middle word, the edges of its field
    right beside them (near-), and inside."""
    picture = GdkPixbuf.Pixbuf.new_from_file(path)
    left, top, _, _ = around(bar)
    popup, box = bar['popup'], bar['slots'][1]
    pixels, stride, channels = picture.get_pixels(), picture.get_rowstride(), picture.get_n_channels()

    def filled(x, y):
        at = int(y - int(top)) * stride + int(x - int(left)) * channels
        return all(abs(a - b) <= 3 for a, b in zip(pixels[at:at + 3], fill))

    # Off the letters: above them, and left of the word.
    row, column = box['y'] + 6 * bar['scale'], box['x'] + 9 * bar['scale']
    thin = bar['scale']
    upper, lower, before, after = popup['y'], popup['y'] + popup['height'] - 1, box['x'] - 1, box['x'] + box['width']
    return {'top': filled(column, upper), 'bottom': filled(column, lower), 'left': filled(before, row), 'right': filled(after, row),
            'near-top': filled(column, upper + thin), 'near-bottom': filled(column, lower - thin),
            'near-left': filled(before + thin, row), 'near-right': filled(after - thin, row), 'inside': filled(column, row)}


FRAME = {'top', 'bottom', 'left', 'right'}
FIELD = {'near-top', 'near-bottom', 'near-left', 'near-right', 'inside'}


def reached(edges):
    return {edge for edge, there in edges.items() if there}


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)

    window = Gtk.Window(title='TapCorrect')
    window.set_default_size(760, 260)
    view = Gtk.TextView()
    view.set_left_margin(24)
    view.set_top_margin(150)
    view.override_font(Pango.FontDescription('Sans 12'))
    window.add(view)
    window.show_all()
    window.present()
    for _ in range(300):
        pump(0.02)
        if window.is_active():
            break
    check('the test window has the focus', window.is_active())
    view.grab_focus()
    pump(0.5)

    helper = Helper()
    known = ''
    for _ in range(100):
        known = helper.call('Source', GLib.Variant('(s)', ('tapcorrect',))).unpack()[0]
        pump(0.1)
        if helper.bar()['source'] == 'tapcorrect':
            break
    check('TapCorrect is the input source', helper.bar()['source'] == 'tapcorrect', f'sources: {known}')
    print('before typing:', {k: v for k, v in helper.bar().items() if k in ('source', 'focus', 'ibus', 'scale')}, flush=True)
    text = lambda: view.get_buffer().get_property('text')  # noqa: E731

    helper.type('ich habe gewchselt')
    pump(0.6)
    bar = helper.bar()
    went = bar['hides']
    helper.type(' wo')
    pump(0.6)
    before = helper.bar()
    for letter in 'hnung':
        helper.type(letter)
        pump(0.15)
    after = helper.bar()
    check('the bar stays from letter to letter', before['visible'] and after['visible'] and before['slots'] != after['slots']
          and before['hides'] == after['hides'], (went, before['hides'], after['hides']))
    helper.key(Gdk.KEY_Escape)
    view.get_buffer().set_text('')
    pump(0.6)
    helper.type('ich habe gewchselt')
    pump(0.6)
    bar = helper.bar()
    # "ich" at the start of the text is capitalized, as on Windows.
    check('typed through GNOME', text() == 'Ich habe gewchselt', repr(text()))
    check('the bar shows', bar['visible'])
    check('it is styled as the TapCorrect bar', bar['styled'])
    words = [slot['text'] for slot in bar['slots']]
    check('two lines between them, from top to bottom', len(bar['lines']) == 2
          and all(line['width'] > 0 and line['height'] >= bar['popup']['height'] - 8 for line in bar['lines']), bar['lines'])
    check('three slots, the last one empty', words == ['"gewchselt"', 'gewechselt', ''], words)
    check('the middle is active', bar['selected'] == 1, bar['selected'])
    popup, cursor = bar['popup'], bar['cursor']
    middle = popup['x'] + popup['width'] / 2
    caret = cursor['x'] + cursor['width'] / 2
    check('centered on the cursor', abs(middle - caret) <= 1.5, f'bar middle {middle}, cursor {caret}')
    check('above the cursor', popup['y'] + popup['height'] <= cursor['y'],
          f'bar bottom {popup["y"] + popup["height"]}, cursor top {cursor["y"]}')
    # A new user's color: the strong accent, here GNOME's own blue.
    gray, dark, white = [224, 224, 227], [28, 28, 30], [255, 255, 255]
    check('the middle in the accent color', bar['colors'][1] == [[53, 132, 228], white], bar['colors'])
    check('the others stay gray', bar['colors'][0] == bar['colors'][2] == [gray, dark], bar['colors'])
    area = around(bar)
    helper.shot(area, os.path.join(out, 'bar.png'))
    edges = fill_edges(bar, os.path.join(out, 'bar.png'), [53, 132, 228])
    check('its color fills the field, the border and the lines go around it', reached(edges) == FIELD, edges)

    helper.type(' ')
    pump(0.6)
    check('Space corrects', text() == 'Ich habe gewechselt ', repr(text()))

    # A completion: the middle not taken by Space, dividers between the
    # gray segments.
    helper.type('zusam')
    pump(0.6)
    bar = helper.bar()
    words = [slot['text'] for slot in bar['slots']]
    check('a completion: three words, the middle not active',
          bar['visible'] and len(words) == 3 and words[0] == '"zusam"' and bar['selected'] != 1, (words, bar['selected']))
    check('a middle Space leaves is gray', bar['colors'][1] == [gray, dark], bar['colors'])
    helper.shot(around(bar), os.path.join(out, 'bar-completion.png'))

    # Another color picked in the settings: with the next word.
    settings = os.path.join(os.environ['XDG_CONFIG_HOME'], 'tapcorrect', 'settings.conf')
    for name, strong, expected in [('green', 1, [[31, 138, 60], white]), ('blue', 0, [[207, 225, 255], dark]),
                                   ('white', 1, [white, dark])]:
        with open(settings) as file:
            lines = [line for line in file if not line.startswith(('color=', 'strongcolor='))]
        with open(settings, 'w') as file:
            file.writelines([*lines, f'color={name}\n', f'strongcolor={strong}\n'])
        helper.key(Gdk.KEY_Escape)
        helper.type(' gewchselt')
        pump(0.6)
        bar = helper.bar()
        check(f'picked in the settings: {name}', bar['visible'] and bar['selected'] == 1 and bar['colors'][1] == expected,
              bar['colors'])
        helper.shot(around(bar), os.path.join(out, f'bar-{name}.png'))

    # The designs: a fixed one, the user's own, like the system after it went
    # dark, and see-through and compact.
    night, light = [36, 36, 40], [240, 240, 243]
    green = [[31, 138, 60], white]
    sizes = {}
    for name, lines, expected, alpha in [
            ('dark', ['design=dark'], [[night, light], green, [night, light]], 255),
            ('own', ['design=own', 'ownbackground=#000000', 'owntext=#ffffff', 'ownhighlight=#ffd400', 'ownframe=#c81e00'],
             [[[0, 0, 0], white], [[255, 212, 0], dark], [[0, 0, 0], white]], 255),
            ('system-dark', ['design=auto'], [[night, light], green, [night, light]], 255),
            ('classic', ['design=light'], [[gray, dark], green, [gray, dark]], 255),
            ('half', ['design=light', 'opacity=50'], [[gray, dark], green, [gray, dark]], 128),
            ('clear', ['design=light', 'opacity=0'], None, 0),
            ('words', ['design=light', 'wordsopacity=40'], [[gray, dark], green, [gray, dark]], 255),
            ('compact', ['design=light', 'compact=1'], [[gray, dark], green, [gray, dark]], 255),
            ('compact-margin', ['design=light', 'compact=1', 'highlightmargin=1'], [[gray, dark], green, [gray, dark]], 255),
            ('margin', ['design=light', 'highlightmargin=1'], [[gray, dark], green, [gray, dark]], 255)]:
        with open(settings) as file:
            kept = [line for line in file
                    if not line.startswith(('design=', 'own', 'color=', 'strongcolor=', 'opacity=', 'wordsopacity=', 'compact=',
                                                'highlightmargin='))]
        with open(settings, 'w') as file:
            file.writelines([*kept, 'color=green\n', 'strongcolor=1\n', *[line + '\n' for line in lines]])
        if name == 'system-dark':
            Gio.Settings.new('org.gnome.desktop.interface').set_string('color-scheme', 'prefer-dark')
            Gio.Settings.sync()
            pump(1.0)
        helper.key(Gdk.KEY_Escape)
        helper.type(' gewchselt')
        pump(0.6)
        bar = helper.bar()
        sizes[name] = bar['popup']['width'], bar['popup']['height']
        check(f'design: {name}', bar['visible'] and (expected is None or bar['colors'] == expected), bar['colors'])
        check(f'design: {name}, the background seen', abs(bar['alpha'] - alpha) <= 1, bar['alpha'])
        check(f'design: {name}, the words seen', bar['words'] == [102 if name == 'words' else 255] * 3, bar['words'])
        picture = os.path.join(out, f'bar-design-{name}.png')
        helper.shot(around(bar), picture)
        if name in ('classic', 'compact', 'margin', 'compact-margin'):
            edges = fill_edges(bar, picture, [31, 138, 60])
            check(f'design: {name}, where the color ends',
                  reached(edges) == ({'inside'} if name.endswith('margin') else FIELD), edges)
        if name == 'own':
            edges = fill_edges(bar, picture, [200, 30, 0])
            check('design: own, the frame in its own color', reached(edges) == FRAME, edges)
    check('compact is smaller', sizes['compact'][0] < sizes['classic'][0] and sizes['compact'][1] < sizes['classic'][1], sizes)
    check('as large with a margin', sizes['margin'] == sizes['classic'] and sizes['compact-margin'] == sizes['compact'], sizes)
    check('see-through is as large', sizes['half'] == sizes['classic'] == sizes['clear'] == sizes['words'], sizes)

    # An excluded app: the shell extension tells the engine which app has
    # the keyboard. This window goes by the script's name.
    helper.key(Gdk.KEY_Escape)
    view.get_buffer().set_text('')
    pump(1.5)
    apps = os.path.join(os.environ['XDG_CONFIG_HOME'], 'tapcorrect', 'excluded_apps.txt')
    with open(apps, 'w') as file:
        file.write(f'+{GLib.get_prgname().lower()}\tTest window\n')
    helper.type('das funktioneirt')
    pump(0.6)
    check('excluded app: no bar', not helper.bar()['visible'])
    helper.type(' ')
    pump(0.6)
    check('excluded app: left alone', text() == 'das funktioneirt ', repr(text()))
    os.remove(apps)
    # Longer than typed letters count as still on their way: nothing tells
    # the engine that the program emptied the field.
    view.get_buffer().set_text('')
    pump(1.5)
    helper.type('das funktioneirt ')
    pump(0.6)
    check('off the list: corrected again', text() == 'Das funktioniert ', repr(text()))

    print(f'{failures} failed', flush=True)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
