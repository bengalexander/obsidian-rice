// Obsidian — Dynamic Island around the panel clock.
//
// Works on top of GNOME's native centre DateMenuButton (so clicking still
// opens the native calendar / notification popover):
//   - compact:  [ 17:42 ]
//   - hover:    [ 17:42   Friday, 25 December ]        (or now-playing row)
//   - media:    [ ♪  17:42  Track — Artist  ▂▄▆▆▄▂ ]  cover art on the left,
//               6-bar live equaliser on the right, auto-expands on track
//               change and stays while playing or hovered.
//
// Width changes are animated in small steps (180 ms, ease-out) by resizing a
// clipped St.Bin inside the native clock box; the shell panel re-centres the
// island automatically.

import Clutter from 'gi://Clutter';
import GdkPixbuf from 'gi://GdkPixbuf';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Pango from 'gi://Pango';
import Soup from 'gi://Soup';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

const DAYS = ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday'];
const MONTHS = ['January', 'February', 'March', 'April', 'May', 'June',
    'July', 'August', 'September', 'October', 'November', 'December'];

function todayString() {
    const now = new Date();
    return `${DAYS[now.getDay()]}, ${now.getDate()} ${MONTHS[now.getMonth()]}`;
}

const EqBars = GObject.registerClass(
class ObsidianEqBars extends St.DrawingArea {
    _init(width, height, count = 3) {
        super._init({
            style_class: 'obsidian-eq',
            width,
            height,
            reactive: false,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._count = count;
        this._active = false;
        this._phase = 0;
        this.connect('repaint', area => this._draw(area));
    }

    setActive(active) {
        if (this._active === active)
            return;
        this._active = active;
        this.queue_repaint();
    }

    setPhase(phase) {
        this._phase = phase;
        this.queue_repaint();
    }

    _draw(area) {
        const cr = area.get_context();
        const [w, h] = area.get_surface_size();
        const count = Math.max(1, this._count);
        const gap = count > 3 ? 2 : Math.max(2, Math.floor(w / 7));
        const barW = Math.max(2, Math.floor((w - gap * (count - 1)) / count));
        const total = barW * count + gap * (count - 1);
        const offset = Math.max(0, Math.floor((w - total) / 2));
        cr.setSourceRGBA(0.93, 0.93, 0.93, 0.95);
        for (let i = 0; i < count; i++) {
            let level;
            if (this._active)
                level = 0.28 + 0.68 * Math.abs(Math.sin(this._phase + i * 0.95));
            else
                level = 0.28;
            const bh = Math.max(3, Math.round(h * level));
            cr.rectangle(offset + i * (barW + gap), h - bh, barW, bh);
        }
        cr.fill();
        cr.$dispose();
    }
});

const ISLAND_ART_SIZE = 96;
const MARQUEE_GAP = 20; // px between repeated title/artist copies

export class DynamicIsland {
    /** @param {() => (object|null)} mediaProvider returns {title, artist, status} or null */
    constructor(mediaProvider, settings = null) {
        this._mediaProvider = mediaProvider ?? (() => null);
        this._settings = settings;
        this._dateMenu = Main.panel.statusArea.dateMenu;
        this._clockBox = this._dateMenu?.get_first_child?.() ?? null;
        if (!this._clockBox)
            throw new Error('clock-display box not found');

        this._media = null;
        this._mediaSignature = '';
        this._hovering = false;
        this._autoExpanded = false;
        this._autoTimer = 0;
        this._animTimer = 0;
        this._animFrom = 0;
        this._animTo = 0;
        this._animStart = 0;
        this._animExpand = false;
        this._eqTimer = 0;
        this._marqueeTimer = 0;
        this._marqueeStart = 0;
        this._marqueeTextW = 0;
        this._marqueeOverflow = false;
        this._expanded = false;
        this._artToken = 0;
        this._artUrl = null;
        this._artLoadedFor = null;
        this._soup = null;
        this._signalIds = [];
        this._destroyed = false;

        // Cover art occupies the left side of the dynamic island (left of the
        // clock) whenever a media player is present. No left equaliser.
        this._clockArt = new St.Bin({
            style_class: 'obsidian-island-art obsidian-island-clock-art',
            width: 22,
            height: 22,
            y_align: Clutter.ActorAlign.CENTER,
            clip_to_allocation: true,
            visible: false,
        });
        this._clockArtFallback = new St.Icon({
            icon_name: 'audio-x-generic-symbolic',
            style_class: 'obsidian-island-art-icon',
            x_align: Clutter.ActorAlign.CENTER,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._clockArt.set_child(this._clockArtFallback);
        this._clockBox.insert_child_at_index(this._clockArt, 0);

        // Expandable section appended after the clock label.
        this._expandedBin = new St.Bin({
            style_class: 'obsidian-island-expand',
            clip_to_allocation: true,
            y_align: Clutter.ActorAlign.CENTER,
            width: 0,
            opacity: 0,
            visible: true,
        });
        this._expandedBox = new St.BoxLayout({
            style_class: 'obsidian-island-expand-box',
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._dateLabel = new St.Label({
            style_class: 'obsidian-island-text',
            text: todayString(),
            y_align: Clutter.ActorAlign.CENTER,
        });
        const MEDIA_WIDTH = 168;
        // Horizontal ScrollView gives us a real clipping viewport whose child
        // is allocated at its full natural width (unlike St.Bin, which can
        // allocate the label at viewport width and truncate the text layout).
        this._mediaClip = new St.ScrollView({
            style_class: 'obsidian-island-marquee',
            width: MEDIA_WIDTH,
            hscrollbar_policy: St.PolicyType.NEVER,
            vscrollbar_policy: St.PolicyType.NEVER,
            enable_mouse_scrolling: false,
            overlay_scrollbars: true,
            reactive: false,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._mediaScroller = new St.BoxLayout({
            x_expand: false,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._mediaLabel = new St.Label({
            style_class: 'obsidian-island-text obsidian-island-track',
            text: '',
            x_expand: false,
            x_align: Clutter.ActorAlign.START,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._mediaLabel.clutter_text.ellipsize = Pango.EllipsizeMode.END;
        this._mediaLabel.clutter_text.single_line_mode = true;
        this._mediaTrail = new St.Widget({ width: 0 });
        this._mediaLabel2 = new St.Label({
            style_class: 'obsidian-island-text obsidian-island-track',
            text: '',
            x_expand: false,
            x_align: Clutter.ActorAlign.START,
            y_align: Clutter.ActorAlign.CENTER,
            visible: false,
        });
        this._mediaLabel2.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
        this._mediaLabel2.clutter_text.single_line_mode = true;
        this._mediaScroller.add_child(this._mediaLabel);
        this._mediaScroller.add_child(this._mediaTrail);
        this._mediaScroller.add_child(this._mediaLabel2);
        this._mediaClip.set_child(this._mediaScroller);
        this._expandedEq = new EqBars(28, 15, 6);
        this._expandedEq.visible = false;

        this._expandedBox.add_child(this._dateLabel);
        this._expandedBox.add_child(this._mediaClip);
        this._expandedBox.add_child(this._expandedEq);
        this._expandedBin.set_child(this._expandedBox);
        this._clockBox.add_child(this._expandedBin);

        this._connect();
        this.notifyMediaChanged();
    }

    _track(obj, id) {
        this._signalIds.push([obj, id]);
    }

    _connect() {
        const dm = this._dateMenu;
        this._track(dm, dm.connect('enter-event', () => {
            this._hovering = true;
            this._refreshExpanded();
            return Clutter.EVENT_PROPAGATE;
        }));
        this._track(dm, dm.connect('leave-event', () => {
            this._hovering = false;
            this._refreshExpanded();
            return Clutter.EVENT_PROPAGATE;
        }));
        if (dm.menu) {
            this._track(dm.menu, dm.menu.connect('open-state-changed', (_menu, isOpen) => {
                // Keep the island compact while the calendar popover is open.
                if (isOpen) {
                    this._hovering = false;
                    this._autoExpanded = false;
                    if (this._autoTimer) {
                        GLib.source_remove(this._autoTimer);
                        this._autoTimer = 0;
                    }
                    this._refreshExpanded();
                }
            }));
        }
    }

    /** Called by the extension whenever MPRIS state may have changed. */
    notifyMediaChanged() {
        if (this._destroyed)
            return;
        let media = null;
        try {
            media = this._mediaProvider();
        } catch (_e) {
            media = null;
        }
        this._media = media && media.title !== undefined ? media : null;

        const sig = this._media
            ? `${this._media.title}|${this._media.artist}|${this._media.status}|${this._media.artUrl ?? ''}`
            : '';
        const status = this._media?.status ?? '';
        const playing = status === 'Playing';

        this._expandedEq.setActive(playing);
        this._updateArt(this._media);
        this._ensureEqTimer();

        if (this._media) {
            const artist = this._media.artist ? ` — ${this._media.artist}` : '';
            const labelText = `${this._media.title || 'Unknown title'}${artist}`;
            this._mediaLabel.text = labelText;
            this._mediaLabel2.text = labelText;
            this._updateMarquee();
            // Auto-expand briefly when playback starts or the track changes.
            if (sig !== this._mediaSignature && playing) {
                this._autoExpanded = true;
                if (this._autoTimer) {
                    GLib.source_remove(this._autoTimer);
                    this._autoTimer = 0;
                }
                this._autoTimer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 4500, () => {
                    this._autoTimer = 0;
                    this._autoExpanded = false;
                    if (!this._destroyed)
                        this._refreshExpanded();
                    return GLib.SOURCE_REMOVE;
                });
            }
        } else {
            if (this._autoTimer) {
                GLib.source_remove(this._autoTimer);
                this._autoTimer = 0;
            }
            this._autoExpanded = false;
            this._mediaLabel.text = '';
            this._mediaLabel2.text = '';
            this._updateMarquee();
        }
        this._mediaSignature = sig;
        this._refreshExpanded();
    }

    _refreshExpanded() {
        if (this._destroyed)
            return;
        const media = this._media;
        const showMedia = !!media;
        const playing = media?.status === 'Playing';
        // While music is playing the island stays expanded with the live
        // now-playing row and animated equaliser.
        const expand = this._hovering || this._autoExpanded || playing;

        this._dateLabel.visible = !showMedia;
        this._clockArt.visible = showMedia;
        this._mediaClip.visible = showMedia;
        this._expandedEq.visible = showMedia;

        if (!showMedia) {
            if (expand)
                this._dateLabel.text = todayString();
        }
        this._expanded = expand;
        this._setExpanded(expand);
        this._syncMarquee();
    }

    // ------------------------------------------------------- marquee text
    _animationsEnabled() {
        const own = !this._settings || this._settings.get_boolean('animation-enabled');
        return own && St.Settings.get().enable_animations;
    }

    _updateMarquee() {
        if (!this._mediaLabel || !this._mediaClip)
            return;
        const viewport = 168;
        const text = this._mediaLabel.text || '';
        this._resetMarquee();
        // Measure the full single-line text with no fixed width/ellipsis.
        this._mediaLabel.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
        this._mediaLabel.set_width(-1);
        const [, natural] = this._mediaLabel.get_preferred_width(-1);
        const textW = Math.max(0, Math.ceil(natural));
        this._marqueeTextW = textW;
        const overflow = !!text && textW > viewport;
        this._marqueeOverflow = overflow;

        this._applyMarqueeWidth(overflow && this._animationsEnabled());
        this._syncMarquee();
    }

    _applyMarqueeWidth(scrolling) {
        if (!this._mediaLabel || !this._mediaTrail || !this._mediaLabel2)
            return;
        const viewport = 168;
        const gap = MARQUEE_GAP;
        if (scrolling) {
            // Two identical copies separated by a gap: wrapping the scroll
            // offset from (textW + gap) back to 0 is visually seamless, so
            // the text scrolls continuously like a looping LED ticker.
            this._mediaLabel.x_align = Clutter.ActorAlign.START;
            this._mediaLabel2.x_align = Clutter.ActorAlign.START;
            for (const label of [this._mediaLabel, this._mediaLabel2]) {
                label.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
                label.set_width(this._marqueeTextW);
            }
            this._mediaTrail.set_width(gap);
            this._mediaLabel2.show();
        } else {
            // Short titles fit inside the viewport, so centre them; only an
            // overflowing title (animations disabled) is left-aligned/ellipsized.
            this._mediaLabel.x_align = this._marqueeOverflow
                ? Clutter.ActorAlign.START
                : Clutter.ActorAlign.CENTER;
            this._mediaLabel.clutter_text.ellipsize = Pango.EllipsizeMode.END;
            this._mediaLabel.set_width(viewport);
            this._mediaLabel2.hide();
            this._mediaTrail.set_width(0);
            this._resetMarquee();
        }
    }

    _syncMarquee() {
        if (!this._mediaLabel || !this._mediaClip)
            return;
        const animate = this._animationsEnabled();
        this._applyMarqueeWidth(this._marqueeOverflow && animate);
        const needed = !this._destroyed && this._expanded && !!this._media &&
            this._marqueeOverflow && animate;
        if (needed && !this._marqueeTimer) {
            this._marqueeStart = GLib.get_monotonic_time();
            this._marqueeTimer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 33, () => {
                if (this._destroyed || !this._media || !this._marqueeOverflow ||
                    !this._expanded || !this._animationsEnabled()) {
                    this._marqueeTimer = 0;
                    this._resetMarquee();
                    return GLib.SOURCE_REMOVE;
                }
                const elapsed = (GLib.get_monotonic_time() - this._marqueeStart) / 1e6;
                const speed = 34; // px/sec
                const gap = MARQUEE_GAP; // gap between repeated copies
                const cycle = Math.max(1, this._marqueeTextW + gap);
                const offset = Math.floor((elapsed * speed) % cycle);
                try {
                    const adj = this._mediaClip.get_hadjustment();
                    if (adj)
                        adj.set_value(offset);
                } catch (_e) {
                    // ignore
                }
                return GLib.SOURCE_CONTINUE;
            });
        } else if (!needed && this._marqueeTimer) {
            GLib.source_remove(this._marqueeTimer);
            this._marqueeTimer = 0;
            this._resetMarquee();
        } else if (!needed) {
            this._resetMarquee();
        }
    }

    _resetMarquee() {
        if (this._mediaLabel)
            this._mediaLabel.translation_x = 0;
        try {
            const adj = this._mediaClip?.get_hadjustment?.();
            if (adj)
                adj.set_value(0);
        } catch (_e) {
            // ignore
        }
    }

    _setExpanded(expand) {
        const [, target] = this._expandedBox.get_preferred_width(-1);
        const to = expand ? Math.max(0, Math.ceil(target)) + 4 : 0;

        if (!expand && this._expandedBin.width <= 1 && !this._animTimer) {
            this._expandedBin.set_width(0);
            this._expandedBin.opacity = 0;
            this._ensureEqTimer();
            return;
        }
        if (expand && !this._animTimer &&
            this._expandedBin.width === to && this._expandedBin.opacity === 255) {
            return;
        }

        if (this._animTimer) {
            GLib.source_remove(this._animTimer);
            this._animTimer = 0;
        }
        this._animFrom = Math.round(this._expandedBin.width);
        this._animTo = to;
        this._animExpand = expand;
        this._animStart = GLib.get_monotonic_time();
        const durationUs = 180 * 1000;

        const tick = () => {
            const elapsed = GLib.get_monotonic_time() - this._animStart;
            let p = Math.min(1, elapsed / durationUs);
            const eased = 1 - Math.pow(1 - p, 3);
            const w = Math.round(this._animFrom + (this._animTo - this._animFrom) * eased);
            this._expandedBin.set_width(w);
            const op = expand ? Math.min(1, p * 1.6) : Math.max(0, 1 - p);
            this._expandedBin.opacity = Math.round(op * 255);
            if (p >= 1) {
                this._animTimer = 0;
                this._expandedBin.set_width(this._animTo);
                this._expandedBin.opacity = expand ? 255 : 0;
                this._ensureEqTimer();
                return GLib.SOURCE_REMOVE;
            }
            return GLib.SOURCE_CONTINUE;
        };
        this._animTimer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 16, tick);
        tick();
    }

    // ----------------------------------------------------------- cover art
    _artCacheDir() {
        const dir = GLib.build_filenamev([GLib.get_user_cache_dir(), 'obsidian-rice']);
        GLib.mkdir_with_parents(dir, 0o700);
        return dir;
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
                if (p !== keepPath)
                    entries.push(p);
            }
            e.close(null);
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

    _updateArt(media) {
        const url = media?.artUrl || '';
        if (url === this._artUrl)
            return;
        this._artUrl = url;
        const token = ++this._artToken;
        const clear = () => {
            if (token !== this._artToken || this._destroyed)
                return;
            try {
                this._clockArt.set_style('');
            } catch (_e) {
                // ignore
            }
            this._clockArtFallback.show();
        };
        if (!url) {
            clear();
            return;
        }
        const hash = GLib.compute_checksum_for_string(GLib.ChecksumType.SHA256, url, -1)
            .substring(0, 16);
        const cachePath = GLib.build_filenamev([this._artCacheDir(), `art-${hash}.png`]);
        const applyPath = (path) => {
            if (token !== this._artToken || this._destroyed)
                return;
            try {
                this._clockArtFallback.hide();
                this._clockArt.set_style(
                    `background-image: url("file://${path}"); background-size: cover; background-position: center;`);
                this._pruneArtCache(path);
            } catch (_e) {
                clear();
            }
        };
        if (GLib.file_test(cachePath, GLib.FileTest.IS_REGULAR)) {
            applyPath(cachePath);
            return;
        }
        if (url.startsWith('file://')) {
            try {
                const path = Gio.File.new_for_uri(url).get_path();
                if (!path || !GLib.file_test(path, GLib.FileTest.IS_REGULAR)) {
                    clear();
                    return;
                }
                const pixbuf = GdkPixbuf.Pixbuf.new_from_file_at_scale(path, ISLAND_ART_SIZE, ISLAND_ART_SIZE, true);
                if (!pixbuf) {
                    clear();
                    return;
                }
                pixbuf.savev(cachePath, 'png', [], []);
                applyPath(cachePath);
            } catch (_e) {
                clear();
            }
            return;
        }
        if (url.startsWith('https://')) {
            try {
                if (!this._soup) {
                    this._soup = new Soup.Session({
                        idle_timeout: 8,
                        timeout: 8,
                        user_agent: 'ObsidianGNOME/1.0',
                    });
                }
                const msg = Soup.Message.new('GET', url);
                if (!msg) {
                    clear();
                    return;
                }
                this._soup.send_and_read_async(msg, GLib.PRIORITY_LOW, null, (session, res) => {
                    if (token !== this._artToken || this._destroyed)
                        return;
                    try {
                        const bytes = session.send_and_read_finish(res);
                        if (msg.get_status() !== Soup.Status.OK) {
                            clear();
                            return;
                        }
                        if (bytes.get_size() === 0 || bytes.get_size() > 5 * 1024 * 1024) {
                            clear();
                            return;
                        }
                        const stream = Gio.MemoryInputStream.new_from_bytes(bytes);
                        const pixbuf = GdkPixbuf.Pixbuf.new_from_stream_at_scale(
                            stream, ISLAND_ART_SIZE, ISLAND_ART_SIZE, true, null);
                        if (!pixbuf) {
                            clear();
                            return;
                        }
                        pixbuf.savev(cachePath, 'png', [], []);
                        applyPath(cachePath);
                    } catch (_e) {
                        clear();
                    }
                });
            } catch (_e) {
                clear();
            }
            return;
        }
        clear();
    }

    _ensureEqTimer() {
        const playing = this._media?.status === 'Playing';
        const needed = !this._destroyed && playing && !!this._media;
        if (needed && !this._eqTimer) {
            this._eqTimer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 110, () => {
                if (this._destroyed || this._media?.status !== 'Playing') {
                    this._eqTimer = 0;
                    return GLib.SOURCE_REMOVE;
                }
                const phase = (GLib.get_monotonic_time() / 1000 / 230) % (2 * Math.PI * 10);
                this._expandedEq.setPhase(phase);
                return GLib.SOURCE_CONTINUE;
            });
        } else if (!needed && this._eqTimer) {
            GLib.source_remove(this._eqTimer);
            this._eqTimer = 0;
        }
    }

    destroy() {
        this._destroyed = true;
        if (this._autoTimer) {
            GLib.source_remove(this._autoTimer);
            this._autoTimer = 0;
        }
        if (this._animTimer) {
            GLib.source_remove(this._animTimer);
            this._animTimer = 0;
        }
        if (this._eqTimer) {
            GLib.source_remove(this._eqTimer);
            this._eqTimer = 0;
        }
        if (this._marqueeTimer) {
            GLib.source_remove(this._marqueeTimer);
            this._marqueeTimer = 0;
        }
        for (const [obj, id] of this._signalIds) {
            try {
                obj.disconnect(id);
            } catch (_e) {
                // already gone
            }
        }
        this._signalIds = [];
        for (const actor of [this._clockArt, this._expandedBin]) {
            try {
                actor?.destroy();
            } catch (_e) {
                // already gone
            }
        }
        this._clockArt = null;
        this._clockArtFallback = null;
        this._expandedBin = null;
        this._expandedBox = null;
        this._mediaClip = null;
        this._mediaScroller = null;
        this._mediaTrail = null;
        this._mediaLabel = null;
        this._mediaLabel2 = null;
        this._clockBox = null;
        this._dateMenu = null;
    }
}
