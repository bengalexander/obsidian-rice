// Obsidian Calendar — Litsycal calendar embedded in the native clock popup.
//
// Keeps the Obsidian clock pill, GNOME's native DateMenuButton popup frame,
// the notification column, world clocks and weather. Only the month calendar +
// events area in the native right-hand column is replaced with Litsycal's
// richer calendar/agenda widget. Disabling the extension puts the native
// calendar back untouched.

import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';

import {LitsycalCalendar} from './calendarWidget.js';

export default class ObsidianCalendarExtension extends Extension {
    enable() {
        this._settings = this.getSettings();
        this._active = false;
        this._retryId = 0;
        this._dm = null;
        this._vbox = null;
        this._lm = null;
        this._oldCal = null;
        this._oldEvents = null;
        this._oldEventsVisible = true;
        this._eventsParent = null;
        this._eventsIndex = -1;
        this._oldDateCal = null;
        this._oldColActors = null;
        this._cal = null;
        this._openStateId = 0;
        this._keyId = 0;

        if (!this._integrate()) {
            this._retryId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 150, () => {
                this._retryId = 0;
                if (!this._integrate())
                    this._scheduleRetry();
                return GLib.SOURCE_REMOVE;
            });
        }
        this._runSelfTestIfRequested();
    }

    _scheduleRetry() {
        if (!this._settings || this._retryId)
            return;
        this._retryId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 250, () => {
            this._retryId = 0;
            if (!this._integrate())
                this._scheduleRetry();
            return GLib.SOURCE_REMOVE;
        });
    }

    _integrate() {
        if (this._active || !this._settings)
            return false;

        const dm = Main.panel.statusArea.dateMenu;
        if (!dm || !dm.menu || !dm._calendar || !dm._date)
            return false;
        const vbox = dm._calendar.get_parent();
        const lm = vbox?.layout_manager;
        if (!vbox || !lm)
            return false;

        this._dm = dm;
        this._vbox = vbox;
        this._lm = lm;
        this._oldCal = dm._calendar;
        this._oldEvents = dm._eventsItem ?? null;
        this._oldEventsVisible = this._oldEvents?.visible ?? true;
        this._eventsParent = this._oldEvents?.get_parent() ?? null;
        this._eventsIndex = this._eventsParent
            ? this._eventsParent.get_children().indexOf(this._oldEvents) : -1;
        this._oldDateCal = dm._date._calendar ?? null;
        this._oldColActors = Array.isArray(lm._colActors) ? [...lm._colActors] : null;

        const cal = new LitsycalCalendar(
            this._settings,
            _anchor => this.openPreferences(),
            _pinned => {},
            () => {},
            _anchor => {},
            () => {}
        );
        this._cal = cal;

        // The embedded calendar lives inside the native popup; pinning or
        // quitting the standalone badge app makes no sense here.
        if (cal._pinBtn)
            cal._pinBtn.hide();

        vbox.remove_child(this._oldCal);
        vbox.insert_child_at_index(cal, 1);
        if (Array.isArray(lm._colActors))
            lm._colActors = [cal, dm._date];

        // Litsycal's agenda replaces GNOME's events card. Detach it rather
        // than only hiding it: EventsSection re-shows itself when its event
        // source syncs calendars.
        if (this._oldEvents && this._eventsParent)
            this._eventsParent.remove_child(this._oldEvents);

        // Keep the native "Today" heading above the calendar; clicking it
        // jumps Litsycal's selection back to today.
        dm._date.reactive = true;
        dm._date._calendar = {
            setDate: () => this._goToday(),
        };

        this._openStateId = dm.menu.connect('open-state-changed',
            (_menu, isOpen) => this._onMenuOpenState(isOpen));
        this._keyId = dm.menu.actor.connect('captured-event',
            (_actor, event) => this._onCapturedEvent(event));

        this._active = true;
        return true;
    }

    _goToday() {
        if (!this._cal)
            return;
        const now = GLib.DateTime.new_now_local();
        const today = GLib.DateTime.new_local(now.get_year(), now.get_month(),
            now.get_day_of_month(), 0, 0, 0);
        this._cal._goToDate(today);
    }

    _onMenuOpenState(isOpen) {
        if (!this._cal)
            return;
        if (isOpen) {
            try {
                this._cal._buildAgenda();
                this._cal._updateTimeZones();
            } catch (_e) {
                // ignore
            }
            if (this._dm?._date)
                this._dm._date.reactive = true;
            GLib.idle_add(GLib.PRIORITY_DEFAULT, () => {
                if (this._cal && this._dm?.menu?.isOpen)
                    this._cal._updateAgendaMaxHeight();
                return GLib.SOURCE_REMOVE;
            });
        } else {
            this._cal._cancelTooltip?.();
        }
    }

    _onCapturedEvent(event) {
        if (event.type() !== Clutter.EventType.KEY_PRESS)
            return Clutter.EVENT_PROPAGATE;
        if (!this._cal || this._cal._eventPanel)
            return Clutter.EVENT_PROPAGATE;

        const keyval = event.get_key_symbol();
        const state = event.get_state();
        const shift = (state & Clutter.ModifierType.SHIFT_MASK) !== 0;
        const ctrl = (state & Clutter.ModifierType.CONTROL_MASK) !== 0;
        const alt = (state & Clutter.ModifierType.MOD1_MASK) !== 0;

        // Don't let Ctrl+Q shut down the clock calendar.
        if (ctrl && (keyval === Clutter.KEY_q || keyval === Clutter.KEY_Q))
            return Clutter.EVENT_STOP;

        return this._cal.handleKeyPress(keyval, shift, ctrl, alt)
            ? Clutter.EVENT_STOP : Clutter.EVENT_PROPAGATE;
    }

    /** Development-only smoke test, enabled by OBSIDIAN_CALENDAR_SELFTEST=1. */
    _runSelfTestIfRequested() {
        if (!GLib.getenv('OBSIDIAN_CALENDAR_SELFTEST'))
            return;
        GLib.timeout_add(GLib.PRIORITY_DEFAULT, 1500, () => {
            const dm = Main.panel.statusArea.dateMenu;
            console.warn(`Obsidian calendar selftest: active=${this._active} parentOk=${this._cal?.get_parent() === this._vbox} oldDetached=${dm?._calendar?.get_parent() !== this._vbox} eventsDetached=${dm?._eventsItem?.get_parent() == null}`);
            Main.panel.toggleCalendar();
            GLib.timeout_add(GLib.PRIORITY_DEFAULT, 450, () => {
                const menuOpen = dm?.menu?.isOpen;
                const [, calH] = this._cal.get_preferred_height(-1);
                const [calW] = this._cal.get_preferred_width(-1);
                const [, menuH] = dm.menu.actor.get_preferred_height(-1);
                const [menuW] = dm.menu.actor.get_preferred_width(-1);
                console.warn(`Obsidian calendar selftest: open=${menuOpen} calVisible=${this._cal?.visible} cal=${calW}x${calH} menu=${menuW}x${menuH}`);
                Main.panel.toggleCalendar();
                GLib.timeout_add(GLib.PRIORITY_DEFAULT, 300, () => {
                    console.warn(`Obsidian calendar selftest: closed=${!dm?.menu?.isOpen}`);
                    return GLib.SOURCE_REMOVE;
                });
                return GLib.SOURCE_REMOVE;
            });
            return GLib.SOURCE_REMOVE;
        });
    }

    _restore() {
        if (!this._active)
            return;
        this._active = false;

        const dm = this._dm;
        const vbox = this._vbox;
        const lm = this._lm;
        const cal = this._cal;
        const oldCal = this._oldCal;
        const oldEvents = this._oldEvents;

        if (dm?.menu) {
            if (this._openStateId) {
                try {
                    dm.menu.disconnect(this._openStateId);
                } catch (_e) {
                    // ignore
                }
            }
            if (this._keyId && dm.menu.actor) {
                try {
                    dm.menu.actor.disconnect(this._keyId);
                } catch (_e) {
                    // ignore
                }
            }
        }
        this._openStateId = 0;
        this._keyId = 0;

        if (cal) {
            for (const panel of [cal._eventPanel, cal._eventInfoPopover,
                cal._eventContextMenu, cal._searchPanel, cal._quickAddPanel]) {
                try {
                    panel?.close?.();
                } catch (_e) {
                    // ignore
                }
            }
            try {
                if (vbox && cal.get_parent() === vbox)
                    vbox.remove_child(cal);
            } catch (_e) {
                // ignore
            }
            try {
                cal.destroy();
            } catch (e) {
                console.warn(`Obsidian Calendar: calendar cleanup failed: ${e.message}`);
            }
        }

        if (oldEvents) {
            oldEvents.visible = this._oldEventsVisible;
            const parent = this._eventsParent;
            if (parent && oldEvents.get_parent() !== parent) {
                const idx = this._eventsIndex >= 0
                    ? Math.min(this._eventsIndex, parent.get_n_children()) : 0;
                parent.insert_child_at_index(oldEvents, idx);
            }
        }

        if (vbox && oldCal) {
            try {
                if (oldCal.get_parent() !== vbox)
                    vbox.insert_child_at_index(oldCal, 1);
            } catch (_e) {
                // ignore
            }
        }
        if (lm && this._oldColActors)
            lm._colActors = this._oldColActors;

        if (dm?._date) {
            dm._date._calendar = this._oldDateCal;
            dm._date.reactive = false;
        }

        this._dm = null;
        this._vbox = null;
        this._lm = null;
        this._oldCal = null;
        this._oldEvents = null;
        this._eventsParent = null;
        this._eventsIndex = -1;
        this._oldDateCal = null;
        this._oldColActors = null;
        this._cal = null;
    }

    disable() {
        if (this._retryId) {
            GLib.source_remove(this._retryId);
            this._retryId = 0;
        }
        this._restore();
        this._settings = null;
    }
}
