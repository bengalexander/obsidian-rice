#!/usr/bin/env bash
# Obsidian rice — read-only verification / acceptance evidence helper.
set -u

echo "===== SESSION ====="
. /etc/os-release && echo "OS: $PRETTY_NAME"
echo "Kernel: $(uname -r)"
echo "GNOME Shell: $(gnome-shell --version 2>&1)"
echo "Session: ${XDG_SESSION_TYPE:-unknown}"
echo "Shell PID: $(pgrep -o gnome-shell 2>/dev/null || echo '?')"

echo
echo "===== EXTENSIONS ====="
gnome-extensions list --enabled 2>/dev/null
echo "Obsidian state: $(gnome-extensions info obsidian@local.whale 2>&1 | awk -F': ' '/^  State/{print $2}')"

echo
echo "===== WORKSPACES / SHORTCUTS ====="
echo "dynamic-workspaces: $(gsettings get org.gnome.mutter dynamic-workspaces)"
echo "num-workspaces: $(gsettings get org.gnome.desktop.wm.preferences num-workspaces)"
for i in 1 2 3 4 5; do
  echo "Super+$i -> $(gsettings get org.gnome.desktop.wm.keybindings switch-to-workspace-$i)"
  echo "Super+Shift+$i -> $(gsettings get org.gnome.desktop.wm.keybindings move-to-workspace-$i)"
done
echo "close: $(gsettings get org.gnome.desktop.wm.keybindings close)"
echo "fullscreen: $(gsettings get org.gnome.desktop.wm.keybindings toggle-fullscreen)"
echo "app grid: $(gsettings get org.gnome.shell.keybindings toggle-application-view)"
echo "message tray: $(gsettings get org.gnome.shell.keybindings toggle-message-tray)"
echo "screensaver/lock: $(gsettings get org.gnome.settings-daemon.plugins.media-keys screensaver)"

echo
echo "===== OBSIDIAN EXTENSION SETTINGS ====="
GS=org.gnome.shell.extensions.obsidian
for k in panel-enabled dashboard-enabled caffeine-enabled media-enabled cava-enabled hover-delay hide-delay cava-bars cava-framerate; do
  echo "$k = $(gsettings get $GS $k 2>/dev/null)"
done

echo
echo "===== APPEARANCE ====="
echo "color-scheme: $(gsettings get org.gnome.desktop.interface color-scheme)"
echo "font-name: $(gsettings get org.gnome.desktop.interface font-name)"
echo "monospace-font-name: $(gsettings get org.gnome.desktop.interface monospace-font-name)"
echo "wallpaper: $(gsettings get org.gnome.desktop.background picture-uri-dark)"
echo "clock-format: $(gsettings get org.gnome.desktop.interface clock-format)"

echo
echo "===== PACKAGES / TOOLS ====="
for p in kitty cava playerctl fastfetch linuxlogo zsh starship git fonts-jetbrains-mono fonts-inter gnome-shell-extension-caffeine; do
  printf "%-34s %s\n" "$p" "$(dpkg-query -W -f='${Version}' "$p" 2>/dev/null || echo 'not installed')"
done
for c in kitty cava playerctl fastfetch starship zsh; do printf "%-12s %s\n" "$c" "$(command -v "$c" || echo missing)"; done
flatpak list --columns=application,name,version,origin 2>/dev/null || true

echo
echo "===== LIVE PROCESS / RESOURCE CHECK ====="
echo "CAVA processes: $(pgrep -c cava 2>/dev/null || echo 0)"
ps -eo pid,pcpu,pmem,comm --sort=-pcpu | head -8
echo "Memory: $(free -h 2>/dev/null | awk '/Mem:/{print $3" used / "$2" total"}')"
echo "Battery: $(upower -i /org/freedesktop/UPower/devices/battery_BAT0 2>/dev/null | awk -F': +' '/state:|percentage:/{printf "%s ", $2}')"

echo
echo "===== RECENT OBSIDIAN / SHELL ERRORS ====="
journalctl --user -b 0 --no-pager 2>/dev/null | grep -iE 'obsidian|JS ERROR' | tail -15 || true
