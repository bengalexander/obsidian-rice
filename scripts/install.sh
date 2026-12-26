#!/usr/bin/env bash
# Obsidian rice — idempotent installation / re-application.
# Does not log out, reboot, touch boot/kernels/auth/partitions, or change security settings.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
HERE="${HOME:-/home/ben}"
EXT_UUID="obsidian@local.whale"
EXT_LOCK_UUID="obsidian-lock@local.whale"
EXT_CAL_UUID="obsidian-clock-calendar@local.whale"
EXT_SRC="$REPO/extensions/$EXT_UUID"
EXT_LOCK_SRC="$REPO/extensions/$EXT_LOCK_UUID"
EXT_CAL_SRC="$REPO/extensions/$EXT_CAL_UUID"
EXT_DEST="$HERE/.local/share/gnome-shell/extensions/$EXT_UUID"
EXT_LOCK_DEST="$HERE/.local/share/gnome-shell/extensions/$EXT_LOCK_UUID"
EXT_CAL_DEST="$HERE/.local/share/gnome-shell/extensions/$EXT_CAL_UUID"
DEPS=(git kitty cava playerctl fastfetch linuxlogo zsh starship fonts-jetbrains-mono fonts-inter sassc
  gir1.2-edataserver-1.2 gir1.2-ecal-2.0 gir1.2-ical-3.0)

echo "==> Obsidian install (repo: $REPO)"

# --- 1. Debian dependencies (only if missing) --------------------------------
missing=()
for p in "${DEPS[@]}"; do
  dpkg-query -W -f='${Status}' "$p" 2>/dev/null | grep -q 'install ok installed' || missing+=("$p")
done
if [ "${#missing[@]}" -gt 0 ]; then
  echo "==> Installing missing Debian packages: ${missing[*]}"
  sudo apt-get update
  sudo apt-get install -y "${missing[@]}"
else
  echo "==> All Debian dependencies already installed."
fi

# --- 2. User configuration files --------------------------------------------
mkdir -p "$HERE/.config/kitty/theme" "$HERE/.config/fastfetch" "$HERE/.config/obsidian-rice"
cp -f "$REPO/kitty/kitty.conf" "$HERE/.config/kitty/kitty.conf"
cp -f "$REPO/kitty/themes/obsidian.conf" "$HERE/.config/kitty/obsidian.conf"
cp -f "$REPO/shell/starship.toml" "$HERE/.config/starship.toml"
cp -f "$REPO/shell/fastfetch.jsonc" "$HERE/.config/fastfetch/obsidian.jsonc"
cp -f "$REPO/cava/config" "$HERE/.config/obsidian-rice/cava.conf"

# Managed Zsh include block (only once; does not alter the login shell).
ZSH_BLOCK_START="# >>> obsidian-rice >>>"
ZSH_BLOCK_END="# <<< obsidian-rice <<<"
if ! grep -qF "$ZSH_BLOCK_START" "$HERE/.zshrc" 2>/dev/null; then
  cat >> "$HERE/.zshrc" <<EOF
$ZSH_BLOCK_START
[[ -r "\$HOME/obsidian-rice/shell/obsidian-zsh-fragment.zsh" ]] && source "\$HOME/obsidian-rice/shell/obsidian-zsh-fragment.zsh"
$ZSH_BLOCK_END
EOF
fi

# --- 3. GNOME settings (native: workspaces, keybindings, appearance) -------
bash "$REPO/gnome/workspace-settings.sh"
bash "$REPO/gnome/keybindings.sh"
bash "$REPO/gnome/appearance-settings.sh"
bash "$REPO/gnome/terminal-profile.sh" || true
bash "$REPO/gnome/copilot-key.sh"

# --- 4. Shell extension ------------------------------------------------------
mkdir -p "$(dirname "$EXT_DEST")"
rm -rf "$EXT_DEST" "$EXT_LOCK_DEST" "$EXT_CAL_DEST"
cp -a "$EXT_SRC" "$EXT_DEST"
cp -a "$EXT_LOCK_SRC" "$EXT_LOCK_DEST"
cp -a "$EXT_CAL_SRC" "$EXT_CAL_DEST"
glib-compile-schemas "$EXT_DEST/schemas"
glib-compile-schemas "$EXT_CAL_DEST/schemas"
# Custom symbolic icon in the user's hicolor theme
mkdir -p "$HERE/.local/share/icons/hicolor/symbolic/actions"
cp -f "$EXT_SRC/icons/obsidian-caffeine-symbolic.svg" \
  "$HERE/.local/share/icons/hicolor/symbolic/actions/obsidian-caffeine-symbolic.svg"

# Enable Obsidian and disable the standalone Caffeine extension (its pill and
# inhibitor are provided by the Obsidian dashboard). Merge instead of clobbering
# any other extensions the user may have enabled later.
if python3 -c 'from gi.repository import Gio' >/dev/null 2>&1; then
  python3 - <<PY
from gi.repository import Gio
s = Gio.Settings(schema_id='org.gnome.shell')
enabled = [e for e in s.get_strv('enabled-extensions') if not e.startswith('obsidian')]
enabled.extend(['$EXT_UUID', '$EXT_LOCK_UUID', '$EXT_CAL_UUID'])
s.set_strv('enabled-extensions', enabled)
disabled = [e for e in s.get_strv('disabled-extensions') if e != 'caffeine@patapon.info']
disabled.append('caffeine@patapon.info')
s.set_strv('disabled-extensions', disabled)
PY
else
  gsettings set org.gnome.shell enabled-extensions "['$EXT_UUID', '$EXT_LOCK_UUID', '$EXT_CAL_UUID']"
  gsettings set org.gnome.shell disabled-extensions "['caffeine@patapon.info']"
fi

# --- 5. GDM sign-in screen theme (needs root; uses greeter dconf defaults) ----
if [ "$(id -u)" -eq 0 ]; then
  bash "$REPO/gnome/gdm-theme.sh" || true
else
  echo "==> For the Obsidian GDM sign-in theme, run: sudo bash $REPO/gnome/gdm-theme.sh"
fi

echo
echo "==> Installed. Extension: $EXT_UUID"
echo "==> If this is the first installation during a running session, log out and back in"
echo "    (GNOME Shell on Wayland only scans new extensions at session start)."
echo "==> Verify with: bash $REPO/scripts/verify.sh"
