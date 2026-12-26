import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Shell from 'gi://Shell';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

export default class MouseLogiFocus extends Extension {
    enable() {
        this._folder = GLib.build_filenamev([GLib.get_user_runtime_dir(), 'mouselogi']);
        this._file = Gio.File.new_for_path(GLib.build_filenamev([this._folder, 'focus']));
        this._signal = global.display.connect('notify::focus-window', () => this._update());
        this._update();
    }

    disable() {
        global.display.disconnect(this._signal);
        this._signal = null;
        this._write('\n');
        this._file = null;
    }

    _update() {
        const window = global.display.focus_window;
        const app = window && Shell.WindowTracker.get_default().get_window_app(window);
        this._write(window ? [window.get_pid(), app?.get_id() ?? '', window.get_wm_class() ?? '',
            window.get_gtk_application_id() ?? ''].join('\n') : '\n');
    }

    _write(text) {
        try {
            GLib.mkdir_with_parents(this._folder, 0o700);
            this._file.replace_contents(new TextEncoder().encode(text), null, false,
                Gio.FileCreateFlags.PRIVATE | Gio.FileCreateFlags.REPLACE_DESTINATION, null);
        } catch (error) {
            console.warn(`MouseLogi: ${error.message}`);
        }
    }
}
