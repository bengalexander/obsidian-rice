// Obsidian — media dashboard (Super+M): MPRIS metadata/transport/seek/volume
// plus a live CAVA audio spectrum, inside one Monochrome rounded overlay.
//
// CAVA is spawned only while the overlay is visible and a player exists; its
// stdout is parsed as documented ASCII raw frames. The process is terminated
// and reaped on close, lock, session change or disable.

import Atk from 'gi://Atk';
import Clutter from 'gi://Clutter';
import GdkPixbuf from 'gi://GdkPixbuf';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Shell from 'gi://Shell';
import Soup from 'gi://Soup';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {Slider} from 'resource:///org/gnome/shell/ui/slider.js';

const MPRIS_PREFIX = 'org.mpris.MediaPlayer2.';
const MPRIS_PATH = '/org/mpris/MediaPlayer2';
const MPRIS_PLAYER_IFACE = 'org.mpris.MediaPlayer2.Player';
const ART_SIZE = 208; // 2x of the 104 logical px artwork card

function formatTime(seconds) {
    if (!Number.isFinite(seconds) || seconds < 0)
        seconds = 0;
    const total = Math.floor(seconds);
    const h = Math.floor(total / 3600);
    const m = Math.floor((total % 3600) / 60);
    const s = total % 60;
    const mm = h > 0 ? String(m).padStart(2, '0') : String(m);
    const ss = String(s).padStart(2, '0');
    return h > 0 ? `${h}:${mm}:${ss}` : `${mm}:${ss}`;
}

function friendlySource(busName) {
    const tail = busName.slice(MPRIS_PREFIX.length);
    const lower = tail.toLowerCase();
    if (lower.includes('spotify'))
        return 'Spotify';
    if (lower.includes('firefox'))
        return 'Firefox';
    if (lower.includes('chrom'))
        return 'Chromium';
    if (lower.includes('vlc'))
        return 'VLC';
    if (lower.includes('rhythmbox'))
        return 'Rhythmbox';
    if (lower.includes('mpv'))
        return 'mpv';
    return tail.split('.').pop().replace(/^\w/, c => c.toUpperCase());
}

/**
 * Pause every MPRIS player currently on the session bus. Used when a
 * Bluetooth audio device disconnects so playback doesn't continue on speakers.
 * Players that are already paused/stopped simply ignore the request.
 */
export function pauseAllMprisPlayers() {
    let names = [];
    try {
        const res = Gio.DBus.session.call_sync('org.freedesktop.DBus',
            '/org/freedesktop/DBus', 'org.freedesktop.DBus', 'ListNames', null,
            new GLib.VariantType('(as)'), Gio.DBusCallFlags.NONE, 1500, null);
        names = res.deepUnpack()[0] || [];
    } catch (e) {
        console.warn(`Obsidian: MPRIS pause discovery failed: ${e.message}`);
        return;
    }
    for (const name of names) {
        if (!name.startsWith(MPRIS_PREFIX) ||
            name === 'org.mpris.MediaPlayer2.playerctld')
            continue;
        try {
            Gio.DBus.session.call(name, MPRIS_PATH, MPRIS_PLAYER_IFACE, 'Pause',
                null, null, Gio.DBusCallFlags.NONE, 1500, null,
                (conn, res) => {
                    try {
                        conn.call_finish(res);
                    } catch (_e) {
                        // player may have exited or not support Pause
                    }
                });
        } catch (e) {
            console.warn(`Obsidian: MPRIS Pause failed for ${name}: ${e.message}`);
        }
    }
}

const Spectrum = GObject.registerClass(
class ObsidianSpectrum extends St.DrawingArea {
    _init() {
        super._init({
            style_class: 'obsidian-spectrum',
            height: 64,
            x_expand: true,
            reactive: false,
        });
        this._bars = [];
        this.connect('repaint', area => this._draw(area));
    }

    setBars(bars) {
        this._bars = bars;
        this.queue_repaint();
    }

    _draw(area) {
        const cr = area.get_context();
        const [w, h] = area.get_surface_size();
        const bars = this._bars;
        if (!bars || bars.length === 0) {
            cr.setSourceRGBA(0.91, 0.91, 0.91, 0.35);
            cr.rectangle(0, h - 2, w, 2);
            cr.fill();
            cr.$dispose();
            return;
        }
        const n = bars.length;
        const gap = n > 32 ? 2.5 : 3.5;
        const barW = Math.max(1.5, (w - gap * (n - 1)) / n);
        const bottom = h - 1;
        const maxH = h - 5;
        cr.setSourceRGBA(0.91, 0.91, 0.91, 0.96);
        for (let i = 0; i < n; i++) {
            const v = Math.max(0, Math.min(1, bars[i] || 0));
            const bh = 2 + v * maxH;
            const x = i * (barW + gap);
            cr.rectangle(x, bottom - bh, barW, bh);
        }
        cr.fill();
        cr.$dispose();
    }
});

export class MediaOverlay {
    constructor(settings, {onRequestClose, onChanged}) {
        this._settings = settings;
        this._onRequestClose = onRequestClose;
        this._onChanged = onChanged;

        this._players = new Map();
        this._currentName = null;
        this._userChoice = null;
        this._visible = false;
        this._seeking = false;
        this._updatingSliders = false;
        this._signalIds = [];
        this._busWatchId = 0;
        this._positionTimer = 0;
        this._positionQueryBusy = false;
        this._volumeDebounce = 0;
        this._artToken = 0;
        this._artLoadedFor = null;
        this._soup = null;

        // CAVA state
        this._cavaProc = null;
        this._cavaStream = null;
        this._cavaRunning = false;
        this._cavaRetryId = 0;
        this._cavaRetryCount = 0;
        this._cavaError = false;
        this._bars = [];

        this.actor = new St.BoxLayout({
            style_class: 'obsidian-media',
            vertical: true,
            reactive: true,
            visible: false,
            can_focus: true,
        });
        this._build();
        this._track(this.actor, this.actor.connect('key-press-event', (_a, event) => {
            if (event.get_key_symbol() === Clutter.KEY_Escape) {
                this._onRequestClose();
                return Clutter.EVENT_STOP;
            }
            return Clutter.EVENT_PROPAGATE;
        }));
        this._initMpris();
    }

    _track(obj, id) {
        this._signalIds.push([obj, id]);
    }

    // ------------------------------------------------------------------ UI
    _build() {
        const header = new St.BoxLayout({style_class: 'obsidian-media-header', x_expand: true});
        header.add_child(new St.Label({
            style_class: 'obsidian-media-kicker',
            text: 'NOW PLAYING',
            x_expand: true,
            y_align: Clutter.ActorAlign.CENTER,
        }));
        const closeButton = new St.Button({
            style_class: 'obsidian-icon-button',
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_name: 'Close media dashboard',
        });
        closeButton.set_child(new St.Icon({icon_name: 'window-close-symbolic', style_class: 'obsidian-icon'}));
        closeButton.connect('clicked', () => this._onRequestClose());
        header.add_child(closeButton);
        this.actor.add_child(header);

        // ---- Empty state -------------------------------------------------
        this._emptyBox = new St.BoxLayout({
            vertical: true,
            style_class: 'obsidian-media-empty',
            x_align: Clutter.ActorAlign.CENTER,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._emptyBox.add_child(new St.Icon({
            icon_name: 'audio-x-generic-symbolic',
            style_class: 'obsidian-empty-icon',
        }));
        this._emptyBox.add_child(new St.Label({
            style_class: 'obsidian-empty-title',
            text: 'Nothing playing',
        }));
        this._emptyBox.add_child(new St.Label({
            style_class: 'obsidian-empty-subtitle',
            text: 'Start music in Spotify or any MPRIS player',
        }));
        this._spotifyApp = Shell.AppSystem.get_default().lookup_app('com.spotify.Client.desktop');
        if (this._spotifyApp) {
            const openSpotify = new St.Button({
                style_class: 'obsidian-empty-button',
                reactive: true,
                can_focus: true,
                track_hover: true,
                accessible_name: 'Open Spotify',
            });
            openSpotify.set_child(new St.Label({text: 'Open Spotify'}));
            openSpotify.connect('clicked', () => {
                this._spotifyApp.activate();
                this._onRequestClose();
            });
            this._emptyBox.add_child(openSpotify);
        }
        this.actor.add_child(this._emptyBox);

        // ---- Player area ------------------------------------------------
        this._playerArea = new St.BoxLayout({vertical: true, style_class: 'obsidian-player-area'});
        this.actor.add_child(this._playerArea);

        const metaRow = new St.BoxLayout({style_class: 'obsidian-meta-row', x_expand: true});
        this._artBin = new St.Bin({style_class: 'obsidian-art', y_align: Clutter.ActorAlign.START});
        this._artFallback = new St.Icon({
            icon_name: 'audio-x-generic-symbolic',
            style_class: 'obsidian-art-fallback',
            x_align: Clutter.ActorAlign.CENTER,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._artBin.set_child(this._artFallback);
        metaRow.add_child(this._artBin);

        const info = new St.BoxLayout({vertical: true, x_expand: true, style_class: 'obsidian-meta-info'});
        this._titleLabel = new St.Label({
            style_class: 'obsidian-track-title',
            text: '—',
            x_expand: true,
        });
        this._titleLabel.clutter_text.ellipsize = 3; // Pango.EllipsizeMode.END
        this._titleLabel.clutter_text.single_line_mode = true;
        this._artistLabel = new St.Label({style_class: 'obsidian-track-artist', text: ''});
        this._artistLabel.clutter_text.ellipsize = 3;
        this._artistLabel.clutter_text.single_line_mode = true;
        this._albumLabel = new St.Label({style_class: 'obsidian-track-album', text: ''});
        this._albumLabel.clutter_text.ellipsize = 3;
        this._albumLabel.clutter_text.single_line_mode = true;
        this._sourceButton = new St.Button({
            style_class: 'obsidian-source-button',
            x_align: Clutter.ActorAlign.START,
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_name: 'Switch media source',
            visible: false,
        });
        this._sourceLabel = new St.Label({style_class: 'obsidian-source-label', text: ''});
        this._sourceButton.set_child(this._sourceLabel);
        this._sourceButton.connect('clicked', () => this._cycleSource());

        info.add_child(this._titleLabel);
        info.add_child(this._artistLabel);
        info.add_child(this._albumLabel);
        info.add_child(this._sourceButton);
        metaRow.add_child(info);
        this._playerArea.add_child(metaRow);

        // ---- Spectrum ---------------------------------------------------
        const spectrumWrap = new St.Widget({
            style_class: 'obsidian-spectrum-wrap',
            layout_manager: new Clutter.BinLayout(),
            height: 68,
            x_expand: true,
        });
        this._spectrum = new Spectrum();
        spectrumWrap.add_child(this._spectrum);
        this._spectrumMessage = new St.Label({
            style_class: 'obsidian-spectrum-message',
            text: 'Visualiser unavailable',
            x_align: Clutter.ActorAlign.CENTER,
            y_align: Clutter.ActorAlign.CENTER,
            visible: false,
        });
        spectrumWrap.add_child(this._spectrumMessage);
        this._playerArea.add_child(spectrumWrap);

        // ---- Seek row ----------------------------------------------------
        const seekRow = new St.BoxLayout({style_class: 'obsidian-seek-row', x_expand: true});
        this._elapsedLabel = new St.Label({style_class: 'obsidian-time-label', text: '0:00'});
        this._seekSlider = new Slider(0);
        this._seekSlider.x_expand = true;
        this._seekSlider.y_align = Clutter.ActorAlign.CENTER;
        this._seekSlider.accessible_name = 'Seek';
        this._seekBin = new St.Bin({
            style_class: 'obsidian-slider-bin',
            child: this._seekSlider,
            x_expand: true,
            y_align: Clutter.ActorAlign.CENTER,
            reactive: true,
            can_focus: true,
        });
        this._totalLabel = new St.Label({style_class: 'obsidian-time-label', text: '0:00'});
        seekRow.add_child(this._elapsedLabel);
        seekRow.add_child(this._seekBin);
        seekRow.add_child(this._totalLabel);
        this._playerArea.add_child(seekRow);

        this._track(this._seekSlider, this._seekSlider.connect('drag-begin', () => {
            this._seeking = true;
        }));
        this._track(this._seekSlider, this._seekSlider.connect('drag-end', () => {
            this._seeking = false;
            this._seekToSlider();
        }));
        this._track(this._seekSlider, this._seekSlider.connect('notify::value', () => {
            if (this._seeking) {
                const p = this._player;
                const len = p ? p.lengthSeconds : 0;
                this._elapsedLabel.text = formatTime(this._seekSlider.value * len);
            }
        }));

        // ---- Transport --------------------------------------------------
        const transport = new St.BoxLayout({
            style_class: 'obsidian-transport',
            x_align: Clutter.ActorAlign.CENTER,
        });
        this._prevButton = this._transportButton('media-skip-backward-symbolic', 'Previous',
            () => this._callActive('Previous'));
        this._playButton = this._transportButton('media-playback-start-symbolic', 'Play/Pause',
            () => this._callActive('PlayPause'));
        this._nextButton = this._transportButton('media-skip-forward-symbolic', 'Next',
            () => this._callActive('Next'));
        transport.add_child(this._prevButton);
        transport.add_child(this._playButton);
        transport.add_child(this._nextButton);
        this._playerArea.add_child(transport);

        // ---- Player volume ----------------------------------------------
        const volRow = new St.BoxLayout({style_class: 'obsidian-player-volume-row', x_expand: true});
        volRow.add_child(new St.Icon({
            icon_name: 'audio-volume-high-symbolic',
            style_class: 'obsidian-player-volume-icon',
        }));
        this._playerVolSlider = new Slider(0);
        this._playerVolSlider.x_expand = true;
        this._playerVolSlider.y_align = Clutter.ActorAlign.CENTER;
        this._playerVolSlider.accessible_name = 'Player volume';
        volRow.add_child(new St.Bin({
            style_class: 'obsidian-slider-bin',
            child: this._playerVolSlider,
            x_expand: true,
            y_align: Clutter.ActorAlign.CENTER,
            reactive: true,
            can_focus: true,
        }));
        this._playerVolLabel = new St.Label({
            style_class: 'obsidian-slider-value',
            text: '—',
        });
        volRow.add_child(this._playerVolLabel);
        this._playerArea.add_child(volRow);

        this._track(this._playerVolSlider, this._playerVolSlider.connect('notify::value', () => {
            if (this._updatingSliders)
                return;
            this._queuePlayerVolume(this._playerVolSlider.value);
        }));

        this._showEmptyState();
    }

    _transportButton(iconName, name, onClick) {
        const button = new St.Button({
            style_class: 'obsidian-transport-button',
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_name: name,
        });
        button.set_child(new St.Icon({icon_name: iconName, style_class: 'obsidian-transport-icon'}));
        button.connect('clicked', onClick);
        return button;
    }

    // ----------------------------------------------------------- MPRIS
    _initMpris() {
        try {
            const res = Gio.DBus.session.call_sync('org.freedesktop.DBus', '/org/freedesktop/DBus',
                'org.freedesktop.DBus', 'ListNames', null, new GLib.VariantType('(as)'),
                Gio.DBusCallFlags.NONE, 1500, null);
            const names = res.deepUnpack()[0] || [];
            for (const name of names) {
                if (name.startsWith(MPRIS_PREFIX) && !name.includes('.player') && !name.includes('.instance'))
                    this._addPlayer(name);
            }
        } catch (e) {
            console.warn(`Obsidian: MPRIS discovery failed: ${e.message}`);
        }
        this._busWatchId = Gio.DBus.session.signal_subscribe('org.freedesktop.DBus',
            'org.freedesktop.DBus', 'NameOwnerChanged', '/org/freedesktop/DBus', null,
            Gio.DBusSignalFlags.NONE, (_conn, _sender, _path, _iface, _signal, params) => {
                const [name, _oldOwner, newOwner] = params.deepUnpack();
                if (!name.startsWith(MPRIS_PREFIX))
                    return;
                if (newOwner && newOwner.length > 0)
                    this._addPlayer(name);
                else
                    this._removePlayer(name);
            });
        this._selectActive();
    }

    _addPlayer(name) {
        if (this._players.has(name))
            return;
        let proxy;
        try {
            proxy = Gio.DBusProxy.new_sync(Gio.DBus.session, Gio.DBusProxyFlags.NONE, null,
                name, MPRIS_PATH, MPRIS_PLAYER_IFACE, null);
        } catch (e) {
            return;
        }
        const player = {
            name,
            proxy,
            status: 'Stopped',
            metadata: {},
            title: '',
            artist: '',
            album: '',
            artUrl: '',
            lengthSeconds: 0,
            trackId: null,
            canGoNext: false,
            canGoPrevious: false,
            canPlay: false,
            canPause: false,
            canSeek: false,
            volume: 1,
        };
        this._players.set(name, player);
        this._readPlayer(player);
        proxy.connect('g-properties-changed', () => {
            if (!this._players.has(name))
                return;
            this._readPlayer(player);
            if (name === this._currentName)
                this._refreshUI();
            this._selectActive();
            this._notifyChanged();
        });
        this._selectActive();
    }

    _removePlayer(name) {
        const p = this._players.get(name);
        if (!p)
            return;
        try {
            p.proxy.disconnect?.(null);
        } catch (_e) {
            // ignore
        }
        this._players.delete(name);
        if (this._userChoice === name)
            this._userChoice = null;
        this._selectActive();
        this._notifyChanged();
    }

    _notifyChanged() {
        if (!this._onChanged)
            return;
        try {
            this._onChanged();
        } catch (e) {
            console.warn(`Obsidian: media change callback failed: ${e.message}`);
        }
    }

    getNowPlaying() {
        const p = this._player;
        if (!p)
            return null;
        return {
            title: p.title,
            artist: p.artist,
            album: p.album,
            status: p.status,
            artUrl: p.artUrl,
            source: friendlySource(p.name),
        };
    }

    _readPlayer(player) {
        const proxy = player.proxy;
        const cached = propName => proxy.get_cached_property(propName);
        const bool = (name) => {
            const v = cached(name);
            return v ? !!v.get_boolean() : false;
        };
        const str = (name) => {
            const v = cached(name);
            return v ? v.get_string()[0] : '';
        };
        player.status = str('PlaybackStatus') || 'Stopped';
        player.canGoNext = bool('CanGoNext');
        player.canGoPrevious = bool('CanGoPrevious');
        player.canPlay = bool('CanPlay');
        player.canPause = bool('CanPause');
        player.canSeek = bool('CanSeek');
        const vol = cached('Volume');
        player.volume = vol ? vol.get_double() : 1;

        const mdVar = cached('Metadata');
        if (mdVar) {
            let md = null;
            try {
                md = mdVar.recursiveUnpack();
            } catch (_e) {
                md = null;
            }
            if (md) {
                const pickString = (key, fallback = '') => {
                    const v = md[key];
                    return typeof v === 'string' ? v : fallback;
                };
                player.title = pickString('xesam:title', 'Unknown title');
                const artists = md['xesam:artist'];
                if (Array.isArray(artists))
                    player.artist = artists.join(', ');
                else if (typeof artists === 'string')
                    player.artist = artists;
                else
                    player.artist = '';
                player.album = pickString('xesam:album', '');
                player.artUrl = pickString('mpris:artUrl', '');
                const len = md['mpris:length'];
                player.lengthSeconds = typeof len === 'number' && len > 0 ? len / 1e6 : 0;
                const tid = md['mpris:trackid'];
                player.trackId = tid || null;
            }
        } else {
            player.title = '';
            player.artist = '';
            player.album = '';
            player.artUrl = '';
            player.lengthSeconds = 0;
            player.trackId = null;
        }
    }

    get _player() {
        return this._currentName ? this._players.get(this._currentName) ?? null : null;
    }

    _selectActive() {
        if (this._players.size === 0) {
            this._currentName = null;
            if (this._visible)
                this._refreshUI();
            return;
        }
        let chosen = null;
        if (this._userChoice && this._players.has(this._userChoice)) {
            chosen = this._userChoice;
        } else {
            const list = [...this._players.values()];
            const preferred = list.filter(p => p.name.toLowerCase().includes('spotify'));
            const find = (pred) => list.find(p => pred(p)) ?? preferred.find(p => pred(p)) ?? null;
            chosen = (find(p => p.status === 'Playing') ??
                preferred.find(p => p.status === 'Paused') ??
                find(p => p.status === 'Paused') ??
                preferred[0] ?? list[0]).name;
        }
        if (chosen !== this._currentName) {
            this._currentName = chosen;
            this._artLoadedFor = null;
            if (this._visible)
                this._refreshUI();
        } else if (this._visible) {
            // same player, keep UI fresh
        }
        if (this._visible) {
            if (this._players.size === 0)
                this._stopCava();
            else if (!this._cavaRunning && !this._cavaError)
                this._ensureCava();
        }
        this._notifyChanged();
    }

    _cycleSource() {
        const names = [...this._players.keys()];
        if (names.length < 2)
            return;
        const idx = names.indexOf(this._currentName);
        const next = names[(idx + 1) % names.length];
        this._userChoice = next;
        this._currentName = next;
        this._artLoadedFor = null;
        this._refreshUI();
        this._notifyChanged();
    }

    _refreshUI() {
        const p = this._player;
        if (!p) {
            this._showEmptyState();
            this._stopCava();
            return;
        }
        this._emptyBox.hide();
        this._playerArea.show();

        this._titleLabel.text = p.title || 'Unknown title';
        this._artistLabel.text = p.artist || 'Unknown artist';
        this._artistLabel.visible = true;
        this._albumLabel.text = p.album || '';
        this._albumLabel.visible = !!p.album;
        this._sourceLabel.text = friendlySource(p.name);
        this._sourceButton.visible = this._players.size > 1;

        // Transport capabilities & state
        this._prevButton.set_sensitive?.(p.canGoPrevious);
        this._prevButton.reactive = p.canGoPrevious;
        this._prevButton.can_focus = p.canGoPrevious;
        this._prevButton.opacity = p.canGoPrevious ? 255 : 90;
        this._nextButton.reactive = p.canGoNext;
        this._nextButton.can_focus = p.canGoNext;
        this._nextButton.opacity = p.canGoNext ? 255 : 90;
        const canPlayPause = p.status === 'Playing' ? p.canPause : p.canPlay;
        this._playButton.reactive = canPlayPause;
        this._playButton.can_focus = canPlayPause;
        this._playButton.opacity = canPlayPause ? 255 : 90;
        const playIcon = p.status === 'Playing'
            ? 'media-playback-pause-symbolic' : 'media-playback-start-symbolic';
        const playChild = this._playButton.get_child();
        if (playChild.icon_name !== playIcon)
            playChild.icon_name = playIcon;
        this._playButton.accessible_name = p.status === 'Playing' ? 'Pause' : 'Play';

        // Seek
        this._seekSlider.reactive = p.canSeek;
        this._seekBin.opacity = p.canSeek ? 255 : 160;
        this._seekBin.reactive = p.canSeek;
        this._seekBin.can_focus = p.canSeek;
        this._totalLabel.text = formatTime(p.lengthSeconds);

        // Volume (MPRIS)
        this._updatingSliders = true;
        this._playerVolSlider.value = Math.max(0, Math.min(1, p.volume));
        this._updatingSliders = false;
        this._playerVolLabel.text = `${Math.round(Math.max(0, Math.min(1, p.volume)) * 100)}%`;

        this._loadArt(p);
        if (!p.canSeek) {
            this._elapsedLabel.text = '—';
        } else if (!this._positionTimer) {
            this._queryPosition();
        }
        this._ensureCava();
    }

    _showEmptyState() {
        this._emptyBox.show();
        this._playerArea.hide();
    }

    _callActive(method) {
        const p = this._player;
        if (!p)
            return;
        try {
            p.proxy.call(method, null, Gio.DBusCallFlags.NONE, 1500, null, (proxy, res) => {
                try {
                    proxy.call_finish(res);
                } catch (e) {
                    // player may have exited; property refresh will follow
                }
            });
        } catch (e) {
            console.warn(`Obsidian: MPRIS ${method} failed: ${e.message}`);
        }
    }

    _queuePlayerVolume(value) {
        const p = this._player;
        if (!p)
            return;
        const v = Math.max(0, Math.min(1, value));
        this._playerVolLabel.text = `${Math.round(v * 100)}%`;
        if (this._volumeDebounce) {
            GLib.source_remove(this._volumeDebounce);
            this._volumeDebounce = 0;
        }
        this._volumeDebounce = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 110, () => {
            this._volumeDebounce = 0;
            const player = this._player;
            if (!player)
                return GLib.SOURCE_REMOVE;
            try {
                Gio.DBus.session.call(player.name, MPRIS_PATH,
                    'org.freedesktop.DBus.Properties', 'Set',
                    new GLib.Variant('(ssv)', [MPRIS_PLAYER_IFACE, 'Volume',
                        new GLib.Variant('d', v)]),
                    null, Gio.DBusCallFlags.NONE, 1500, null, (conn, res) => {
                        try {
                            conn.call_finish(res);
                        } catch (_e) {
                            // ignore
                        }
                    });
            } catch (_e) {
                // ignore
            }
            return GLib.SOURCE_REMOVE;
        });
    }

    _seekToSlider() {
        const p = this._player;
        if (!p || !p.canSeek || !p.trackId || p.lengthSeconds <= 0)
            return;
        const targetUs = Math.round(this._seekSlider.value * p.lengthSeconds * 1e6);
        try {
            Gio.DBus.session.call(p.name, MPRIS_PATH, MPRIS_PLAYER_IFACE, 'SetPosition',
                new GLib.Variant('(ox)', [p.trackId, targetUs]),
                null, Gio.DBusCallFlags.NONE, 1500, null, (conn, res) => {
                    try {
                        conn.call_finish(res);
                    } catch (_e) {
                        // ignore
                    }
                });
        } catch (_e) {
            // ignore
        }
    }

    // ------------------------------------------------------------ position
    _startPositionTimer() {
        if (this._positionTimer)
            return;
        this._positionTimer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 1000, () => {
            if (!this._visible) {
                this._positionTimer = 0;
                return GLib.SOURCE_REMOVE;
            }
            const p = this._player;
            if (p && p.status === 'Playing')
                this._queryPosition();
            return GLib.SOURCE_CONTINUE;
        });
    }

    _stopPositionTimer() {
        if (this._positionTimer) {
            GLib.source_remove(this._positionTimer);
            this._positionTimer = 0;
        }
    }

    _queryPosition() {
        const p = this._player;
        if (!p || this._positionQueryBusy || !this._visible)
            return;
        this._positionQueryBusy = true;
        try {
            Gio.DBus.session.call(p.name, MPRIS_PATH, 'org.freedesktop.DBus.Properties', 'Get',
                new GLib.Variant('(ss)', [MPRIS_PLAYER_IFACE, 'Position']),
                new GLib.VariantType('(v)'), Gio.DBusCallFlags.NONE, 1200, null,
                (conn, res) => {
                    this._positionQueryBusy = false;
                    let posUs = null;
                    try {
                        posUs = conn.call_finish(res).recursiveUnpack()[0];
                    } catch (_e) {
                        return;
                    }
                    if (typeof posUs !== 'number' || !this._visible)
                        return;
                    const cur = this._player;
                    if (!cur || cur.name !== p.name)
                        return;
                    const pos = posUs / 1e6;
                    const len = cur.lengthSeconds;
                    if (pos >= 0) {
                        this._elapsedLabel.text = formatTime(pos);
                        if (len > 0) {
                            this._totalLabel.text = formatTime(len);
                            if (!this._seeking) {
                                this._updatingSliders = true;
                                this._seekSlider.value = Math.max(0, Math.min(1, pos / len));
                                this._updatingSliders = false;
                            }
                        }
                    }
                    // refresh cached volume if player changed it externally
                    this._refreshPlayerVolumeFromProps(cur);
                });
        } catch (_e) {
            this._positionQueryBusy = false;
        }
    }

    _refreshPlayerVolumeFromProps(player) {
        try {
            const v = player.proxy.get_cached_property('Volume');
            if (!v)
                return;
            const vol = Math.max(0, Math.min(1, v.get_double()));
            if (Math.abs(vol - this._playerVolSlider.value) > 0.005) {
                this._updatingSliders = true;
                this._playerVolSlider.value = vol;
                this._updatingSliders = false;
            }
            this._playerVolLabel.text = `${Math.round(vol * 100)}%`;
        } catch (_e) {
            // ignore
        }
    }

    // ------------------------------------------------------------ artwork
    _artCacheDir() {
        const dir = GLib.build_filenamev([GLib.get_user_cache_dir(), 'obsidian-rice']);
        GLib.mkdir_with_parents(dir, 0o700);
        return dir;
    }

    _loadArt(player) {
        if (this._artLoadedFor === player.artUrl) {
            return;
        }
        this._artLoadedFor = player.artUrl;
        const token = ++this._artToken;
        const url = player.artUrl;
        const clear = () => {
            if (token !== this._artToken)
                return;
            try {
                this._artBin.set_style('');
            } catch (_e) {
                // ignore
            }
            this._artFallback.show();
        };
        if (!url) {
            clear();
            return;
        }
        const applyPixbuf = (pixbuf) => {
            if (token !== this._artToken)
                return;
            try {
                const hash = GLib.compute_checksum_for_string(GLib.ChecksumType.SHA256, url, -1)
                    .substring(0, 16);
                const cachePath = GLib.build_filenamev([this._artCacheDir(), `art-${hash}.png`]);
                pixbuf.savev(cachePath, 'png', [], []);
                this._artFallback.hide();
                this._artBin.set_style(`background-image: url("file://${cachePath}"); background-size: cover;`);
                this._pruneArtCache(cachePath);
            } catch (e) {
                clear();
            }
        };

        if (url.startsWith('file://')) {
            try {
                const path = Gio.File.new_for_uri(url).get_path();
                if (!path || !GLib.file_test(path, GLib.FileTest.IS_REGULAR)) {
                    clear();
                    return;
                }
                const pixbuf = GdkPixbuf.Pixbuf.new_from_file_at_scale(path, ART_SIZE, ART_SIZE, true);
                if (pixbuf)
                    applyPixbuf(pixbuf);
                else
                    clear();
            } catch (_e) {
                clear();
            }
            return;
        }
        if (url.startsWith('https://')) {
            try {
                if (!this._soup)
                    this._soup = new Soup.Session({
                        idle_timeout: 8,
                        timeout: 8,
                        user_agent: 'ObsidianGNOME/1.0',
                    });
                const msg = Soup.Message.new('GET', url);
                if (!msg) {
                    clear();
                    return;
                }
                this._soup.send_and_read_async(msg, GLib.PRIORITY_LOW, null, (session, res) => {
                    if (token !== this._artToken)
                        return;
                    try {
                        const bytes = session.send_and_read_finish(res);
                        const status = msg.get_status();
                        if (status !== Soup.Status.OK) {
                            clear();
                            return;
                        }
                        if (bytes.get_size() === 0 || bytes.get_size() > 5 * 1024 * 1024) {
                            clear();
                            return;
                        }
                        const stream = Gio.MemoryInputStream.new_from_bytes(bytes);
                        const pixbuf = GdkPixbuf.Pixbuf.new_from_stream_at_scale(stream, ART_SIZE, ART_SIZE, true, null);
                        if (pixbuf)
                            applyPixbuf(pixbuf);
                        else
                            clear();
                    } catch (_e) {
                        clear();
                    }
                });
            } catch (_e) {
                clear();
            }
            return;
        }
        clear(); // http:// and unknown schemes are not fetched
    }

    _pruneArtCache(keepPath) {
        try {
            const dir = Gio.File.new_for_path(this._artCacheDir());
            const entries = [];
            const e = dir.enumerate_children('standard::name', Gio.FileQueryInfoFlags.NONE, null);
            let info;
            while ((info = e.next_file(null)) !== null) {
                const name = info.get_name();
                if (!name.startsWith('art-'))
                    continue;
                const p = GLib.build_filenamev([dir.get_path(), name]);
                if (p === keepPath)
                    continue;
                entries.push(p);
            }
            e.close(null);
            // keep at most 8 cached covers
            if (entries.length > 7) {
                entries.sort();
                for (const p of entries.slice(0, entries.length - 7)) {
                    try {
                        Gio.File.new_for_path(p).delete(null);
                    } catch (_e) {
                        // ignore
                    }
                }
            }
        } catch (_e) {
            // best effort
        }
    }

    // --------------------------------------------------------------- CAVA
    _writeCavaConfig() {
        const bars = Math.max(16, Math.min(64, this._settings.get_int('cava-bars')));
        const fps = Math.max(15, Math.min(60, this._settings.get_int('cava-framerate')));
        const dir = GLib.build_filenamev([GLib.get_user_cache_dir(), 'obsidian-rice']);
        GLib.mkdir_with_parents(dir, 0o700);
        const path = GLib.build_filenamev([dir, 'cava.conf']);
        const conf = `[general]
bars = ${bars}
framerate = ${fps}
autosens = 1
sensitivity = 100
lower_cutoff_freq = 50
higher_cutoff_freq = 12000
sleep_timer = 0
[input]
method = pipewire
source = auto
[output]
method = raw
raw_target = /dev/stdout
data_format = ascii
ascii_max_range = 100
bar_delimiter = 59
frame_delimiter = 10
`;
        GLib.file_set_contents(path, conf);
        return path;
    }

    _ensureCava() {
        if (!this._visible)
            return;
        if (!this._settings.get_boolean('cava-enabled')) {
            this._showSpectrumMessage('Visualiser disabled');
            return;
        }
        if (this._cavaRunning || this._cavaProc)
            return;
        if (this._cavaError) {
            this._showSpectrumMessage('Visualiser unavailable');
            return;
        }
        this._startCava();
    }

    _startCava() {
        this._stopCava();
        let cfgPath;
        try {
            cfgPath = this._writeCavaConfig();
        } catch (e) {
            this._cavaError = true;
            this._showSpectrumMessage('Visualiser unavailable');
            return;
        }
        try {
            this._cavaProc = Gio.Subprocess.new(['cava', '-p', cfgPath],
                Gio.SubprocessFlags.STDOUT_PIPE | Gio.SubprocessFlags.STDERR_SILENCE);
            this._cavaStream = new Gio.DataInputStream({
                base_stream: this._cavaProc.get_stdout_pipe(),
            });
            this._cavaRunning = true;
            this._cavaError = false;
            this._cavaRetryCount = 0;
            this._spectrumMessage.hide();
            this._readCavaLine();
            this._cavaWatch = this._cavaProc.wait_async(null, (_p, res) => {
                try {
                    this._cavaProc?.wait_finish(res);
                } catch (_e) {
                    // ignore
                }
                if (this._cavaRunning)
                    this._onCavaEnded();
            });
        } catch (e) {
            console.warn(`Obsidian: CAVA could not start: ${e.message}`);
            this._onCavaEnded();
        }
    }

    _readCavaLine() {
        const stream = this._cavaStream;
        if (!stream || !this._cavaRunning)
            return;
        stream.read_line_async(GLib.PRIORITY_DEFAULT, null, (s, res) => {
            if (!this._cavaRunning || this._cavaStream !== s)
                return;
            let line = null;
            try {
                const out = s.read_line_finish_utf8(res);
                line = Array.isArray(out) ? out[0] : out;
            } catch (_e) {
                line = null;
            }
            if (line === null || line === undefined) {
                this._onCavaEnded();
                return;
            }
            this._parseCavaLine(line);
            this._readCavaLine();
        });
    }

    _parseCavaLine(line) {
        const parts = line.trim().split(';').filter(p => p.length > 0);
        if (parts.length < 8)
            return;
        const bars = [];
        for (const p of parts) {
            const n = Number(p);
            if (!Number.isFinite(n))
                return;
            bars.push(Math.max(0, Math.min(1, n / 100)));
        }
        if (bars.length > 64)
            bars.length = 64;
        this._bars = bars;
        this._cavaError = false;
        this._spectrumMessage.hide();
        this._spectrum.setBars(bars);
    }

    _onCavaEnded() {
        const wasRunning = this._cavaRunning;
        this._cavaRunning = false;
        this._cavaProc = null;
        this._cavaStream = null;
        this._bars = [];
        this._spectrum.setBars([]);
        if (!wasRunning)
            return;
        if (this._visible && !this._cavaError) {
            if (this._cavaRetryCount < 1) {
                this._cavaRetryCount++;
                this._showSpectrumMessage('Visualiser unavailable');
                this._cavaRetryId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 2000, () => {
                    this._cavaRetryId = 0;
                    if (this._visible && this._player && !this._cavaRunning)
                        this._startCava();
                    return GLib.SOURCE_REMOVE;
                });
            } else {
                this._cavaError = true;
                this._showSpectrumMessage('Visualiser unavailable');
            }
        }
    }

    _showSpectrumMessage(text) {
        this._spectrumMessage.text = text;
        this._spectrumMessage.show();
    }

    _stopCava() {
        if (this._cavaRetryId) {
            GLib.source_remove(this._cavaRetryId);
            this._cavaRetryId = 0;
        }
        const wasRunning = this._cavaRunning;
        this._cavaRunning = false;
        this._bars = [];
        this._spectrum.setBars([]);
        this._cavaRetryCount = 0;
        this._cavaError = false;
        if (this._cavaProc) {
            const proc = this._cavaProc;
            this._cavaProc = null;
            try {
                proc.send_signal(15);
            } catch (_e) {
                // process may already be gone
            }
            GLib.timeout_add(GLib.PRIORITY_DEFAULT, 400, () => {
                try {
                    if (!proc.get_if_exited())
                        proc.force_exit();
                } catch (_e) {
                    // ignore
                }
                return GLib.SOURCE_REMOVE;
            });
            try {
                proc.wait_async(null, () => {});
            } catch (_e) {
                // ignore
            }
        }
        this._cavaStream = null;
        this._spectrumMessage.hide();
    }

    // ------------------------------------------------------------- open/close
    show() {
        if (this._visible)
            return;
        this._visible = true;
        this._cavaError = false;
        this._cavaRetryCount = 0;
        this._selectActive();
        this._refreshUI();
        this.actor.show();
        try {
            this.actor.grab_key_focus();
        } catch (_e) {
            // keyboard Escape is also handled by the extension keybinding
        }
        this._startPositionTimer();
        this._queryPosition();
        if (this._player)
            this._ensureCava();
    }

    hide() {
        if (!this._visible)
            return;
        this._visible = false;
        this._seeking = false;
        this._stopPositionTimer();
        if (this._volumeDebounce) {
            GLib.source_remove(this._volumeDebounce);
            this._volumeDebounce = 0;
        }
        this._stopCava();
        this.actor.hide();
        try {
            global.stage.set_key_focus(null);
        } catch (_e) {
            // ignore
        }
    }

    get visible() {
        return this._visible;
    }

    destroy() {
        this.hide();
        if (this._busWatchId) {
            Gio.DBus.session.signal_unsubscribe(this._busWatchId);
            this._busWatchId = 0;
        }
        for (const [obj, id] of this._signalIds) {
            try {
                obj.disconnect(id);
            } catch (_e) {
                // ignore
            }
        }
        this._signalIds = [];
        this._players.clear();
        if (this._soup) {
            try {
                this._soup.abort();
            } catch (_e) {
                // ignore
            }
            this._soup = null;
        }
        this.actor.destroy();
    }
}
