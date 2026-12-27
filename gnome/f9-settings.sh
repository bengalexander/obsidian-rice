#!/usr/bin/env bash
# Obsidian — bind F9 to open Obsidian Settings (user-local native app).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CMD="${HOME:-/home/ben}/.local/bin/obsidian-settings"

python3 - "$CMD" <<'PY2'
import sys
from gi.repository import Gio

command = sys.argv[1]
BASE = '/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/'
rel = 'obsidian-settings-f9/'
path = BASE + rel
media = Gio.Settings(schema_id='org.gnome.settings-daemon.plugins.media-keys')
paths = list(media.get_strv('custom-keybindings'))
kb = Gio.Settings.new_with_path(
    'org.gnome.settings-daemon.plugins.media-keys.custom-keybinding', path)
kb.set_string('name', 'Obsidian Settings')
kb.set_string('command', command)
kb.set_string('binding', '<F9>')
if path not in paths:
    paths.append(path)
    media.set_strv('custom-keybindings', paths)
    media.sync()
print('F9 keybinding:', kb.get_string('binding'), '->', kb.get_string('command'))
PY2
