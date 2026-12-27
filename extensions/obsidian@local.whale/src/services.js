// Obsidian — native system service adapters (NetworkManager, BlueZ, UPower,
// gsd-power brightness, gnome-session inhibitor).
//
// All state comes from real D-Bus services; nothing here is hard-coded or
// simulated. Services emit 'changed' when their visible state changes.

import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';

const NM_XML = `
<node>
  <interface name="org.freedesktop.NetworkManager">
    <property name="WirelessEnabled" type="b" access="readwrite"/>
    <property name="WirelessHardwareEnabled" type="b" access="read"/>
    <property name="NetworkingEnabled" type="b" access="readwrite"/>
    <property name="State" type="u" access="read"/>
    <property name="Connectivity" type="u" access="read"/>
    <property name="PrimaryConnection" type="o" access="read"/>
    <property name="ActiveConnections" type="ao" access="read"/>
  </interface>
</node>`;

const BT_XML = `
<node>
  <interface name="org.bluez.Adapter1">
    <property name="Powered" type="b" access="readwrite"/>
    <property name="Discoverable" type="b" access="read"/>
    <property name="Discovering" type="b" access="read"/>
    <property name="Alias" type="s" access="read"/>
  </interface>
</node>`;

const UPower_XML = `
<node>
  <interface name="org.freedesktop.UPower.Device">
    <property name="Percentage" type="d" access="read"/>
    <property name="State" type="u" access="read"/>
    <property name="IsPresent" type="b" access="read"/>
    <property name="TimeToEmpty" type="x" access="read"/>
    <property name="TimeToFull" type="x" access="read"/>
    <property name="IconName" type="s" access="read"/>
    <property name="PowerSupply" type="b" access="read"/>
  </interface>
</node>`;

const Brightness_XML = `
<node>
  <interface name="org.gnome.SettingsDaemon.Power.Screen">
    <property name="Brightness" type="i" access="readwrite"/>
  </interface>
</node>`;

const Session_XML = `
<node>
  <interface name="org.gnome.SessionManager">
    <method name="Inhibit">
      <arg type="s" direction="in"/>
      <arg type="u" direction="in"/>
      <arg type="s" direction="in"/>
      <arg type="u" direction="in"/>
      <arg type="u" direction="out"/>
    </method>
    <method name="Uninhibit">
      <arg type="u" direction="in"/>
    </method>
    <method name="IsInhibited">
      <arg type="u" direction="in"/>
      <arg type="b" direction="out"/>
    </method>
  </interface>
</node>`;

const Rfkill_XML = `
<node>
  <interface name="org.gnome.SettingsDaemon.Rfkill">
    <property name="AirplaneMode" type="b" access="readwrite"/>
    <property name="HardwareAirplaneMode" type="b" access="read"/>
    <property name="HasAirplaneMode" type="b" access="read"/>
    <property name="ShouldShowAirplaneMode" type="b" access="read"/>
  </interface>
</node>`;

const NMProxy = Gio.DBusProxy.makeProxyWrapper(NM_XML);
const BTProxy = Gio.DBusProxy.makeProxyWrapper(BT_XML);
const UPowerProxy = Gio.DBusProxy.makeProxyWrapper(UPower_XML);
const BrightnessProxy = Gio.DBusProxy.makeProxyWrapper(Brightness_XML);
const SessionProxy = Gio.DBusProxy.makeProxyWrapper(Session_XML);
const RfkillProxy = Gio.DBusProxy.makeProxyWrapper(Rfkill_XML);

/** Async Properties.Get → Promise<unpacked value>. Resolves null on error. */
export function dbusGet(bus, name, path, iface, prop) {
    return new Promise(resolve => {
        try {
            bus.call(name, path, 'org.freedesktop.DBus.Properties', 'Get',
                new GLib.Variant('(ss)', [iface, prop]),
                new GLib.VariantType('(v)'), Gio.DBusCallFlags.NONE, 1500, null,
                (conn, res) => {
                    try {
                        const v = conn.call_finish(res).recursiveUnpack()[0];
                        resolve(v);
                    } catch (_e) {
                        resolve(null);
                    }
                });
        } catch (_e) {
            resolve(null);
        }
    });
}

export const NetworkService = GObject.registerClass({
    Signals: {'changed': {}},
}, class NetworkService extends GObject.Object {
    _init() {
        super._init();
        this._proxy = null;
        this._ready = false;
        this._ssid = '';
        this._strength = -1;
        this._wired = false;
        this._connType = '';
        this._refreshPending = false;
        this._lastRefresh = 0;

        new NMProxy(Gio.DBus.system, 'org.freedesktop.NetworkManager',
            '/org/freedesktop/NetworkManager', (proxy, error) => {
                if (error) {
                    console.warn(`Obsidian: NetworkManager unavailable: ${error.message}`);
                    this._ready = false;
                    this.emit('changed');
                    return;
                }
                this._proxy = proxy;
                this._ready = true;
                proxy.connect('g-properties-changed', () => this._onChanged());
                this._onChanged();
            });
    }

    get ready() { return this._ready; }
    get hardwareEnabled() {
        return this._proxy ? this._proxy.WirelessHardwareEnabled : false;
    }
    get wifiEnabled() {
        return this._proxy ? this._proxy.WirelessEnabled : false;
    }
    get state() {
        return this._proxy ? this._proxy.State : 0;
    }
    get connected() {
        return this._ready && this.state >= 60;
    }
    get ssid() { return this._ssid; }
    get strength() { return this._strength; }
    get wired() { return this._wired; }

    get iconName() {
        if (!this._ready)
            return 'network-wireless-offline-symbolic';
        if (!this._proxy.WirelessHardwareEnabled)
            return 'network-wireless-offline-symbolic';
        if (this.wired && this.connected)
            return 'network-wired-symbolic';
        if (!this._proxy.WirelessEnabled)
            return 'network-wireless-offline-symbolic';
        const st = this.state;
        if (st >= 60) {
            const s = this._strength;
            if (s < 0)
                return 'network-wireless-symbolic';
            if (s >= 80)
                return 'network-wireless-signal-excellent-symbolic';
            if (s >= 60)
                return 'network-wireless-signal-good-symbolic';
            if (s >= 40)
                return 'network-wireless-signal-ok-symbolic';
            if (s >= 20)
                return 'network-wireless-signal-weak-symbolic';
            return 'network-wireless-signal-none-symbolic';
        }
        if (st === 40)
            return 'network-wireless-acquiring-symbolic';
        return 'network-wireless-offline-symbolic';
    }

    get statusText() {
        if (!this._ready)
            return 'Unavailable';
        if (!this._proxy.WirelessHardwareEnabled)
            return 'Unavailable';
        if (!this._proxy.WirelessEnabled)
            return 'Off';
        const st = this.state;
        if (st >= 60) {
            if (this._wired && this._connType.includes('ethernet'))
                return this._ssid ? `Wired · ${this._ssid}` : 'Wired connection';
            return this._ssid ? `Connected · ${this._ssid}` : 'Connected';
        }
        if (st === 40)
            return 'Connecting…';
        if (st === 30)
            return 'Disconnecting…';
        return 'Disconnected';
    }

    get tooltip() {
        if (!this._ready)
            return 'Wi-Fi: network service unavailable';
        if (!this._proxy.WirelessHardwareEnabled)
            return 'Wi-Fi: hardware disabled';
        if (!this._proxy.WirelessEnabled)
            return 'Wi-Fi: off';
        return `Wi-Fi: ${this.connected ? (this._ssid || 'connected') : 'disconnected'}`;
    }

    toggleWifi() {
        if (!this._proxy || !this._proxy.WirelessHardwareEnabled)
            return;
        try {
            this._proxy.WirelessEnabled = !this._proxy.WirelessEnabled;
        } catch (e) {
            console.warn(`Obsidian: toggling Wi-Fi failed: ${e.message}`);
        }
    }

    _onChanged() {
        this.emit('changed');
        const now = GLib.get_monotonic_time() / 1000;
        if (this._refreshPending || now - this._lastRefresh < 800)
            return;
        this._lastRefresh = now;
        this._refreshDetails().catch(() => {});
    }

    async _refreshDetails() {
        if (!this._proxy)
            return;
        this._refreshPending = true;
        try {
            const primary = this._proxy.PrimaryConnection;
            if (!primary || primary === '/') {
                this._ssid = '';
                this._strength = -1;
                this._wired = false;
                this._connType = '';
                return;
            }
            const connType = await dbusGet(Gio.DBus.system, 'org.freedesktop.NetworkManager',
                primary, 'org.freedesktop.NetworkManager.Connection.Active', 'Type');
            const connId = await dbusGet(Gio.DBus.system, 'org.freedesktop.NetworkManager',
                primary, 'org.freedesktop.NetworkManager.Connection.Active', 'Id');
            const devices = await dbusGet(Gio.DBus.system, 'org.freedesktop.NetworkManager',
                primary, 'org.freedesktop.NetworkManager.Connection.Active', 'Devices');

            this._connType = typeof connType === 'string' ? connType : '';
            this._wired = this._connType.includes('ethernet');
            this._ssid = typeof connId === 'string' ? connId : '';
            this._strength = -1;

            if (!this._wired && Array.isArray(devices) && devices.length) {
                const dev = devices[0];
                const ap = await dbusGet(Gio.DBus.system, 'org.freedesktop.NetworkManager',
                    dev, 'org.freedesktop.NetworkManager.Device.Wireless', 'ActiveAccessPoint');
                if (ap && ap !== '/') {
                    const strength = await dbusGet(Gio.DBus.system, 'org.freedesktop.NetworkManager',
                        ap, 'org.freedesktop.NetworkManager.AccessPoint', 'Strength');
                    if (typeof strength === 'number')
                        this._strength = strength;
                }
            }
        } finally {
            this._refreshPending = false;
            this.emit('changed');
        }
    }
});

function isBluetoothAudioDevice({UUIDs = [], Icon = '', Class = 0} = {}) {
    // Audio Sink (A2DP) / Audio Source (HFP) service UUIDs.
    if (Array.isArray(UUIDs) && UUIDs.some(u => typeof u === 'string' &&
        (u.toLowerCase().startsWith('0000110a-') || u.toLowerCase().startsWith('0000110b-'))))
        return true;
    if (typeof Icon === 'string' && Icon.startsWith('audio-'))
        return true;
    const cls = Number(Class);
    return Number.isFinite(cls) && cls > 0 && ((cls >> 8) & 0x1f) === 0x04;
}

export const BluetoothService = GObject.registerClass({
    Signals: {'changed': {}, 'audio-disconnected': {}},
}, class BluetoothService extends GObject.Object {
    _init() {
        super._init();
        this._proxy = null;
        this._ready = false;
        this._adapterPath = null;
        this._devices = new Map();
        this._deviceSignalId = 0;
        this._watchDevices();
        this._findAdapter().catch(e => {
            console.warn(`Obsidian: Bluetooth unavailable: ${e.message}`);
            this._ready = false;
            this.emit('changed');
        });
    }

    _watchDevices() {
        try {
            this._deviceSignalId = Gio.DBus.system.signal_subscribe(
                'org.bluez', null, null, null, null,
                Gio.DBusSignalFlags.NONE,
                (_conn, _sender, path, iface, signal, params) => {
                    try {
                        this._onBlueZSignal(path, iface, signal, params);
                    } catch (e) {
                        console.warn(`Obsidian: Bluetooth device signal failed: ${e.message}`);
                    }
                });
        } catch (e) {
            console.warn(`Obsidian: Bluetooth device watch failed: ${e.message}`);
        }
    }

    _onBlueZSignal(path, iface, signal, params) {
        if (signal === 'PropertiesChanged' &&
            iface === 'org.freedesktop.DBus.Properties') {
            if (!path || !path.startsWith('/org/bluez/'))
                return;
            const [targetIface, changed] = params.recursiveUnpack();
            if (!changed || typeof changed !== 'object')
                return;
            if (targetIface === 'org.bluez.Adapter1') {
                // Powering the adapter off disconnects all devices.
                if (changed.Powered === false) {
                    let hadAudio = false;
                    for (const rec of this._devices.values()) {
                        if (rec.connected) {
                            rec.connected = false;
                            if (rec.audio)
                                hadAudio = true;
                        }
                    }
                    if (hadAudio)
                        this.emit('audio-disconnected');
                }
                return;
            }
            if (targetIface !== 'org.bluez.Device1')
                return;
            this._applyDeviceProperties(path, changed, false);
            return;
        }
        if (signal === 'InterfacesAdded' &&
            iface === 'org.freedesktop.DBus.ObjectManager') {
            const [objectPath, interfaces] = params.recursiveUnpack();
            const props = interfaces?.['org.bluez.Device1'];
            if (props && objectPath?.startsWith('/org/bluez/'))
                this._applyDeviceProperties(objectPath, props, true);
            return;
        }
        if (signal === 'InterfacesRemoved' &&
            iface === 'org.freedesktop.DBus.ObjectManager') {
            const [objectPath, removed] = params.recursiveUnpack();
            if (!objectPath?.startsWith('/org/bluez/') || !Array.isArray(removed) ||
                !removed.includes('org.bluez.Device1'))
                return;
            const rec = this._devices.get(objectPath);
            if (!rec)
                return;
            this._devices.delete(objectPath);
            if (rec.connected && rec.audio)
                this.emit('audio-disconnected');
        }
    }

    _applyDeviceProperties(path, props, isNew) {
        let rec = this._devices.get(path);
        if (!rec) {
            if (!isNew && !('Connected' in props) && !('UUIDs' in props) &&
                !('Icon' in props) && !('Class' in props))
                return;
            rec = {connected: false, audio: false, uuids: [], icon: '', class: 0};
            this._devices.set(path, rec);
        }
        if (Array.isArray(props.UUIDs))
            rec.uuids = props.UUIDs;
        if ('Icon' in props)
            rec.icon = typeof props.Icon === 'string' ? props.Icon : '';
        if ('Class' in props)
            rec.class = Number(props.Class) || 0;
        rec.audio = isBluetoothAudioDevice({
            UUIDs: rec.uuids,
            Icon: rec.icon,
            Class: rec.class,
        });
        if ('Connected' in props) {
            const wasConnected = rec.connected;
            rec.connected = !!props.Connected;
            if (wasConnected && !rec.connected && rec.audio)
                this.emit('audio-disconnected');
        }
    }

    destroy() {
        if (this._deviceSignalId) {
            try {
                Gio.DBus.system.signal_unsubscribe(this._deviceSignalId);
            } catch (_e) {
                // ignore
            }
            this._deviceSignalId = 0;
        }
        this._devices.clear();
    }

    get ready() { return this._ready; }
    get powered() { return this._proxy ? this._proxy.Powered : false; }
    get iconName() {
        return this.powered ? 'bluetooth-active-symbolic' : 'bluetooth-disabled-symbolic';
    }
    get statusText() {
        if (!this._ready)
            return 'Unavailable';
        return this.powered ? 'Enabled' : 'Off';
    }
    get tooltip() {
        if (!this._ready)
            return 'Bluetooth: unavailable';
        return `Bluetooth: ${this.powered ? 'on' : 'off'}`;
    }

    async _findAdapter() {
        const res = await new Promise((resolve, reject) => {
            Gio.DBus.system.call('org.bluez', '/', 'org.freedesktop.DBus.ObjectManager',
                'GetManagedObjects', null, new GLib.VariantType('(a{oa{sa{sv}}})'),
                Gio.DBusCallFlags.NONE, 2000, null, (conn, r) => {
                    try {
                        resolve(conn.call_finish(r).recursiveUnpack()[0]);
                    } catch (e) {
                        reject(e);
                    }
                });
        });
        for (const path of Object.keys(res || {})) {
            const interfaces = res[path] || {};
            if (interfaces['org.bluez.Adapter1'] && !this._adapterPath)
                this._adapterPath = path;
            const device = interfaces['org.bluez.Device1'];
            if (!device)
                continue;
            if (this._devices.has(path)) {
                // Keep live Connected state from signals; fill in metadata.
                const meta = {...device};
                delete meta.Connected;
                this._applyDeviceProperties(path, meta, false);
            } else {
                this._applyDeviceProperties(path, device, true);
            }
        }
        if (!this._adapterPath)
            throw new Error('no Bluetooth adapter');
        await new Promise((resolve, reject) => {
            new BTProxy(Gio.DBus.system, 'org.bluez', this._adapterPath, (proxy, error) => {
                if (error) {
                    reject(error);
                    return;
                }
                this._proxy = proxy;
                this._ready = true;
                proxy.connect('g-properties-changed', () => this.emit('changed'));
                this.emit('changed');
                resolve();
            });
        });
    }

    toggle() {
        if (!this._proxy)
            return;
        try {
            this._proxy.Powered = !this._proxy.Powered;
        } catch (e) {
            console.warn(`Obsidian: toggling Bluetooth failed: ${e.message}`);
        }
    }
});

export const AirplaneService = GObject.registerClass({
    Signals: {'changed': {}},
}, class AirplaneService extends GObject.Object {
    _init() {
        super._init();
        this._proxy = null;
        this._ready = false;

        new RfkillProxy(Gio.DBus.session, 'org.gnome.SettingsDaemon.Rfkill',
            '/org/gnome/SettingsDaemon/Rfkill', (proxy, error) => {
                if (error) {
                    console.warn(`Obsidian: Rfkill service unavailable: ${error.message}`);
                    this._ready = false;
                    this.emit('changed');
                    return;
                }
                this._proxy = proxy;
                this._ready = true;
                proxy.connect('g-properties-changed', () => this.emit('changed'));
                this.emit('changed');
            });
    }

    get ready() { return this._ready; }
    get available() {
        return this._ready && this._proxy && !!this._proxy.HasAirplaneMode;
    }
    get active() {
        return this._proxy ? !!this._proxy.AirplaneMode : false;
    }
    get hardwareBlocked() {
        return this._proxy ? !!this._proxy.HardwareAirplaneMode : false;
    }
    get iconName() {
        return this.active ? 'airplane-mode-symbolic' : 'airplane-mode-disabled-symbolic';
    }
    get statusText() {
        if (!this.available)
            return 'Unavailable';
        return this.active ? 'On' : 'Off';
    }
    get tooltip() {
        if (!this.available)
            return 'Airplane mode: unavailable';
        if (this.hardwareBlocked)
            return 'Airplane mode: hardware switch on';
        return `Airplane mode: ${this.active ? 'on' : 'off'}`;
    }

    toggle() {
        if (!this.available)
            return;
        try {
            this._proxy.AirplaneMode = !this._proxy.AirplaneMode;
        } catch (e) {
            console.warn(`Obsidian: toggling airplane mode failed: ${e.message}`);
        }
    }
});

export const BatteryService = GObject.registerClass({
    Signals: {'changed': {}},
}, class BatteryService extends GObject.Object {
    _init() {
        super._init();
        this._proxy = null;
        this._ready = false;
        new UPowerProxy(Gio.DBus.system, 'org.freedesktop.UPower',
            '/org/freedesktop/UPower/devices/DisplayDevice', (proxy, error) => {
                if (error) {
                    console.warn(`Obsidian: UPower unavailable: ${error.message}`);
                    this.emit('changed');
                    return;
                }
                this._proxy = proxy;
                this._ready = true;
                proxy.connect('g-properties-changed', () => this.emit('changed'));
                this.emit('changed');
            });
    }

    get ready() { return this._ready && !!this._proxy && this._proxy.IsPresent; }
    get percentage() {
        return this._proxy ? Math.max(0, Math.min(100, Math.round(this._proxy.Percentage || 0))) : 0;
    }
    // UPower DeviceState: 0 unknown, 1 charging, 2 discharging, 3 empty, 4 fully-charged, 5 pending-charge, 6 pending-discharge
    get state() { return this._proxy ? this._proxy.State : 0; }
    get charging() { return this.state === 1 || this.state === 4; }
    get discharging() { return this.state === 2; }
    get timeToEmptySeconds() { return this._proxy ? this._proxy.TimeToEmpty : 0; }

    get iconName() {
        if (!this.ready)
            return 'battery-missing-symbolic';
        const pct = this.percentage;
        const charging = this.state === 1;
        if (this.state === 4 || (charging && pct >= 100))
            return 'battery-level-100-charged-symbolic';
        const fill = Math.max(0, Math.min(100, 10 * Math.floor(pct / 10)));
        return `battery-level-${fill}${charging ? '-charging' : ''}-symbolic`;
    }

    get statusText() {
        if (!this.ready)
            return 'No battery';
        const pct = this.percentage;
        if (this.state === 1) {
            const mins = this._proxy.TimeToFull > 0 ? Math.round(this._proxy.TimeToFull / 60) : 0;
            return mins > 0 ? `Charging · ${mins} min to full` : 'Charging';
        }
        if (this.state === 4)
            return 'Fully charged';
        if (this.state === 2) {
            const mins = this.timeToEmptySeconds > 0 ? Math.round(this.timeToEmptySeconds / 60) : 0;
            if (mins > 0) {
                const h = Math.floor(mins / 60);
                const m = mins % 60;
                return `Discharging · ${h ? `${h} h ` : ''}${m} min left`;
            }
            return 'Discharging';
        }
        return `${pct}%`;
    }
});

export const BrightnessService = GObject.registerClass({
    Signals: {'changed': {}},
}, class BrightnessService extends GObject.Object {
    _init() {
        super._init();
        this._proxy = null;
        this._ready = false;
        this._available = false;
        new BrightnessProxy(Gio.DBus.session, 'org.gnome.SettingsDaemon.Power',
            '/org/gnome/SettingsDaemon/Power', (proxy, error) => {
                if (error) {
                    console.warn(`Obsidian: brightness service unavailable: ${error.message}`);
                    this.emit('changed');
                    return;
                }
                this._proxy = proxy;
                this._ready = true;
                proxy.connect('g-properties-changed', () => this._check());
                this._check();
            });
    }

    _check() {
        const b = this._proxy ? this._proxy.Brightness : -1;
        this._available = Number.isInteger(b) && b >= 0;
        this.emit('changed');
    }

    get available() { return this._ready && this._available; }
    get value() {
        if (!this.available)
            return 0;
        return Math.max(0, Math.min(1, this._proxy.Brightness / 100));
    }
    setValue(fraction) {
        if (!this._proxy)
            return;
        const pct = Math.round(Math.max(0, Math.min(1, fraction)) * 100);
        try {
            this._proxy.Brightness = pct;
        } catch (e) {
            console.warn(`Obsidian: setting brightness failed: ${e.message}`);
        }
    }
});

// 8 = inhibit session idle only. Do not set 4 (suspend): that blocks
// intentional manual suspend (dashboard Sleep button, lid close) too.
const CAFFEINE_FLAGS = 8;

export const CaffeineService = GObject.registerClass({
    Signals: {'changed': {}},
}, class CaffeineService extends GObject.Object {
    _init() {
        super._init();
        this._cookie = 0;
        this._active = false;
        this._proxy = new SessionProxy(Gio.DBus.session, 'org.gnome.SessionManager',
            '/org/gnome/SessionManager');
    }

    get active() { return this._active; }

    _inhibitSync() {
        const res = this._proxy.call_sync('Inhibit',
            new GLib.Variant('(susu)', ['obsidian@local.whale', 0,
                'Obsidian Caffeine: keep session awake', CAFFEINE_FLAGS]),
            Gio.DBusCallFlags.NONE, 3000, null);
        return res.recursiveUnpack()[0];
    }

    setActive(active) {
        if (active === this._active)
            return;
        if (active) {
            try {
                this._cookie = this._inhibitSync();
                this._active = this._cookie !== 0;
            } catch (e) {
                console.warn(`Obsidian: Caffeine inhibit failed: ${e.message}`);
                this._active = false;
                this._cookie = 0;
            }
        } else {
            if (this._cookie) {
                try {
                    this._proxy.call_sync('Uninhibit', new GLib.Variant('(u)', [this._cookie]),
                        Gio.DBusCallFlags.NONE, 3000, null);
                } catch (e) {
                    console.warn(`Obsidian: Caffeine uninhibit failed: ${e.message}`);
                }
            }
            this._cookie = 0;
            this._active = false;
        }
        this.emit('changed');
    }

    toggle() {
        this.setActive(!this._active);
    }

    /** Release only our own inhibitor (used on disable / session end). */
    destroy() {
        if (this._cookie) {
            try {
                this._proxy.call_sync('Uninhibit', new GLib.Variant('(u)', [this._cookie]),
                    Gio.DBusCallFlags.NONE, 2000, null);
            } catch (_e) {
                // session manager may already be gone
            }
        }
        this._cookie = 0;
        this._active = false;
    }
});
