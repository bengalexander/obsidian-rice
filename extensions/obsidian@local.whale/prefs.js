// Obsidian — preferences (gnome-extensions prefs / Extensions app).
import Adw from 'gi://Adw';
import Gio from 'gi://Gio';
import Gtk from 'gi://Gtk';

import {ExtensionPreferences} from 'resource:///org/gnome/shell/extensions/prefs.js';

export default class ObsidianPreferences extends ExtensionPreferences {
    fillPreferencesWindow(window) {
        const settings = this.getSettings();
        window._settings = settings;

        const page = new Adw.PreferencesPage({
            title: 'General',
            icon_name: 'preferences-system-symbolic',
        });
        window.add(page);

        // ---- Features -----------------------------------------------------
        const features = new Adw.PreferencesGroup({
            title: 'Features',
            description: 'Panel and media feature changes take effect when the extension is re-enabled (log out/in or toggle it in Extensions).',
        });
        page.add(features);

        const addSwitch = (key, title, subtitle) => {
            const row = new Adw.SwitchRow({title, subtitle});
            settings.bind(key, row, 'active', Gio.SettingsBindFlags.DEFAULT);
            features.add(row);
        };
        addSwitch('panel-enabled', 'Obsidian panel', 'Separated islands, workspace pills and compact status icons');
        addSwitch('dashboard-enabled', 'Hover system dashboard', 'Control centre under the right status island');
        addSwitch('caffeine-enabled', 'Caffeine pill', 'Session inhibitor pill in the dashboard');
        addSwitch('caffeine-default-on', 'Start with Caffeine on', 'Keep the session awake automatically at login; the pill can still switch it off for the session');
        addSwitch('media-enabled', 'Media dashboard', 'Super+M MPRIS + CAVA overlay');
        addSwitch('animation-enabled', 'Animations', 'Respects the system-wide animation setting');

        // ---- Behaviour ----------------------------------------------------
        const behaviour = new Adw.PreferencesGroup({title: 'Dashboard timing'});
        page.add(behaviour);

        const addSpin = (group, key, title, subtitle, lower, upper, step) => {
            const row = new Adw.SpinRow({
                title,
                subtitle,
                adjustment: new Gtk.Adjustment({
                    lower, upper, step_increment: step, page_increment: step * 5,
                }),
            });
            row.value = settings.get_int(key);
            row.connect('notify::value', () => {
                const v = Math.round(row.value);
                if (settings.get_int(key) !== v)
                    settings.set_int(key, v);
            });
            group.add(row);
        };
        addSpin(behaviour, 'hover-delay', 'Hover open delay (ms)', 'Wait after entering the right island before opening', 0, 1000, 10);
        addSpin(behaviour, 'hide-delay', 'Hover close delay (ms)', 'Grace period after leaving the shared hover region', 100, 2000, 25);

        // ---- Visualiser ---------------------------------------------------
        const cava = new Adw.PreferencesGroup({title: 'Audio visualiser (CAVA)'});
        page.add(cava);

        const cavaSwitch = new Adw.SwitchRow({
            title: 'Enable CAVA spectrum',
            subtitle: 'Runs only while the media dashboard is open and a player exists',
        });
        settings.bind('cava-enabled', cavaSwitch, 'active', Gio.SettingsBindFlags.DEFAULT);
        cava.add(cavaSwitch);
        addSpin(cava, 'cava-bars', 'Bar count', 'Number of spectrum bars', 16, 64, 1);
        addSpin(cava, 'cava-framerate', 'Target frame rate', 'Frames per second', 15, 60, 5);
    }
}
