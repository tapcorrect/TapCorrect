#!/usr/bin/env python3
"""TapCorrect in a real, logged-in GNOME session (a test VM, run over SSH):
types into real apps through the test helper extension's virtual keyboard
(the compositor, GNOME's input method, IBus, the engine: the way a key
takes), reads the field back over accessibility (AT-SPI), checks the bar's
place next to the cursor and saves pictures of it.

    real_session.py <app> <picture folder>

app: editor (GNOME Text Editor), firefox, writer (LibreOffice), terminal
(must stay untouched: excluded), editor-excluded and firefox-excluded (the
same apps on the user's list of excluded apps, for this run only). The app is started by the script and
closed afterwards. Needs the helper extension (tests/linux_e2e/gnome)
enabled in that session, gir1.2-atspi-2.0, and the session's environment
(DBUS_SESSION_BUS_ADDRESS, WAYLAND_DISPLAY, XDG_RUNTIME_DIR).
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

import gi
gi.require_version('Atspi', '2.0')
from gi.repository import Atspi, Gio, GLib

KEYVALS = {' ': 0x20, '\b': 0xff08, '\n': 0xff0d}
ESCAPE, CONTROL_L, BACKSPACE = 0xff1b, 0xffe3, 0xff08
LEFT, INSERT = 0xff51, 0xff63


class Helper:
    def __init__(self):
        self.bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)

    def call(self, method, args=None, reply=None):
        result = self.bus.call_sync('com.tapcorrect.Test', '/com/tapcorrect/Test', 'com.tapcorrect.Test',
                                    method, args, GLib.VariantType(reply) if reply else None,
                                    Gio.DBusCallFlags.NONE, 10000, None)
        return result.unpack() if result is not None else None

    def key(self, keyval):
        self.call('Key', GLib.Variant('(u)', (keyval,)))
        time.sleep(0.06)

    def type(self, text):
        for c in text:
            self.key(KEYVALS.get(c, ord(c)))

    def press(self, keyval, down):
        self.call('Press', GLib.Variant('(ub)', (keyval, down)))
        time.sleep(0.03)

    def click(self, x, y):
        self.call('Click', GLib.Variant('(ii)', (int(x), int(y))))
        time.sleep(0.06)

    def bar(self):
        return json.loads(self.call('Bar', None, '(s)')[0])

    def shot(self, box, path):
        x, y, w, h = (int(v) for v in box)
        self.call('Shot', GLib.Variant('(iiiis)', (x, y, w, h, path)))

    def source(self, ident):
        return self.call('Source', GLib.Variant('(s)', (ident,)), '(s)')[0]


def focused_text(app_names, editable=True):
    """The focused (editable) text of one of the apps, over AT-SPI."""
    desktop = Atspi.get_desktop(0)
    for i in range(desktop.get_child_count()):
        app = desktop.get_child_at_index(i)
        if app is None or (app.get_name() or '').lower() not in app_names:
            continue
        found = find_focused(app, 0, editable)
        if found is not None:
            return found
    return None


def find_focused(node, depth, editable):
    if node is None or depth > 40:
        return None
    try:
        states = node.get_state_set()
        if states.contains(Atspi.StateType.FOCUSED) and (states.contains(Atspi.StateType.EDITABLE) or not editable):
            if node.get_text_iface() is not None:
                return node
        count = node.get_child_count()
    except GLib.Error:
        return None
    if count > 500:
        return None
    for i in range(count):
        try:
            found = find_focused(node.get_child_at_index(i), depth + 1, editable)
        except GLib.Error:
            found = None
        if found is not None:
            return found
    return None


def text_of(node):
    return Atspi.Text.get_text(node, 0, Atspi.Text.get_character_count(node))


# Firefox in a profile of its own (no session to restore after it was
# ended, nothing of the user's touched), on a page with one text field.
FIREFOX_PROFILE = os.path.expanduser('~/tc-firefox-profile')
FIELD_PAGE = os.path.expanduser('~/tc-field.html')


def prepare_firefox():
    os.makedirs(FIREFOX_PROFILE, exist_ok=True)
    with open(os.path.join(FIREFOX_PROFILE, 'user.js'), 'w') as file:
        file.write('user_pref("browser.sessionstore.resume_from_crash", false);\n'
                   'user_pref("browser.shell.checkDefaultBrowser", false);\n'
                   'user_pref("browser.aboutwelcome.enabled", false);\n'
                   'user_pref("datareporting.policy.dataSubmissionEnabled", false);\n')
    with open(FIELD_PAGE, 'w') as file:
        file.write('<!doctype html><title>TapCorrect test</title><textarea autofocus rows=8 cols=60></textarea>')


# LibreOffice in a profile of its own too: the test answers its questions,
# and it remembers answers.
WRITER_PROFILE = os.path.expanduser('~/tc-writer-profile')


def prepare_writer():
    shutil.rmtree(WRITER_PROFILE, ignore_errors=True)
    os.makedirs(os.path.join(WRITER_PROFILE, 'user'))
    items = ''.join(f'<item oor:path="/org.openoffice.Office.Common/Misc"><prop oor:name="{name}" oor:op="fuse">'
                    '<value>false</value></prop></item>' for name in ('FirstRun', 'ShowTipOfTheDay'))
    with open(os.path.join(WRITER_PROFILE, 'user', 'registrymodifications.xcu'), 'w') as file:
        file.write('<?xml version="1.0" encoding="UTF-8"?>\n<oor:items xmlns:oor="http://openoffice.org/2001/registry" '
                   'xmlns:xs="http://www.w3.org/2001/XMLSchema" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">'
                   + items + '</oor:items>\n')


# command, the names its accessibility tree goes by, the processes that
# end it (the commands hand the window to a running service).
APPS = {
    'editor': (['gnome-text-editor', '--new-window', '--ignore-session'], ['gnome-text-editor'], ['gnome-text-editor']),
    'firefox': (['firefox', '--no-remote', '--profile', FIREFOX_PROFILE, 'file://' + FIELD_PAGE], ['firefox'], ['firefox']),
    'writer': (['libreoffice', '-env:UserInstallation=file://' + WRITER_PROFILE, '--writer', '--norestore'], ['soffice', 'libreoffice writer', 'libreoffice'], ['soffice.bin']),
    'terminal': (['gnome-terminal', '--', 'bash', '--norc', '--noprofile'], ['gnome-terminal-server'],
                 ['gnome-terminal-']),
}


class Run:
    def __init__(self, app, shots):
        self.helper = Helper()
        self.app = app
        self.shots = shots
        self.failed = 0
        self.passed = 0
        if app == 'firefox':
            prepare_firefox()
        if app == 'writer':
            prepare_writer()
        command, self.names, self.ends = APPS[app]
        self.editable = app != 'terminal'
        # Firefox speaks to accessibility only when asked to, and starts
        # without its safe-mode question after an app was ended by the test.
        env = dict(os.environ, GNOME_ACCESSIBILITY='1', MOZ_DISABLE_AUTO_SAFE_MODE='1')
        self.process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
        self.field = None
        end = time.time() + 60
        while time.time() < end and self.field is None:
            time.sleep(1)
            self.field = focused_text(self.names, self.editable)
        if self.field is None:
            self.close()
            raise SystemExit(f'{app}: no focused text field found over accessibility')
        time.sleep(1)

    def check(self, name, ok, expected, actual):
        print(f"{'PASS' if ok else 'FAIL'}  {self.app}: {name}" + ('' if ok else f': expected {expected!r}, got {actual!r}'))
        if ok:
            self.passed += 1
        else:
            self.failed += 1

    def text(self):
        # LibreOffice makes a new object for the paragraph as it changes.
        if self.app == 'writer':
            self.field = focused_text(self.names, self.editable) or self.field
        try:
            return text_of(self.field)
        except GLib.Error:
            self.field = focused_text(self.names, self.editable)
            return text_of(self.field) if self.field else None

    def settle(self, expected, seconds=3):
        end = time.time() + seconds
        actual = self.text()
        while time.time() < end and actual != expected:
            time.sleep(0.1)
            actual = self.text()
        return actual

    def dialog_buttons(self):
        """The buttons of the app's open dialog, in its order."""
        def buttons(node, depth=0):
            if node is None or depth > 12:
                return []
            if node.get_role() == Atspi.Role.PUSH_BUTTON:
                return [node]
            return [found for i in range(min(node.get_child_count(), 40))
                    for found in buttons(node.get_child_at_index(i), depth + 1)]

        desktop = Atspi.get_desktop(0)
        for i in range(desktop.get_child_count()):
            app = desktop.get_child_at_index(i)
            if app is None or (app.get_name() or '').lower() not in self.names:
                continue
            for j in range(app.get_child_count()):
                window = app.get_child_at_index(j)
                if window is not None and window.get_role() in (Atspi.Role.DIALOG, Atspi.Role.ALERT):
                    return buttons(window)
        return []

    def answer(self, names, seconds=5):
        """Presses the dialog's button of one of these names; False if no
        dialog with it came or it stays open."""
        end = time.time() + seconds
        pressed = False
        while time.time() < end:
            button = next((b for b in self.dialog_buttons() if b.get_name() in names), None)
            if button is None and pressed:
                return True
            if button is not None and not pressed:
                button.get_action_iface().do_action(0)
                pressed = True
            time.sleep(0.2)
        return False

    def clear(self):
        # Ctrl+A, BackSpace: the field empty, nothing for the engine to learn.
        self.helper.press(CONTROL_L, True)
        self.helper.type('a')
        self.helper.press(CONTROL_L, False)
        self.helper.key(BACKSPACE)
        self.settle('')

    def expect(self, name, expected):
        actual = self.settle(expected)
        self.check(name, actual == expected, expected, actual)

    def language(self, code, warm_up=True):
        conf = os.path.join(os.environ.get('XDG_CONFIG_HOME', os.path.expanduser('~/.config')), 'tapcorrect', 'settings.conf')
        os.makedirs(os.path.dirname(conf), exist_ok=True)
        with open(conf, 'w') as file:
            file.write(f'enabled=1\nlanguage={code}\nlanguages=en,de\nautodetect=0\nbar=1\nshortcuts=0\n')
        if not warm_up:
            return
        # Until the word lists are there: the bar shows for a start.
        end = time.time() + 20
        shown = False
        while time.time() < end and not shown:
            self.clear()
            self.helper.type('hel')
            shown = self.wait_bar() is not None
        self.clear()
        if not shown:
            # The app's input context never reached the engine: everything
            # after would fail for the same reason.
            self.check(f'{code}: TapCorrect answers in this window at all', False, 'a bar for "hel"', None)
            raise NotAnswering()

    def wait_bar(self, seconds=3):
        end = time.time() + seconds
        while time.time() < end:
            bar = self.helper.bar()
            if bar['visible'] and bar['slots']:
                return bar
            time.sleep(0.1)
        return None

    def no_bar(self, seconds=2):
        end = time.time() + seconds
        while time.time() < end:
            bar = self.helper.bar()
            if not (bar['visible'] and bar['slots']):
                return True
            time.sleep(0.1)
        return False

    def settled_bar(self, seconds=3):
        """The bar once it stays where it is: it follows the cursor a
        moment after the text moved (a line wrapping, the app's redraw)."""
        bar = self.wait_bar(seconds)
        end = time.time() + seconds
        while bar is not None and time.time() < end:
            time.sleep(0.3)
            again = self.helper.bar()
            if not (again['visible'] and again['slots']):
                return None
            if again['popup'] == bar['popup'] and again['cursor'] == bar['cursor']:
                return again
            bar = again
        return bar

    def bar_place(self, label):
        bar = self.settled_bar()
        if bar is None:
            self.check(f'{label}: the bar shows', False, 'a bar', None)
            return None
        popup, cursor = bar['popup'], bar['cursor']
        center = popup['x'] + popup['width'] / 2
        caret = cursor['x'] + cursor['width'] / 2
        above = popup['y'] + popup['height'] <= cursor['y'] + 1
        below = popup['y'] >= cursor['y'] + cursor['height'] - 1
        self.check(f'{label}: the bar is the TapCorrect bar', bar['styled'], True, bar['styled'])
        # Near the left edge it is held inside the work area, which starts
        # right of a dock (Ubuntu's is on the left).
        self.check(f'{label}: centered on the cursor (within 2 px, or held inside the work area)',
                   abs(center - caret) <= 2 or popup['x'] <= 80, round(caret), round(center))
        self.check(f'{label}: above or below the cursor, not over it', above or below, 'above/below', (popup, cursor))
        if self.shots:
            margin = 60
            box = (max(0, min(popup['x'], cursor['x']) - margin), max(0, min(popup['y'], cursor['y']) - margin),
                   max(popup['width'], cursor['width']) + 2 * margin,
                   popup['height'] + cursor['height'] + 2 * margin + abs(popup['y'] - cursor['y']))
            path = os.path.join(self.shots, f'{self.app}-{label.replace(" ", "-")}.png')
            self.helper.shot(box, path)
            print(f'saved {path}')
        return bar

    def quit_like_a_person(self):
        """Empty the field and Ctrl+Q, as someone closing the app (an
        emptied document asks nothing)."""
        try:
            self.clear()
            self.helper.press(CONTROL_L, True)
            self.helper.type('q')
            self.helper.press(CONTROL_L, False)
        except Exception:
            return
        try:
            self.process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            pass

    def close(self):
        if self.app == 'editor':
            self.quit_like_a_person()
        self.process.terminate()
        # The kernel keeps 15 characters of a process name.
        for name in self.ends:
            subprocess.run(['pkill', '-x', name[:15]], check=False)
        for name in self.ends:
            for _ in range(50):
                if subprocess.run(['pgrep', '-x', name[:15]], capture_output=True).returncode != 0:
                    break
                time.sleep(0.1)


def typing(run):
    # Each line starts with "1 ": no sentence start, as in the other suites.
    h = run.helper
    run.language('en')
    run.clear(); h.type('1 teh')
    bar = run.bar_place('en teh')
    run.check('en: "teh" offers "the" in the middle', bar is not None and [s['text'] for s in bar['slots']][1:2] == ['the'],
              'the', bar and [s['text'] for s in bar['slots']])
    h.type(' ')
    run.expect('en: Space corrects', '1 the ')
    h.key(BACKSPACE)
    run.expect('en: Backspace right after gives the word back', '1 teh')
    run.clear(); h.type('1 I wnat to go, ')
    run.expect('en: a sentence, a comma corrects', '1 I want to go, ')
    run.clear(); h.type('1 teh'); run.wait_bar(); h.key(ESCAPE); h.type(' ')
    run.expect('en: Esc leaves the word', '1 teh ')
    run.clear(); h.type('teh ')
    run.expect('en: the start of the text gets its capital', 'The ')
    # Overwrite mode (Insert, in GTK's text widgets and LibreOffice): a
    # commit would take characters after the cursor over, so nothing of ours
    # changes the line there, and it is what the keys alone make of it.
    if run.app in ('editor', 'writer'):
        run.clear(); h.type('1 abcdef')
        for _ in range(6):
            h.key(LEFT)
        h.key(INSERT)
        if run.app == 'writer':
            # LibreOffice asks before it switches; until it has its answer
            # the letters go to its question.
            run.check('en: LibreOffice asks about overwriting', run.answer(('Yes', 'Ja')), 'Yes pressed', 'no such dialog')
            time.sleep(1)
        h.type('teh '); h.key(BACKSPACE); h.key(INSERT)
        run.expect('en: overwrite mode: the keys alone change the line', '1 tehef')
    # A click further left in the line: the bar goes at once, and Space
    # there corrects nothing (the word it showed is no longer at the cursor).
    line = '1 we want to go on teh'
    run.clear(); h.type(line)
    bar = run.settled_bar()
    if bar is None:
        run.check('en: a click elsewhere: the bar before it', False, 'a bar', None)
    else:
        cursor = bar['cursor']
        h.click(cursor['x'] - 90, cursor['y'] + cursor['height'] / 2)
        # LibreOffice on X11 doesn't tell the input method about a click: the
        # bar stays until the next key, which then reads the new place.
        if run.app == 'writer' and os.environ.get('XDG_SESSION_TYPE') == 'x11':
            print('NOTE  writer: on X11 the bar stays after a click until the next key')
        else:
            run.check('en: a click elsewhere hides the bar', run.no_bar(), 'no bar', run.helper.bar()['slots'])
        h.type(' ')
        actual = run.settle(None, 1)
        ok = actual is not None and len(actual) == len(line) + 1 and actual.endswith(' teh') and actual != line + ' '
        run.check('en: a click elsewhere: Space there corrects nothing', ok, 'a space inside, "teh" kept', actual)

    run.language('de')
    run.clear(); h.type('1 ich habe gewchselt und das funktioneirt ')
    run.expect('de: a sentence typed fast', '1 ich habe gewechselt und das funktioniert ')
    run.clear(); h.type('1 das haus,')
    run.expect('de: a comma corrects the noun', '1 das Haus,')
    run.clear(); h.type('1 gehts ')
    run.expect("de: gehts becomes geht's", "1 geht's ")
    for attempt in range(3):
        run.clear(); h.type('1 das ist s\u00fcss und sch\u00f6n f\u00fcr sie ')
        run.expect(f'de: umlauts typed fast, {attempt + 1}', '1 das ist s\u00fc\u00df und sch\u00f6n f\u00fcr sie ')
    run.clear(); h.type('1 fpt ')
    run.expect('de: a neighbouring key on QWERTZ', '1 f\u00fcr ')
    run.clear(); h.type('1 geburtst')
    run.bar_place('de geburtst')
    h.key(CONTROL_L)
    run.expect('de: Ctrl tapped takes the right word', '1 Geburtstagsparty ')
    # A long line: the bar stays next to the cursor at the right end too.
    run.clear(); h.type('1 Das ist ein langer Satz, damit der Cursor weiter rechts steht und wir sehen, wo die Leiste ')
    h.type('hinkomm')
    run.bar_place('de right')
    run.clear()


def excluded(run):
    """An excluded app: no bar, nothing changed."""
    h = run.helper
    run.language('en', warm_up=False)
    time.sleep(1)
    h.type('echo teh')
    time.sleep(1)
    bar = run.helper.bar()
    run.check('no bar', not (bar['visible'] and bar['slots']), 'no bar', bar['slots'])
    h.type(' ')
    time.sleep(1)
    after = run.text() or ''
    run.check('nothing corrected', 'echo teh ' in after and 'echo the' not in after, '... echo teh ', after.strip()[-40:])


class NotAnswering(Exception):
    pass


def main():
    app, shots = sys.argv[1], (sys.argv[2] if len(sys.argv) > 2 else None)
    app, _, listed = app.partition('-')
    if shots:
        os.makedirs(shots, exist_ok=True)
    print('input sources:', Helper().source('tapcorrect'))
    apps = os.path.expanduser('~/.config/tapcorrect/excluded_apps.txt')
    before = open(apps).read() if os.path.exists(apps) else None
    if listed:
        with open(apps, 'w') as file:
            file.write({'editor': '+org.gnome.texteditor\tText Editor\n', 'firefox': '+firefox_firefox\tFirefox\n'}[app])
    run = None
    try:
        run = Run(app, shots)
        (excluded if listed or app == 'terminal' else typing)(run)
    except NotAnswering:
        pass
    finally:
        if run is not None:
            run.close()
        if listed and before is None:
            os.remove(apps)
        elif listed:
            with open(apps, 'w') as file:
                file.write(before)
    print(f'{run.passed} passed, {run.failed} failed')
    sys.exit(1 if run.failed else 0)


if __name__ == '__main__':
    main()
