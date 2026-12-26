// Obsidian — separated top-bar islands:
//   left   : numbered workspace pills (one per workspace, up to 10)
//   centre : native GNOME date/clock button, restyled as an island
//   right  : compact live status cluster (network, volume, battery, caffeine cup)
//
// The native GNOME Shell panel widget is preserved (work area, fullscreen and
// overview behaviour stay native). Only its child indicators are hidden while
// Obsidian is enabled and restored on disable().

import Atk from 'gi://Atk';
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GObject from 'gi://GObject';
import St from 'gi://St';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';

export const WorkspaceIsland = GObject.registerClass(
class WorkspaceIsland extends St.BoxLayout {
    _init() {
        super._init({
            style_class: 'obsidian-island obsidian-workspaces',
            y_align: Clutter.ActorAlign.CENTER,
            reactive: true,
        });
        this._buttons = [];
        this._manager = global.workspace_manager;
        this._build();

        this._activeId = this._manager.connect('active-workspace-changed',
            () => this._syncActive());
        this._countId = this._manager.connect('notify::n-workspaces',
            () => this._rebuild());
    }

    _build() {
        const count = Math.min(10, this._manager.get_n_workspaces());
        for (let i = 0; i < count; i++) {
            const label = new St.Label({
                text: `${i + 1}`,
                style_class: 'obsidian-ws-label',
                y_align: Clutter.ActorAlign.CENTER,
            });
            const button = new St.Button({
                style_class: 'obsidian-ws-button',
                child: label,
                reactive: true,
                can_focus: true,
                track_hover: true,
                accessible_role: Atk.Role.PUSH_BUTTON,
                accessible_name: `Workspace ${i + 1}`,
            });
            button.connect('clicked', () => {
                const ws = this._manager.get_workspace_by_index(i);
                if (ws)
                    Main.wm.actionMoveWorkspace(ws);
            });
            this.add_child(button);
            this._buttons.push(button);
        }
        this._syncActive();
    }

    _rebuild() {
        for (const b of this._buttons)
            b.destroy();
        this._buttons = [];
        while (this.get_first_child())
            this.remove_child(this.get_first_child());
        this._build();
    }

    _syncActive() {
        const active = this._manager.get_active_workspace_index();
        this._buttons.forEach((b, i) => {
            if (i === active)
                b.add_style_class_name('active');
            else
                b.remove_style_class_name('active');
        });
    }

    destroy() {
        if (this._activeId) {
            this._manager.disconnect(this._activeId);
            this._activeId = 0;
        }
        if (this._countId) {
            this._manager.disconnect(this._countId);
            this._countId = 0;
        }
        super.destroy();
    }
});

export const StatusIsland = GObject.registerClass(
class StatusIsland extends St.Button {
    _init(cupIconPath) {
        super._init({
            style_class: 'obsidian-island obsidian-status',
            reactive: true,
            can_focus: true,
            track_hover: true,
            accessible_role: Atk.Role.BUTTON,
            accessible_name: 'System status and control centre',
        });
        this._tooltipParts = [];
        this._box = new St.BoxLayout({
            style_class: 'obsidian-status-box',
            y_align: Clutter.ActorAlign.CENTER,
        });
        this.set_child(this._box);

        this._networkIcon = new St.Icon({
            icon_name: 'network-wireless-offline-symbolic',
            style_class: 'obsidian-status-icon',
        });
        this._volumeIcon = new St.Icon({
            icon_name: 'audio-volume-high-symbolic',
            style_class: 'obsidian-status-icon',
        });
        this._batteryIcon = new St.Icon({
            icon_name: 'battery-level-100-symbolic',
            style_class: 'obsidian-status-icon',
        });
        this._cupIcon = new St.Icon({
            gicon: cupIconPath ? Gio.icon_new_for_string(cupIconPath) : null,
            style_class: 'obsidian-status-icon obsidian-status-cup',
            visible: false,
        });
        this._chevron = new St.Icon({
            icon_name: 'pan-down-symbolic',
            style_class: 'obsidian-chevron',
        });

        this._box.add_child(this._networkIcon);
        this._box.add_child(this._volumeIcon);
        this._box.add_child(this._batteryIcon);
        this._box.add_child(this._cupIcon);
        this._box.add_child(this._chevron);

        this._networkText = '';
        this._volumeText = '';
        this._batteryText = '';
        this._caffeineText = '';
        this._refreshTooltip();
    }

    setNetwork(iconName, text) {
        if (this._networkIcon.icon_name !== iconName)
            this._networkIcon.icon_name = iconName;
        this._networkText = text || '';
        this._refreshTooltip();
    }

    setVolume(iconName, text) {
        if (this._volumeIcon.icon_name !== iconName)
            this._volumeIcon.icon_name = iconName;
        this._volumeText = text || '';
        this._refreshTooltip();
    }

    setBattery(iconName, text, visible = true) {
        if (this._batteryIcon.icon_name !== iconName)
            this._batteryIcon.icon_name = iconName;
        this._batteryIcon.visible = visible;
        this._batteryText = text || '';
        this._refreshTooltip();
    }

    setCaffeine(active, text) {
        this._cupIcon.visible = !!active;
        this._caffeineText = active ? (text || 'Caffeine active') : '';
        this._refreshTooltip();
    }

    _refreshTooltip() {
        const parts = [this._networkText, this._volumeText, this._batteryText, this._caffeineText]
            .filter(p => p);
        this.accessible_name = parts.length
            ? `System status: ${parts.join(', ')}`
            : 'System status and control centre';
        // Keep a plain tooltip for keyboard/pointer discovery
        const tooltip = parts.join('\n');
        if (this._tooltipText !== tooltip) {
            this._tooltipText = tooltip;
        }
    }
});

/**
 * Owns the native-panel hiding and the custom islands. Everything is restored
 * in destroy().
 */
export class PanelController {
    constructor(settings, cupIconPath) {
        this._settings = settings;
        this._cupIconPath = cupIconPath;
        this._panel = Main.panel;
        this._hidden = new Set();
        this._guards = [];
        this._enabled = false;
        this._workspaces = null;
        this._status = null;
        this._applied = false;
    }

    enable() {
        if (this._enabled)
            return;
        this._enabled = true;

        const left = this._panel._leftBox;
        const right = this._panel._rightBox;
        const center = this._panel._centerBox;

        this._workspaces = new WorkspaceIsland();
        this._workspaces.add_style_class_name('obsidian-left-island');
        left.insert_child_at_index(this._workspaces, 0);

        this._status = new StatusIsland(this._cupIconPath);
        this._status.add_style_class_name('obsidian-right-island');
        right.insert_child_at_index(this._status, 0);

        const dateMenu = this._panel.statusArea.dateMenu;
        if (dateMenu) {
            dateMenu.add_style_class_name('obsidian-clock-island');
            dateMenu.container?.add_style_class_name('obsidian-clock-container');
        }
        this._panel.add_style_class_name('obsidian-panel');

        this._applyNativeVisibility();
        this._sessionId = Main.sessionMode.connect('updated',
            () => this._applyNativeVisibility());
    }

    /** Hide every native child except the centre date menu and our islands. */
    _applyNativeVisibility() {
        const panel = this._panel;
        if (!panel)
            return;
        const dateMenu = panel.statusArea.dateMenu;
        const dateContainer = dateMenu?.container ?? null;

        for (const box of [panel._leftBox, panel._centerBox, panel._rightBox]) {
            if (!box)
                continue;
            for (const child of box.get_children()) {
                if (child === this._workspaces || child === this._status)
                    continue;
                if (child === dateContainer)
                    continue;
                this._hide(child);
            }
        }
        this._applied = true;
    }

    _hide(actor) {
        if (!actor || actor === this._workspaces || actor === this._status)
            return;
        if (actor === this._panel.statusArea?.dateMenu?.container)
            return;
        if (actor.visible)
            actor.hide();
        if (!this._hidden.has(actor)) {
            this._hidden.add(actor);
            const id = actor.connect('notify::visible', () => {
                if (this._enabled && actor.visible)
                    actor.hide();
            });
            this._guards.push([actor, id]);
        }
    }

    get status() { return this._status; }
    get workspaces() { return this._workspaces; }

    destroy() {
        this._enabled = false;
        if (this._sessionId) {
            Main.sessionMode.disconnect(this._sessionId);
            this._sessionId = 0;
        }
        for (const [actor, id] of this._guards) {
            try {
                actor.disconnect(id);
            } catch (_e) {
                // actor may already be gone
            }
        }
        this._guards = [];
        for (const actor of this._hidden) {
            try {
                actor.show();
            } catch (_e) {
                // actor may already be gone
            }
        }
        this._hidden.clear();

        this._panel.remove_style_class_name('obsidian-panel');
        const dateMenu = this._panel.statusArea.dateMenu;
        if (dateMenu) {
            dateMenu.remove_style_class_name('obsidian-clock-island');
            dateMenu.container?.remove_style_class_name('obsidian-clock-container');
        }
        if (this._workspaces) {
            this._workspaces.destroy();
            this._workspaces = null;
        }
        if (this._status) {
            this._status.destroy();
            this._status = null;
        }
    }
}
