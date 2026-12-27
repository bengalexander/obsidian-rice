// Obsidian — keyboard shortcut help overlay (Super+H).
//
// Shows every rice keybinding in a monochrome panel matching the dashboard
// and media overlay. Escape, Super+H or a click outside closes it.

import Clutter from 'gi://Clutter';
import St from 'gi://St';

const SECTIONS = [
    {
        title: 'WORKSPACE & WINDOWS',
        rows: [
            ['Super + 1…5', 'Switch to workspace 1–5'],
            ['Super + Shift + 1…5', 'Move window to workspace 1–5'],
            ['Super + Page Up / Down', 'Previous / next workspace (Fn + ↑/↓)'],
            ['Super + Alt + ← / →', 'Previous / next workspace (alternate)'],
            ['Super + Shift + Page Up / Down', 'Move window left / right (Fn + ↑/↓)'],
            ['Super + Shift + Alt + ← / →', 'Move window left / right (alternate)'],
            ['Super + X / Alt + F4', 'Close focused window'],
            ['Super + F / F11', 'Toggle fullscreen'],
            ['Super + D', 'Application grid'],
        ],
    },
    {
        title: 'APPS & MEDIA',
        rows: [
            ['Super + Q', 'New Kitty window'],
            ['Super + E', 'New Files window'],
            ['Super + S', 'Open / focus Spotify'],
            ['Super + M', 'Media dashboard'],
            ['Copilot key', 'Kitty + opencode'],
        ],
    },
    {
        title: 'SYSTEM',
        rows: [
            ['Super', 'Activities overview'],
            ['Super + V', 'Notifications'],
            ['Super + L', 'Lock screen'],
            ['Print', 'Screenshot / snip'],
            ['F9', 'Open Obsidian Settings'],
            ['Super + H', 'Toggle this help'],
            ['Escape', 'Close overlay / dashboard'],
        ],
    },
];

export class HelpOverlay {
    constructor({onRequestClose}) {
        this._onRequestClose = onRequestClose;
        this._visible = false;

        this.actor = new St.BoxLayout({
            style_class: 'obsidian-help',
            vertical: true,
            reactive: true,
            visible: false,
            can_focus: true,
        });
        this._build();
        this.actor.connect('key-press-event', (_a, event) => {
            if (event.get_key_symbol() === Clutter.KEY_Escape) {
                this._onRequestClose();
                return Clutter.EVENT_STOP;
            }
            return Clutter.EVENT_PROPAGATE;
        });
    }

    // ------------------------------------------------------------------ UI
    _build() {
        const header = new St.BoxLayout({style_class: 'obsidian-media-header', x_expand: true});
        header.add_child(new St.Label({
            style_class: 'obsidian-media-kicker',
            text: 'KEYBOARD SHORTCUTS',
            x_expand: true,
            y_align: Clutter.ActorAlign.CENTER,
        }));
        const closeButton = new St.Button({
            style_class: 'obsidian-icon-button',
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_name: 'Close keyboard shortcuts',
        });
        closeButton.set_child(new St.Icon({icon_name: 'window-close-symbolic', style_class: 'obsidian-icon'}));
        closeButton.connect('clicked', () => this._onRequestClose());
        header.add_child(closeButton);
        this.actor.add_child(header);

        for (const section of SECTIONS) {
            const sectionBox = new St.BoxLayout({
                vertical: true,
                style_class: 'obsidian-help-section',
                x_expand: true,
            });
            sectionBox.add_child(new St.Label({
                style_class: 'obsidian-help-section-title',
                text: section.title,
                x_align: Clutter.ActorAlign.START,
            }));
            for (const [key, desc] of section.rows) {
                const row = new St.BoxLayout({
                    style_class: 'obsidian-help-row',
                    x_expand: true,
                });
                const keyBin = new St.Bin({
                    style_class: 'obsidian-help-key-bin',
                    x_align: Clutter.ActorAlign.START,
                    y_align: Clutter.ActorAlign.CENTER,
                });
                keyBin.set_child(new St.Label({
                    style_class: 'obsidian-help-key',
                    text: key,
                }));
                row.add_child(keyBin);
                row.add_child(new St.Label({
                    style_class: 'obsidian-help-desc',
                    text: desc,
                    x_expand: true,
                    y_align: Clutter.ActorAlign.CENTER,
                }));
                sectionBox.add_child(row);
            }
            this.actor.add_child(sectionBox);
        }

        this.actor.add_child(new St.Label({
            style_class: 'obsidian-help-footer',
            text: 'Press Esc or click outside to close  ·  Super + H toggles this help',
            x_align: Clutter.ActorAlign.CENTER,
        }));
    }

    // ------------------------------------------------------------- open/close
    show() {
        if (this._visible)
            return;
        this._visible = true;
        this.actor.show();
        try {
            this.actor.grab_key_focus();
        } catch (_e) {
            // Escape is also handled by the extension dismiss keybinding
        }
    }

    hide() {
        if (!this._visible)
            return;
        this._visible = false;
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
        this.actor.destroy();
    }
}
