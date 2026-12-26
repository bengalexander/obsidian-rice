#!/usr/bin/env bash
# Obsidian rice — pre-change backup of the current desktop configuration.
# Creates a timestamped, read-only-friendly snapshot OUTSIDE the git repo.
set -euo pipefail

HOME_DIR="${HOME:-/home/ben}"
STAMP="$(date +%Y%m%d-%H%M%S)"
BACKUP_ROOT="${OBSIDIAN_BACKUP_ROOT:-$HOME_DIR/obsidian-rice-backups}"
DEST="$BACKUP_ROOT/$STAMP"
mkdir -p "$DEST/files"

echo "==> Backing up to $DEST"

# --- GNOME / dconf state -------------------------------------------------
dconf dump / > "$DEST/dconf-dump-all.ini" 2>/dev/null || true

{
  echo "# GNOME settings snapshot ($STAMP)"
  echo "## session"
  echo "os: $(. /etc/os-release && echo "$PRETTY_NAME")"
  echo "kernel: $(uname -r)"
  echo "gnome-shell: $(gnome-shell --version 2>&1)"
  echo "session-type: ${XDG_SESSION_TYPE:-unknown}"
  echo
  echo "## enabled extensions"
  gnome-extensions list --enabled 2>/dev/null || true
  echo
  echo "## all extensions"
  gnome-extensions list 2>/dev/null || true
  echo
  echo "## relevant gsettings"
  for schema in \
    org.gnome.desktop.interface \
    org.gnome.desktop.background \
    org.gnome.desktop.screensaver \
    org.gnome.desktop.wm.preferences \
    org.gnome.desktop.wm.keybindings \
    org.gnome.shell.keybindings \
    org.gnome.shell.extensions.dash-to-dock \
    org.gnome.mutter \
    org.gnome.settings-daemon.plugins.media-keys \
    org.gnome.settings-daemon.plugins.power \
    org.gnome.desktop.session \
    org.gnome.desktop.input-sources; do
    echo "### $schema"
    gsettings list-recursively "$schema" 2>/dev/null || echo "(schema unavailable)"
    echo
  done
  echo "## custom keybindings"
  gsettings get org.gnome.settings-daemon.plugins.media-keys custom-keybindings 2>/dev/null || true
  echo
  echo "## wallpaper file(s) currently referenced"
  gsettings get org.gnome.desktop.background picture-uri 2>/dev/null || true
  gsettings get org.gnome.desktop.background picture-uri-dark 2>/dev/null || true
  echo
  echo "## shell (login shell and env)"
  echo "login-shell: $(getent passwd "${USER:-ben}" | cut -d: -f7)"
  echo "SHELL=${SHELL:-}"
} > "$DEST/manifest.txt"

# --- Existing files that the rice may touch ------------------------------
copy_if_exists() {
  local src="$1"
  [ -e "$src" ] || return 0
  local rel="${src#"$HOME_DIR"/}"
  mkdir -p "$DEST/files/$(dirname "$rel")"
  cp -a "$src" "$DEST/files/$rel"
}

copy_if_exists "$HOME_DIR/.config/kitty"
copy_if_exists "$HOME_DIR/.config/cava"
copy_if_exists "$HOME_DIR/.config/starship.toml"
copy_if_exists "$HOME_DIR/.zshrc"
copy_if_exists "$HOME_DIR/.config/zsh"
copy_if_exists "$HOME_DIR/.bashrc"
copy_if_exists "$HOME_DIR/.config/autostart"
copy_if_exists "$HOME_DIR/.config/gtk-3.0"
copy_if_exists "$HOME_DIR/.config/gtk-4.0"
copy_if_exists "$HOME_DIR/.local/share/applications/kitty.desktop"
copy_if_exists "$HOME_DIR/.local/share/applications/spotify.desktop"
copy_if_exists "$HOME_DIR/.local/share/gnome-shell/extensions/obsidian@local.whale"

# Wallpaper currently in use (if it lives in the user's home)
for uri in $(gsettings get org.gnome.desktop.background picture-uri 2>/dev/null | tr -d "'" | sed 's|^file://||'); do
  copy_if_exists "$uri"
done

# Keep backups private where they contain face/personal-ish config
chmod -R go-rwx "$BACKUP_ROOT" 2>/dev/null || true

cat >> "$DEST/manifest.txt" <<EOF

## Backup contents
- dconf-dump-all.ini : full user dconf dump
- manifest.txt       : settings, extensions and file inventory at $STAMP
- files/             : copies of pre-existing config files/directories (only those that existed)
EOF

ln -sfn "$DEST" "$BACKUP_ROOT/latest"
echo "==> Backup complete: $DEST"
echo "==> Latest symlink: $BACKUP_ROOT/latest"
