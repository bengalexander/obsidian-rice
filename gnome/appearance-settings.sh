#!/usr/bin/env bash
# Obsidian rice — Phase 2: visual foundation (wallpaper, fonts, dark appearance).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
HERE="${HOME:-/home/ben}"
BG_DIR="$HERE/.local/share/backgrounds"
mkdir -p "$BG_DIR"
cp -f "$REPO/assets/wallpapers/obsidian-topo-sparse.png" "$BG_DIR/obsidian-topo-sparse.png"
cp -f "$REPO/assets/wallpapers/obsidian-topo-dense.png" "$BG_DIR/obsidian-topo-dense.png"

URI_SPARSE="file://$BG_DIR/obsidian-topo-sparse.png"
URI_DENSE="file://$BG_DIR/obsidian-topo-dense.png"

# Desktop wallpaper (both light/dark keys) + lock screen wallpaper where supported.
gsettings set org.gnome.desktop.background picture-uri "$URI_SPARSE"
gsettings set org.gnome.desktop.background picture-uri-dark "$URI_SPARSE"
gsettings set org.gnome.desktop.background picture-options 'zoom'
gsettings set org.gnome.desktop.background primary-color '#080808'
gsettings set org.gnome.desktop.background secondary-color '#080808'
gsettings set org.gnome.desktop.background show-desktop-icons false 2>/dev/null || true
gsettings set org.gnome.desktop.screensaver picture-uri "$URI_SPARSE" 2>/dev/null || true
gsettings set org.gnome.desktop.screensaver picture-options 'zoom' 2>/dev/null || true
gsettings set org.gnome.desktop.screensaver primary-color '#080808' 2>/dev/null || true
gsettings set org.gnome.desktop.screensaver secondary-color '#080808' 2>/dev/null || true

# Dark appearance, Inter UI font, JetBrains Mono monospace.
gsettings set org.gnome.desktop.interface color-scheme 'prefer-dark'
gsettings set org.gnome.desktop.interface font-name 'Inter 11'
gsettings set org.gnome.desktop.interface document-font-name 'Inter 11'
gsettings set org.gnome.desktop.interface monospace-font-name 'JetBrains Mono 11'
gsettings set org.gnome.desktop.interface clock-format '12h'
# No hot corner: avoid the overview / app grid opening at login or on pointer bumps
gsettings set org.gnome.desktop.interface enable-hot-corners false
gsettings set org.gnome.desktop.wm.preferences audible-bell false
gsettings set org.gnome.desktop.interface clock-show-date false
gsettings set org.gnome.desktop.interface clock-show-seconds false
gsettings set org.gnome.desktop.interface clock-show-weekday false
# Minimal window controls (no appmenu button in titlebars)
gsettings set org.gnome.desktop.wm.preferences button-layout ':close'

# Touchpad: bottom-right corner acts as right-click (Windows-style areas mode).
gsettings set org.gnome.desktop.peripherals.touchpad click-method 'areas'

echo "Wallpaper: $(gsettings get org.gnome.desktop.background picture-uri)"
echo "Lock screen: $(gsettings get org.gnome.desktop.screensaver picture-uri 2>/dev/null || echo 'n/a')"
echo "Fonts: $(gsettings get org.gnome.desktop.interface font-name) / $(gsettings get org.gnome.desktop.interface monospace-font-name)"
echo "Dense variant available at: $URI_DENSE"
