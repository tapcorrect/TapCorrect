// GNOME Shell draws the candidate list of every IBus input method itself
// (ui/ibusCandidatePopup.js): a list under the cursor, aligned to its left.
// While TapCorrect is the input source, this turns it into TapCorrect's
// bar: three segments in one rounded light bar, centered above the cursor
// (below only when there is no room above), the middle highlighted when
// Space takes it. Nothing changes for other input methods.
//
// It also tells the engine which app has the keyboard, for the apps
// TapCorrect does nothing in: only the shell knows that, and only the
// engine is told.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import IBus from 'gi://IBus';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as IBusManager from 'resource:///org/gnome/shell/misc/ibusManager.js';
import * as Keyboard from 'resource:///org/gnome/shell/ui/status/keyboard.js';

const ENGINE = 'tapcorrect';
const STYLE = 'tapcorrect-bar';
const AREA_STYLE = 'tapcorrect-segments';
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

        // The shell shows the candidates' text only; the middle's colors come
        // with it as text attributes. A restarted IBus brings a new service.
        this._setPanelService = this._popup.setPanelService;
        this._popup.setPanelService = service => {
            this._watch(null);
            this._setPanelService.call(this._popup, service);
            this._watch(service);
        };
        this._watch(this._popup._panelService);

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
            delete this._popup.setPanelService;
            this._popup._dummyCursor.disconnect(this._cursorMoved);
            const boxPointer = this._boxPointer();
            delete boxPointer.setPosition;
            boxPointer._userArrowSide = this._arrowSide;
        }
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

    // The middle in the color the engine names, while Space takes it.
    _paint(table) {
        const middle = this._popup._candidateArea._candidateBoxes[MIDDLE];
        let style = null;
        if (this._ours && table?.is_cursor_visible() && table.get_number_of_candidates() === SLOTS) {
            const attributes = table.get_candidate(MIDDLE).get_attributes();
            const names = new Map([[IBus.AttrType.BACKGROUND, 'background-color'], [IBus.AttrType.FOREGROUND, 'color']]);
            const parts = [];
            for (let i = 0, attribute; (attribute = attributes?.get(i)); ++i) {
                const name = names.get(attribute.get_attr_type());
                if (name)
                    parts.push(`${name}: #${(attribute.get_value() & 0xffffff).toString(16).padStart(6, '0')};`);
            }
            style = parts.length > 0 ? parts.join(' ') : null;
        }
        if (middle.get_style() !== style)
            middle.set_style(style);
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

        // The segments sit 1px apart on the divider color.
        const area = this._popup._candidateArea;
        if (ours)
            area.add_style_class_name(AREA_STYLE);
        else
            area.remove_style_class_name(AREA_STYLE);

        // The number labels ("1", "2", "3") are not part of the bar, and
        // the ends of the bar are rounded.
        const boxes = area._candidateBoxes;
        boxes.forEach((box, i) => {
            box._indexLabel.visible = !ours;
            for (const [name, on] of [['tapcorrect-first', i === 0], ['tapcorrect-last', i === SLOTS - 1]]) {
                if (ours && on)
                    box.add_style_class_name(name);
                else
                    box.remove_style_class_name(name);
            }
        });
    }
}
