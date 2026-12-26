#!/usr/bin/env bash
# Run isolated developer gates and logic/UI tests. Never mutates live GSettings:
# all mutation tests use GSETTINGS_BACKEND=memory and temporary XDG_DATA_HOME.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

BLOOD_BIN="${BLOOD_BIN:-$HOME/.blood/bin/blood}"
TMP_ROOT="${TMPDIR:-/tmp}/obsidian-settings-gates"
rm -rf "$TMP_ROOT"
mkdir -p "$TMP_ROOT"

echo "== Prepare disposable schema and isolated extension view =="
mkdir -p "$TMP_ROOT/schema" "$TMP_ROOT/data/gnome-shell" "$TMP_ROOT/build"
cat > "$TMP_ROOT/schema/org.example.ObsidianGate.gschema.xml" <<'XML'
<?xml version="1.0" encoding="UTF-8"?>
<schemalist>
  <schema id="org.example.ObsidianGate" path="/org/example/ObsidianGate/">
    <key name="count" type="i">
      <range min="0" max="100"/>
      <default>40</default>
    </key>
    <key name="enabled" type="b"><default>false</default></key>
    <key name="label" type="s"><default>'initial'</default></key>
    <key name="items" type="as"><default>['a']</default></key>
  </schema>
</schemalist>
XML
glib-compile-schemas "$TMP_ROOT/schema"
if [ -d "$HOME/.local/share/gnome-shell/extensions" ]; then
    ln -s "$HOME/.local/share/gnome-shell/extensions" "$TMP_ROOT/data/gnome-shell/extensions"
fi
REAL_SCHEMA_DIR="$HOME/.local/share/gnome-shell/extensions/obsidian@local.whale/schemas"

COMMON_FLAGS="-std=c11 -O2 -g -I $ROOT/native -I $ROOT/build"
PKG_CFLAGS="$(pkg-config --cflags gtk4 libadwaita-1 gio-2.0)"
PKG_LIBS="$(pkg-config --libs gtk4 libadwaita-1 gio-2.0)"

echo "== Build gate binaries =="
clang $COMMON_FLAGS $PKG_CFLAGS "$ROOT/native/obs_ffi.c" "$ROOT/tests/ffi_gate_test.c" -o "$TMP_ROOT/build/ffi_gate_test" $PKG_LIBS -lpthread -ldl -lm
clang $COMMON_FLAGS $PKG_CFLAGS -c "$ROOT/native/obs_ffi.c" -o "$TMP_ROOT/build/obs_ffi.o"
clang $COMMON_FLAGS $PKG_CFLAGS "$ROOT/tests/logic_test.c" "$TMP_ROOT/build/obs_ffi.o" "$ROOT/build/libobsidian_settings.a" -o "$TMP_ROOT/build/logic_test" $PKG_LIBS -lpthread -ldl -lm

echo "== B-02/B-06/B-08 native FFI gate =="
XDG_DATA_HOME="$TMP_ROOT/data" GSETTINGS_BACKEND=memory "$TMP_ROOT/build/ffi_gate_test" "$TMP_ROOT/schema" "$REAL_SCHEMA_DIR"

echo "== B-04 native widget events gate =="
if [ -n "${WAYLAND_DISPLAY:-}${DISPLAY:-}" ]; then
    clang $COMMON_FLAGS $PKG_CFLAGS "$ROOT/tests/b04_events_test.c" "$TMP_ROOT/build/obs_ffi.o" "$ROOT/build/libobsidian_settings.a" -o "$TMP_ROOT/build/b04_events_test" $PKG_LIBS -lpthread -ldl -lm
    rm -rf "$TMP_ROOT/b04-data"
    mkdir -p "$TMP_ROOT/b04-data/gnome-shell"
    if [ -d "$HOME/.local/share/gnome-shell/extensions" ]; then ln -s "$HOME/.local/share/gnome-shell/extensions" "$TMP_ROOT/b04-data/gnome-shell/extensions"; fi
    XDG_DATA_HOME="$TMP_ROOT/b04-data" GSETTINGS_BACKEND=memory GTK_A11Y=atspi "$TMP_ROOT/build/b04_events_test"
else
    echo "skip: no graphical session display for native widget gate"
fi

echo "== Fault-injected rollback / RecoveryRequired gate (test shim) =="
clang -std=c11 -O2 -g -DOBS_TEST_FAULT -I "$ROOT/native" -I "$ROOT/build" $PKG_CFLAGS -c "$ROOT/native/obs_ffi.c" -o "$TMP_ROOT/build/obs_ffi_fault.o"
clang -std=c11 -O2 -g -I "$ROOT/native" -I "$ROOT/build" $PKG_CFLAGS "$ROOT/tests/rollback_test.c" "$TMP_ROOT/build/obs_ffi_fault.o" "$ROOT/build/libobsidian_settings.a" -o "$TMP_ROOT/build/rollback_test" $PKG_LIBS -lpthread -ldl -lm
rm -rf "$TMP_ROOT/rollback-data"; mkdir -p "$TMP_ROOT/rollback-data/gnome-shell"
if [ -d "$HOME/.local/share/gnome-shell/extensions" ]; then ln -s "$HOME/.local/share/gnome-shell/extensions" "$TMP_ROOT/rollback-data/gnome-shell/extensions"; fi
XDG_DATA_HOME="$TMP_ROOT/rollback-data" GSETTINGS_BACKEND=memory "$TMP_ROOT/build/rollback_test"

echo "== B-08 API ownership stress (ASAN) =="
clang -std=c11 -O1 -g -fsanitize=address -I "$ROOT/native" -I "$ROOT/build" $PKG_CFLAGS -c "$ROOT/native/obs_ffi.c" -o "$TMP_ROOT/build/obs_ffi_asan.o"
clang -std=c11 -O1 -g -fsanitize=address -I "$ROOT/native" -I "$ROOT/build" $PKG_CFLAGS "$ROOT/tests/api_stress_test.c" "$TMP_ROOT/build/obs_ffi_asan.o" "$ROOT/build/libobsidian_settings.a" -o "$TMP_ROOT/build/api_stress_test" $PKG_LIBS -lpthread -ldl -lm
rm -rf "$TMP_ROOT/stress-data"; mkdir -p "$TMP_ROOT/stress-data/gnome-shell"
if [ -d "$HOME/.local/share/gnome-shell/extensions" ]; then ln -s "$HOME/.local/share/gnome-shell/extensions" "$TMP_ROOT/stress-data/gnome-shell/extensions"; fi
ASAN_OPTIONS=detect_leaks=0:abort_on_error=1 XDG_DATA_HOME="$TMP_ROOT/stress-data" GSETTINGS_BACKEND=memory "$TMP_ROOT/build/api_stress_test"

echo "== Blood logic integration test (ASAN) =="
clang -std=c11 -O1 -g -fsanitize=address -I "$ROOT/native" -I "$ROOT/build" $PKG_CFLAGS "$ROOT/tests/logic_test.c" "$TMP_ROOT/build/obs_ffi_asan.o" "$ROOT/build/libobsidian_settings.a" -o "$TMP_ROOT/build/logic_test_asan" $PKG_LIBS -lpthread -ldl -lm
rm -rf "$TMP_ROOT/logic-data-asan"
mkdir -p "$TMP_ROOT/logic-data-asan/gnome-shell"
if [ -d "$HOME/.local/share/gnome-shell/extensions" ]; then ln -s "$HOME/.local/share/gnome-shell/extensions" "$TMP_ROOT/logic-data-asan/gnome-shell/extensions"; fi
ASAN_OPTIONS=detect_leaks=0:abort_on_error=1 XDG_DATA_HOME="$TMP_ROOT/logic-data-asan" GSETTINGS_BACKEND=memory "$TMP_ROOT/build/logic_test_asan" "$TMP_ROOT/logic-data-asan"
rm -rf "$TMP_ROOT/logic-data"
mkdir -p "$TMP_ROOT/logic-data/gnome-shell"
if [ -d "$HOME/.local/share/gnome-shell/extensions" ]; then
    ln -s "$HOME/.local/share/gnome-shell/extensions" "$TMP_ROOT/logic-data/gnome-shell/extensions"
fi
XDG_DATA_HOME="$TMP_ROOT/logic-data" GSETTINGS_BACKEND=memory "$TMP_ROOT/build/logic_test" "$TMP_ROOT/logic-data"

if command -v python3 >/dev/null 2>&1 && [ -x "$ROOT/build/obsidian-settings" ] && [ -n "${AT_SPI_BUS_ADDRESS:-unix:path=/run/user/$(id -u)/at-spi/bus}" ]; then
    if python3 -c 'import gi; gi.require_version("Atspi","2.0"); from gi.repository import Atspi' >/dev/null 2>&1; then
        echo "== Optional AT-SPI UI test =="
        python3 "$ROOT/tests/ui_atspi_test.py" "$ROOT/build/obsidian-settings"
    else
        echo "skip: python3 Atspi GI bindings not available"
    fi
else
    echo "skip: optional AT-SPI UI test prerequisites missing"
fi

echo
echo "Gates complete. Temporary data: $TMP_ROOT"
