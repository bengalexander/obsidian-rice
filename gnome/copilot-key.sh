#!/usr/bin/env bash
# Obsidian — bind the Copilot key to open a new GNOME Terminal running Zsh + opencode.
#
# On this Lenovo the Copilot key arrives as kernel KEY_F23; with XKB's inet
# mapping <FK23> produces keysym XF86TouchpadOff, usually together with
# Super+Shift (the Microsoft Copilot-key convention). We bind both the
# Super+Shift combo and the bare key as a fallback. Stored as native GNOME
# custom keybindings (idempotent, no extension reload needed).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CMD="$REPO/scripts/copilot-terminal.sh"
chmod +x "$CMD"

python3 - "$CMD" <<'PY'
import sys
from gi.repository import Gio

command = sys.argv[1]
BASE = '/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/'
entries = [
    ('copilot-opencode/', '<Super><Shift>XF86TouchpadOff', 'Copilot: opencode terminal'),
    ('copilot-opencode-plain/', 'XF86TouchpadOff', 'Copilot: opencode terminal (bare key fallback)'),
]
media = Gio.Settings(schema_id='org.gnome.settings-daemon.plugins.media-keys')
paths = list(media.get_strv('custom-keybindings'))
for rel, binding, name in entries:
    full = BASE + rel
    kb = Gio.Settings.new_with_path(
        'org.gnome.settings-daemon.plugins.media-keys.custom-keybinding', full)
    # Set the child values first so gsd-media-keys can grab on first sight.
    kb.set_string('name', name)
    kb.set_string('command', command)
    kb.set_string('binding', binding)
    if full not in paths:
        paths.append(full)
media.set_strv('custom-keybindings', paths)
PY

python3 - <<'PY'
from gi.repository import Gio
BASE = '/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/'
for rel in ('copilot-opencode/', 'copilot-opencode-plain/'):
    s = Gio.Settings.new_with_path(
        'org.gnome.settings-daemon.plugins.media-keys.custom-keybinding', BASE + rel)
    print('Copilot keybinding:', s.get_string('binding'), '->', s.get_string('command'))
PY
