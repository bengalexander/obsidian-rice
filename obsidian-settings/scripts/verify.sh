#!/usr/bin/env bash
# Verify a built/installed Obsidian Settings without changing desktop configuration.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="${1:-$ROOT/build/obsidian-settings}"
BIN_DIR="${XDG_BIN_HOME:-$HOME/.local/bin}"
APPS_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
ICONS_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/scalable/apps"
DESKTOP_DEST="$APPS_DIR/org.obsidian.Settings.desktop"
ICON_DEST="$ICONS_DIR/org.obsidian.Settings.svg"

fail=0
ok() { echo "ok: $*"; }
bad() { echo "FAIL: $*" >&2; fail=1; }

if [ -x "$BIN" ]; then ok "native executable present: $BIN"; else bad "native executable missing or not executable: $BIN"; fi
if [ -x "$BIN" ]; then
    if file "$BIN" | grep -q 'ELF 64-bit LSB.*x86-64'; then ok "ELF x86-64 native binary"; else bad "not an x86-64 ELF binary"; fi
    deps="$(ldd "$BIN" 2>/dev/null || true)"
    for lib in libgtk-4 libadwaita-1 libgio-2.0 libglib-2.0; do
        if printf '%s\n' "$deps" | grep -q "$lib"; then ok "runtime dependency present: $lib"; else bad "missing runtime dependency: $lib"; fi
    done
    if printf '%s\n' "$deps" | grep -Eqi 'python|node|electron|webkit|libcef'; then bad "unexpected web/Python runtime dependency in binary"; else ok "no Python/web/Electron runtime dependency"; fi
    symcount="$(nm "$BIN" 2>/dev/null | grep -c ' T obs_new$' || true)"
    if [ "${symcount:-0}" -ge 1 ]; then ok "Blood static library symbols linked (obs_new)"; else bad "Blood symbols not found in binary"; fi
fi

if [ -f "$DESKTOP_DEST" ]; then
    ok "desktop entry installed: $DESKTOP_DEST"
    if command -v desktop-file-validate >/dev/null 2>&1; then
        if desktop-file-validate "$DESKTOP_DEST"; then ok "desktop entry validates"; else bad "desktop entry validation failed"; fi
    fi
    exec_line="$(grep '^Exec=' "$DESKTOP_DEST" | head -n1 | cut -d= -f2- | tr -d '"')"
    if [ -n "$exec_line" ] && [ -x "$exec_line" ]; then ok "desktop Exec points to an executable absolute path: $exec_line"; else bad "desktop Exec path is not executable: $exec_line"; fi
    if grep -q '^Terminal=false$' "$DESKTOP_DEST"; then ok "desktop entry does not open a terminal"; else bad "desktop entry Terminal=false missing"; fi
else
    bad "desktop entry not installed at $DESKTOP_DEST (run scripts/install.sh)"
fi
if [ -f "$ICON_DEST" ]; then ok "icon installed: $ICON_DEST"; else bad "icon not installed at $ICON_DEST"; fi

echo
if [ "$fail" -eq 0 ]; then echo "verify: PASS"; else echo "verify: FAIL"; exit 1; fi
