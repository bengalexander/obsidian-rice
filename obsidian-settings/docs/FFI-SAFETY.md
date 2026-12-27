# FFI safety, ownership and threading

Scope: the native boundary between the **Blood 0.0.23** core (`*.blood`, 5,235 lines, 35 `@export` entry points) and the local C interoperability layer (`native/obs_ffi.c` 1,412 lines and `native/gtk_host.c` 3,060 lines). The C layer is toolkit/system glue only; it contains no settings registry, validation rules, transaction planner, snapshot format, shortcut conflict policy or import policy. Those live in Blood.

## Linking model and trusted symbols

- **Model B**: `blood build obsidian_settings --emit staticlib --emit-header native/blood_api.h` produces `build/libobsidian_settings.a`, linked into the native executable `build/obsidian-settings`. The C host owns `main` and the GTK/Adw main loop and calls `obs_*` exports.
- `package.blood` grants only `ffi.symbols: ["obs_*"]` (exact/trailing wildcard per Blood 0.0.23 guide). The 40 C symbols imported by `host.blood`'s `extern service Host` all have prefix `obs_c_` and map to functions in `native/obs_ffi.c`. No fetched packages are used.
- System libraries linked: GTK4 4.18.6, Libadwaita 1.7.6, GLib/GIO/GObject 2.84.4, GdkPixbuf, Pango, Cairo, libc/pthread/dl/m. Nothing is bundled or globally installed; no network library is called.
- Generated header (`native/blood_api.h`) declares the 35 exports plus Blood's embedding runtime: `blood_thread_enter()`, `blood_thread_leave()`, `blood_last_trap_code()`, `blood_last_trap_msg()`, `blood_cdylib_last_trap()`.

### Exported Blood API (`@export("obs_*")`)

`obs_new`, `obs_free`, `obs_frame`, `obs_status`, `obs_page`, `obs_edit`, `obs_shortcuts`, `obs_search`, `obs_shortcut_propose`, `obs_shortcut_reassign`, `obs_shortcut_clear`, `obs_shortcut_reset`, `obs_discard`, `obs_pending_review`, `obs_apply`, `obs_undo`, `obs_history`, `obs_plan_reset_page`, `obs_plan_reset_all`, `obs_plan_restore`, `obs_plan_import`, `obs_plan_recover`, `obs_plan_apply`, `obs_plan_cancel`, `obs_snapshots`, `obs_snapshot_create`, `obs_snapshot_delete`, `obs_snapshot_detail`, `obs_export`, `obs_external`, `obs_watch_list`, `obs_action`, `obs_perf`, `obs_perf_reset`, `obs_diagnostics_bg`.

### C shim symbols (`extern service Host`, implemented in `native/obs_ffi.c`)

| Group | Symbols | Purpose / why C is required |
|---|---|---|
| Buffers / time / hashing | `obs_c_home_dir`, `obs_c_getenv`, `obs_c_now_ms`, `obs_c_now_text`, `obs_c_sha256` | NUL-free slice output, UTC timestamp, GLib checksum |
| Filesystem | `obs_c_fs_read`, `obs_c_fs_write`, `obs_c_fs_append`, `obs_c_fs_delete`, `obs_c_fs_exists`, `obs_c_fs_is_dir`, `obs_c_fs_size`, `obs_c_fs_list`, `obs_c_fs_mkdirs` | Atomic temp+fsync+rename writes, explicit modes, directory listing sorting, recursive mkdir |
| GSettings / schema discovery | `obs_c_schema_add_dir`, `obs_c_gs_get`, `obs_c_gs_get_strv`, `obs_c_gs_set`, `obs_c_gs_set_strv`, `obs_c_gs_reset`, `obs_c_gs_default`, `obs_c_gs_writable`, `obs_c_gs_user_set`, `obs_c_gs_schema_present`, `obs_c_gs_list_keys`, `obs_c_gs_key_meta` | GVariant typed conversion, extension schema source registration, explicit-set vs default, range/choices metadata |
| Discovery / status | `obs_c_sysinfo`, `obs_c_extensions_list`, `obs_c_extension_info`, `obs_c_caffeine_status`, `obs_c_mpris_players`, `obs_c_power_info`, `obs_c_power_set`, `obs_c_which`, `obs_c_debian_logo` | Read-only session D-Bus queries, version queries, bounded fixed-argv captures, power-profile service, numeric power-profile validation |
| UI glue | `obs_c_open_folder`, `obs_c_open_terminal`, `obs_c_open_settings`, `obs_c_import_wallpaper`, `obs_c_accel_normalize` | Launch default handler/fixed apps, validate and copy local wallpaper through GdkPixbuf, GTK accelerator parsing/normalising |

`native/gtk_host.c` uses `obs_settings_new()` from `obs_ffi.c` (shared schema source lookup) to create GSettings objects only for change watches; values are still read/validated/transacted by Blood through C adapters.

## String and buffer rules

- Blood slices are `(const uint8_t *ptr, size_t len)` without a guaranteed trailing NUL. `slice_to_cstr()` copies exactly `len` bytes and appends a C NUL before use. Empty slices work with `ptr == NULL, len == 0`.
- Output buffers are C-owned (host uses a single 1 MiB buffer for normal calls; diagnostics worker allocates its own 1 MiB buffer; wallet/read adapters use 512 KiB Blood buffers). `obs_*` exports copy at most `out_len` bytes and NUL-terminate when capacity allows; `api.blood`'s `write_output` enforces bounds. All callers allocate `BLOOD_OUT_CAP` (1 MiB). Oversized text is truncated only at the protocol boundary; limits inside Blood reject oversized imports/values before mutation.
- Fields crossing the line protocol are sanitised to single-line/tab fields (`sanitize_field`) in Blood; C splits lines on `\n` and tabs with GLib string utilities and never renders fields as Pango markup (every row disables markup before setting title/subtitle; group titles/descriptions are markup-escaped).
- File read in `obs_c_fs_read` detects files larger than the buffer (reads one extra byte) and returns `-1` rather than silently truncating JSON/snapshots.
- Imported files are read with a hard 2 MiB limit in Blood; wallpaper import validates format/size/dimensions in C before an atomic copy with explicit mode `0644`; destination must be a direct child of the managed `$XDG_DATA_HOME/backgrounds/obsidian-rice/` directory with no path traversal.
- `obs_c_fs_write` writes temp file in the destination directory with `O_EXCL`, `fsync`s file, renames atomically and `fsync`s the parent directory; it rejects trailing slash and `/../` paths. Snapshot/journal/commit/metadata writes use mode `0600`; app directories are `0700`.
- Memory for returned strings in C is GLib-owned and freed at the right scope; no C pointer is stored in a Blood struct. Blood owns all owned buffers; C also checks `blood_last_trap_code()` after every export call and displays a sanitised internal error (raw trap text to stderr only).

## Handles, ownership and GObject lifetime

- Persistent Blood state lives in one `std.hot` generation-tagged box (`State`), created by `obs_new()` via `try_box_new` and dropped by `obs_free()` via `try_box_drop`. Exports use `try_with_box` / `try_with_box_mut` scoped leases; a null/invalid/stale/busy handle yields `error\tInvalid application state handle` (no arbitrary-pointer dereference). Scoped leases are unwound on Blood traps inside `@export` frames, so a rejected call does not strand a busy slot.
- C never passes GObject/GTK pointers into Blood; widgets are identified only by C-side contexts attached to widgets (`g_object_set_data_full`). Blood handles are opaque `u64` tokens.
- GSettings objects are created per operation through `obs_settings_new`/`open_checked` and `g_object_unref`'d immediately after use. `open_checked` verifies schema presence, key existence and relocatable path validity before touching GSettings, preventing GLib criticals/aborts on malformed keys or paths (tested in `tests/ffi_gate_test.c`).
- `GVariant`s: `g_settings_get_value`/`get_user_value`/`default_value`/`key_get_range`/`get_strv` results are unref'd/freed on every path; values passed to `g_settings_set_value` are sunk with `g_variant_ref_sink` and unreffed after use.
- **Fixed ownership bug**: `gtk_font_dialog_button_new()` and `gtk_color_dialog_button_new()` take **full ownership** (`transfer full`) of their dialog argument. An earlier double-unref (our `g_object_set_data_full(..., g_object_unref)` plus the button's own unref) was found by ASAN during repeated Terminal/Appearance page rebuilds and removed; only the widget owns the dialog now.
- Widget contexts (`RowCtx`, `SCInfo`, `SnapCtx`, `ReviewCtx`) are freed by `g_object_set_data_full` destroy notifiers when their owning row/dialog dies; callbacks never outlive their widget. Shortcut rows keep their `SCInfo` alive via the row, and the temporary parsing array does not free elements a second time.
- `AdwAlertDialog`s are sunk with `g_object_ref_sink` before `adw_alert_dialog_choose` and unreffed once in the completion callback; `ReviewCtx` duplicates plan token/kind before the temporary parse strings are freed (another ASAN-found double free, fixed).
- `GtkFileDialog` is created once per App and reused; `GtkFontDialog`/`GtkColorDialog` are owned by their buttons as documented above.
- `GtkSearchEntry` popover is parented to a wrapper box (container) rather than directly to the non-container entry, avoiding a GTK finalization warning; finalization/close is warning-free under tests.

## Threading model and cancellation

- **Main thread**: all GTK/Libadwaita widget creation/mutation, all Blood state access, GSettings watches and transactions. `blood_thread_enter()` is called once before `g_application_run`; `blood_thread_leave()` after. C callbacks from GSettings changed signals coalesce through a 180 ms timer; while `app->applying` is true (set around `obs_apply`/`obs_plan_apply`/`obs_undo`), self-induced changed signals are ignored to prevent feedback loops.
- **Background diagnostics only**: `run_diagnostics_async()` starts a `GTask` worker which allocates its own 1 MiB buffer, calls `blood_thread_enter()`, calls the stateless exported `obs_diagnostics_bg()` (does not touch the `State` box), reads trap code, calls `blood_thread_leave()`, and returns the buffer via `g_task_return_pointer`; the GTK-thread completion shows the dialog. UI navigation remains responsive during the worker, and closing the window while diagnostics is running exits cleanly without a crash. No GTK API is called from the worker. No other Blood API is called off the main thread.
- No Blood-captured closures cross into C. No C callback calls back into Blood except the normal main-thread GSettings watch callback which schedules `obs_external()` on the main loop. Signal subscriptions/timers are removed on window destroy/shutdown; Performance polling stops on navigation, window close and app shutdown (`obs_perf_reset` resets sampling baseline). Diagnostics worker is short and bounded; process exit tears down its process-owned thread.

## Bounded commands, subprocesses and D-Bus

- No shell is ever invoked. `run_capture()` uses `fork`/`execvp` with a fixed argv built in C (only whitelisted binary names/arguments: `gnome-shell --version`, `powerprofilesctl get|list|set <validated enum>`, `fastfetch --logo debian --structure os:kernel:de:wm:cpu:gpu:memory:uptime`), non-blocking pipe reads with both a hard byte cap and monotonic timeout; on timeout it sends `SIGKILL` and reaps. `obs_c_debian_logo` reconstructs Fastfetch's ANSI cursor layout into aligned plain text (logo + system summary) and requests no title/hostname fields (no username/hostname in output).
- `obs_c_open_terminal`/`obs_c_open_settings`/`obs_c_open_folder` launch via GLib spawn/default-handler with fixed enum/panel values; `settings.open` validates panel against a whitelist in Blood; folders are checked to exist as directories before opening. Terminal/profile/config filenames are never interpolated into shells.
- D-Bus calls are read-only queries (`ListExtensions`, `GetExtensionInfo`, `IsInhibited`, `ListNames`) on the session bus with 1.5–2 s timeouts, except power profile changes which are made by `powerprofilesctl` (validated enum, read-back check) rather than bypassing daemon policy. No arbitrary D-Bus method name or destination comes from imported data.
- `obs_c_import_wallpaper` uses `gdk_pixbuf_get_file_info` (header inspection, no full decode/decompression) to check PNG/JPEG/WebP, dimensions 64–16384 and file size ≤40 MiB, then streams a copy; no remote URLs or executable content.

## Secrets, privacy, resource bounds

- Snapshots, commits, journal, diagnostics and exports never include passwords, network secrets, tokens, clipboard contents, music, browsing/history or whole dconf dumps. Only managed setting IDs/values and shortcut bindings (no custom command strings) are stored; paths are stored relative to `~` for managed wallpapers. Diagnostics shortens home paths and excludes hostname/username; tests assert no `/home/ben` appears.
- Snapshot app directory `0700`, snapshot/commit/journal/meta files `0600`; exports written `0600` to the user-chosen destination. Automatic transaction snapshots retained ≤40 entries and ~10 MiB; adoption/manual snapshots never auto-deleted.
- Output buffers and imports are size-bounded; no network code or telemetry exists in the binary.

## Known pre-alpha caveats

Blood 0.0.23 is a pre-alpha compiler with acknowledged ownership-checker gaps. We rely on its checked ownership rules, staticlib ABI, trap codes, scoped hot-box leases, and extensive tests (Blood unit tests, C ABI gate, B-04 widget events, ASAN integration/stress/UI runs). This documentation does not claim formal memory safety or production readiness. The C layer stays small and audited; any new C symbol or GTK API must be added to `host.blood`/`obs_ffi.c`, compiled, and tested under `tests/run-gates.sh` (including ASAN) before release.
