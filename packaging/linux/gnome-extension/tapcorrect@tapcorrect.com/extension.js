// GNOME Shell draws the candidate list of every IBus input method itself
// (ui/ibusCandidatePopup.js): a list under the cursor, aligned to its left.
// While TapCorrect is the input source, this turns it into TapCorrect's
// bar: three segments in one rounded bar, centered above the cursor
// (below only when there is no room above), the middle highlighted when
// Space takes it. Nothing changes for other input methods.
//
// It also tells the engine which app has the keyboard, for the apps
// TapCorrect does nothing in: only the shell knows that, and only the
// engine is told. And it passes on to a screen reader which word the engine
// has just put into the text.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as IBusManager from 'resource:///org/gnome/shell/misc/ibusManager.js';
import * as Keyboard from 'resource:///org/gnome/shell/ui/status/keyboard.js';

const ENGINE = 'tapcorrect';
const STYLE = 'tapcorrect-bar';
const AREA_STYLE = 'tapcorrect-segments';
const COMPACT_STYLE = 'tapcorrect-compact';
const MARGIN_STYLE = 'tapcorrect-margin';
const ACTIVE_STYLE = 'tapcorrect-active';
const SLOTS = 3;
const MIDDLE = 1;
// How long after being switched on the shell's current source may still
// catch up with the settings (see _catchUp).
const CATCH_UP_SECONDS = 20;
// The engine on the session bus (src/linux/focused_app.cpp).
const ENGINE_BUS = 'com.tapcorrect.Engine';
const ENGINE_PATH = '/com/tapcorrect/Engine';

export default class TapCorrectBar extends Extension {
    enable() {
        this._popup = IBusManager.getIBusManager()._candidatePopup;
        this._sources = Keyboard.getInputSourceManager();
        const boxPointer = this._boxPointer();

        // Centered on the caret, above it.
        this._setPosition = boxPointer.setPosition;
        boxPointer.setPosition = (actor, alignment) =>
            this._setPosition.call(boxPointer, actor, this._ours ? 0.5 : alignment);
        this._arrowSide = boxPointer._userArrowSide;

        // The popup is placed from where its invisible cursor stands, but
        // it can be laid out before that cursor in the same frame and so
        // stand one cursor move behind (a letter to the side). Place it
        // again once the cursor has moved.
        this._cursorMoved = this._popup._dummyCursor.connect('notify::allocation', () => {
            if (!this._ours || !boxPointer.visible || this._later)
                return;
            this._later = global.compositor.get_laters().add(Meta.LaterType.BEFORE_REDRAW, () => {
                this._later = 0;
                boxPointer.queue_relayout();
                return GLib.SOURCE_REMOVE;
            });
        });

        // The shell shows the candidates' text only; the colors come with it
        // as text attributes. A restarted IBus brings a new service.
        this._setPanelService = this._popup.setPanelService;
        this._popup.setPanelService = service => {
            this._watch(null);
            this._setPanelService.call(this._popup, service);
            this._watch(service);
        };
        this._watch(this._popup._panelService);

        // The lines between the words. (The shell draws no border on one side
        // of a box only.)
        const area = this._popup._candidateArea;
        this._lines = area._candidateBoxes.slice(1, SLOTS).map(box => {
            const line = new St.Widget({style_class: 'tapcorrect-line', visible: false, y_expand: true});
            area.insert_child_below(line, box);
            return line;
        });

        // The shell marks the candidate that would be taken as selected, and
        // a screen reader goes to what is selected in the shell: in the middle
        // of a word it left the text and said the window's title. So the bar
        // keeps the mark to itself; its color comes with the word.
        for (const box of area._candidateBoxes) {
            for (const [method, style] of [['add_style_pseudo_class', 'add_style_class_name'], ['remove_style_pseudo_class', 'remove_style_class_name']]) {
                box[method] = name => {
                    if (this._ours && name === 'selected')
                        box[style](ACTIVE_STYLE);
                    else
                        St.Widget.prototype[method].call(box, name);
                };
            }
        }

        // The word under the mouse gets a color too.
        this._hovers = this._popup._candidateArea._candidateBoxes.slice(0, SLOTS)
            .map(box => [box, box.connect('notify::hover', () => this._style())]);

        this._sourceChanged = this._sources.connect('current-source-changed', () => this._follow());
        this._follow();

        // The package's login setup makes TapCorrect the first recent input
        // source, but the shell reads that list only when it starts, and the
        // setup runs after it (it also switches this extension on). So for a
        // short while after being switched on, a source list change with
        // TapCorrect first among the recent ones makes it current. A choice
        // the user makes is written into that list, so it is never undone.
        this._inputSettings = new Gio.Settings({schema_id: 'org.gnome.desktop.input-sources'});
        this._sourcesChanged = this._sources.connect('sources-changed', () => this._catchUp());
        this._catchUpEnd = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, CATCH_UP_SECONDS, () => {
            this._catchUpEnd = 0;
            this._stopCatchingUp();
            return GLib.SOURCE_REMOVE;
        });
        this._catchUp();

        this._tracker = Shell.WindowTracker.get_default();
        this._focusApp = this._tracker.connect('notify::focus-app', () => this._tellFocus());
        this._focusWindow = global.display.connect('notify::focus-window', () => this._tellFocus());
        this._engineWatch = Gio.bus_watch_name(Gio.BusType.SESSION, ENGINE_BUS, Gio.BusNameWatcherFlags.NONE,
            () => {
                this._engineThere = true;
                this._told = null;
                this._tellFocus();
            },
            () => (this._engineThere = false));
        this._wordReplaced = Gio.DBus.session.signal_subscribe(ENGINE_BUS, ENGINE_BUS, 'WordReplaced', ENGINE_PATH,
            null, Gio.DBusSignalFlags.NONE, (_bus, _sender, _path, _interface, _signal, word) => this._say(word.deepUnpack()[0]));
    }

    // Sent by the engine only while a screen reader is switched on.
    _say(word) {
        try {
            this._popup.get_accessible().emit('announcement', word);
        } catch {
            // Before GNOME 44 there are no announcements.
        }
    }

    // Every name the app with the keyboard goes by: its desktop file, its
    // window's class. None: the shell itself has it.
    _tellFocus() {
        if (!this._engineThere)
            return;
        const window = global.display.focus_window;
        const names = window ? [
            this._tracker.focus_app?.get_id(),
            window.get_wm_class(),
            window.get_wm_class_instance(),
            window.get_gtk_application_id(),
            window.get_sandboxed_app_id(),
        ].filter(name => name) : [];
        const told = names.join('\n');
        if (told === this._told)
            return;
        this._told = told;
        Gio.DBus.session.call(ENGINE_BUS, ENGINE_PATH, ENGINE_BUS, 'AppFocused', new GLib.Variant('(as)', [names]),
            null, Gio.DBusCallFlags.NO_AUTO_START, -1, null, (connection, result) => {
                try {
                    connection.call_finish(result);
                } catch {
                    // The engine has just gone; its successor is told anew.
                }
            });
    }

    _catchUp() {
        const [type, id] = this._inputSettings.get_value('mru-sources').deepUnpack()[0] ?? [];
        const current = this._sources.currentSource;
        if (type !== 'ibus' || id !== ENGINE || (current?.type === 'ibus' && current?.id === ENGINE))
            return;
        const ours = Object.values(this._sources.inputSources).find(source => source.type === 'ibus' && source.id === ENGINE);
        if (ours) {
            ours.activate(false);
            this._stopCatchingUp();
        }
    }

    _stopCatchingUp() {
        if (this._sourcesChanged)
            this._sources.disconnect(this._sourcesChanged);
        this._sourcesChanged = null;
        if (this._catchUpEnd)
            GLib.source_remove(this._catchUpEnd);
        this._catchUpEnd = 0;
        this._inputSettings = null;
    }

    disable() {
        this._stopCatchingUp();
        Gio.bus_unwatch_name(this._engineWatch);
        Gio.DBus.session.signal_unsubscribe(this._wordReplaced);
        this._engineThere = false;
        this._tracker.disconnect(this._focusApp);
        global.display.disconnect(this._focusWindow);
        this._tracker = null;
        if (this._sourceChanged)
            this._sources.disconnect(this._sourceChanged);
        this._sourceChanged = null;
        this._apply(false);
        if (this._later)
            global.compositor.get_laters().remove(this._later);
        this._later = 0;
        if (this._popup) {
            this._watch(null);
            for (const box of this._popup._candidateArea._candidateBoxes) {
                delete box.add_style_pseudo_class;
                delete box.remove_style_pseudo_class;
            }
            for (const [box, id] of this._hovers)
                box.disconnect(id);
            for (const line of this._lines)
                line.destroy();
            delete this._popup.setPanelService;
            this._popup._dummyCursor.disconnect(this._cursorMoved);
            const boxPointer = this._boxPointer();
            delete boxPointer.setPosition;
            boxPointer._userArrowSide = this._arrowSide;
        }
        this._hovers = null;
        this._lines = null;
        this._popup = null;
        this._sources = null;
    }

    _watch(service) {
        if (this._service)
            this._service.disconnect(this._tableUpdated);
        this._service = service;
        if (service)
            this._tableUpdated = service.connect('update-lookup-table', (_service, table) => this._paint(table));
    }

    // How the bar looks, as the engine names it (src/linux/ibus_engine.cpp):
    // the highlight's colors on the middle word, the rest on the first label.
    _read(table) {
        if (!this._ours || table?.get_number_of_candidates() !== SLOTS)
            return null;
        const numbers = text => {
            const attributes = text?.get_attributes();
            const found = [];
            for (let i = 0, attribute; (attribute = attributes?.get(i)); ++i)
                found.push(attribute.get_value());
            return found;
        };
        const bar = numbers(table.get_label(0));
        if (bar.length < 7)
            return null;
        const [background, border, divider, hover, text, compact, opacity, words = 100, margin = 1] = bar;
        const active = table.is_cursor_visible() ? numbers(table.get_candidate(MIDDLE)) : [];
        return {background, border, divider, hover, text, compact: compact === 1, opacity, words, margin: margin === 1, active: active.length === 2 ? active : null};
    }

    _paint(table) {
        this._look = this._read(table);
        this._style();
    }

    _style() {
        const look = this._look;
        const area = this._popup._candidateArea;
        const set = (actor, style) => {
            if (actor.get_style() !== style)
                actor.set_style(style);
        };
        // The background, the border and the lines fade by one share, a word
        // together with its highlight by the other.
        const color = (value, percent = 100) =>
            `rgba(${value >> 16 & 255}, ${value >> 8 & 255}, ${value & 255}, ${percent / 100})`;
        const boxes = area._candidateBoxes.slice(0, SLOTS);
        for (const [name, on] of [[COMPACT_STYLE, look?.compact], [MARGIN_STYLE, look?.margin]]) {
            if (on)
                area.add_style_class_name(name);
            else
                area.remove_style_class_name(name);
        }
        if (!look) {
            set(area.get_parent(), null);
            for (const box of boxes) {
                set(box._candidateLabel, null);
                box._candidateLabel.opacity = 255;
            }
            return;
        }
        set(area.get_parent(), `background-color: ${color(look.background, look.opacity)}; border-color: ${color(look.border, look.opacity)};`);
        const active = i => i === MIDDLE && look.active;
        const fills = boxes.map((box, i) => active(i) ? look.active[0] : box.hover ? look.hover : null);
        for (const line of this._lines)
            set(line, `background-color: ${color(look.divider, look.opacity)};`);
        boxes.forEach((box, i) => {
            let style = `color: ${color(active(i) ? look.active[1] : look.text)};`;
            if (fills[i] !== null)
                style += ` background-color: ${color(fills[i])};`;
            if (fills[i] !== null && !look.margin) {
                // The outer ones follow the bar's round corners, inside its border.
                if (i === 0)
                    style += ' border-radius: 9px 0 0 9px;';
                else if (i === SLOTS - 1)
                    style += ' border-radius: 0 9px 9px 0;';
            }
            set(box._candidateLabel, style);
            box._candidateLabel.offscreen_redirect = Clutter.OffscreenRedirect.AUTOMATIC_FOR_OPACITY;
            box._candidateLabel.opacity = Math.round(look.words * 255 / 100);
        });
    }

    // The popup is a BoxPointer itself; older shells wrapped one.
    _boxPointer() {
        return this._popup._boxPointer ?? this._popup;
    }

    _follow() {
        const source = this._sources.currentSource;
        this._apply(source !== null && source !== undefined && source.type === 'ibus' && source.id === ENGINE);
    }

    _apply(ours) {
        this._ours = ours;
        const boxPointer = this._boxPointer();
        boxPointer._userArrowSide = ours ? St.Side.BOTTOM : this._arrowSide;
        if (ours)
            boxPointer.add_style_class_name(STYLE);
        else
            boxPointer.remove_style_class_name(STYLE);
        if (!ours)
            this._paint(null);

        const area = this._popup._candidateArea;
        if (ours)
            area.add_style_class_name(AREA_STYLE);
        else
            area.remove_style_class_name(AREA_STYLE);

        // The number labels ("1", "2", "3") are not part of the bar.
        for (const box of area._candidateBoxes) {
            box._indexLabel.visible = !ours;
            // Whichever mark is left from the input method before.
            St.Widget.prototype.remove_style_pseudo_class.call(box, 'selected');
            box.remove_style_class_name(ACTIVE_STYLE);
        }
        for (const line of this._lines)
            line.visible = ours;
    }
}
