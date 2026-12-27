// Obsidian — GNOME Shell extension entry point.
//
// Owns: separated panel islands, hover control centre, Caffeine pill/inhibitor,
// MPRIS + CAVA media overlay, and the application keybindings (Super+Q/S/E/M).
// Everything created here is released in disable().

import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {getMixerControl} from 'resource:///org/gnome/shell/ui/status/volume.js';

import {PanelController} from './src/panel.js';
import {SystemDashboard} from './src/dashboard.js';
import {MediaOverlay, pauseAllMprisPlayers} from './src/media.js';
import {HelpOverlay} from './src/help.js';
import {DynamicIsland} from './src/island.js';
import {
    NetworkService, BluetoothService, AirplaneService, BatteryService,
    BrightnessService, CaffeineService,
} from './src/services.js';

const VOL_ICONS = ['audio-volume-muted-symbolic', 'audio-volume-low-symbolic',
    'audio-volume-medium-symbolic', 'audio-volume-high-symbolic'];
const APP_IDS = {
    terminal: 'kitty.desktop',
    spotify: 'com.spotify.Client.desktop',
    files: 'org.gnome.Nautilus.desktop',
};

export default class ObsidianExtension extends Extension {
    enable() {
        this._settings = this.getSettings();
        this._cleanupTempSuperQ();

        // ---- Native service adapters ------------------------------------
        this._network = new NetworkService();
        this._bluetooth = new BluetoothService();
        this._airplane = new AirplaneService();
        this._battery = new BatteryService();
        this._brightness = new BrightnessService();
        this._caffeine = new CaffeineService();
        if (this._settings.get_boolean('caffeine-default-on'))
            this._caffeine.setActive(true);
        this._services = {
            network: this._network,
            bluetooth: this._bluetooth,
            airplane: this._airplane,
            battery: this._battery,
            brightness: this._brightness,
            caffeine: this._caffeine,
        };

        // ---- State --------------------------------------------------------
        this._dashboard = null;
        this._media = null;
        this._help = null;
        this._island = null;
        this._panel = null;
        this._dashboardOpen = false;
        this._dashboardPinned = false;
        this._hoverTimeout = 0;
        this._hideTimeout = 0;
        this._stageHandlers = [];
        this._signalIds = [];
        this._volumeIcon = 'audio-volume-high-symbolic';
        this._volumeText = '';
        this._volumeStream = null;
        this._mediaStageHandlers = [];
        this._helpStageHandlers = [];
        this._mediaHiddenToken = 0;
        this._dashHideToken = 0;
        this._dismissBound = false;
        this._dashFocusGrabbed = false;
        this._startupOverviewTimer = 0;
        this._enabled = true;

        const cupLightPath = GLib.build_filenamev([this.path, 'icons', 'obsidian-caffeine-light.png']);
        const cupDarkPath = GLib.build_filenamev([this.path, 'icons', 'obsidian-caffeine-dark.png']);

        // ---- Panel islands + hover control centre ------------------------
        if (this._settings.get_boolean('panel-enabled')) {
            try {
                this._panel = new PanelController(this._settings, cupLightPath);
                this._panel.enable();
            } catch (e) {
                console.warn(`Obsidian: panel setup failed: ${e.message}`);
                this._panel = null;
            }
        }

        if (this._panel && this._settings.get_boolean('dashboard-enabled')) {
            try {
                this._dashboard = new SystemDashboard(this._settings, this._services, {
                    cupIconPath: cupLightPath,
                    cupDarkPath,
                    onRequestClose: () => this._closeDashboard(),
                    onOpenSettings: panel => this._openSettings(panel),
                });
                Main.layoutManager.uiGroup.add_child(this._dashboard.actor);
                this._setupHover();
            } catch (e) {
                console.warn(`Obsidian: dashboard setup failed: ${e.message}`);
                this._dashboard = null;
            }
        }

        // ---- Media overlay ------------------------------------------------
        if (this._settings.get_boolean('media-enabled')) {
            try {
                this._media = new MediaOverlay(this._settings, {
                    onRequestClose: () => this._hideMedia(),
                    onChanged: () => this._island?.notifyMediaChanged(),
                });
                Main.layoutManager.uiGroup.add_child(this._media.actor);
            } catch (e) {
                console.warn(`Obsidian: media setup failed: ${e.message}`);
                this._media = null;
            }
        }

        // ---- Keyboard shortcuts help overlay -----------------------------
        try {
            this._help = new HelpOverlay({
                onRequestClose: () => this._hideHelp(),
            });
            Main.layoutManager.uiGroup.add_child(this._help.actor);
        } catch (e) {
            console.warn(`Obsidian: help overlay setup failed: ${e.message}`);
            this._help = null;
        }

        // ---- Dynamic Island around the centre clock -----------------------
        if (this._panel) {
            try {
                this._island = new DynamicIsland(() => this._media?.getNowPlaying?.() ?? null, this._settings);
            } catch (e) {
                console.warn(`Obsidian: dynamic island setup failed: ${e.message}`);
                this._island = null;
            }
        }

        // ---- Status island bindings ---------------------------------------
        this._setupStatusBindings();

        // ---- Keybindings ---------------------------------------------------
        this._registerKeybindings();

        // ---- Session / overview / monitor lifecycle ------------------------
        this._track(Main.sessionMode, Main.sessionMode.connect('updated', () => {
            if (Main.sessionMode.isLocked || Main.sessionMode.isGreeter) {
                this._closeDashboard();
                this._hideMedia();
                this._hideHelp();
            }
        }));
        this._track(Main.overview, Main.overview.connect('showing', () => {
            this._closeDashboard();
            this._hideMedia();
            this._hideHelp();
        }));
        this._track(Main.layoutManager, Main.layoutManager.connect('monitors-changed', () => {
            this._closeDashboard();
            this._hideMedia();
            this._hideHelp();
        }));

        // Make sure a fresh login lands on the wallpaper, not the app grid /
        // overview (e.g. if a hot corner or pointer position opened it).
        this._startupOverviewTimer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 1500, () => {
            this._startupOverviewTimer = 0;
            if (this._enabled && Main.sessionMode.currentMode === 'user' &&
                !Main.sessionMode.isLocked && Main.overview.visible)
                Main.overview.hide();
            return GLib.SOURCE_REMOVE;
        });

        this._runSelfTestIfRequested();
    }

    /** Development-only smoke test, enabled by OBSIDIAN_SELFTEST=1 in the environment. */
    _runSelfTestIfRequested() {
        const mode = GLib.getenv('OBSIDIAN_SELFTEST');
        if (!mode)
            return;
        if (mode === 'dashboard') {
            GLib.timeout_add(GLib.PRIORITY_DEFAULT, 1500, () => {
                console.debug('Obsidian selftest: hold dashboard');
                this._openDashboard(true);
                return GLib.SOURCE_REMOVE;
            });
            return;
        }
        if (mode === 'media') {
            GLib.timeout_add(GLib.PRIORITY_DEFAULT, 1500, () => {
                console.debug('Obsidian selftest: hold media');
                this._toggleMedia();
                return GLib.SOURCE_REMOVE;
            });
            return;
        }
        const steps = [
            [1200, 'open dashboard', () => this._openDashboard(true)],
            [2200, 'close dashboard', () => this._closeDashboard()],
            [2600, 'open media', () => this._toggleMedia()],
            [3600, 'hide media', () => this._hideMedia()],
            [4200, 'caffeine off', () => this._caffeine.setActive(false)],
            [4800, 'caffeine on', () => this._caffeine.setActive(true)],
            [5400, 'open help', () => this._toggleHelp()],
            [6400, 'hide help', () => this._hideHelp()],
        ];
        for (const [ms, label, fn] of steps) {
            GLib.timeout_add(GLib.PRIORITY_DEFAULT, ms, () => {
                console.debug(`Obsidian selftest: ${label}`);
                try {
                    fn();
                } catch (e) {
                    console.warn(`Obsidian selftest error (${label}): ${e.message}\n${e.stack}`);
                }
                return GLib.SOURCE_REMOVE;
            });
        }
    }

    _track(obj, id) {
        this._signalIds.push([obj, id]);
    }

    // ================================================================ panel
    _setupStatusBindings() {
        this._track(this._network, this._network.connect('changed', () => this._syncPanelStatus()));
        this._track(this._bluetooth, this._bluetooth.connect('changed', () => this._syncPanelStatus()));
        this._track(this._bluetooth, this._bluetooth.connect('audio-disconnected',
            () => this._onBluetoothAudioDisconnected()));
        this._track(this._battery, this._battery.connect('changed', () => this._syncPanelStatus()));
        this._track(this._caffeine, this._caffeine.connect('changed', () => this._syncPanelStatus()));

        this._mixer = getMixerControl();
        this._track(this._mixer, this._mixer.connect('state-changed', () => this._readVolumeStream()));
        this._track(this._mixer, this._mixer.connect('default-sink-changed', () => this._readVolumeStream()));
        this._readVolumeStream();
        this._syncPanelStatus();
    }

    _onBluetoothAudioDisconnected() {
        try {
            pauseAllMprisPlayers();
        } catch (e) {
            console.warn(`Obsidian: pausing media after Bluetooth disconnect failed: ${e.message}`);
        }
    }

    _readVolumeStream() {
        let stream = null;
        try {
            stream = this._mixer.get_default_sink();
        } catch (_e) {
            stream = null;
        }
        if (this._volumeStream === stream)
            return;
        if (this._volumeStream) {
            try {
                this._volumeStream.disconnectObject(this);
            } catch (_e) {
                // ignore
            }
        }
        this._volumeStream = stream;
        if (this._volumeStream) {
            this._volumeStream.connectObject(
                'notify::volume', () => this._syncVolumeIcon(),
                'notify::is-muted', () => this._syncVolumeIcon(),
                this);
        }
        this._syncVolumeIcon();
    }

    _syncVolumeIcon() {
        const stream = this._volumeStream;
        if (!stream) {
            this._volumeIcon = VOL_ICONS[0];
            this._volumeText = 'Volume unavailable';
        } else {
            const max = this._mixer.get_vol_max_norm();
            const muted = stream.is_muted || stream.volume <= 0;
            const level = Math.max(0, Math.min(1, stream.volume / max));
            const n = muted ? 0 : Math.max(1, Math.min(3, Math.ceil(3 * level)));
            this._volumeIcon = VOL_ICONS[n];
            this._volumeText = muted ? 'Volume muted' : `Volume ${Math.round(level * 100)}%`;
        }
        this._syncPanelStatus();
    }

    _syncPanelStatus() {
        const status = this._panel?.status;
        if (!status)
            return;
        status.setNetwork(this._network.iconName, this._network.tooltip);
        status.setVolume(this._volumeIcon, this._volumeText);
        const b = this._battery;
        status.setBattery(b.iconName,
            b.ready ? `Battery ${b.percentage}%${b.charging ? ' charging' : ''}` : 'No battery',
            b.ready);
        status.setCaffeine(this._caffeine.active,
            this._caffeine.active ? 'Caffeine active' : '');
    }

    _openSettings(panel) {
        this._closeDashboard();
        Main.overview.hide();
        // gnome-control-center <panel> opens the exact Settings page (wifi,
        // bluetooth, sound, power, ...) in the native Settings application.
        const args = ['/usr/bin/gnome-control-center'];
        if (panel)
            args.push(panel);
        try {
            const proc = Gio.Subprocess.new(args,
                Gio.SubprocessFlags.STDOUT_SILENCE | Gio.SubprocessFlags.STDERR_SILENCE);
            proc.wait_async(null, (p, res) => {
                try {
                    p.wait_finish(res);
                } catch (_e) {
                    // ignore
                }
            });
            return;
        } catch (e) {
            console.warn(`Obsidian: launching Settings panel failed: ${e.message}`);
        }
        const app = Shell.AppSystem.get_default().lookup_app('org.gnome.Settings.desktop');
        if (app)
            app.activate();
    }

    // ============================================================ dashboard
    _setupHover() {
        const trigger = this._panel?.status;
        const dash = this._dashboard?.actor;
        if (!trigger || !dash)
            return;

        this._track(trigger, trigger.connect('enter-event', () => {
            if (!this._dashboardOpen) {
                const delay = this._settings.get_int('hover-delay');
                this._hoverTimeout = GLib.timeout_add(GLib.PRIORITY_DEFAULT, delay, () => {
                    this._hoverTimeout = 0;
                    if (this._enabled && this._dashboard && !this._dashboardOpen &&
                        !this._dashboardPinned)
                        this._openDashboard(false);
                    return GLib.SOURCE_REMOVE;
                });
            } else if (!this._dashboardPinned) {
                this._cancelHideCheck();
            }
            return Clutter.EVENT_PROPAGATE;
        }));
        this._track(trigger, trigger.connect('leave-event', () => {
            if (this._hoverTimeout) {
                GLib.source_remove(this._hoverTimeout);
                this._hoverTimeout = 0;
            }
            if (this._dashboardOpen && !this._dashboardPinned)
                this._scheduleHideCheck();
            return Clutter.EVENT_PROPAGATE;
        }));
        this._track(trigger, trigger.connect('clicked', () => {
            if (!this._dashboard)
                return;
            if (!this._dashboardOpen)
                this._openDashboard(true);
            else if (!this._dashboardPinned) {
                this._cancelHideCheck();
                this._dashboardPinned = true;
                this._grabDashboardFocus();
            } else {
                this._closeDashboard();
            }
        }));
        this._track(dash, dash.connect('enter-event', () => {
            if (!this._dashboardPinned)
                this._cancelHideCheck();
            return Clutter.EVENT_PROPAGATE;
        }));
        this._track(dash, dash.connect('leave-event', () => {
            if (this._dashboardOpen && !this._dashboardPinned)
                this._scheduleHideCheck();
            return Clutter.EVENT_PROPAGATE;
        }));
    }

    _cancelHideCheck() {
        if (this._hideTimeout) {
            GLib.source_remove(this._hideTimeout);
            this._hideTimeout = 0;
        }
    }

    _scheduleHideCheck() {
        if (this._hideTimeout || this._dashboardPinned || !this._dashboardOpen)
            return;
        const delay = this._settings.get_int('hide-delay');
        this._hideTimeout = GLib.timeout_add(GLib.PRIORITY_DEFAULT, delay, () => {
            this._hideTimeout = 0;
            if (!this._dashboardOpen || this._dashboardPinned)
                return GLib.SOURCE_REMOVE;
            const [x, y] = global.get_pointer();
            if (!this._pointerInDashboardRegion(x, y))
                this._closeDashboard();
            return GLib.SOURCE_REMOVE;
        });
    }

    _pointerInDashboardRegion(x, y) {
        // Trigger, dashboard and the 8 px transit gap all count as one region.
        return this._pointerInRect(this._dashboard?.actor, x, y, 8) ||
            this._pointerInRect(this._panel?.status, x, y, 8);
    }

    _pointerInRect(actor, x, y, pad = 0) {
        if (!actor || !actor.visible)
            return false;
        const [ax, ay] = actor.get_transformed_position();
        const [aw, ah] = actor.get_transformed_size();
        return x >= ax - pad && x <= ax + aw + pad && y >= ay - pad && y <= ay + ah + pad;
    }

    _positionDashboard() {
        const dash = this._dashboard.actor;
        const trigger = this._panel.status;
        const [tw, th] = trigger.get_transformed_size();
        const [tx, ty] = trigger.get_transformed_position();

        const [, natW] = dash.get_preferred_width(-1);
        const [, natH] = dash.get_preferred_height(natW);
        dash.set_size(natW, natH);

        const monitor = Main.layoutManager.findMonitorForActor(trigger) ??
            Main.layoutManager.primaryMonitor;
        const margin = 10;
        let x = Math.round(tx + tw - natW + 4);
        x = Math.max(monitor.x + margin, Math.min(x, monitor.x + monitor.width - natW - margin));
        let y = Math.round(ty + th + 8);
        const maxY = monitor.y + monitor.height - natH - margin;
        if (y > maxY)
            y = Math.max(monitor.y + margin, maxY);
        dash.set_position(x, y);
    }

    _openDashboard(pinned) {
        if (!this._dashboard || !this._panel?.status)
            return;
        if (Main.sessionMode.isLocked || Main.sessionMode.isGreeter)
            return;
        this._hideHelp();
        if (this._hoverTimeout) {
            GLib.source_remove(this._hoverTimeout);
            this._hoverTimeout = 0;
        }
        this._cancelHideCheck();
        this._dashboardPinned = !!pinned;

        if (!this._dashboardOpen) {
            this._dashboardOpen = true;
            // Invalidate any in-flight closing animation before reopening.
            this._dashHideToken++;
            this._dashboard.show();
            this._positionDashboard();
            const dash = this._dashboard.actor;
            dash.reactive = true;
            dash.remove_all_transitions();
            const animate = this._settings.get_boolean('animation-enabled') &&
                St.Settings.get().enable_animations;
            if (animate) {
                // If the pointer re-enters while the panel is still fading out,
                // continue from its current opacity/offset instead of flashing.
                const midClose = dash.visible && dash.opacity < 255;
                if (!midClose) {
                    dash.opacity = 0;
                    dash.translation_y = -8;
                }
                dash.ease({
                    opacity: 255,
                    translation_y: 0,
                    duration: 160,
                    mode: Clutter.AnimationMode.EASE_OUT_CUBIC,
                });
            } else {
                dash.opacity = 255;
                dash.translation_y = 0;
            }
            dash.show();
            this._installDashboardStageHandlers();
            this._syncDismiss();
        }
        if (this._dashboardPinned)
            this._grabDashboardFocus();
    }

    _grabDashboardFocus() {
        const dash = this._dashboard?.actor;
        if (!dash)
            return;
        try {
            dash.grab_key_focus();
            this._dashFocusGrabbed = true;
        } catch (_e) {
            // Escape is also handled by the dismiss keybinding
        }
    }

    _releaseDashboardFocus() {
        if (!this._dashFocusGrabbed)
            return;
        this._dashFocusGrabbed = false;
        try {
            global.stage.set_key_focus(null);
        } catch (_e) {
            // ignore
        }
    }

    _bindDismiss(active) {
        if (active && !this._dismissBound) {
            try {
                Main.wm.addKeybinding('dismiss-keybinding', this._settings,
                    Meta.KeyBindingFlags.NONE,
                    Shell.ActionMode.NORMAL | Shell.ActionMode.OVERVIEW,
                    () => {
                        if (this._dashboardOpen)
                            this._closeDashboard();
                        else if (this._media?.visible)
                            this._hideMedia();
                        else if (this._help?.visible)
                            this._hideHelp();
                    });
                this._dismissBound = true;
            } catch (e) {
                console.warn(`Obsidian: dismiss keybinding failed: ${e.message}`);
            }
        } else if (!active && this._dismissBound) {
            try {
                Main.wm.removeKeybinding('dismiss-keybinding');
            } catch (_e) {
                // ignore
            }
            this._dismissBound = false;
        }
    }

    _syncDismiss() {
        this._bindDismiss(this._dashboardOpen || !!this._media?.visible || !!this._help?.visible);
    }

    _installDashboardStageHandlers() {
        this._removeDashboardStageHandlers();
        const swallow = (actor, event) => {
            const type = event.type();
            if (type === Clutter.EventType.KEY_PRESS) {
                if (event.get_key_symbol() === Clutter.KEY_Escape) {
                    this._closeDashboard();
                    return Clutter.EVENT_STOP;
                }
            } else if (type === Clutter.EventType.BUTTON_PRESS || type === Clutter.EventType.TOUCH_BEGIN) {
                const [x, y] = event.get_coords();
                if (this._pointerInRect(this._dashboard?.actor, x, y, 2) ||
                    this._pointerInRect(this._panel?.status, x, y, 2))
                    return Clutter.EVENT_PROPAGATE;
                this._closeDashboard();
                return Clutter.EVENT_STOP;
            } else if (type === Clutter.EventType.MOTION && this._dashboardOpen && !this._dashboardPinned) {
                const [x, y] = global.get_pointer();
                if (this._pointerInRect(this._dashboard?.actor, x, y, 8) ||
                    this._pointerInRect(this._panel?.status, x, y, 8))
                    this._cancelHideCheck();
                else if (!this._hideTimeout)
                    this._scheduleHideCheck();
            }
            return Clutter.EVENT_PROPAGATE;
        };
        const id = global.stage.connect('captured-event', swallow);
        this._stageHandlers.push([global.stage, id]);
    }

    _removeDashboardStageHandlers() {
        for (const [obj, id] of this._stageHandlers) {
            try {
                obj.disconnect(id);
            } catch (_e) {
                // ignore
            }
        }
        this._stageHandlers = [];
    }

    _closeDashboard() {
        if (this._hoverTimeout) {
            GLib.source_remove(this._hoverTimeout);
            this._hoverTimeout = 0;
        }
        this._cancelHideCheck();
        this._removeDashboardStageHandlers();
        this._dashboardPinned = false;
        if (!this._dashboardOpen) {
            return;
        }
        this._dashboardOpen = false;
        const dash = this._dashboard?.actor;
        const token = ++this._dashHideToken;
        this._releaseDashboardFocus();
        const animate = this._enabled &&
            this._settings.get_boolean('animation-enabled') &&
            St.Settings.get().enable_animations;
        if (dash && animate) {
            // Keep the actor mounted while it fades/slides away; hide the
            // dashboard and stop its sampling timer once the animation ends.
            dash.remove_all_transitions();
            dash.reactive = false;
            dash.ease({
                opacity: 0,
                translation_y: -8,
                duration: 140,
                mode: Clutter.AnimationMode.EASE_IN_CUBIC,
                onComplete: () => {
                    if (token !== this._dashHideToken || this._dashboardOpen || !this._dashboard)
                        return;
                    this._dashboard.hide();
                    const actor = this._dashboard.actor;
                    actor.opacity = 255;
                    actor.translation_y = 0;
                    actor.reactive = true;
                },
            });
        } else {
            if (dash) {
                dash.remove_all_transitions();
                dash.opacity = 255;
                dash.translation_y = 0;
                dash.reactive = true;
            }
            this._dashboard?.hide();
        }
        this._syncDismiss();
    }

    // ================================================================ media
    _toggleMedia() {
        if (!this._media)
            return;
        if (this._media.visible)
            this._hideMedia();
        else
            this._showMedia();
    }

    _showMedia() {
        if (!this._media || this._media.visible)
            return;
        if (Main.sessionMode.isLocked || Main.sessionMode.isGreeter)
            return;
        this._hideHelp();
        if (Main.overview.visible)
            Main.overview.hide();
        this._media.show();

        const actor = this._media.actor;
        const [, natW] = actor.get_preferred_width(-1);
        const [, natH] = actor.get_preferred_height(natW);
        actor.set_size(natW, natH);

        let mon = Main.layoutManager.primaryMonitor;
        try {
            const idx = global.display.get_current_monitor();
            mon = Main.layoutManager.monitors[idx] ?? mon;
        } catch (_e) {
            // stay with primary monitor
        }
        const margin = 26;
        let x = Math.round(mon.x + (mon.width - natW) / 2);
        x = Math.max(mon.x + margin, Math.min(x, mon.x + mon.width - natW - margin));
        let y = Math.round(mon.y + (mon.height - natH) / 2 - 42);
        y = Math.max(mon.y + 48, Math.min(y, mon.y + mon.height - natH - margin));
        actor.set_position(x, y);

        actor.remove_all_transitions();
        const animate = this._settings.get_boolean('animation-enabled') &&
            St.Settings.get().enable_animations;
        if (animate) {
            actor.opacity = 0;
            actor.translation_y = 10;
            actor.ease({
                opacity: 255,
                translation_y: 0,
                duration: 180,
                mode: Clutter.AnimationMode.EASE_OUT_CUBIC,
            });
        } else {
            actor.opacity = 255;
            actor.translation_y = 0;
        }
        this._mediaHiddenToken++;
        this._installMediaStageHandlers();
        this._syncDismiss();
    }

    _installMediaStageHandlers() {
        this._removeMediaStageHandlers();
        const handler = (actor, event) => {
            const type = event.type();
            if (type === Clutter.EventType.KEY_PRESS) {
                if (event.get_key_symbol() === Clutter.KEY_Escape) {
                    this._hideMedia();
                    return Clutter.EVENT_STOP;
                }
            } else if (type === Clutter.EventType.BUTTON_PRESS || type === Clutter.EventType.TOUCH_BEGIN) {
                const [x, y] = event.get_coords();
                if (this._pointerInRect(this._media?.actor, x, y, 2))
                    return Clutter.EVENT_PROPAGATE;
                this._hideMedia();
                return Clutter.EVENT_STOP;
            }
            return Clutter.EVENT_PROPAGATE;
        };
        const id = global.stage.connect('captured-event', handler);
        this._mediaStageHandlers.push([global.stage, id]);
    }

    _removeMediaStageHandlers() {
        for (const [obj, id] of this._mediaStageHandlers) {
            try {
                obj.disconnect(id);
            } catch (_e) {
                // ignore
            }
        }
        this._mediaStageHandlers = [];
    }

    _hideMedia() {
        this._removeMediaStageHandlers();
        if (this._media && this._media.visible) {
            const actor = this._media.actor;
            this._media.hide();
            actor.remove_all_transitions();
            actor.hide();
        }
        this._syncDismiss();
    }

    // ================================================================== help
    _toggleHelp() {
        if (!this._help)
            return;
        if (this._help.visible)
            this._hideHelp();
        else
            this._showHelp();
    }

    _showHelp() {
        if (!this._help || this._help.visible)
            return;
        if (Main.sessionMode.isLocked || Main.sessionMode.isGreeter)
            return;
        this._closeDashboard();
        this._hideMedia();
        if (Main.overview.visible)
            Main.overview.hide();
        this._help.show();

        const actor = this._help.actor;
        const [, natW] = actor.get_preferred_width(-1);
        const [, natH] = actor.get_preferred_height(natW);
        actor.set_size(natW, natH);

        let mon = Main.layoutManager.primaryMonitor;
        try {
            const idx = global.display.get_current_monitor();
            mon = Main.layoutManager.monitors[idx] ?? mon;
        } catch (_e) {
            // stay with primary monitor
        }
        const margin = 26;
        let x = Math.round(mon.x + (mon.width - natW) / 2);
        x = Math.max(mon.x + margin, Math.min(x, mon.x + mon.width - natW - margin));
        let y = Math.round(mon.y + (mon.height - natH) / 2 - 26);
        y = Math.max(mon.y + 48, Math.min(y, mon.y + mon.height - natH - margin));
        actor.set_position(x, y);

        actor.remove_all_transitions();
        const animate = this._settings.get_boolean('animation-enabled') &&
            St.Settings.get().enable_animations;
        if (animate) {
            actor.opacity = 0;
            actor.translation_y = 8;
            actor.ease({
                opacity: 255,
                translation_y: 0,
                duration: 160,
                mode: Clutter.AnimationMode.EASE_OUT_CUBIC,
            });
        } else {
            actor.opacity = 255;
            actor.translation_y = 0;
        }
        this._installHelpStageHandlers();
        this._syncDismiss();
    }

    _installHelpStageHandlers() {
        this._removeHelpStageHandlers();
        const handler = (actor, event) => {
            const type = event.type();
            if (type === Clutter.EventType.KEY_PRESS) {
                if (event.get_key_symbol() === Clutter.KEY_Escape) {
                    this._hideHelp();
                    return Clutter.EVENT_STOP;
                }
            } else if (type === Clutter.EventType.BUTTON_PRESS || type === Clutter.EventType.TOUCH_BEGIN) {
                const [x, y] = event.get_coords();
                if (this._pointerInRect(this._help?.actor, x, y, 2))
                    return Clutter.EVENT_PROPAGATE;
                this._hideHelp();
                return Clutter.EVENT_STOP;
            }
            return Clutter.EVENT_PROPAGATE;
        };
        const id = global.stage.connect('captured-event', handler);
        this._helpStageHandlers.push([global.stage, id]);
    }

    _removeHelpStageHandlers() {
        for (const [obj, id] of this._helpStageHandlers) {
            try {
                obj.disconnect(id);
            } catch (_e) {
                // ignore
            }
        }
        this._helpStageHandlers = [];
    }

    _hideHelp() {
        this._removeHelpStageHandlers();
        if (this._help && this._help.visible) {
            const actor = this._help.actor;
            this._help.hide();
            actor.remove_all_transitions();
            actor.hide();
        }
        this._syncDismiss();
    }

    // =========================================================== keybindings
    _launchApp(id) {
        const app = Shell.AppSystem.get_default().lookup_app(id);
        if (!app) {
            console.warn(`Obsidian: application not installed: ${id}`);
            return;
        }
        Main.overview.hide();
        // Open a new window on the current workspace instead of jumping to an
        // existing window on another workspace. Spotify is single-instance, so
        // it is activated/focused normally.
        if (id === APP_IDS.spotify) {
            app.activate();
            return;
        }
        try {
            app.open_new_window(-1);
        } catch (_e) {
            app.activate();
        }
    }

    // One-time migration: while the previous extension module was still
    // loaded in the running session, Super+Q was temporarily provided by a
    // native custom keybinding. Remove that shim and restore the extension's
    // own kitty-keybinding so Super+Q launches Kitty cleanly after reload.
    _cleanupTempSuperQ() {
        const TEMP_PATH = '/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/obsidian-super-q-temp/';
        try {
            const media = new Gio.Settings({schema_id: 'org.gnome.settings-daemon.plugins.media-keys'});
            const paths = media.get_strv('custom-keybindings');
            if (!paths.includes(TEMP_PATH))
                return;
            media.set_strv('custom-keybindings', paths.filter(p => p !== TEMP_PATH));
            if (this._settings.get_strv('kitty-keybinding').length === 0)
                this._settings.set_strv('kitty-keybinding', ['<Super>q']);
        } catch (e) {
            console.warn(`Obsidian: temporary Super+Q cleanup failed: ${e.message}`);
        }
    }

    _registerKeybindings() {
        const bind = (key, name, handler, modes) => {
            Main.wm.addKeybinding(key, this._settings, Meta.KeyBindingFlags.NONE, modes, handler);
            this._keybindings = this._keybindings || [];
            this._keybindings.push(key);
        };
        const normalOverview = Shell.ActionMode.NORMAL | Shell.ActionMode.OVERVIEW;

        bind('media-keybinding', 'Obsidian media dashboard',
            () => this._toggleMedia(), Shell.ActionMode.NORMAL);
        bind('kitty-keybinding', 'Obsidian launch Terminal',
            () => this._launchApp(APP_IDS.terminal), normalOverview);
        bind('spotify-keybinding', 'Obsidian launch Spotify',
            () => this._launchApp(APP_IDS.spotify), normalOverview);
        bind('files-keybinding', 'Obsidian launch Files',
            () => this._launchApp(APP_IDS.files), normalOverview);
        bind('help-keybinding', 'Obsidian keyboard shortcuts help',
            () => this._toggleHelp(), normalOverview);
    }

    // ============================================================== disable
    disable() {
        this._enabled = false;

        this._bindDismiss(false);
        if (this._keybindings) {
            for (const key of this._keybindings) {
                try {
                    Main.wm.removeKeybinding(key);
                } catch (_e) {
                    // ignore
                }
            }
            this._keybindings = [];
        }

        this._closeDashboard();
        this._hideMedia();
        this._hideHelp();
        if (this._hoverTimeout) {
            GLib.source_remove(this._hoverTimeout);
            this._hoverTimeout = 0;
        }
        if (this._hideTimeout) {
            GLib.source_remove(this._hideTimeout);
            this._hideTimeout = 0;
        }
        if (this._startupOverviewTimer) {
            GLib.source_remove(this._startupOverviewTimer);
            this._startupOverviewTimer = 0;
        }

        for (const [obj, id] of this._signalIds) {
            try {
                obj.disconnect(id);
            } catch (_e) {
                // ignore
            }
        }
        this._signalIds = [];

        if (this._volumeStream) {
            try {
                this._volumeStream.disconnectObject(this);
            } catch (_e) {
                // ignore
            }
            this._volumeStream = null;
        }
        if (this._mixer) {
            try {
                this._mixer.disconnectObject(this);
            } catch (_e) {
                // ignore
            }
            this._mixer = null;
        }

        if (this._island) {
            this._island.destroy();
            this._island = null;
        }
        if (this._dashboard) {
            try {
                Main.layoutManager.uiGroup.remove_child(this._dashboard.actor);
            } catch (_e) {
                // ignore
            }
            this._dashboard.destroy();
            this._dashboard = null;
        }
        if (this._media) {
            try {
                Main.layoutManager.uiGroup.remove_child(this._media.actor);
            } catch (_e) {
                // ignore
            }
            this._media.destroy();
            this._media = null;
        }
        if (this._help) {
            try {
                Main.layoutManager.uiGroup.remove_child(this._help.actor);
            } catch (_e) {
                // ignore
            }
            this._help.destroy();
            this._help = null;
        }
        if (this._panel) {
            this._panel.destroy();
            this._panel = null;
        }

        // Release only the inhibitor Obsidian itself acquired.
        this._caffeine?.destroy();

        // Let D-Bus proxies be garbage-collected with the extension instance.
        if (this._bluetooth) {
            this._bluetooth.destroy();
            this._bluetooth = null;
        }
        this._network = null;
        this._airplane = null;
        this._battery = null;
        this._brightness = null;
        this._caffeine = null;
        this._services = null;
        this._settings = null;
    }
}
