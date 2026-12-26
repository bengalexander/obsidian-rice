// Obsidian Lock Screen — applies Obsidian styling while GNOME is locked.
//
// The extension stays enabled in the normal user session (so GNOME keeps it
// in enabled-extensions), does nothing while unlocked, and on lock replaces
// GNOME's heavily blurred desktop wallpaper with the same Obsidian
// topographic wallpaper used on the desktop. Everything is restored on unlock.

import GLib from 'gi://GLib';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';

export default class ObsidianLockExtension extends Extension {
    enable() {
        this._enabled = true;
        this._actor = null;
        this._bgGroup = null;
        this._retryId = 0;
        this._retries = 0;
        this._sessionId = Main.sessionMode.connect('updated', () => this._syncLockState());
        this._syncLockState();
    }

    disable() {
        this._enabled = false;
        if (this._sessionId) {
            try {
                Main.sessionMode.disconnect(this._sessionId);
            } catch (_e) {
                // already gone
            }
            this._sessionId = 0;
        }
        this._detach();
    }

    _isLocked() {
        return Main.sessionMode.isLocked ||
            Main.sessionMode.currentMode === 'unlock-dialog';
    }

    _syncLockState() {
        if (!this._enabled)
            return;
        if (this._isLocked())
            this._attach();
        else
            this._detach();
    }

    _cancelRetry() {
        if (this._retryId) {
            GLib.source_remove(this._retryId);
            this._retryId = 0;
        }
    }

    _attach() {
        if (!this._enabled || !this._isLocked() || this._actor)
            return;

        const shield = Main.screenShield;
        const dialog = shield?._dialog;
        if (!dialog) {
            // The unlock dialog is created shortly after the session mode changes.
            if (this._retries++ < 30) {
                this._cancelRetry();
                this._retryId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 150, () => {
                    this._retryId = 0;
                    if (this._enabled && this._isLocked())
                        this._attach();
                    return GLib.SOURCE_REMOVE;
                });
            }
            return;
        }

        const dialogGroup = dialog.get_parent();
        const monitor = Main.layoutManager.primaryMonitor ??
            Main.layoutManager.monitors[0];
        if (!dialogGroup || !monitor)
            return;

        const bgFile = GLib.build_filenamev([this.path, 'lock-background.png']);
        const actor = new St.Widget({
            name: 'obsidian-lock-background',
            style_class: 'obsidian-lock-background',
            reactive: false,
            can_focus: false,
            x: monitor.x,
            y: monitor.y,
            width: monitor.width,
            height: monitor.height,
            style: `background-image: url("file://${bgFile}"); background-size: cover; background-color: #080808;`,
        });
        // Insert above the opaque #lockDialogGroup background but below the
        // UnlockDialog itself, so the wallpaper is visible when the native
        // blurred background group is hidden below.
        dialogGroup.insert_child_at_index(actor, 0);
        this._actor = actor;

        if (dialog._backgroundGroup) {
            try {
                dialog._backgroundGroup.hide();
                this._bgGroup = dialog._backgroundGroup;
            } catch (_e) {
                this._bgGroup = null;
            }
        }
    }

    _detach() {
        this._cancelRetry();
        this._retries = 0;
        if (this._actor) {
            try {
                this._actor.destroy();
            } catch (_e) {
                // already gone
            }
            this._actor = null;
        }
        if (this._bgGroup) {
            try {
                this._bgGroup.show();
            } catch (_e) {
                // already gone
            }
            this._bgGroup = null;
        }
    }
}
