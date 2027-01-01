#!/usr/bin/env python3
# Typing tests for the IBus engine, the Linux counterpart of
# scripts/e2e_typing.ps1: real keys (xdotool) into a real GTK app through
# ibus-daemon and ibus-engine-tapcorrect, on a virtual X screen that no
# one sees. This process is the app (a GTK window with a multi-line field
# and a password field) and the IBus panel at once. Two ways the bar is
# drawn, TC_BAR=panel or window: as IBus' candidate list (GNOME Shell draws
# it on a desktop; here the panel only records and clicks it), or as the
# engine's own X11 window, read back from it, clicks sent to it.
#
# Run by tests/linux_e2e/run.sh, which sets up the screen, the bus and the
# engine. Exit code: the number of failures.
import ctypes
import os
import subprocess
import sys
import threading
import time

import gi

gi.require_version('Gtk', '3.0')
gi.require_version('IBus', '1.0')
from gi.repository import GLib, Gtk, IBus  # noqa: E402

KEY_DELAY_MS = int(os.environ.get('TC_KEY_DELAY_MS', '60'))
SETTINGS = os.path.join(os.environ['XDG_CONFIG_HOME'], 'tapcorrect', 'settings.conf')
BAR = os.environ.get('TC_BAR', 'panel')


class Panel:
    """The bar as the engine sends it: three slots, the middle active or not."""

    def __init__(self, bus):
        self.labels_grow = False
        self.slots = None
        self.active = False
        self.cursor = None
        self.menu = {}
        self.service = IBus.PanelService.new(bus.get_connection())
        self.service.connect('update-lookup-table', self._update)
        self.service.connect('hide-lookup-table', self._hide)
        self.service.connect('set-cursor-location', self._cursor)
        self.service.connect('register-properties', self._properties)
        bus.request_name(IBus.SERVICE_PANEL, IBus.BusNameFlag.REPLACE_EXISTING)

    def _update(self, _service, table, visible):
        if not visible:
            self.slots = None
            return
        self.slots = [table.get_candidate(i).get_text() for i in range(table.get_number_of_candidates())]
        # One label for each word, however many bars came before.
        self.labels_grow = self.labels_grow or table.get_label(len(self.slots)) is not None
        self.active = table.is_cursor_visible() and table.get_cursor_pos() == 1

    def _hide(self, _service):
        self.slots = None

    def _cursor(self, _service, x, y, w, h):
        self.cursor = (x, y, w, h)

    def _properties(self, _service, properties):
        self.menu = {}
        i = 0
        while (prop := properties.get(i)) is not None:
            self.menu[prop.get_key()] = prop.get_label().get_text()
            i += 1

    def click(self, index):
        self.service.candidate_clicked(index, 1, 0)


class MouseEvent(ctypes.Structure):
    """XButtonEvent, padded to the size of an XEvent; XMotionEvent and
    XCrossingEvent begin the same way."""
    _fields_ = [('type', ctypes.c_int), ('serial', ctypes.c_ulong), ('send_event', ctypes.c_int),
                ('display', ctypes.c_void_p), ('window', ctypes.c_ulong), ('root', ctypes.c_ulong),
                ('subwindow', ctypes.c_ulong), ('time', ctypes.c_ulong), ('x', ctypes.c_int), ('y', ctypes.c_int),
                ('x_root', ctypes.c_int), ('y_root', ctypes.c_int), ('state', ctypes.c_uint),
                ('detail', ctypes.c_uint), ('same_screen', ctypes.c_int), ('pad', ctypes.c_long * 12)]


class WindowBar:
    """The engine's own bar window: what it shows (a property the engine
    publishes for tests), where it is, and clicks on it, sent to the window
    itself: no test moves a mouse pointer."""

    def __init__(self):
        self.x = ctypes.cdll.LoadLibrary('libX11.so.6')
        self.x.XOpenDisplay.restype = ctypes.c_void_p
        self.x.XOpenDisplay.argtypes = [ctypes.c_char_p]
        self.x.XInternAtom.restype = ctypes.c_ulong
        self.x.XInternAtom.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
        self.x.XGetWindowProperty.argtypes = [
            ctypes.c_void_p, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_long, ctypes.c_long, ctypes.c_int, ctypes.c_ulong,
            ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_ulong),
            ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.POINTER(ctypes.c_ubyte))]
        self.x.XFree.argtypes = [ctypes.c_void_p]
        self.x.XSendEvent.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_long, ctypes.c_void_p]
        self.x.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
        self.display = self.x.XOpenDisplay(None)
        self.atom = self.x.XInternAtom(self.display, b'_TAPCORRECT_BAR', 0)
        self.id = None

    def window(self):
        if self.id is None:
            found = subprocess.run(['xdotool', 'search', '--classname', 'tapcorrect-bar'],
                                   capture_output=True, text=True).stdout.split()
            self.id = int(found[0]) if found else None
        return self.id

    def geometry(self):
        """(x, y, width, height) when the bar shows, else None."""
        if self.window() is None:
            return None
        info = subprocess.run(['xwininfo', '-id', str(self.id)], capture_output=True, text=True).stdout
        values = {}
        for line in info.splitlines():
            if ':' in line:
                key, _, value = line.strip().partition(':')
                values[key] = value.strip()
        if values.get('Map State') != 'IsViewable':
            return None
        return (int(values['Absolute upper-left X']), int(values['Absolute upper-left Y']),
                int(values['Width']), int(values['Height']))

    def state(self):
        if self.geometry() is None:
            return None
        kind, form = ctypes.c_ulong(), ctypes.c_int()
        items, left = ctypes.c_ulong(), ctypes.c_ulong()
        data = ctypes.POINTER(ctypes.c_ubyte)()
        self.x.XGetWindowProperty(self.display, self.id, self.atom, 0, 4096, 0, 0, ctypes.byref(kind),
                                  ctypes.byref(form), ctypes.byref(items), ctypes.byref(left), ctypes.byref(data))
        if not data:
            return None
        text = ctypes.string_at(data, items.value).decode('utf-8')
        self.x.XFree(data)
        values = dict(line.split('=', 1) for line in text.splitlines() if '=' in line)
        values['slots'] = values['slots'].split('\t')
        values['segments'] = [tuple(map(int, pair.split())) for pair in values['segments'].split(',')]
        values['caret'] = tuple(map(int, values['caret'].split()))
        return values

    def bar(self):
        state = self.state()
        if state is None:
            return None, False
        return state['slots'], state['active'] == '1'

    def middle(self, index):
        """The middle of a word, inside the bar's window."""
        box, state = self.geometry(), self.state()
        if box is None or state is None:
            return None
        left, right = state['segments'][index]
        return (left + right) // 2, box[3] // 2

    def send(self, kind, mask, x, y, button=0):
        """A mouse event (XButtonEvent and its kin) to the window itself."""
        event = MouseEvent(type=kind, display=self.display, window=self.id, x=x, y=y, detail=button, same_screen=1)
        self.x.XSendEvent(self.display, self.id, 0, mask, ctypes.byref(event))
        self.x.XSync(self.display, 0)

    def click(self, index):
        """Nothing when the bar isn't there (the check fails)."""
        point = self.middle(index)
        if point is not None:
            self.send(4, 1 << 2, *point, button=1)

    def hover(self, index):
        point = self.middle(index)
        if point is not None:
            self.send(6, 1 << 6, *point)

    def leave(self):
        self.send(8, 1 << 5, 0, 0)


class App:
    def __init__(self):
        self.window = Gtk.Window(title='tapcorrect-e2e')
        self.window.set_default_size(700, 300)
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.view = Gtk.TextView()
        self.password = Gtk.Entry()
        self.password.set_visibility(False)
        self.password.set_input_purpose(Gtk.InputPurpose.PASSWORD)
        box.pack_start(self.view, True, True, 0)
        box.pack_start(self.password, False, False, 0)
        self.window.add(box)
        self.window.show_all()
        # Seconds the app is busy after every change of the text.
        self.busy = 0
        self.view.get_buffer().connect('changed', lambda _: time.sleep(self.busy))

    def text(self, field):
        if field == 'password':
            return self.password.get_text()
        buffer = self.view.get_buffer()
        return buffer.get_text(buffer.get_start_iter(), buffer.get_end_iter(), True)

    def clear(self, field):
        if field == 'password':
            self.password.set_text('')
            self.password.grab_focus()
        else:
            self.view.get_buffer().set_text('')
            self.view.grab_focus()


def on_main(function, *args):
    """Runs function on the GTK thread and returns its result."""
    done = threading.Event()
    result = []

    def call():
        result.append(function(*args))
        done.set()
        return False

    GLib.idle_add(call)
    done.wait(20)
    return result[0] if result else None


class Driver:
    def __init__(self, app, panel):
        self.app = app
        self.panel = panel
        self.passed = 0
        self.failed = 0
        self.field = 'text'
        self.window = WindowBar() if BAR == 'window' else None

    # Keys
    def xdo(self, *args):
        subprocess.run(['xdotool', *args], check=True)

    def type(self, text):
        # Line breaks and spaces as keys, so they reach the engine as keys.
        for part in text.replace('\n', '\0\n\0').split('\0'):
            if part == '\n':
                self.xdo('key', '--delay', str(KEY_DELAY_MS), 'Return')
            elif part:
                self.xdo('type', '--delay', str(KEY_DELAY_MS), part)

    def key(self, *names):
        self.xdo('key', '--delay', str(KEY_DELAY_MS), *names)

    def hold(self, name, seconds):
        self.xdo('keydown', name)
        time.sleep(seconds)
        self.xdo('keyup', name)

    # Fields
    def start(self, field='text'):
        self.field = field
        on_main(self.app.clear, field)
        self.settle()

    def text(self):
        return on_main(self.app.text, self.field)

    def settle(self, expected=None, timeout=2.0):
        """Waits until the field shows expected, or stays the same 150 ms."""
        end = time.time() + timeout
        last = None
        steady = time.time()
        while time.time() < end:
            now = self.text()
            if expected is not None and now == expected:
                return now
            if now != last:
                last = now
                steady = time.time()
            elif expected is None and time.time() - steady > 0.15:
                return now
            time.sleep(0.02)
        return last

    # Checks
    def check(self, name, ok, expected='', actual=''):
        if ok:
            self.passed += 1
            print(f'PASS  {name}')
        else:
            self.failed += 1
            print(f'FAIL  {name}: expected {expected!r}, got {actual!r}')

    def expect(self, name, expected):
        actual = self.settle(expected)
        self.check(name, actual == expected, expected, actual)

    def expect_any(self, name, choices):
        actual = self.settle(choices[0])
        self.check(name, actual in choices, ' or '.join(map(repr, choices)), actual)

    def bar(self):
        time.sleep(0.2)
        if self.window is not None:
            return self.window.bar()
        return self.panel.slots, self.panel.active

    def click(self, index):
        if self.window is not None:
            self.window.click(index)
        else:
            self.panel.click(index)

    def language(self, code, keyboard, languages='en,de'):
        os.makedirs(os.path.dirname(SETTINGS), exist_ok=True)
        with open(SETTINGS, 'w') as file:
            file.write(f'enabled=1\nlanguage={code}\nlanguages={languages}\nautodetect=0\n')
        subprocess.run(['setxkbmap', keyboard], check=True)
        # The layout as GNOME names it; the engine reads its rows from there.
        subprocess.run(['gsettings', 'set', 'org.gnome.desktop.input-sources', 'mru-sources',
                        f"[('xkb', '{keyboard}')]"], check=True)
        time.sleep(0.2)
        self.warm_up()

    def warm_up(self):
        """Until the engine has its word lists: a word typed until the bar
        shows (the first key loads them; a busy machine takes seconds)."""
        end = time.time() + 20
        while time.time() < end:
            # Cleared by the field, not Esc or Space: nothing to learn.
            self.start()
            self.panel.slots = None  # an engine switched off never hid it
            self.type('1 hel')
            shown = time.time() + 3
            while time.time() < shown and self.bar()[0] is None:
                pass
            if self.bar()[0] is not None:
                break
        self.start()


def english(d):
    d.language('en', 'us')

    d.start(); d.type('1 teh ')
    d.expect('Space corrects', '1 the ')
    d.key('BackSpace')
    d.expect('Backspace right after gives the word back', '1 teh')
    d.type(' ')
    d.expect('Space after the undo keeps it', '1 teh ')

    d.start(); d.type('1 teh')
    slots, active = d.bar()
    d.check('the bar: "teh" / the, active', slots is not None and slots[0] == '"teh"' and slots[1] == 'the' and active,
            '["\\"teh\\"", "the", ...] active', (slots, active))
    d.key('Escape')
    slots, _ = d.bar()
    d.check('Esc hides the bar', slots is None, None, slots)
    d.type(' ')
    d.expect('Space after Esc keeps the word', '1 teh ')

    for typed, fixed in [('teh,', 'the,'), ('wnat?', 'want?'), ('teh.', 'the.'), ('teh"', 'the"'), ('teh)', 'the)'),
                         ('hel,', 'help,'), ('hel"', 'help"'), ('hel.', 'hel.'), ('hel:', 'hel:')]:
        d.start(); d.type('1 ' + typed)
        d.expect(f'mark: {typed}', '1 ' + fixed)

    d.start(); d.type('1 teh ,')
    d.expect('a mark after the correction takes its space', '1 the,')
    d.key('BackSpace')
    d.expect('Backspace after it gives back the typed word', '1 teh')

    for typed, fixed in [("didn't", "didn't"), ("it's", "it's"), ("we're", "we're"), ('didn', "didn't"), ("i'm", "I'm"),
                         ("'teh", "'the")]:
        d.start(); d.type('1 ' + typed + ' ')
        d.expect(f'contraction: {typed}', '1 ' + fixed + ' ')

    d.start(); d.type('teh ')
    d.expect('a sentence start', 'The ')

    d.start(); d.type('1 teh')
    d.bar(); d.click(1)
    d.expect('a click on the middle', '1 the ')
    d.start(); d.type('1 teh')
    d.bar(); d.click(0)
    d.expect('a click on the typed word', '1 teh ')
    d.start(); d.type('1 hel')
    slots, _ = d.bar()
    right = slots[2] if slots else ''
    d.click(2)
    d.expect(f'a click on the right word ({right})', '1 ' + right + ' ')

    d.start(); d.type('1 hel'); d.bar()
    d.key('Control_L')
    d.expect('Ctrl tapped: the right word', '1 hello ')
    d.key('BackSpace')
    d.expect('Ctrl tapped: then Backspace -> typed word', '1 hel')
    d.start(); d.type('1 hel'); d.bar()
    d.hold('Control_L', 0.6)
    d.expect('Ctrl held: nothing', '1 hel')
    d.start(); d.type('1 hte'); d.bar()
    d.key('Control_L')
    d.expect('Ctrl tapped, no right word: nothing', '1 hte')

    d.start(); d.type('1 teh\n')
    d.expect('Enter: the word stays, the line break goes in', '1 teh\n')

    d.start(); d.type('1 i think teh weahter is nice ')
    d.expect('typed fast: a sentence', '1 I think the weather is nice ')
    for typed, fixed in [('definately', 'definitely'), ('accomodation', 'accommodation')]:
        d.start(); d.type('1 ' + typed + ' ')
        d.expect(f'long word: {typed}', '1 ' + fixed + ' ')

    d.start('password'); d.type('teh ')
    d.expect('password field: not corrected', 'teh ')
    slots, _ = d.bar()
    d.check('password field: no bar', slots is None, None, slots)

    # A word no list knows, finished three times, is learned.
    for _ in range(3):
        d.start(); d.type('1 Qwzxvy '); d.settle('1 Qwzxvy ')
    learned = os.path.join(os.environ['XDG_DATA_HOME'], 'tapcorrect', 'learned_words.txt')
    # The keys are still on their way on a busy PC.
    for _ in range(50):
        words = open(learned, encoding='utf-8').read() if os.path.exists(learned) else ''
        if 'Qwzxvy' in words:
            break
        time.sleep(0.1)
    d.check('typed three times: learned', 'Qwzxvy' in words, 'Qwzxvy in the file', words)

    # Off: every key is the app's.
    with open(SETTINGS, 'a') as file:
        file.write('enabled=0\n')
    time.sleep(0.2)
    d.start(); d.type('1 teh ')
    d.expect('off: nothing corrected', '1 teh ')


def move(title, x, y):
    subprocess.run(['xdotool', 'search', '--name', title, 'windowmove', '--sync', str(x), str(y)], check=True)
    time.sleep(0.3)


def pixel(x, y):
    """A point of the screen: '31 138 60'."""
    color = subprocess.run(['import', '-window', 'root', '-crop', f'1x1+{x}+{y}', '-depth', '8', 'rgb:-'],
                           capture_output=True, check=True).stdout
    return ' '.join(str(channel) for channel in color[:3])


def window_bar(d):
    """The engine's own bar: place, hover, look, and that the panel has
    nothing to draw (no second list next to it)."""
    d.language('en', 'us')
    with open(SETTINGS, 'a') as file:
        file.write('color=green\n')
    # Room above the caret: the window away from the screen's top left.
    move('tapcorrect-e2e', 300, 300)
    d.start(); d.type('1 wo')
    d.bar()
    before = d.window.state()
    for letter in 'nderful':
        d.type(letter)
    d.bar()
    after = d.window.state()
    d.check('own bar: stays from letter to letter', before is not None and after is not None and
            before['slots'] != after['slots'] and before['hides'] == after['hides'], before and before['hides'], after and after['hides'])
    d.start(); d.type('1 teh')
    d.bar()
    state, box = d.window.state(), d.window.geometry()
    d.check('own bar: shows', state is not None and box is not None, 'a bar', state)
    if state is None or box is None:
        return
    x, y, width, height = box
    left, top, right, bottom = state['caret']
    d.check('own bar: the caret the app told', d.panel.cursor is not None and (left, top) == d.panel.cursor[:2],
            d.panel.cursor, state['caret'])
    middle = (left + right) / 2
    d.check('own bar: centered on the caret', abs(x + width / 2 - middle) <= 1, middle, x + width / 2)
    d.check('own bar: above the caret, 10 px apart', y + height == top - 10, top - 10, y + height)
    d.check('own bar: as tall as on Windows (text + 2 x 10 px)', 30 <= height <= 44, '30 to 44', height)
    d.check('own bar: the middle in the picked color', state['colors'] == '31 138 60,255 255 255',
            '31 138 60,255 255 255', state['colors'])
    d.check('own bar: no list from the panel too', d.panel.slots is None, None, d.panel.slots)
    shots = os.environ.get('TC_SHOTS')
    if shots:
        os.makedirs(shots, exist_ok=True)
        crop = f'{width + 40}x{height + 40}+{x - 20}+{y - 20}'
        subprocess.run(['import', '-window', 'root', '-crop', crop, os.path.join(shots, 'x11-bar.png')], check=True)
    d.window.hover(2)
    time.sleep(0.2)
    hover = d.window.state()['hover']
    if shots:
        subprocess.run(['import', '-window', 'root', '-crop', crop, os.path.join(shots, 'x11-bar-hover.png')], check=True)
    d.window.leave()
    time.sleep(0.2)
    d.check('own bar: hover on the right word', hover == '2', '2', hover)
    d.check('own bar: hover gone when the mouse leaves', d.window.state()['hover'] == '-1', '-1', d.window.state()['hover'])
    d.type(' ')
    d.expect('own bar: Space corrects', '1 the ')
    d.check('own bar: gone after Space', d.window.geometry() is None, None, d.window.geometry())

    # No room above: below the caret, and kept inside the screen's left edge.
    move('tapcorrect-e2e', 0, 0)
    d.start(); d.type('1 teh')
    d.bar()
    state, box = d.window.state(), d.window.geometry()
    if state is not None and box is not None:
        d.check('own bar: below the caret at the screen top', box[1] == state['caret'][3] + 10,
                state['caret'][3] + 10, box[1])
        d.check('own bar: inside the screen on the left', box[0] == 0, 0, box[0])
    else:
        d.check('own bar: shows at the screen top', False, 'a bar', state)
    d.key('Escape')

    d.language('de', 'de')
    d.start(); d.type('1 zusam')
    slots, active = d.bar()
    d.check('own bar: a completion, the middle not active', slots is not None and not active, 'not active', (slots, active))
    if shots:
        x, y, width, height = d.window.geometry()
        subprocess.run(['import', '-window', 'root', '-crop', f'{width + 40}x{height + 40}+{x - 20}+{y - 20}',
                        os.path.join(shots, 'x11-bar-completion.png')], check=True)
    d.key('Escape')

    # Another design, own colors, and compact: with the next word.
    normal = None
    for lines, palette, colors in [
            ('design=light\ncolor=green\nstrongcolor=1\n', '224 224 227,28 28 30', '31 138 60,255 255 255'),
            ('design=dark\n', '36 36 40,240 240 243', '31 138 60,255 255 255'),
            ('design=own\nownbackground=#fff0c0\nowntext=#402000\nownhighlight=#802000\n', '255 240 192,64 32 0', '128 32 0,255 255 255'),
            ('ownframe=#c81e00\n', '255 240 192,64 32 0', '128 32 0,255 255 255'),
            ('highlightmargin=1\n', '255 240 192,64 32 0', '128 32 0,255 255 255'),
            ('compact=1\n', '255 240 192,64 32 0', '128 32 0,255 255 255')]:
        with open(SETTINGS, 'a') as file:
            file.write(lines)
        name = lines.split('\n')[0]
        d.start(); d.type('1 nciht')
        d.bar()
        state = d.window.state()
        d.check(f'own bar: {name}', state is not None and state['palette'] == palette and state['colors'] == colors,
                (palette, colors), state)
        x, y, width, height = d.window.geometry()
        if name == 'compact=1':
            d.check('own bar: compact is smaller', width < normal[0] and height < normal[1], normal, (width, height))
        # The color up to the border and the lines, or with a margin: above
        # the letters at the middle word's left edge, and inside.
        if state is not None:
            left, right = state['segments'][1]
            fill = state['colors'].split(',')[0]
            frame = [pixel(x + dx, y + dy) for dx, dy in [(left + 9, 0), (left + 9, height - 1), (left, 11), (right, 11)]]
            at = {spot: pixel(x + dx, y + dy) == fill for spot, dx, dy in
                  [('top', left + 9, 1), ('bottom', left + 9, height - 2), ('left', left + 1, 11), ('right', right - 1, 11), ('inside', left + 9, 11)]}
            reached = {spot for spot, there in at.items() if there}
            d.check(f'own bar: {name}, where the color ends', fill not in frame and
                    reached == ({'inside'} if 'margin' in lines or name == 'compact=1' else set(at)), '', (at, frame))
            if 'ownframe' in lines:
                d.check('own bar: the frame in its own color', frame == ['200 30 0'] * 4, '200 30 0', frame)
        normal = width, height
        if shots:
            subprocess.run(['import', '-window', 'root', '-crop', f'{width + 40}x{height + 40}+{x - 20}+{y - 20}',
                            os.path.join(shots, f'x11-bar-{name.replace("=", "-")}.png')], check=True)
        d.key('Escape')


def excluded_app(d):
    """Nothing happens in an excluded app, and it does again once the app is
    off the list: the engine asks the X server for the window's class."""
    d.language('en', 'us')  # on again: the tests before end with it off
    d.start(); d.type('1 becuase '); d.expect('not excluded yet: corrected', '1 because ')
    d.check('the word list sent to the panel does not grow', not d.panel.labels_grow, False, d.panel.labels_grow)
    folder = os.path.join(os.environ['XDG_CONFIG_HOME'], 'tapcorrect')
    path = os.path.join(folder, 'excluded_apps.txt')
    names = subprocess.run(['xprop', '-name', 'tapcorrect-e2e', 'WM_CLASS'], capture_output=True, text=True).stdout
    names = names.split('=')[1].replace('"', '').split(',')
    os.makedirs(folder, exist_ok=True)
    with open(path, 'w') as file:
        file.write(f'+{names[1].strip()}\tTest app\n')
    d.panel.slots = None
    d.start(); d.type('1 becuase '); d.expect('excluded app: left alone', '1 becuase ')
    d.start(); d.type('1 becuase'); d.settle('1 becuase')
    slots, _ = d.bar()
    d.check('excluded app: no bar', slots is None, None, slots)
    with open(path, 'w') as file:
        file.write('+some.other.app\tOther\n')
    d.start(); d.type('1 becuase '); d.expect('off the list: corrected again', '1 because ')
    os.remove(path)


def star_line(d):
    """The menu's first lines, about a coffee and a star on GitHub: after a
    week, the star's until it's clicked. The pages open in a stand-in for
    the browser."""
    data = os.environ['XDG_DATA_HOME']
    path = os.path.join(data, 'tapcorrect', 'star_hint.txt')
    opened = os.path.join(data, 'opened')
    browser = os.path.join(data, 'browser.sh')
    os.makedirs(os.path.join(data, 'applications'), exist_ok=True)
    with open(browser, 'w') as file:
        file.write(f'#!/bin/sh\necho "$1" >"{opened}"\n')
    os.chmod(browser, 0o755)
    with open(os.path.join(data, 'applications', 'test-browser.desktop'), 'w') as file:
        file.write(f'[Desktop Entry]\nType=Application\nName=Test\nExec={browser} %u\nMimeType=x-scheme-handler/https;\n')
    with open(os.path.join(os.environ['XDG_CONFIG_HOME'], 'mimeapps.list'), 'w') as file:
        file.write('[Default Applications]\nx-scheme-handler/https=test-browser.desktop\n')

    def menu():
        d.panel.menu = {}
        d.start('password'); time.sleep(0.3)
        d.start(); time.sleep(0.5)
        return d.panel.menu

    shown = menu()
    d.check("coffee and star: not in a new user's menu", 'enabled' in shown and 'star' not in shown
            and 'coffee' not in shown, 'neither', shown)
    noted = open(path).read() if os.path.exists(path) else ''
    d.check('star: the week starts with the engine', noted.startswith('since='), 'since=', noted)
    with open(path, 'w') as file:
        file.write(f'since={int(time.time()) - 8 * 86400}\n')
    shown = menu()
    d.check('coffee and star: first in the menu after a week', list(shown)[:2] == ['coffee', 'star'], 'coffee, star', shown)
    d.check('coffee and star: with a cup and a star', shown.get('coffee', '').startswith('\u2615 ')
            and shown.get('star', '').startswith('\u2B50 '), 'the symbols', shown)

    def click(name):
        if os.path.exists(opened):
            os.remove(opened)
        d.panel.service.property_activate(name, IBus.PropState.UNCHECKED)
        time.sleep(1)
        return open(opened).read().strip() if os.path.exists(opened) else ''

    page = click('coffee')
    d.check('coffee: a click opens the page', page in ('https://tapcorrect.com/en/#coffee', 'https://tapcorrect.com/#kaffee'),
            'the page', page)
    page = click('star')
    d.check('star: a click opens the page', page == 'https://github.com/tapcorrect/TapCorrect', 'the page', page)
    shown = menu()
    d.check('star: gone after the click, the coffee stays', 'enabled' in shown and 'star' not in shown and 'coffee' in shown,
            'the coffee only', shown)


def slow_app(d):
    """An app that answers later than a key waits: words may stay as typed,
    but nothing else may change."""
    words = [('das', 'das'), ('ist', 'ist'), ('süss', 'süß'), ('und', 'und'), ('schön', 'schön'), ('für', 'für'),
             ('sie', 'sie'), ('gewchselt', 'gewechselt'), ('haus', 'Haus'), ('vieleicht', 'vielleicht')]
    for busy in (0.05, 0.12, 0.25):
        d.start()
        d.app.busy = busy
        d.type('1 ' + ' '.join(typed for typed, _ in words) + ' ')
        last, steady, end = None, time.time(), time.time() + 30
        while time.time() < end and time.time() - steady < 2.5:
            now = d.text()
            if now is not None and now != last:
                last, steady = now, time.time()
            time.sleep(0.05)
        d.app.busy = 0
        got = (last or '').split(' ')
        ok = len(got) == len(words) + 2 and got[0] == '1' and got[-1] == '' and \
            all(word in choices for word, choices in zip(got[1:], words))
        d.check(f'slow app, {int(busy * 1000)} ms a key: no word damaged', ok, 'every word typed or corrected', last)
        print('     ', repr(last))


def german(d):
    d.language('de', 'de')
    for typed, fixed in [('haus,', 'Haus,'), ('vieleicht?', 'vielleicht?'), ('haus.', 'Haus.'), ('haus"', 'Haus"'),
                         ('haus)', 'Haus)'), ('geburtst,', 'Geburtstag,'), ('geburtst.', 'geburtst.')]:
        d.start(); d.type('1 ' + typed)
        d.expect(f'de mark: {typed}', '1 ' + fixed)
    d.start(); d.type('1 ich habe gewchselt und das funktioneirt ')
    d.expect('de typed fast: a sentence', '1 ich habe gewechselt und das funktioniert ')
    d.start(); d.type('1 bearbietet ')
    d.expect('de long word', '1 bearbeitet ')
    d.start(); d.type("1 gehts ")
    d.expect("de contraction: gehts", "1 geht's ")
    d.start(); d.type('1 geburtst'); d.bar()
    d.key('Control_L')
    d.expect('de Ctrl tapped: the right word', '1 Geburtstagsparty ')
    d.start(); d.type('1 fpt ')
    d.expect('de neighbouring key on QWERTZ: fpt', '1 für ')
    d.start(); d.type('1 süss ')
    d.expect('de ss for the sharp s: corrected', '1 süß ')
    for attempt in range(5):
        d.start(); d.type('1 das ist süss und schön für sie ')
        d.expect(f'de umlauts typed fast, {attempt + 1}', '1 das ist süß und schön für sie ')
    d.start(); d.type('1 SÜSS ')
    d.expect('de ss for the sharp s: capitals keep SS', '1 SÜSS ')
    slow_app(d)
    d.language('de', 'ch')
    d.start(); d.type('1 süss ')
    d.expect('de on a Swiss keyboard: ss is the standard spelling', '1 süss ')


def right_to_left(d):
    """Hebrew and Arabic keyboards. The key for lam and alef together writes
    the two letters, not the one character X11 names it after."""
    d.language('en', 'il', 'en,he')
    letters = lambda *codes: ''.join(map(chr, codes))
    shalom = letters(0x5E9, 0x5DC, 0x5D5, 0x5DD)
    d.start(); d.key('1', 'space', 'hebrew_shin', 'hebrew_lamed', 'hebrew_waw', 'hebrew_mem')
    slots, active = d.bar()
    typed = '"' + letters(0x5E9, 0x5DC, 0x5D5, 0x5DE) + '"'
    # The panel follows the system's language (English here): turned round.
    at = 0 if d.window is not None else 2
    d.check('Hebrew: the bar, mirrored', slots is not None and slots[at] == typed and slots[1] == shalom and active,
            (typed, shalom), (slots, active))
    if d.window is not None:
        segments = d.window.state()['segments']
        d.check('Hebrew: the typed word on the right', segments[0][0] > segments[1][0] > segments[2][0], 'right to left', segments)
    d.key('space')
    d.expect('Hebrew: Space corrects', '1 ' + shalom + ' ')
    d.key('BackSpace')
    d.expect('Hebrew: Backspace gives the word back', '1 ' + typed.strip('"'))
    d.start(); d.key('1', 'space', 'hebrew_shin', 'hebrew_lamed', 'hebrew_waw', 'hebrew_mem'); d.bar()
    d.click(at)
    d.expect('Hebrew: a click on the typed word keeps it', '1 ' + typed.strip('"') + ' ')

    d.language('en', 'ara', 'en,ar')
    d.start(); d.key('1', 'space', 'Arabic_alef', 'UFEFB', 'Arabic_noon', 'space')
    d.expect('Arabic: Space corrects', '1 ' + letters(0x627, 0x644, 0x622, 0x646, 0x20))
    lam, alef = chr(0x644), chr(0x627)
    d.start(); d.key('Arabic_seen', 'UFEFB', 'Arabic_meem')
    d.expect('the lam-alef key: two letters', chr(0x633) + lam + alef + chr(0x645))
    d.start(); d.key('UFEFB', 'space', 'UFEFB', 'BackSpace')
    d.expect('the lam-alef key: Backspace takes one letter', lam + alef + ' ' + lam)
    d.language('en', 'us')


def main():
    IBus.init()
    bus = IBus.Bus()
    if not bus.is_connected():
        print('no IBus daemon')
        return 1
    panel = Panel(bus)
    app = App()
    # The engine registers itself a moment after its start.
    for _ in range(100):
        if bus.set_global_engine('tapcorrect'):
            break
        time.sleep(0.2)
    driver = Driver(app, panel)
    result = {'code': 1}

    def run():
        try:
            time.sleep(1.0)
            subprocess.run(['xdotool', 'search', '--sync', '--name', 'tapcorrect-e2e', 'windowfocus', '--sync'],
                           check=True)
            on_main(app.view.grab_focus)
            suites = sys.argv[1:] or ['en', 'de']
            if 'en' in suites:
                english(driver)
                excluded_app(driver)
                star_line(driver)
                right_to_left(driver)
                if driver.window is not None:
                    window_bar(driver)
            if 'de' in suites:
                german(driver)
        except Exception as error:  # a crash is a failure, not a hang
            driver.check('the run finished', False, 'no error', repr(error))
        print(f'{driver.passed} passed, {driver.failed} failed')
        result['code'] = driver.failed
        GLib.idle_add(Gtk.main_quit)

    threading.Thread(target=run, daemon=True).start()
    Gtk.main()
    return result['code']


if __name__ == '__main__':
    sys.exit(main())
