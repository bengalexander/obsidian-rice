#!/usr/bin/env bash
# Obsidian rice — Phase 1: five fixed workspaces.
set -euo pipefail

# No dynamic workspaces; exactly five permanent workspaces on the primary monitor.
gsettings set org.gnome.mutter dynamic-workspaces false
gsettings set org.gnome.desktop.wm.preferences num-workspaces 5
gsettings set org.gnome.mutter workspaces-only-on-primary true

echo "Workspaces configured:"
echo "  dynamic-workspaces         = $(gsettings get org.gnome.mutter dynamic-workspaces)"
echo "  num-workspaces             = $(gsettings get org.gnome.desktop.wm.preferences num-workspaces)"
echo "  workspaces-only-on-primary = $(gsettings get org.gnome.mutter workspaces-only-on-primary)"
