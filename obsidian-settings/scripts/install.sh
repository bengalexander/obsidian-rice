#!/usr/bin/env bash
# User-local install of an already-built Obsidian Settings binary. No sudo required.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN_SRC="$ROOT/build/obsidian-settings"
ICON_SRC="$ROOT/assets/org.obsidian.Settings.png"
DESKTOP_TEMPLATE="$ROOT/packaging/org.obsidian.Settings.desktop.in"

if [ ! -x "$BIN_SRC" ]; then
    echo "error: $BIN_SRC not found. Run scripts/build.sh first (install does not install unbuilt development output automatically)." >&2
    exit 1
fi
if [ ! -f "$ICON_SRC" ] || [ ! -f "$DESKTOP_TEMPLATE" ]; then
    echo "error: packaging assets are missing under $ROOT" >&2
    exit 1
fi

BIN_DIR="${XDG_BIN_HOME:-$HOME/.local/bin}"
APPS_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
ICONS_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/512x512/apps"
DATA_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/obsidian-settings"
BIN_DEST="$BIN_DIR/obsidian-settings"
DESKTOP_DEST="$APPS_DIR/org.obsidian.Settings.desktop"
ICON_DEST="$ICONS_DIR/org.obsidian.Settings.png"

case "$BIN_DIR" in /*) ;; *) echo "error: XDG_BIN_HOME must resolve to an absolute path" >&2; exit 1;; esac
case "$APPS_DIR" in /*) ;; *) echo "error: XDG_DATA_HOME must resolve to an absolute path" >&2; exit 1;; esac

mkdir -p "$BIN_DIR" "$APPS_DIR" "$ICONS_DIR"
mkdir -p "$DATA_DIR"
chmod 700 "$DATA_DIR" 2>/dev/null || true

install -m 0755 "$BIN_SRC" "$BIN_DEST.tmp.$$"
mv -f "$BIN_DEST.tmp.$$" "$BIN_DEST"
install -m 0644 "$ICON_SRC" "$ICON_DEST.tmp.$$"
mv -f "$ICON_DEST.tmp.$$" "$ICON_DEST"
# Replace the earlier monochrome SVG icon with the raster photo-style icon.
rm -f "${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/scalable/apps/org.obsidian.Settings.svg"
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t "${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor" >/dev/null 2>&1 || true
fi

# Escape the absolute Exec path for the desktop entry Exec field and sed substitution.
EXEC_PATH="$BIN_DEST"
case "$EXEC_PATH" in
    *'"'*|*$'\n'*) echo "error: executable path contains unsupported characters for desktop entry" >&2; exit 1;;
esac
ESCAPED_EXEC="$(printf '%s' "$EXEC_PATH" | sed 's/[\\&|]/\\&/g')"
if printf '%s' "$EXEC_PATH" | grep -q ' '; then
    ESCAPED_EXEC="\"$ESCAPED_EXEC\""
fi
sed "s|@EXEC@|$ESCAPED_EXEC|g" "$DESKTOP_TEMPLATE" > "$DESKTOP_DEST.tmp.$$"
chmod 0644 "$DESKTOP_DEST.tmp.$$"
mv -f "$DESKTOP_DEST.tmp.$$" "$DESKTOP_DEST"

if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "$DESKTOP_DEST"
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$APPS_DIR" >/dev/null 2>&1 || true
fi

# Record app-owned install metadata for Overview (no rice setting or config file is written).
REVISION=""
if command -v git >/dev/null 2>&1 && git -C "$ROOT" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    REVISION="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || true)"
fi
json_escape() {
    printf '%s' "$1" | sed 's/\\/\\\\/g; s/"/\\"/g'
}
ROOT_JSON="$(json_escape "$ROOT")"
REV_JSON="$(json_escape "$REVISION")"
printf '{"repo_path":"%s","revision":"%s"}\n' "$ROOT_JSON" "$REV_JSON" > "$DATA_DIR/install.json.tmp.$$"
chmod 0600 "$DATA_DIR/install.json.tmp.$$"
mv -f "$DATA_DIR/install.json.tmp.$$" "$DATA_DIR/install.json"

echo "Installed:"
echo "  executable: $BIN_DEST"
echo "  desktop:    $DESKTOP_DEST"
echo "  icon:       $ICON_DEST"
echo "  app data:   $DATA_DIR (snapshots remain private, user-only)"
echo "No rice configuration, extensions or settings were modified by install."
