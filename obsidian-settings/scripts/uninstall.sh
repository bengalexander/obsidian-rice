#!/usr/bin/env bash
# User-local uninstall of Obsidian Settings. Never removes the rice or Blood toolchain.
set -euo pipefail

REMOVE_DATA=0
for arg in "$@"; do
    case "$arg" in
        --remove-data) REMOVE_DATA=1 ;;
        --help|-h)
            echo "Usage: $0 [--remove-data]"
            echo "  Default: remove the app executable, desktop entry and icon only."
            echo "  --remove-data: also remove the app's local snapshots, history and journal."
            echo "Snapshots are recovery data; --remove-data is explicit and irreversible."
            exit 0;;
        *) echo "error: unknown option $arg" >&2; exit 2;;
    esac
done

BIN_DIR="${XDG_BIN_HOME:-$HOME/.local/bin}"
APPS_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
ICONS_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/512x512/apps"
DATA_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/obsidian-settings"

BIN_DEST="$BIN_DIR/obsidian-settings"
DESKTOP_DEST="$APPS_DIR/org.obsidian.Settings.desktop"
ICON_DEST="$ICONS_DIR/org.obsidian.Settings.png"

rm -f "$BIN_DEST" "$DESKTOP_DEST" "$ICON_DEST" "${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/scalable/apps/org.obsidian.Settings.svg"
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$APPS_DIR" >/dev/null 2>&1 || true
fi

if [ "$REMOVE_DATA" -eq 1 ]; then
    case "$DATA_DIR" in
        */obsidian-settings) ;;
        *) echo "refusing to remove unexpected data path: $DATA_DIR" >&2; exit 1;;
    esac
    if [ -d "$DATA_DIR" ]; then
        rm -rf "$DATA_DIR"
        echo "Removed app data: $DATA_DIR (including snapshots and journal)"
    fi
else
    echo "Kept app data and snapshots: $DATA_DIR (use --remove-data to remove them explicitly)"
fi

echo "Removed Obsidian Settings executable, desktop entry and icon."
echo "Rice extensions, GNOME configuration, wallpapers, terminal profiles and the Blood toolchain were left untouched."
