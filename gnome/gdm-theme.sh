#!/usr/bin/env bash
# Obsidian rice — GDM sign-in screen theme (dark topographic background,
# Debian 13 wordmark logo, Inter / JetBrains Mono fonts, prefer-dark).
# Uses Debian's supported greeter dconf defaults; no GNOME Shell/GDM files are patched.
# Run with: sudo bash gnome/gdm-theme.sh
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
  echo "Run as root: sudo bash gnome/gdm-theme.sh" >&2
  exit 1
fi

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
USER_HOME="$(getent passwd "${SUDO_USER:-ben}" | cut -d: -f6)"
STAMP="$(date +%Y%m%d-%H%M%S)"
BACKUP="$USER_HOME/obsidian-rice-backups/gdm-$STAMP"
mkdir -p "$BACKUP"
cp -a /etc/gdm3/greeter.dconf-defaults "$BACKUP/greeter.dconf-defaults.bak"
echo "==> GDM config backup: $BACKUP"

install -d -m 755 /usr/share/backgrounds/obsidian /usr/share/images/obsidian
install -m 644 "$REPO/assets/wallpapers/obsidian-topo-sparse.png" /usr/share/backgrounds/obsidian/obsidian-topo-sparse.png
install -m 644 "$REPO/assets/boot/obsidian/logo.png" /usr/share/images/obsidian/obsidian-logo.png

# System GNOME Shell extension active only in the GDM greeter session; its
# stylesheet replaces the opaque #lockDialogGroup background with the wallpaper.
install -d -m 755 /usr/share/gnome-shell/extensions
rm -rf /usr/share/gnome-shell/extensions/obsidian-gdm@local.whale
cp -a "$REPO/extensions/obsidian-gdm@local.whale" /usr/share/gnome-shell/extensions/obsidian-gdm@local.whale
chown -R root:root /usr/share/gnome-shell/extensions/obsidian-gdm@local.whale

cat > /etc/gdm3/greeter.dconf-defaults <<'EOF'
# Managed by obsidian-rice (gnome/gdm-theme.sh)
# These are the options for the greeter session that can be set through
# GSettings. See dconf(7) and /usr/share/gdm/dconf/90-debian-settings.

# Login manager options
[org/gnome/login-screen]
logo='/usr/share/images/obsidian/obsidian-logo.png'
enable-smartcard-authentication=false

# Obsidian look for the sign-in screen
[org/gnome/desktop/interface]
color-scheme='prefer-dark'
font-name='Inter 11'
document-font-name='Inter 11'
monospace-font-name='JetBrains Mono 11'
clock-format='12h'

[org/gnome/desktop/background]
picture-uri='file:///usr/share/backgrounds/obsidian/obsidian-topo-sparse.png'
picture-uri-dark='file:///usr/share/backgrounds/obsidian/obsidian-topo-sparse.png'
picture-options='zoom'
primary-color='#080808'
secondary-color='#080808'

# Load the system GDM wallpaper extension in the greeter session.
[org/gnome/shell]
enabled-extensions=['obsidian-gdm@local.whale']
disable-user-extensions=false

# Automatic suspend (Debian default kept commented)
[org/gnome/settings-daemon/plugins/power]
# sleep-inactive-ac-timeout=1200
# sleep-inactive-ac-type='suspend'
EOF

/usr/share/gdm/generate-config
# GDM's per-user dconf database may carry disable-user-extensions=true from
# the initial setup; reset it so enabled-extensions from the greeter defaults
# can load the system GDM wallpaper extension.
if [ -f /var/lib/gdm3/.config/dconf/user ]; then
  GDM_RT="$(mktemp -d /tmp/gdm-dconf-XXXXXX)"
  chown Debian-gdm:Debian-gdm "$GDM_RT"
  chmod 700 "$GDM_RT"
  runuser -u Debian-gdm -- env HOME=/var/lib/gdm3 \
    XDG_CONFIG_HOME=/var/lib/gdm3/.config XDG_RUNTIME_DIR="$GDM_RT" \
    DCONF_PROFILE=gdm dbus-run-session -- \
    dconf reset /org/gnome/shell/disable-user-extensions >/dev/null 2>&1 || true
  rm -rf "$GDM_RT"
fi
echo "==> GDM sign-in screen theme installed (takes effect on next logout/reboot)."
