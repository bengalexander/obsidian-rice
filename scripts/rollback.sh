#!/usr/bin/env bash
# Obsidian rice — rollback changed GNOME settings and files, disable extension.
# Usage: scripts/rollback.sh [BACKUP_DIR]
# Defaults to $HOME/obsidian-rice-backups/latest if present.
set -euo pipefail

HERE="${HOME:-/home/ben}"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BACKUP="${1:-$HERE/obsidian-rice-backups/latest}"

echo "==> Rolling back Obsidian"

# 1. Disable the extension and restore native extensions list from backup
gsettings set org.gnome.shell enabled-extensions "['caffeine@patapon.info']" 2>/dev/null || true
gsettings set org.gnome.shell disabled-extensions "@as []" 2>/dev/null || true
gnome-extensions disable obsidian@local.whale 2>/dev/null || true
gnome-extensions enable caffeine@patapon.info 2>/dev/null || true

# 2. Reset GNOME keys changed by the rice
# Workspaces
gsettings reset org.gnome.mutter dynamic-workspaces 2>/dev/null || true
gsettings set org.gnome.mutter dynamic-workspaces true 2>/dev/null || true
gsettings reset org.gnome.desktop.wm.preferences num-workspaces 2>/dev/null || true
gsettings reset org.gnome.mutter workspaces-only-on-primary 2>/dev/null || true
# Keybindings
WM=org.gnome.desktop.wm.keybindings
for i in 1 2 3 4 5; do
  gsettings reset "$WM" "switch-to-workspace-$i" 2>/dev/null || true
  gsettings reset "$WM" "move-to-workspace-$i" 2>/dev/null || true
done
gsettings reset "$WM" close 2>/dev/null || true
gsettings reset "$WM" toggle-fullscreen 2>/dev/null || true
gsettings reset org.gnome.shell.keybindings toggle-application-view 2>/dev/null || true
gsettings reset org.gnome.shell.keybindings toggle-message-tray 2>/dev/null || true
# Appearance
gsettings reset org.gnome.desktop.background picture-uri 2>/dev/null || true
gsettings reset org.gnome.desktop.background picture-uri-dark 2>/dev/null || true
gsettings reset org.gnome.desktop.screensaver picture-uri 2>/dev/null || true
gsettings reset org.gnome.desktop.interface font-name 2>/dev/null || true
gsettings reset org.gnome.desktop.interface document-font-name 2>/dev/null || true
gsettings reset org.gnome.desktop.interface monospace-font-name 2>/dev/null || true
gsettings reset org.gnome.desktop.interface clock-show-date 2>/dev/null || true
gsettings reset org.gnome.desktop.wm.preferences button-layout 2>/dev/null || true
gsettings set org.gnome.desktop.background show-desktop-icons true 2>/dev/null || true

# 3. Restore backed-up user files if present; otherwise remove managed files
restore_or_remove() {
  local rel="$1"
  local dst="$HERE/$rel"
  local src="$BACKUP/files/$rel"
  if [ -e "$src" ]; then
    mkdir -p "$(dirname "$dst")"
    rm -rf "$dst"
    cp -a "$src" "$dst"
  else
    rm -rf "$dst"
  fi
}

rm -rf "$HERE/.local/share/gnome-shell/extensions/obsidian@local.whale"
for rel in .config/kitty/kitty.conf .config/kitty/obsidian.conf .config/starship.toml \
           .config/fastfetch/obsidian.jsonc .config/autostart/uk-keyboard-gb.desktop; do
  restore_or_remove "$rel"
done
rm -f "$HERE/.local/share/backgrounds/obsidian-topo-sparse.png" "$HERE/.local/share/backgrounds/obsidian-topo-dense.png"

# Remove the managed zsh include block
if [ -f "$HERE/.zshrc" ]; then
  python3 - "$HERE/.zshrc" <<'PY'
import sys, re
p = sys.argv[1]
s = open(p).read()
s = re.sub(r'\n?# >>> obsidian-rice >>>.*?# <<< obsidian-rice <<<\n?', '\n', s, flags=re.S)
open(p, 'w').write(s)
PY
fi

# 4. Clear Obsidian runtime artifacts
rm -rf "$HERE/.cache/obsidian-rice"
echo "==> Rollback complete. Log out and back in (or reboot) to restore the native panel fully."
