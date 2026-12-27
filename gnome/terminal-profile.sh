#!/usr/bin/env bash
# Obsidian rice — GNOME Terminal (normal terminal) profile:
# dark monochrome styling, JetBrains Mono 11, Zsh + Starship + coloured Debian banner.
set -euo pipefail

PROFILE_ID="$(gsettings get org.gnome.Terminal.ProfilesList default 2>/dev/null | tr -d "'")"
if [ -z "$PROFILE_ID" ]; then
  echo "No GNOME Terminal default profile found; open gnome-terminal once first." >&2
  exit 1
fi
P="org.gnome.Terminal.Legacy.Profile:/org/gnome/terminal/legacy/profiles:/:$PROFILE_ID/"

gsettings set "$P" visible-name 'Obsidian'
gsettings set "$P" use-system-font false
gsettings set "$P" font 'JetBrains Mono 11'
gsettings set "$P" use-theme-colors false
gsettings set "$P" background-color '#080808'
gsettings set "$P" foreground-color '#f5f5f5'
gsettings set "$P" bold-color-same-as-fg true
gsettings set "$P" cursor-background-color '#f5f5f5'
gsettings set "$P" cursor-foreground-color '#080808'
gsettings set "$P" cursor-shape 'ibeam'
gsettings set "$P" palette "['#1a1a1a', '#c96a6a', '#8fae7f', '#c9b37a', '#7f9bb5', '#a88bb5', '#7fb5b0', '#cccccc', '#4a4a4a', '#e08585', '#a9c79a', '#e0c98f', '#9ab5cf', '#c0a3cc', '#9acfc9', '#f5f5f5']"
gsettings set "$P" use-custom-command true
gsettings set "$P" custom-command '/usr/bin/zsh'
gsettings set "$P" login-shell false
gsettings set "$P" audible-bell false

echo "GNOME Terminal profile ($PROFILE_ID) configured: JetBrains Mono 11, Obsidian colours, launches Zsh."
