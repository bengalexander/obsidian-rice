#!/usr/bin/env bash
# Reproducible build for Obsidian Settings (Blood static core + native GTK4 host).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

BLOOD_BIN="${BLOOD_BIN:-}"
if [ -z "$BLOOD_BIN" ]; then
    if [ -x "$HOME/.blood/bin/blood" ]; then
        BLOOD_BIN="$HOME/.blood/bin/blood"
    elif command -v blood >/dev/null 2>&1; then
        BLOOD_BIN="$(command -v blood)"
    else
        echo "error: Blood compiler not found. Expected \$HOME/.blood/bin/blood or blood on PATH." >&2
        echo "Install the pinned toolchain documented in docs/TOOLCHAIN.md." >&2
        exit 1
    fi
fi

BLOOD_VER="$("$BLOOD_BIN" --version 2>/dev/null | head -n1 || true)"
echo "Blood compiler: $BLOOD_BIN ($BLOOD_VER)"
if ! "$BLOOD_BIN" --version 2>/dev/null | grep -q '0\.0\.23'; then
    echo "warning: package.blood pins toolchain 0.0.23; the Blood wrapper should switch automatically." >&2
fi

for tool in clang pkg-config; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "error: required build tool '$tool' is missing" >&2
        exit 1
    fi
done

for mod in gtk4 libadwaita-1 gio-2.0; do
    if ! pkg-config --exists "$mod"; then
        echo "error: pkg-config module '$mod' is missing (install dev packages documented in docs/TOOLCHAIN.md)" >&2
        exit 1
    fi
done

export PATH="$(dirname "$BLOOD_BIN"):$PATH"
mkdir -p build

echo "== Blood checks =="
"$BLOOD_BIN" check
echo "== Blood tests =="
"$BLOOD_BIN" test
echo "== Blood static library + generated C header =="
"$BLOOD_BIN" build obsidian_settings --emit staticlib --emit-header native/blood_api.h -o build/libobsidian_settings.a

CFLAGS_COMMON=(-std=c11 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations -I native -I build)
PKG_CFLAGS=($(pkg-config --cflags gtk4 libadwaita-1 gio-2.0))
PKG_LIBS=($(pkg-config --libs gtk4 libadwaita-1 gio-2.0))

echo "== Native GTK/GLib bridge =="
clang "${CFLAGS_COMMON[@]}" "${PKG_CFLAGS[@]}" -c native/obs_ffi.c -o build/obs_ffi.o
clang "${CFLAGS_COMMON[@]}" "${PKG_CFLAGS[@]}" -c native/gtk_host.c -o build/gtk_host.o

echo "== Link executable =="
clang build/gtk_host.o build/obs_ffi.o build/libobsidian_settings.a -o build/obsidian-settings \
    "${PKG_LIBS[@]}" -lpthread -ldl -lm

echo "Built: $ROOT/build/obsidian-settings"
ls -l "$ROOT/build/obsidian-settings"
