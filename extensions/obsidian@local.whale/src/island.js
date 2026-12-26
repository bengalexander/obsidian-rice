// Obsidian — Dynamic Island around the panel clock.
//
// Works on top of GNOME's native centre DateMenuButton (so clicking still
// opens the native calendar / notification popover):
//   - compact:  [ 17:42 ]
//   - hover:    [ 17:42   Friday, 25 December ]        (or now-playing row)
//   - media:    [ ▂▄▆  17:42  ♪  Track — Artist ]      live equaliser, auto
//               expands for a few seconds on track change, stays while hovered.
//
// Width changes are animated in small steps (180 ms, ease-out) by resizing a
// clipped St.Bin inside the native clock box; the shell panel re-centres the
// island automatically.

import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Pango from 'gi://Pango';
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
    _init(size) {
        super._init({
            style_class: 'obsidian-eq',
            width: size,
            height: size,
            reactive: false,
            y_align: Clutter.ActorAlign.CENTER,
        });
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
        const count = 3;
        const gap = Math.max(2, Math.floor(w / 7));
        const barW = Math.max(2, Math.floor((w - gap * (count - 1)) / count));
        cr.setSourceRGBA(0.93, 0.93, 0.93, 0.95);
        for (let i = 0; i < count; i++) {
            let level;
            if (this._active)
                level = 0.28 + 0.68 * Math.abs(Math.sin(this._phase + i * 0.95));
            else
                level = 0.28;
            const bh = Math.max(3, Math.round(h * level));
            cr.rectangle(i * (barW + gap), h - bh, barW, bh);
        }
        cr.fill();
        cr.$dispose();
    }
});

export class DynamicIsland {
    /** @param {() => (object|null)} mediaProvider returns {title, artist, status} or null */
    constructor(mediaProvider) {
        this._mediaProvider = mediaProvider ?? (() => null);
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
        this._signalIds = [];
        this._destroyed = false;

        // Collapsed live-activity miniature equaliser (left of the clock).
        this._badgeEq = new EqBars(13);
        this._badgeEq.visible = false;
        this._clockBox.insert_child_at_index(this._badgeEq, 0);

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
        this._mediaArt = new St.Bin({
            style_class: 'obsidian-island-art',
            width: 22,
            height: 22,
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._mediaArt.set_child(new St.Icon({
            icon_name: 'audio-x-generic-symbolic',
            style_class: 'obsidian-island-art-icon',
            x_align: Clutter.ActorAlign.CENTER,
            y_align: Clutter.ActorAlign.CENTER,
        }));
        this._mediaLabel = new St.Label({
            style_class: 'obsidian-island-text obsidian-island-track',
            text: '',
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._mediaLabel.clutter_text.ellipsize = Pango.EllipsizeMode.END;
        this._mediaLabel.clutter_text.single_line_mode = true;
        this._mediaLabel.set_width(168);
        this._expandedEq = new EqBars(15);
        this._expandedEq.visible = false;

        this._expandedBox.add_child(this._dateLabel);
        this._expandedBox.add_child(this._mediaArt);
        this._expandedBox.add_child(this._mediaLabel);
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
            ? `${this._media.title}|${this._media.artist}|${this._media.status}`
            : '';
        const status = this._media?.status ?? '';
        const playing = status === 'Playing';

        this._badgeEq.setActive(playing);
        this._badgeEq.visible = !!this._media;
        this._expandedEq.setActive(playing);
        this._ensureEqTimer();

        if (this._media) {
            const artist = this._media.artist ? ` — ${this._media.artist}` : '';
            this._mediaLabel.text = `${this._media.title || 'Unknown title'}${artist}`;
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
        } else if (this._autoTimer) {
            GLib.source_remove(this._autoTimer);
            this._autoTimer = 0;
            this._autoExpanded = false;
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
        this._mediaArt.visible = showMedia;
        this._mediaLabel.visible = showMedia;
        this._expandedEq.visible = showMedia;

        if (!showMedia) {
            if (expand)
                this._dateLabel.text = todayString();
        }
        this._setExpanded(expand);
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
                this._badgeEq.setPhase(phase);
                this._expandedEq.setPhase(phase + 0.6);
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
        for (const [obj, id] of this._signalIds) {
            try {
                obj.disconnect(id);
            } catch (_e) {
                // already gone
            }
        }
        this._signalIds = [];
        for (const actor of [this._badgeEq, this._expandedBin]) {
            try {
                actor?.destroy();
            } catch (_e) {
                // already gone
            }
        }
        this._badgeEq = null;
        this._expandedBin = null;
        this._expandedBox = null;
        this._clockBox = null;
        this._dateMenu = null;
    }
}
