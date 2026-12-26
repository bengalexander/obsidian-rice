# Agent guide — obsidian-settings

This is the self-contained **Obsidian Settings** Blood package for the existing rice.
The running desktop implementation is authoritative; preserve its existing behaviour and workflow.

## Pinned tool / commands

- Blood **0.0.23** pinned in `package.blood` (`toolchain: "0.0.23"`). Local compiler: `$HOME/.blood/bin/blood`; export `PATH="$HOME/.blood/bin:$PATH"`.
- Inner loop: `blood check`, `blood test`, then `./scripts/build.sh` (also regenerates `native/blood_api.h`).
- Full isolated gates: `./tests/run-gates.sh` (memory GSettings backend + temporary XDG dirs; never live mutations).
- Packaging: `./scripts/install.sh`, `./scripts/verify.sh`, `./scripts/uninstall.sh` (no sudo; user-local).
- `blood guide language|std|ffi|testing` and `blood show --sig` are the language references; do not guess syntax from Rust/Zig.

## Conventions / architecture

- **Blood owns semantics**: registry (`registry.blood`), discovery (`discovery.blood`), model/validation (`model.blood`), pending state (`state.blood`), transactions/undo (`transactions.blood`), reviewed plans/import/export (`plans.blood`), shortcuts (`shortcuts.blood`), snapshots/journal/commits (`store.blood`), diagnostics (`diagnostics.blood`), performance (`perf.blood`), page/API protocol (`api.blood`).
- **C is narrow glue**: `native/obs_ffi.c` implements only `obs_c_*` adapters (GSettings/GVariant, filesystem, bounded fixed-argv read-only captures, read-only D-Bus queries, image validation, SHA-256, accelerator normalisation, opening folders/settings/terminal). `native/gtk_host.c` builds native GTK4/Libadwaita widgets, parses Blood's tab-separated line protocol, and forwards events. Do not put setting IDs, validation rules, transaction logic or snapshot format in C.
- **C ABI model B**: Blood builds a static library + generated C header (`blood build obsidian_settings --emit staticlib --emit-header native/blood_api.h -o build/libobsidian_settings.a`); the C host owns `main`/GTK loop and calls `obs_*` exports. Handles are generation-tagged `std.hot` boxes accessed with `try_with_box` / `try_with_box_mut`; C checks `blood_last_trap_code()` after every export call.
- **String/slice protocol**: Blood slices cross as `(const uint8_t*, size_t)`; C copies and NUL-terminates. Blood output is written to a C-provided buffer (currently 1 MiB) by `write_output`, NUL-terminated where capacity allows; output fields are sanitised to single-line tab protocol. Maximum payload is bounded; never pass unvalidated paths/commands to C.
- **Integration**: extension schema/UUIDs are discovered dynamically from user/system extension roots and `metadata.json` (no machine-specific UUID/schema-path hardcoding); extension schema dir is registered via `obs_c_schema_add_dir`; the terminal default profile is discovered through `org.gnome.Terminal.ProfilesList`.
- **Safety invariants**: no root runtime; no network; no background daemon; no shell command execution (fixed argv only in `obs_c_open_*`/`run_capture`); atomic file writes (temp + fsync + rename + dir fsync) with modes `0600`/`0644`; snapshot app dirs `0700`; no secrets/personal data in snapshots/diagnostics/exports; never reset unrelated GNOME config; never mutate boot/kernel/graphics/security/PAM/firewall/updates.
- **Pending/transactions**: all edits staged; Apply review then transaction (before-state snapshot + journal → writes → read-back verify → commit record; rollback or RecoveryRequired). Plans (reset/restore/import/recover) are diff-reviewed and only selected enabled IDs apply. External GSettings changes watched via C watches → `obs_external` → conflict blocking.

## FFI C symbol contract

`package.blood` grants `ffi.symbols: ["obs_*"]`. `host.blood`'s `extern service Host` lists every `obs_c_*` symbol and signature; keep `native/obs_ffi.c` in exact ABI sync. Export list is rooted by `@export("obs_*")` in `api.blood`. Owned GObject transfers: `gtk_font_dialog_button_new`/`gtk_color_dialog_button_new` take **full ownership** of the dialog (do not unref again); `gs_settings_new` objects are unref'd after use; `g_variant` refs sink/unref carefully. No Blood closures cross the C boundary; no C callback invokes Blood off the main thread except `obs_diagnostics_bg` (stateless, thread-enter/leave, bounded buffer).

## Tests / environment

- `blood test` tests are pure (no Host calls) — validation, canonical accelerators, collisions, JSON round trips, metadata parsing.
- Native/integration gates use `GSETTINGS_BACKEND=memory` and temp `XDG_DATA_HOME` with a temp symlink view of user extensions; never run mutation tests against live GSettings.
- ASAN runs caught ownership bugs (GtkFontDialog/ColorDialog full-transfer double unref; review token double free); keep `tests/run-gates.sh` and ASAN steps passing.
- Do not run `blood update`, package installs, logout/reboot, or live desktop changes without explicit user approval. Do not modify the main rice repo files outside `obsidian-settings/` unless requested.
