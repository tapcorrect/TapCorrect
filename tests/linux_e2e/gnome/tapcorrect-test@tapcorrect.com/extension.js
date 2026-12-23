// Only for the GNOME typing tests (tests/linux_e2e/gnome_bar.sh), never
// shipped: a D-Bus object on the test's private session bus that types
// keys through a virtual keyboard (so they take the same way as real ones:
// the compositor, GNOME's input method, IBus, the engine), tells where the
// candidate popup and the cursor are, and saves a picture of an area.
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as IBusManager from 'resource:///org/gnome/shell/misc/ibusManager.js';
import * as Keyboard from 'resource:///org/gnome/shell/ui/status/keyboard.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const BUS_NAME = 'com.tapcorrect.Test';
const PATH = '/com/tapcorrect/Test';
const IFACE = `
<node>
  <interface name="${BUS_NAME}">
    <method name="Key">
      <arg type="u" direction="in" name="keyval"/>
    </method>
    <method name="Press">
      <arg type="u" direction="in" name="keyval"/>
      <arg type="b" direction="in" name="down"/>
    </method>
    <method name="Source">
      <arg type="s" direction="in" name="id"/>
      <arg type="s" direction="out" name="known"/>
    </method>
    <method name="Bar">
      <arg type="s" direction="out" name="json"/>
    </method>
    <method name="Click">
      <arg type="i" direction="in" name="x"/>
      <arg type="i" direction="in" name="y"/>
    </method>
    <method name="Hover">
      <arg type="i" direction="in" name="x"/>
      <arg type="i" direction="in" name="y"/>
    </method>
    <method name="Shot">
      <arg type="i" direction="in" name="x"/>
      <arg type="i" direction="in" name="y"/>
      <arg type="i" direction="in" name="width"/>
      <arg type="i" direction="in" name="height"/>
      <arg type="s" direction="in" name="path"/>
    </method>
  </interface>
</node>`;

function box(actor) {
    const [x, y] = actor.get_transformed_position();
    const [width, height] = actor.get_transformed_size();
    return {x, y, width, height};
}

export default class TestHelper extends Extension {
    enable() {
        // The shell starts in the overview, where a new window gets no
        // focus.
        if (Main.layoutManager._startingUp)
            this._startup = Main.layoutManager.connect('startup-complete', () => Main.overview.hide());
        else
            Main.overview.hide();
        const seat = Clutter.get_default_backend().get_default_seat();
        this._keyboard = seat.create_virtual_device(Clutter.InputDeviceType.KEYBOARD_DEVICE);
        this._pointer = seat.create_virtual_device(Clutter.InputDeviceType.POINTER_DEVICE);
        this._object = Gio.DBusExportedObject.wrapJSObject(IFACE, this);
        this._object.export(Gio.DBus.session, PATH);
        this._owner = Gio.bus_own_name_on_connection(Gio.DBus.session, BUS_NAME,
            Gio.BusNameOwnerFlags.NONE, null, null);
    }

    disable() {
        if (this._startup)
            Main.layoutManager.disconnect(this._startup);
        this._startup = null;
        Gio.bus_unown_name(this._owner);
        this._object.unexport();
        this._object = null;
        this._keyboard = null;
        this._pointer = null;
    }

    Key(keyval) {
        const time = GLib.get_monotonic_time();
        this._keyboard.notify_keyval(time, keyval, Clutter.KeyState.PRESSED);
        this._keyboard.notify_keyval(time + 1000, keyval, Clutter.KeyState.RELEASED);
    }

    // One half of a key: a modifier held around other keys (Ctrl+A).
    Press(keyval, down) {
        this._keyboard.notify_keyval(GLib.get_monotonic_time(), keyval,
            down ? Clutter.KeyState.PRESSED : Clutter.KeyState.RELEASED);
    }

    // Makes an input source current, as a click in the keyboard menu does.
    // Returns the ids of the sources the shell knows.
    Source(id) {
        const manager = Keyboard.getInputSourceManager();
        const sources = Object.values(manager.inputSources);
        sources.find(source => source.id === id)?.activate(false);
        return sources.map(source => source.id).join(',');
    }

    // A click with the primary button, as a person moves the cursor in the
    // text with the mouse.
    Click(x, y) {
        const time = GLib.get_monotonic_time();
        this._pointer.notify_absolute_motion(time, x, y);
        this._pointer.notify_button(time + 1000, Clutter.BUTTON_PRIMARY, Clutter.ButtonState.PRESSED);
        this._pointer.notify_button(time + 2000, Clutter.BUTTON_PRIMARY, Clutter.ButtonState.RELEASED);
    }

    Hover(x, y) {
        this._pointer.notify_absolute_motion(GLib.get_monotonic_time(), x, y);
    }

    Bar() {
        const popup = IBusManager.getIBusManager()._candidatePopup;
        const area = popup._candidateArea;
        const slots = area._candidateBoxes
            .filter(slot => slot.visible)
            .map(slot => ({text: slot._candidateLabel.text, ...box(slot)}));
        return JSON.stringify({
            visible: popup.visible,
            styled: popup.has_style_class_name('tapcorrect-bar'),
            popup: box(popup),
            cursor: box(popup._dummyCursor),
            // The highlighted segment, -1 for none.
            selected: area._candidateBoxes.findIndex(slot => slot.visible && slot.has_style_pseudo_class('selected')),
            slots,
            // Each segment's colors as they are painted: fill, text.
            colors: area._candidateBoxes.filter(slot => slot.visible).map(slot => [
                slot.get_theme_node().get_background_color(),
                slot._candidateLabel.get_theme_node().get_foreground_color(),
            ].map(color => [color.red, color.green, color.blue])),
            scale: monitorScale(),
            source: Keyboard.getInputSourceManager().currentSource?.id ?? null,
            focus: global.display.focus_window?.title ?? null,
            ibus: IBusManager.getIBusManager()._ready ?? null,
        });
    }

    ShotAsync([x, y, width, height, path], invocation) {
        const file = Gio.File.new_for_path(path);
        const stream = file.replace(null, false, Gio.FileCreateFlags.NONE, null);
        const shooter = new Shell.Screenshot();
        shooter.screenshot_area(x, y, width, height, stream, (source, result) => {
            try {
                source.screenshot_area_finish(result);
                stream.close(null);
                invocation.return_value(null);
            } catch (e) {
                invocation.return_dbus_error(`${BUS_NAME}.Error`, e.message);
            }
        });
    }
}

function monitorScale() {
    return global.display.get_monitor_scale(global.display.get_primary_monitor());
}
