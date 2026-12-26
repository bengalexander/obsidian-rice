// Obsidian — hover control centre (system dashboard).
//
// All controls read and mutate real system state through native services
// (NetworkManager, BlueZ, UPower, gsd-power, Gvc/PipeWire, gnome-session).
// CPU and RAM are sampled from /proc only while the dashboard is visible.

import Atk from 'gi://Atk';
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Shell from 'gi://Shell';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {Slider} from 'resource:///org/gnome/shell/ui/slider.js';
import * as SystemActions from 'resource:///org/gnome/shell/misc/systemActions.js';
import {getMixerControl} from 'resource:///org/gnome/shell/ui/status/volume.js';

const DAYS = ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday'];
const MONTHS = ['January', 'February', 'March', 'April', 'May', 'June',
    'July', 'August', 'September', 'October', 'November', 'December'];
const VOL_ICONS = ['audio-volume-muted-symbolic', 'audio-volume-low-symbolic',
    'audio-volume-medium-symbolic', 'audio-volume-high-symbolic'];
const TEMP_ITEMS = [
    ['cpu', 'CPU'],
    ['ssd', 'SSD'],
    ['ram', 'RAM'],
];
const TEMP_WARN = {cpu: 85, ssd: 70, ram: 60};

function readText(path) {
    try {
        const [ok, bytes] = GLib.file_get_contents(path);
        if (!ok)
            return '';
        return new TextDecoder().decode(bytes);
    } catch (_e) {
        return '';
    }
}

class CpuSampler {
    constructor() {
        this._prev = null;
    }

    sample() {
        const line = readText('/proc/stat').split('\n')[0];
        const parts = line.trim().split(/\s+/);
        if (parts.length < 5 || parts[0] !== 'cpu')
            return null;
        const nums = parts.slice(1).map(Number);
        const idle = nums[3] + (nums[4] || 0);
        const total = nums.reduce((a, b) => a + b, 0);
        let pct = null;
        if (this._prev) {
            const dTotal = total - this._prev.total;
            const dIdle = idle - this._prev.idle;
            if (dTotal > 0)
                pct = Math.max(0, Math.min(100, (1 - dIdle / dTotal) * 100));
        }
        this._prev = {total, idle};
        return pct;
    }
}

function readMemory() {
    const m = readText('/proc/meminfo');
    const total = /MemTotal:\s+(\d+)/.exec(m);
    const avail = /MemAvailable:\s+(\d+)/.exec(m);
    if (!total || !avail)
        return null;
    return {
        totalKb: Number(total[1]),
        availableKb: Number(avail[1]),
        usedKb: Number(total[1]) - Number(avail[1]),
        fraction: (Number(total[1]) - Number(avail[1])) / Number(total[1]),
    };
}

function readTempC(path) {
    const raw = readText(path).trim();
    if (!raw)
        return null;
    const milli = Number(raw);
    return Number.isFinite(milli) ? milli / 1000 : null;
}

function readCoretempPackage(base) {
    for (let i = 1; i <= 48; i++) {
        const label = readText(`${base}/temp${i}_label`).trim();
        if (label === 'Package id 0') {
            const t = readTempC(`${base}/temp${i}_input`);
            if (t !== null)
                return t;
        }
    }
    return readTempC(`${base}/temp1_input`);
}

function readTemps() {
    const temps = {cpu: null, ssd: null, ram: null};
    for (let i = 0; i <= 15; i++) {
        const base = `/sys/class/hwmon/hwmon${i}`;
        const name = readText(`${base}/name`).trim();
        if (!name)
            continue;
        if (name === 'coretemp' && temps.cpu === null) {
            temps.cpu = readCoretempPackage(base);
        } else if (name === 'nvme' && temps.ssd === null) {
            temps.ssd = readTempC(`${base}/temp1_input`);
        } else if (name === 'spd5118' && temps.ram === null) {
            temps.ram = readTempC(`${base}/temp1_input`);
        }
    }
    if (temps.cpu === null) {
        for (let i = 0; i <= 15; i++) {
            const base = `/sys/class/thermal/thermal_zone${i}`;
            const type = readText(`${base}/type`).trim();
            if (type === 'x86_pkg_temp') {
                temps.cpu = readTempC(`${base}/temp`);
                if (temps.cpu !== null)
                    break;
            }
        }
    }
    return temps;
}

const Ring = GObject.registerClass(
class ObsidianRing extends St.DrawingArea {
    _init() {
        super._init({
            style_class: 'obsidian-ring',
            width: 46,
            height: 46,
            x_align: Clutter.ActorAlign.CENTER,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._value = 0;
        this._accent = [0.93, 0.93, 0.93, 1.0];
        this.connect('repaint', area => {
            const cr = area.get_context();
            const [w, h] = area.get_surface_size();
            const r = Math.min(w, h) / 2 - 3;
            const cx = w / 2;
            const cy = h / 2;
            cr.setLineWidth(3.2);
            cr.setSourceRGBA(0.21, 0.21, 0.21, 1.0);
            cr.arc(cx, cy, r, 0, 2 * Math.PI);
            cr.stroke();
            const v = Math.max(0, Math.min(1, this._value));
            if (v > 0) {
                cr.setSourceRGBA(...this._accent);
                cr.arc(cx, cy, r, -Math.PI / 2, -Math.PI / 2 + 2 * Math.PI * v);
                cr.stroke();
            }
            cr.$dispose();
        });
    }

    setValue(v, accent = null) {
        this._value = v;
        this._accent = accent || [0.93, 0.93, 0.93, 1.0];
        this.queue_repaint();
    }
});

const Metric = GObject.registerClass(
class ObsidianMetric extends St.BoxLayout {
    _init(name) {
        super._init({
            style_class: 'obsidian-metric',
            x_expand: true,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._name = name;
        this._ring = new Ring();
        const texts = new St.BoxLayout({
            vertical: true,
            y_align: Clutter.ActorAlign.CENTER,
            style_class: 'obsidian-metric-texts',
        });
        this._valueLabel = new St.Label({style_class: 'obsidian-metric-value', text: '—'});
        this._nameLabel = new St.Label({style_class: 'obsidian-metric-name', text: name});
        texts.add_child(this._valueLabel);
        texts.add_child(this._nameLabel);
        this.add_child(this._ring);
        this.add_child(texts);
    }

    set(value, text, accent = null) {
        this._ring.setValue(value, accent);
        if (this._valueLabel.text !== text)
            this._valueLabel.text = text;
    }
});

export class SystemDashboard {
    constructor(settings, services, {cupIconPath, cupDarkPath, onRequestClose, onOpenSettings}) {
        this._settings = settings;
        this._services = services;
        this._cupIconPath = cupIconPath;
        this._cupDarkPath = cupDarkPath;
        this._onRequestClose = onRequestClose;
        this._onOpenSettings = onOpenSettings;

        this._metricsTimer = 0;
        this._cpu = new CpuSampler();
        this._visible = false;

        this.actor = new St.BoxLayout({
            style_class: 'obsidian-dashboard',
            vertical: true,
            reactive: true,
            visible: false,
            can_focus: true,
        });
        this._signalIds = [];
        this._stream = null;

        this._build();
        this._bindServices();
        this._track(this.actor, this.actor.connect('key-press-event', (_a, event) => {
            if (event.get_key_symbol() === Clutter.KEY_Escape) {
                this._onRequestClose();
                return Clutter.EVENT_STOP;
            }
            return Clutter.EVENT_PROPAGATE;
        }));
    }

    _track(obj, id) {
        this._signalIds.push([obj, id]);
    }

    _build() {
        // ---- Header: avatar / user + date / settings --------------------
        const header = new St.BoxLayout({style_class: 'obsidian-dash-header'});
        const avatar = new St.Bin({style_class: 'obsidian-avatar', y_align: Clutter.ActorAlign.CENTER});
        avatar.set_child(new St.Icon({icon_name: 'avatar-default-symbolic', style_class: 'obsidian-avatar-icon'}));
        header.add_child(avatar);

        const who = new St.BoxLayout({vertical: true, x_expand: true, style_class: 'obsidian-user-block'});
        const realName = GLib.get_real_name() || GLib.get_user_name();
        this._nameLabel = new St.Label({
            style_class: 'obsidian-user-name',
            text: realName.charAt(0).toUpperCase() + realName.slice(1),
        });
        const now = new Date();
        this._dateLabel = new St.Label({
            style_class: 'obsidian-date-label',
            text: `${DAYS[now.getDay()]}, ${now.getDate()} ${MONTHS[now.getMonth()]}`,
        });
        who.add_child(this._nameLabel);
        who.add_child(this._dateLabel);
        header.add_child(who);

        this._settingsApp = Shell.AppSystem.get_default().lookup_app('org.gnome.Settings.desktop');
        const gearButton = new St.Button({
            style_class: 'obsidian-icon-button',
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_name: 'Open Settings',
        });
        const gearIcon = new St.Icon({style_class: 'obsidian-icon'});
        if (this._settingsApp)
            gearIcon.gicon = this._settingsApp.get_icon();
        else
            gearIcon.icon_name = 'emblem-system-symbolic';
        gearButton.set_child(gearIcon);
        gearButton.connect('clicked', () => this._onOpenSettings());
        header.add_child(gearButton);
        this.actor.add_child(header);

        // ---- Wi-Fi / Bluetooth tiles -----------------------------------
        const tiles = new St.BoxLayout({
            style_class: 'obsidian-toggle-grid',
            x_expand: true,
        });

        this._wifiTile = this._buildTile('network-wireless-symbolic', 'Wi-Fi',
            () => this._services.network.toggleWifi(),
            () => this._onOpenSettings('wifi'));
        this._btTile = this._buildTile('bluetooth-disabled-symbolic', 'Bluetooth',
            () => this._services.bluetooth.toggle(),
            () => this._onOpenSettings('bluetooth'));
        this._airplaneTile = this._buildTile('airplane-mode-disabled-symbolic', 'Airplane',
            () => this._services.airplane.toggle(),
            () => this._onOpenSettings('wifi'));
        tiles.add_child(this._wifiTile.wrap);
        tiles.add_child(this._btTile.wrap);
        tiles.add_child(this._airplaneTile.wrap);
        this.actor.add_child(tiles);

        // ---- Caffeine pill ---------------------------------------------
        this._caffeinePill = new St.Button({
            style_class: 'obsidian-caffeine',
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_role: Atk.Role.TOGGLE_BUTTON,
            accessible_name: 'Caffeine',
        });
        const caffBox = new St.BoxLayout({style_class: 'obsidian-caffeine-box', x_expand: true});
        this._caffIcon = new St.Icon({
            gicon: this._cupIconPath ? Gio.icon_new_for_string(this._cupIconPath) : null,
            style_class: 'obsidian-caffeine-icon',
        });
        caffBox.add_child(this._caffIcon);
        const caffTexts = new St.BoxLayout({vertical: true, x_expand: true, style_class: 'obsidian-caffeine-texts'});
        this._caffTitle = new St.Label({style_class: 'obsidian-caffeine-title', text: 'Caffeine'});
        this._caffSubtitle = new St.Label({
            style_class: 'obsidian-caffeine-subtitle',
            text: 'Automatic sleep enabled',
        });
        caffTexts.add_child(this._caffTitle);
        caffTexts.add_child(this._caffSubtitle);
        caffBox.add_child(caffTexts);
        this._caffSwitch = new St.BoxLayout({
            style_class: 'obsidian-switch',
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._caffKnob = new St.Widget({
            style_class: 'obsidian-switch-knob',
            width: 16,
            height: 16,
        });
        this._caffPad = new St.Widget({x_expand: true});
        caffBox.add_child(this._caffSwitch);
        this._caffeinePill.set_child(caffBox);
        this._caffeinePill.connect('clicked', () => this._services.caffeine.toggle());
        this.actor.add_child(this._caffeinePill);

        // ---- Volume slider ---------------------------------------------
        this._volRow = this._buildSliderRow('audio-volume-high-symbolic', 'Volume', 'sound');
        this.actor.add_child(this._volRow.row);
        this._volSlider = this._volRow.slider;

        // ---- Brightness slider -----------------------------------------
        this._brightRow = this._buildSliderRow('display-brightness-symbolic', 'Brightness', 'power');
        this.actor.add_child(this._brightRow.row);
        this._brightSlider = this._brightRow.slider;

        this._track(this._volSlider, this._volSlider.connect('notify::value',
            () => this._onVolumeSliderChanged()));
        this._track(this._brightSlider, this._brightSlider.connect('notify::value',
            () => this._onBrightnessSliderChanged()));

        // ---- Metrics row -----------------------------------------------
        const metrics = new St.BoxLayout({style_class: 'obsidian-metrics', x_expand: true});
        this._cpuMetric = new Metric('CPU');
        this._ramMetric = new Metric('RAM');
        this._batMetric = new Metric('BAT');
        metrics.add_child(this._cpuMetric);
        metrics.add_child(this._ramMetric);
        metrics.add_child(this._batMetric);
        this.actor.add_child(metrics);

        // ---- Temperatures row ------------------------------------------
        const temps = new St.BoxLayout({style_class: 'obsidian-temps', x_expand: true});
        this._tempItems = {};
        for (const [key, label] of TEMP_ITEMS) {
            const item = new St.BoxLayout({
                style_class: 'obsidian-temp',
                vertical: true,
                x_expand: true,
            });
            const valueLabel = new St.Label({
                style_class: 'obsidian-temp-value',
                text: '—',
                x_align: Clutter.ActorAlign.CENTER,
            });
            const nameLabel = new St.Label({
                style_class: 'obsidian-temp-label',
                text: label,
                x_align: Clutter.ActorAlign.CENTER,
            });
            item.add_child(valueLabel);
            item.add_child(nameLabel);
            temps.add_child(item);
            this._tempItems[key] = {item, valueLabel};
        }
        this.actor.add_child(temps);

        this._batteryStatus = new St.Label({
            style_class: 'obsidian-battery-status',
            text: '',
            x_align: Clutter.ActorAlign.CENTER,
        });
        this.actor.add_child(this._batteryStatus);

        // ---- Power / session actions -----------------------------------
        const power = new St.BoxLayout({style_class: 'obsidian-power-row', x_expand: true});
        this._systemActions = SystemActions.getDefault();
        this._powerButtons = {
            lock: this._buildPowerButton('system-lock-screen-symbolic', 'Lock',
                () => this._systemActions.activateLockScreen(), 'can-lock-screen'),
            suspend: this._buildPowerButton('media-playback-pause-symbolic', 'Sleep',
                () => this._systemActions.activateSuspend(), 'can-suspend'),
            restart: this._buildPowerButton('system-reboot-symbolic', 'Restart',
                () => this._systemActions.activateRestart(), 'can-restart'),
            power: this._buildPowerButton('system-shutdown-symbolic', 'Off',
                () => this._systemActions.activatePowerOff(), 'can-power-off'),
        };
        for (const key of ['lock', 'suspend', 'restart', 'power'])
            power.add_child(this._powerButtons[key].button);
        this.actor.add_child(power);
    }

    _buildTile(iconName, title, onToggle, onMore) {
        const wrap = new St.BoxLayout({
            style_class: 'obsidian-tile-wrap',
            x_expand: true,
        });
        const button = new St.Button({
            style_class: 'obsidian-tile',
            x_expand: true,
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_role: Atk.Role.TOGGLE_BUTTON,
            accessible_name: title,
        });
        const box = new St.BoxLayout({style_class: 'obsidian-tile-box', x_expand: true});
        const icon = new St.Icon({icon_name: iconName, style_class: 'obsidian-tile-icon'});
        const texts = new St.BoxLayout({vertical: true, x_expand: true, style_class: 'obsidian-tile-texts'});
        const titleLabel = new St.Label({style_class: 'obsidian-tile-title', text: title});
        const statusLabel = new St.Label({style_class: 'obsidian-tile-status', text: '…'});
        texts.add_child(titleLabel);
        texts.add_child(statusLabel);
        box.add_child(icon);
        box.add_child(texts);
        button.set_child(box);
        button.connect('clicked', onToggle);
        wrap.add_child(button);

        const more = new St.Button({
            style_class: 'obsidian-tile-more',
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_name: `${title} settings`,
        });
        more.set_child(new St.Icon({icon_name: 'go-next-symbolic', style_class: 'obsidian-tile-more-icon'}));
        more.connect('clicked', onMore);
        wrap.add_child(more);
        return {wrap, button, icon, titleLabel, statusLabel};
    }

    _buildSliderRow(iconName, name, panel) {
        const row = new St.BoxLayout({
            style_class: 'obsidian-slider-row',
            x_expand: true,
            accessible_name: name,
        });
        const icon = new St.Icon({icon_name: iconName, style_class: 'obsidian-slider-icon'});
        const iconButton = new St.Button({
            style_class: 'obsidian-slider-icon-button',
            child: icon,
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_name: `${name} settings`,
        });
        iconButton.connect('clicked', () => this._onOpenSettings(panel));
        row.add_child(iconButton);
        const slider = new Slider(0);
        slider.x_expand = true;
        slider.y_align = Clutter.ActorAlign.CENTER;
        const bin = new St.Bin({
            style_class: 'obsidian-slider-bin',
            child: slider,
            x_expand: true,
            y_align: Clutter.ActorAlign.CENTER,
            reactive: true,
            can_focus: true,
        });
        row.add_child(bin);
        const label = new St.Label({style_class: 'obsidian-slider-value', text: '—'});
        row.add_child(label);
        return {row, icon, slider, label};
    }

    _buildPowerButton(iconName, label, onActivate, availableProp) {
        const button = new St.Button({
            style_class: 'obsidian-power-button',
            x_expand: true,
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_name: label,
        });
        const box = new St.BoxLayout({vertical: true, y_align: Clutter.ActorAlign.CENTER});
        box.add_child(new St.Icon({icon_name: iconName, style_class: 'obsidian-power-icon'}));
        box.add_child(new St.Label({style_class: 'obsidian-power-label', text: label}));
        button.set_child(box);
        button.connect('clicked', () => {
            try {
                onActivate();
                this._onRequestClose();
            } catch (e) {
                console.warn(`Obsidian: power action "${label}" failed: ${e.message}`);
            }
        });
        // Keep availability in sync with GNOME's SystemActions capabilities.
        const sync = () => {
            let enabled = true;
            try {
                enabled = !!this._systemActions.get_property(availableProp);
            } catch (_e) {
                enabled = true; // let the native action itself decide
            }
            button.reactive = enabled;
            button.can_focus = enabled;
            button.opacity = enabled ? 255 : 90;
        };
        this._track(this._systemActions, this._systemActions.connect(`notify::${availableProp}`, sync));
        sync();
        return {button, sync};
    }

    _bindServices() {
        const s = this._services;
        this._track(s.network, s.network.connect('changed', () => this._syncNetwork()));
        this._track(s.bluetooth, s.bluetooth.connect('changed', () => this._syncBluetooth()));
        this._track(s.airplane, s.airplane.connect('changed', () => this._syncAirplane()));
        this._track(s.battery, s.battery.connect('changed', () => this._syncBattery()));
        this._track(s.brightness, s.brightness.connect('changed', () => this._syncBrightness()));
        this._track(s.caffeine, s.caffeine.connect('changed', () => this._syncCaffeine()));

        this._mixer = getMixerControl();
        this._track(this._mixer, this._mixer.connect('state-changed', () => this._readOutput()));
        this._track(this._mixer, this._mixer.connect('default-sink-changed', () => this._readOutput()));
        this._readOutput();

        this._syncNetwork();
        this._syncBluetooth();
        this._syncAirplane();
        this._syncBattery();
        this._syncBrightness();
        this._syncCaffeine();
    }

    // ---- Volume (Gvc / PipeWire) ---------------------------------------
    _readOutput() {
        let stream = null;
        try {
            stream = this._mixer.get_default_sink();
        } catch (_e) {
            stream = null;
        }
        if (this._stream === stream)
            return;
        if (this._stream) {
            try {
                this._stream.disconnectObject(this);
            } catch (_e) {
                // ignore
            }
        }
        this._stream = stream;
        if (this._stream) {
            this._stream.connectObject(
                'notify::volume', () => this._syncVolume(),
                'notify::is-muted', () => this._syncVolume(),
                this);
        }
        this._syncVolume();
    }

    _syncVolume() {
        const stream = this._stream;
        const available = !!stream;
        this._volSlider.reactive = available;
        this._volRow.icon.opacity = available ? 255 : 120;
        if (!available) {
            this._volRow.label.text = '—';
            return;
        }
        const max = this._mixer.get_vol_max_norm();
        const muted = stream.is_muted || stream.volume <= 0;
        const level = Math.max(0, Math.min(1, stream.volume / max));
        const display = Math.round(level * 100);
        this._setSliderQuietly(this._volSlider, level);
        this._volRow.label.text = muted ? 'Muted' : `${display}%`;

        let n = 0;
        if (!muted)
            n = Math.max(1, Math.min(3, Math.ceil(3 * level)));
        this._volRow.icon.icon_name = VOL_ICONS[n];
    }

    _onVolumeSliderChanged() {
        if (this._updatingSliders)
            return;
        const stream = this._stream;
        if (!stream)
            return;
        const max = this._mixer.get_vol_max_norm();
        const value = this._volSlider.value;
        try {
            if (value <= 0.001) {
                stream.volume = 0;
                stream.change_is_muted(true);
            } else {
                stream.volume = Math.round(value * max);
                if (stream.is_muted)
                    stream.change_is_muted(false);
            }
            stream.push_volume();
        } catch (e) {
            console.warn(`Obsidian: volume change failed: ${e.message}`);
        }
    }

    _setSliderQuietly(slider, value) {
        const prev = this._updatingSliders;
        this._updatingSliders = true;
        slider.value = value;
        this._updatingSliders = prev;
    }

    // ---- Brightness -----------------------------------------------------
    _syncBrightness() {
        const b = this._services.brightness;
        const ok = b.available;
        this._brightSlider.reactive = ok;
        this._brightRow.icon.opacity = ok ? 255 : 110;
        if (!ok) {
            this._brightRow.label.text = 'N/A';
            return;
        }
        this._updatingSliders = true;
        this._brightSlider.value = b.value;
        this._updatingSliders = false;
        this._brightRow.label.text = `${Math.round(b.value * 100)}%`;
    }

    _onBrightnessSliderChanged() {
        if (this._updatingSliders)
            return;
        const b = this._services.brightness;
        if (!b.available)
            return;
        b.setValue(this._brightSlider.value);
        this._brightRow.label.text = `${Math.round(this._brightSlider.value * 100)}%`;
    }

    // ---- Tiles ----------------------------------------------------------
    _syncNetwork() {
        const n = this._services.network;
        this._wifiTile.icon.icon_name = n.iconName;
        this._wifiTile.statusLabel.text = n.statusText;
        const on = n.ready && n.wifiEnabled;
        this._wifiTile.button.accessible_name = `Wi-Fi: ${n.statusText}`;
        this._setTileState(this._wifiTile, on);
    }

    _syncBluetooth() {
        const b = this._services.bluetooth;
        this._btTile.icon.icon_name = b.iconName;
        this._btTile.statusLabel.text = b.statusText;
        this._btTile.button.accessible_name = `Bluetooth: ${b.statusText}`;
        this._setTileState(this._btTile, b.ready && b.powered);
    }

    _syncAirplane() {
        const a = this._services.airplane;
        this._airplaneTile.icon.icon_name = a.iconName;
        this._airplaneTile.statusLabel.text = a.statusText;
        this._airplaneTile.button.accessible_name = `Airplane mode: ${a.statusText}`;
        this._setTileState(this._airplaneTile, a.active);
        const available = a.available;
        this._airplaneTile.button.reactive = available;
        this._airplaneTile.button.can_focus = available;
        this._airplaneTile.wrap.opacity = available ? 255 : 110;
    }

    _setTileState(tile, on) {
        for (const obj of [tile.wrap, tile.button]) {
            if (on)
                obj.add_style_class_name('active');
            else
                obj.remove_style_class_name('active');
        }
        tile.button.accessible_role = Atk.Role.TOGGLE_BUTTON;
    }

    // ---- Caffeine -------------------------------------------------------
    _syncCaffeine() {
        const active = this._services.caffeine.active;
        if (active) {
            this._caffeinePill.add_style_class_name('active');
            this._caffTitle.text = 'Caffeine';
            this._caffSubtitle.text = 'Keeping Whale awake';
        } else {
            this._caffeinePill.remove_style_class_name('active');
            this._caffTitle.text = 'Caffeine';
            this._caffSubtitle.text = 'Automatic sleep enabled';
        }
        if (this._cupIconPath && this._cupDarkPath) {
            const iconPath = active ? this._cupDarkPath : this._cupIconPath;
            this._caffIcon.gicon = Gio.icon_new_for_string(iconPath);
        }
        // switch knob side
        for (const child of this._caffSwitch.get_children())
            this._caffSwitch.remove_child(child);
        if (active) {
            this._caffSwitch.add_child(this._caffPad);
            this._caffSwitch.add_child(this._caffKnob);
        } else {
            this._caffSwitch.add_child(this._caffKnob);
            this._caffSwitch.add_child(this._caffPad);
        }
    }

    // ---- Battery / metrics ---------------------------------------------
    _syncBattery() {
        const b = this._services.battery;
        if (!b.ready) {
            this._batMetric.set(0, '—');
            this._batteryStatus.text = 'No battery';
            return;
        }
        const pct = b.percentage;
        const low = pct <= 15 && !b.charging;
        const accent = low ? [0.85, 0.42, 0.42, 1.0] : null;
        this._batMetric.set(pct / 100, `${pct}%`, accent);
        this._batteryStatus.text = b.statusText;
    }

    _syncTemps() {
        const temps = readTemps();
        if (!this._tempItems)
            return;
        for (const [key] of TEMP_ITEMS) {
            const entry = this._tempItems[key];
            if (!entry)
                continue;
            const value = temps[key];
            if (value === null || value === undefined) {
                entry.valueLabel.text = '—';
                entry.item.remove_style_class_name('hot');
            } else {
                entry.valueLabel.text = `${Math.round(value)}°C`;
                if (value >= (TEMP_WARN[key] ?? Infinity))
                    entry.item.add_style_class_name('hot');
                else
                    entry.item.remove_style_class_name('hot');
            }
        }
    }

    _sampleMetrics() {
        const pct = this._cpu.sample();
        if (pct !== null) {
            this._cpuMetric.set(pct / 100, `${Math.round(pct)}%`);
        } else if (this._cpuMetric._valueLabel.text === '—') {
            this._cpuMetric.set(0, '…');
        }
        const mem = readMemory();
        if (mem)
            this._ramMetric.set(mem.fraction, `${Math.round(mem.fraction * 100)}%`);
        else
            this._ramMetric.set(0, '—');
        this._syncBattery();
        this._syncTemps();
    }

    // ---- Open / close lifecycle ----------------------------------------
    show() {
        if (this._visible)
            return;
        this._visible = true;
        const now = new Date();
        this._dateLabel.text = `${DAYS[now.getDay()]}, ${now.getDate()} ${MONTHS[now.getMonth()]}`;
        this._cpu = new CpuSampler();
        this._cpu.sample();
        this._syncNetwork();
        this._syncBluetooth();
        this._syncAirplane();
        this._syncBattery();
        this._syncBrightness();
        this._syncCaffeine();
        this._readOutput();
        this._sampleMetrics();
        this.actor.show();

        this._metricsTimer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 1000, () => {
            if (!this._visible)
                return GLib.SOURCE_REMOVE;
            this._sampleMetrics();
            return GLib.SOURCE_CONTINUE;
        });
        try {
            this._services.network._refreshDetails?.();
        } catch (_e) {
            // optional refresh
        }
    }

    hide() {
        if (!this._visible)
            return;
        this._visible = false;
        if (this._metricsTimer) {
            GLib.source_remove(this._metricsTimer);
            this._metricsTimer = 0;
        }
        this.actor.hide();
    }

    destroy() {
        this.hide();
        for (const [obj, id] of this._signalIds) {
            try {
                obj.disconnect(id);
            } catch (_e) {
                // object may be gone
            }
        }
        this._signalIds = [];
        if (this._stream) {
            try {
                this._stream.disconnectObject(this);
            } catch (_e) {
                // ignore
            }
            this._stream = null;
        }
        this.actor.destroy();
    }
}
