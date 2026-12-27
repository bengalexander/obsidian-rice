# Configuration map and discovery baseline

Discovery was performed read-only on the actual deployed rice (2026-12-26) before any mutation. The running configuration is authoritative and differs in several places from the original desktop specification; differences are preserved and reported rather than reset.

Machine-readable inventory: **`inventory.tsv`** (193 rows: 101 page settings/status/actions + 92 discoverable shortcuts) with columns:

`setting_id, page, owner, source, type, current, known_default, writable, application, validator, backup_strategy, verification, capability_reason`

Human-readable tables generated from the same data are included at the end of this document. Current values are the observed deployed baseline (taken without modifying GSettings); `known_default` is the captured initial adoption baseline used for section/all reset, not a fabricated generic GNOME default. A live adoption snapshot is stored on first app launch at `$XDG_DATA_HOME/obsidian-settings/snapshots/adoption-*.json` with explicit-set state per GSettings key.

## Discovered sources (no hardcoded UUID/schema path)

- Extension roots scanned: `$XDG_DATA_HOME/gnome-shell/extensions` (user) and `/usr/share/gnome-shell/extensions` (system); `metadata.json` supplies UUID, name, description, shell-version, session-modes and `settings-schema`; each extension's `schemas/` directory is registered as a read-only GSettings schema source. Schema ID is taken from metadata when present and verified, otherwise read from the extension's `.gschema.xml`.
- Discovered user extensions (current baseline):
  - `obsidian@local.whale` — Obsidian shell extension, enabled, compatible with GNOME Shell 48, schema `org.gnome.shell.extensions.obsidian` (found by schema keys `panel-enabled` + `dashboard-enabled`, not by hardcoded UUID).
  - `obsidian-lock@local.whale` — Obsidian lock-screen extension, enabled (session modes `user`, `unlock-dialog`).
- Discovered system extension: `obsidian-gdm@local.whale` — GDM greeter extension (session mode `gdm`), shown read-only.
- GNOME native schemas used: `org.gnome.desktop.interface`, `org.gnome.desktop.background`, `org.gnome.desktop.wm.preferences`, `org.gnome.desktop.wm.keybindings`, `org.gnome.shell.keybindings`, `org.gnome.mutter`, `org.gnome.settings-daemon.plugins.media-keys`, `org.gnome.settings-daemon.plugins.media-keys.custom-keybinding` (relocatable), `org.gnome.Terminal.ProfilesList`, `org.gnome.Terminal.Legacy.Profile` (relocatable path from the discovered default profile id).
- Session/status sources: `org.gnome.Shell.Extensions` D-Bus (`ListExtensions`, `GetExtensionInfo`), `org.gnome.SessionManager.IsInhibited(8)`, session D-Bus `ListNames` (MPRIS), `powerprofilesctl` (power-profiles-daemon), `/proc/stat`, `/proc/meminfo`, `/sys/class/power_supply`, `/sys/class/thermal`, installed executables located via `g_find_program_in_path`, Fastfetch (bounded fixed-argv Debian logo + system-summary preview).
- Application data: `$XDG_DATA_HOME/obsidian-settings/` (`snapshots/`, `commits/`, `journal.json`, `adoption.id`, `install.json`, optional `install.json` written by install script containing the repository path/revision for Overview), and managed imported wallpapers under `$XDG_DATA_HOME/backgrounds/obsidian-rice/`.

## Baseline snapshot (observed live)

| Item | Observed value |
|---|---|
| OS / kernel / session | Debian GNU/Linux 13 (trixie), `7.3.8+deb13-amd64`, GNOME Shell 48.7, Wayland |
| Obsidian extension | `obsidian@local.whale` enabled; schema keys `panel-enabled`, `dashboard-enabled`, `caffeine-enabled`, `caffeine-default-on`, `media-enabled`, `hover-delay` (140 ms), `hide-delay` (300 ms), `animation-enabled`, `cava-enabled`, `cava-bars` (40, schema range 16–64), `cava-framerate` (60, range 15–60), keybindings `media`, `kitty`, `spotify`, `files`, `help`, `dismiss` |
| Panel / dashboard / media | panel islands on, hover dashboard on, media overlay on, CAVA installed (`/usr/bin/cava`), MPRIS player observed (`org.mpris.MediaPlayer2.spotify`) |
| Caffeine | `caffeine-default-on=true`; session-wide idle inhibitor observed active via `IsInhibited(8)` (attribution not exposed by SessionManager); `caffeine-enabled` exists in schema but is not read by the deployed extension |
| Appearance | colour scheme `prefer-dark`; clock format `12h`; interface font `Inter 11`; monospace `JetBrains Mono 11`; animations on; text scaling 1.0 preserved; wallpaper `~/.local/share/backgrounds/obsidian-topo-sparse.png` (picture-uri-dark and picture-uri) |
| Status bar clock extras | date/seconds/weekday off; three fixed panel islands; stylesheet-fixed geometry |
| Terminal | GNOME Terminal default profile `b1dcc9dd-5262-4d8d-a863-c897e6d979b9`; name “Obsidian”; font `JetBrains Mono 11`; foreground `#f5f5f5`; background `#080808`; theme colours off; system font off; cursor `ibeam`; blink `system`; custom command `/usr/bin/zsh`; Kitty installed as primary translucent terminal (`~/.config/kitty/kitty.conf`, `background_opacity 0.75`, config read-only to the app; Super+Q/default terminal via `kitty.desktop`); GNOME Terminal profile is the opaque fallback; Fastfetch installed |
| Workspaces | fixed (`dynamic-workspaces=false`), `num-workspaces=5`; Super+1…5 switch, Super+Shift+1…5 move; extra workspaces 6–10 have no keyboard shortcuts and are click-only via the numbered panel pills (extension shows one pill per workspace up to 10) or GNOME overview; `switch-to-application-6…9` remain `<Super>6…9` |
| Power | `power-profiles-daemon` active `balanced`; available `performance, balanced, power-saver`; no battery charge-limit interface used |
| Shortcuts | 92 discoverable bindings in current baseline (unbound workspaces 6–12 omitted); one pre-existing collision: `<Super>s` between GNOME Shell “Quick settings” and Obsidian “Open / focus Spotify (Super+S baseline)”; custom shortcuts include Copilot opener paths (commands preserved untouched, not exported) |
| Extensions/utilities | hover dashboard, media overlay, shortcut help overlay, CAVA visualiser, Dynamic Island, lock-screen styling and GDM wallpaper. Not present/detected: command palette, clipboard history, scratchpad, tiling engine, focus timer |

## Ownership classification (DISC-03)

1. **Persistent native GSettings**: appearance (interface/background), status-bar clock extras, workspaces count/dynamic mode, media keys / shell / wm keybinding overrides, terminal profile settings, custom shortcut bindings.
2. **Persistent extension GSettings**: discovered `org.gnome.shell.extensions.obsidian` keys (panel/dashboard/media enable keys, hover/hide delays, animation, Caffeine default-on, CAVA enabled/bars/framerate, extension shortcut bindings).
3. **Persistent application-owned storage**: snapshots/commits/journal under `$XDG_DATA_HOME/obsidian-settings` and imported wallpaper assets under `$XDG_DATA_HOME/backgrounds/obsidian-rice` (not a competing setting authority; explicit-set state and backups only).
4. **Volatile runtime actions/status**: power profile via power-profiles-daemon (not stored in snapshots/exports), Caffeine runtime inhibition observation, MPRIS player list, active/occupied workspace state (unavailable), performance metrics sampled while page visible. None are serialized into persistent settings.
5. **Derived read-only status**: extension health, versions, snapshot/journal/transaction summaries, CAVA backend/process policy, terminal/shell status, drift/limitations.
6. **Unsupported/out of scope**: palette/theme token editing, panel island layout/position/geometry/indicator customization, dashboard widget ordering/visibility, media rendering extras beyond enabled/bars/framerate, workspace names/window rules/active state, Kitty config file editing (read-only status), lock/GDM appearance edits, power charge limit, boot/kernel/GPU/security/PAM/Howdy/firewall/updates, login shell.

## Reload / application behaviour

| Target | Application scope shown in UI | Mechanism |
|---|---|---|
| GNOME native settings (interface, background, wm/mutter, shell/media keybindings, terminal profile) | **Live** (terminal profile: **New terminals**) | GSettings writes via typed GVariant, read-back verification; GNOME services observe changes |
| Workspaces count | **Live** | `org.gnome.desktop.wm.preferences num-workspaces` (1–10); adding workspaces does not create shortcuts — extra workspaces are click-only via numbered panel pills (one pill per workspace, up to 10) or GNOME overview; assign shortcuts manually in Shortcuts if wanted; dynamic-workspaces mode blocks fixed-count changes with explanation |
| Obsidian extension `hover-delay`, `hide-delay`, `animation-enabled` | **Live** | Extension reads keys on each hover/leave/animation |
| Obsidian extension `cava-enabled`, `cava-bars`, `cava-framerate` | **Next media overlay open** | Extension reads keys and writes managed `cava.conf` when the overlay opens; no CAVA started by the app |
| Obsidian extension `panel-enabled`, `dashboard-enabled`, `media-enabled`, `caffeine-default-on` (and unused `caffeine-enabled`) | **Next login / extension reload** | Extension reads these only in `enable()`; app never restarts GNOME Shell under Wayland |
| Power profile | **Live (session)** | power-profiles-daemon via validated fixed command; read-back active profile; volatile, not exported |
| Shortcuts / custom bindings | **Live** (Obsidian dismiss key is overlay-scoped) | Mutter/GSettings keybinding service; conflict analysis across live + pending; protected session/power/accessibility shortcuts read-only |
| Snapshots/import/export/reset/undo/recovery | **Reviewed transaction** | Before-state snapshot + recovery journal + read-back verify + commit record/history; rollback/recovery on failure |

## Drift, limitations and capability reasons (DISC-04 / OV-04)

- Kitty is installed as the primary translucent terminal (`background_opacity 0.75` in `~/.config/kitty/kitty.conf`) and Super+Q/default terminal use `kitty.desktop`. Kitty config editing (opacity/palette/comments) is reported read-only rather than rewritten; the terminal page still manages the real GNOME Terminal fallback profile.
- Palette/theme tokens live in `obsidian@local.whale/stylesheet.css` with no override schema key or CSS loader; GNOME Shell cannot be safely restarted from an app under Wayland, so the palette editor/theme presets are unavailable and shown read-only rather than inventing a second token system.
- Panel island geometry/layout/indicator reordering and dashboard widget visibility/ordering and media rendering extras have no deployed schema/API support; shown as fixed/read-only. No widgets/radio/power actions are ever triggered automatically from settings review.
- `caffeine-enabled` is read by `prefs.js` only, not by `extension.js`; reported as unused/read-only. Caffeine runtime state is observed session-wide (not attributed to one app) and no duplicate inhibitor is acquired; manual Sleep/lock policy is untouched.
- Workspace names/window rules and active/occupied workspace state are not exposed by stable GNOME Shell 48 settings/API; `org.gnome.Shell.Eval` is deliberately not used.
- Extra workspaces above five have **no automatic keyboard shortcuts**: the app only changes the fixed workspace count, and the Obsidian panel shows one numbered pill per workspace (up to 10) which you click to switch; GNOME overview also lists them. You can assign Super+6…N or any other shortcut manually on the Shortcuts page if wanted; `switch-to-application-6…9` remain bound to `<Super>6…9` and are not overwritten.
- Existing baseline collision `<Super>s` (Quick settings vs Spotify) is detected and shown in Overview/Shortcuts; it is never automatically repaired.
- Custom shortcut command strings are never edited/exported; hardware media-key fallback `*-static` keys, compositor/application-internal bindings are documented as not fully discoverable and not listed as editable.
- No text-file settings backend is used in the deployed rice; managed persistent state is GSettings (including relocatable terminal profile and custom shortcut entries). Snapshots capture exact GSettings values/explicit-set state; imported wallpaper assets are retained separately. Shell/prompt files are read-only status.
- Wallpaper imports apply to the desktop background and preserve old assets; lock/GDM wallpapers remain extension-owned/system-level.
- Power profile changes are session state only and excluded from snapshots/exports; boot/kernel/GPU/security/PAM/Howdy/firewall/updates are out of scope and untouched.
- Locale/username/hostname/screen size/UUID/schema path/kernel path are not hardcoded in the app; all are discovered from XDG dirs, metadata, GSettings and session services (Obsidian UUIDs appear only in the observed baseline documentation).

## Backup and verification strategy

Every managed persistent descriptor and every discoverable shortcut has a snapshot item: `{id,title,scope,backend,schema,key,path,value,was_set}` (plus app/snapshot metadata; snapshots version 1 JSON). Before an apply, the planner re-reads current values and explicit-set state, writes an automatic rollback snapshot (`kind=transaction`), records a durable `journal.json`, applies operations, reads back effective state and compares, commits a `CommitRecord` with before/after changes, or rolls back in reverse and verifies restored values; unverified rollback becomes `RecoveryRequired` with journal retained for reviewed recovery. `was_set=false` items restore by `g_settings_reset`, preserving unset/default vs explicit override. Commit records feed history/undo; undo checks live values against expected after-state and asks explicitly before forcing past external changes. Import/restore/reset/recover always produce a reviewable plan with per-item enable/disable, warnings and path/format validation before any mutation. Validators/types/ranges are listed per row in `inventory.tsv` and the tables below.

## Human-readable inventory tables

The following tables are generated from `inventory.tsv`; where a value is long, the table truncates for readability while the TSV retains the full sanitised value. `Shortcuts` entries are summarised in the table; see `inventory.tsv` for every binding.

### Overview (29 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `overview.app` | live system/session discovery / Derived discovery (read-only) | derived metric | 0.1.0 (Blood 0.0.23) | no | Read-only | none (read-only) |
| `overview.os` | live system/session discovery / Derived discovery (read-only) | derived metric | Debian GNU/Linux 13 (trixie) | no | Read-only | none (read-only) |
| `overview.shell` | live system/session discovery / Derived discovery (read-only) | derived metric | GNOME Shell 48.7 | no | Read-only | none (read-only) |
| `overview.session` | live system/session discovery / Derived discovery (read-only) | derived metric | wayland · GNOME | no | Read-only | none (read-only) |
| `overview.kernel` | live system/session discovery / Derived discovery (read-only) | derived metric | 7.3.8+deb13-amd64 | no | Read-only | none (read-only) |
| `overview.toolkit` | live system/session discovery / Derived discovery (read-only) | derived metric | GTK 4.18.6 · Libadwaita 1.7.6 | no | Read-only | none (read-only) |
| `overview.terminal` | live system/session discovery / Derived discovery (read-only) | derived metric | Kitty — translucent (background_opacity 0.75) | no | Read-only | none (read-only) |
| `overview.revision` | live system/session discovery / Derived discovery (read-only) | derived metric | unknown | no | Read-only | none (read-only) |
| `overview.store` | live system/session discovery / Derived discovery (read-only) | derived metric | Initial adoption snapshot · 2026-12-26T20:27:40Z · 190 values | no | Read-only | none (read-only) |
| `overview.ext.obsidian` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | obsidian@local.whale: enabled; compatible with GNOME Shell 48 | no | Observed | none (read-only) |
| `overview.ext.lock` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | obsidian-lock@local.whale: enabled | no | Observed | none (read-only) |
| `overview.ext.gdm` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | obsidian-gdm@local.whale: system extension (GDM session) | no | Observed | none (read-only) |
| `overview.statusbar` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Panel islands on · hover dashboard on | no | Observed | none (read-only) |
| `overview.caffeine` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Idle inhibitor active · start-on default true | no | Observed | none (read-only) |
| `overview.media` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Media overlay true · CAVA installed · 1+ on session bus | no | Observed | none (read-only) |
| `overview.terminal_status` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Kitty primary · GNOME Terminal fallback · Fastfetch present | no | Observed | none (read-only) |
| `overview.shortcuts` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | 92 discoverable bindings · 1 collision(s) | no | Observed | none (read-only) |
| `overview.workspaces` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Fixed workspaces · count 5 | no | Observed | none (read-only) |
| `overview.optional` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Detected: hover dashboard, media overlay, shortcut help overlay, CAVA visualiser. Not implemented in deployed extension: command palette, clipboard… | no | Observed | none (read-only) |
| `overview.snapshot` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Initial adoption snapshot · 2026-12-26T20:27:40Z · 190 values | no | Observed | none (read-only) |
| `overview.last_tx` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | No committed transaction yet | no | Observed | none (read-only) |
| `overview.drift.kitty` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Running rice uses GNOME Terminal | no | Observed | none (read-only) |
| `overview.drift.caffeine_key` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | caffeine-enabled exists in schema but is not read | no | Observed | none (read-only) |
| `overview.drift.appearance` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | Palette · island geometry · widget ordering | no | Observed | none (read-only) |
| `overview.drift.conflicts` | extension service + discovered metadata/settings / Derived discovery (read-only) | derived component status | <Super>s: Quick settings ↔ Open / focus Spotify (Super+S baseline) | no | Observed | none (read-only) |
| `overview.run_diagnostics` | action:overview.run_diagnostics / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id |
| `overview.copy_diagnostics` | action:overview.copy_diagnostics / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id |
| `overview.open_config` | action:overview.open_config / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id |
| `overview.history` | action:overview.history / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id |

### Appearance (10 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `appearance.wallpaper` | org.gnome.desktop.background -> picture-uri-dark / GNOME background setting + app asset policy | managed local asset path | ~/.local/share/backgrounds/obsidian-topo-sparse.png | yes | Live | local PNG/JPEG/WebP, 64–16384 px, <=40 MiB, copied under managed background folder; path policy for restore/import |
| `appearance.color_scheme` | org.gnome.desktop.interface -> color-scheme / GNOME native settings | enum | prefer-dark | yes | Live | one of: prefer-dark,default,prefer-light |
| `appearance.clock_format` | org.gnome.desktop.interface -> clock-format / GNOME native settings | enum | 12h | yes | Live | one of: 12h,24h |
| `appearance.ui_font` | org.gnome.desktop.interface -> font-name / GNOME native settings | string (Pango font description) | Inter 11 | yes | Live | non-empty, trimmed, <=128 chars, no control chars |
| `appearance.mono_font` | org.gnome.desktop.interface -> monospace-font-name / GNOME native settings | string (Pango font description) | JetBrains Mono 11 | yes | Live | non-empty, trimmed, <=128 chars, no control chars |
| `appearance.animations` | org.gnome.desktop.interface -> enable-animations / GNOME native settings | boolean | true | yes | Live | true/false |
| `appearance.text_scaling` | derived / read-only / Derived status (read-only) | derived read-only | 1× native GNOME text scaling (preserved) | no | Read-only | none (read-only) |
| `appearance.theme` | derived / read-only / Derived status (read-only) | derived read-only | Obsidian Dark — fixed palette in obsidian extension stylesheet (editing unavailable) | no | Read-only | none (read-only) |
| `appearance.window_chrome` | derived / read-only / Derived status (read-only) | derived read-only | Unavailable — Wayland exposes no universal window opacity or blur | no | Read-only | none (read-only) |
| `appearance.lock_screen` | derived / read-only / Derived status (read-only) | derived read-only | Read-only — lock extension obsidian-lock@local.whale: enabled; GDM greeter extension is system-level | no | Read-only | none (read-only) |

### Status bar (7 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `statusbar.panel_enabled` | org.gnome.shell.extensions.obsidian -> panel-enabled / Obsidian Shell extension | boolean | true | yes | Next login / extension reload | true/false |
| `statusbar.clock_show_date` | org.gnome.desktop.interface -> clock-show-date / GNOME native settings | boolean | false | yes | Live | true/false |
| `statusbar.clock_show_seconds` | org.gnome.desktop.interface -> clock-show-seconds / GNOME native settings | boolean | false | yes | Live | true/false |
| `statusbar.clock_show_weekday` | org.gnome.desktop.interface -> clock-show-weekday / GNOME native settings | boolean | false | yes | Live | true/false |
| `statusbar.layout` | derived / read-only / Derived status (read-only) | derived read-only | Three separated islands (fixed) | no | Read-only | none (read-only) |
| `statusbar.geometry` | derived / read-only / Derived status (read-only) | derived read-only | Fixed in extension stylesheet — not configurable in deployed extension | no | Read-only | none (read-only) |
| `statusbar.indicators` | derived / read-only / Derived status (read-only) | derived read-only | Network, volume, battery, Caffeine (fixed set) | no | Read-only | none (read-only) |

### Dashboard (8 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `dashboard.dashboard_enabled` | org.gnome.shell.extensions.obsidian -> dashboard-enabled / Obsidian Shell extension | boolean | true | yes | Next login / extension reload | true/false |
| `dashboard.hover_delay` | org.gnome.shell.extensions.obsidian -> hover-delay / Obsidian Shell extension | integer [0..1000] step 10 | 140 | yes | Live | integer 0..1000 step 10 |
| `dashboard.hide_delay` | org.gnome.shell.extensions.obsidian -> hide-delay / Obsidian Shell extension | integer [100..2000] step 50 | 300 | yes | Live | integer 100..2000 step 50 |
| `dashboard.animation_enabled` | org.gnome.shell.extensions.obsidian -> animation-enabled / Obsidian Shell extension | boolean | true | yes | Live | true/false |
| `dashboard.caffeine_default_on` | org.gnome.shell.extensions.obsidian -> caffeine-default-on / Obsidian Shell extension | boolean | true | yes | Next login / extension reload | true/false |
| `dashboard.caffeine_runtime` | derived / read-only / Derived status (read-only) | derived read-only | Session idle inhibitor active (session-wide observation; not attributed to one app) | no | Read-only | none (read-only) |
| `dashboard.caffeine_enabled` | derived / read-only / Derived status (read-only) | derived read-only | Not consulted by deployed extension — Caffeine pill is always shown | no | Read-only | none (read-only) |
| `dashboard.widgets` | derived / read-only / Derived status (read-only) | derived read-only | Fixed set: Wi-Fi, Bluetooth, Airplane, Caffeine, Volume, Brightness, CPU/RAM/BAT, Temperatures, Power actions; ordering unavailable | no | Read-only | none (read-only) |

### Media (8 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `media.media_enabled` | org.gnome.shell.extensions.obsidian -> media-enabled / Obsidian Shell extension | boolean | true | yes | Next login / extension reload | true/false |
| `media.cava_enabled` | org.gnome.shell.extensions.obsidian -> cava-enabled / Obsidian Shell extension | boolean | true | yes | Next media overlay open | true/false |
| `media.cava_bars` | org.gnome.shell.extensions.obsidian -> cava-bars / Obsidian Shell extension | integer [16..64] step 1 | 40 | yes | Next media overlay open | integer 16..64 step 1 |
| `media.cava_framerate` | org.gnome.shell.extensions.obsidian -> cava-framerate / Obsidian Shell extension | integer [15..60] step 1 | 60 | yes | Next media overlay open | integer 15..60 step 1 |
| `media.cava_status` | derived / read-only / Derived status (read-only) | derived read-only | CAVA installed at /usr/bin/cava; config present | no | Read-only | none (read-only) |
| `media.players` | derived / read-only / Derived status (read-only) | derived read-only | MPRIS players: org.mpris.MediaPlayer2.spotify | no | Read-only | none (read-only) |
| `media.preferred_player` | derived / read-only / Derived status (read-only) | derived read-only | Spotify preferred for Super+S; overlay cycles all MPRIS sources | no | Read-only | none (read-only) |
| `media.rendering` | derived / read-only / Derived status (read-only) | derived read-only | Unavailable — only enabled, bars and framerate are configurable | no | Read-only | none (read-only) |

### Terminal (13 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `terminal.font` | org.gnome.Terminal.Legacy.Profile -> font @ <default GNOME Terminal profile path> / GNOME Terminal profile | string (Pango font description) | JetBrains Mono 11 | yes | New terminals | non-empty, trimmed, <=128 chars, no control chars |
| `terminal.foreground` | org.gnome.Terminal.Legacy.Profile -> foreground-color @ <default GNOME Terminal profile path> / GNOME Terminal profile | colour | #f5f5f5 | yes | New terminals | canonical #rrggbb |
| `terminal.background` | org.gnome.Terminal.Legacy.Profile -> background-color @ <default GNOME Terminal profile path> / GNOME Terminal profile | colour | #080808 | yes | New terminals | canonical #rrggbb |
| `terminal.use_theme_colors` | org.gnome.Terminal.Legacy.Profile -> use-theme-colors @ <default GNOME Terminal profile path> / GNOME Terminal fallback profile | boolean | false | yes | New terminals | true/false |
| `terminal.use_system_font` | org.gnome.Terminal.Legacy.Profile -> use-system-font @ <default GNOME Terminal profile path> / GNOME Terminal fallback profile | boolean | false | yes | New terminals | true/false |
| `terminal.cursor_shape` | org.gnome.Terminal.Legacy.Profile -> cursor-shape @ <default GNOME Terminal profile path> / GNOME Terminal fallback profile | enum | ibeam | yes | New terminals | one of: block,ibeam,underline |
| `terminal.cursor_blink` | org.gnome.Terminal.Legacy.Profile -> cursor-blink-mode @ <default GNOME Terminal profile path> / GNOME Terminal fallback profile | enum | system | yes | New terminals | one of: system,on,off |
| `terminal.primary` | derived / read-only / Derived status (read-only) | derived read-only | Kitty — translucent (background_opacity 0.75, config read-only) · Zsh + Starship + Fastfetch Debian banner | no | Read-only | none (read-only) |
| `terminal.kitty` | derived / read-only / Derived status (read-only) | derived read-only | Kitty installed — translucent background_opacity 0.75 in ~/.config/kitty/kitty.conf (config read-only) | no | Read-only | none (read-only) |
| `terminal.shell` | derived / read-only / Derived status (read-only) | derived read-only | Zsh config present (read-only); Starship/Fastfetch assets in repo | no | Read-only | none (read-only) |
| `terminal.profile` | derived / read-only / Derived status (read-only) | derived read-only | Fallback default profile id: b1dcc9dd-5262-4d8d-a863-c897e6d979b9 | no | Read-only | none (read-only) |
| `terminal.branding` | derived / read-only / Derived status (read-only) | derived read-only | Fastfetch installed — bounded read-only Debian logo + system-summary preview | no | Read-only | none (read-only) |
| `terminal.open_test` | action:terminal.open_test / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |

### Shortcuts (92 entries)
The Shortcuts page contains 92 discoverable bindings in the current baseline; all are enumerated in `inventory.tsv` with owner, source, type, current accelerators, writable/protected state, scope and validators. Unbound workspace keys 6–12 are omitted until assigned. Summary categories:
| Owner | Binding count |
|---|---:|
| GNOME window manager | 49 |
| GNOME Shell | 28 |
| Obsidian extension | 6 |
| GNOME media keys | 7 |
| Custom shortcut (media-keys) | 2 |

### Workspaces (7 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `workspaces.count` | org.gnome.desktop.wm.preferences -> num-workspaces / GNOME Mutter workspace settings | integer [1..10] step 1 | 5 | yes | Live | integer 1..10 step 1 |
| `workspaces.dynamic_enabled` | org.gnome.mutter -> dynamic-workspaces / GNOME native settings | boolean | false | yes | Live | true/false |
| `workspaces.mode` | derived / read-only / Derived status (read-only) | derived read-only | Fixed workspaces: 5 | no | Read-only | none (read-only) |
| `workspaces.active` | derived / read-only / Derived status (read-only) | derived read-only | Not available on GNOME Shell 48 Wayland | no | Read-only | none (read-only) |
| `workspaces.names` | derived / read-only / Derived status (read-only) | derived read-only | Not editable on GNOME Shell 48 | no | Read-only | none (read-only) |
| `workspaces.indicator` | derived / read-only / Derived status (read-only) | derived read-only | Numbered pills for each workspace in the top-left panel (click to switch) | no | Read-only | none (read-only) |
| `workspaces.shortcuts_link` | link / Navigation link | navigation/link |  | no | Link | none (opens page or GNOME Settings panel) |

### Performance (6 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `performance.power_profile` | power-profiles-daemon (ActiveProfile / available profiles) / power-profiles-daemon (volatile) | enum | balanced | yes | Live (session) | one of: power-saver,balanced,performance |
| `performance.available_profiles` | derived / read-only / Derived status (read-only) | derived read-only | performance, balanced, power-saver | no | Read-only | none (read-only) |
| `performance.battery_preset` | action:performance.battery_preset / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `performance.extension_health` | derived / read-only / Derived status (read-only) | derived read-only | obsidian@local.whale: enabled; compatible with GNOME Shell 48 | no | Read-only | none (read-only) |
| `performance.cava_status` | derived / read-only / Derived status (read-only) | derived read-only | CAVA runs only while the media overlay is open; this app never starts it | no | Read-only | none (read-only) |
| `performance.power_settings_link` | link / Navigation link | navigation/link |  | no | Link | none (opens page or GNOME Settings panel) |

### Backup (13 entries)
| Setting ID | Source / owner | Type | Current baseline value | Writable | Application | Validator |
|---|---|---|---|---|---|---|
| `backup.create_snapshot` | action:backup.create_snapshot / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `backup.export_settings` | action:backup.export_settings / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `backup.import_settings` | action:backup.import_settings / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `backup.export_shortcuts` | action:backup.export_shortcuts / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `backup.reset_all` | action:backup.reset_all / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `backup.undo` | action:backup.undo / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `backup.history` | action:backup.history / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `backup.recover` | action:backup.recover / Obsidian Settings action (Blood) | action |  | no | Action | fixed action id; no user argument except file chooser path where applicable |
| `backup.adoption` | derived / read-only / Derived status (read-only) | derived read-only | Protected baseline: Initial adoption snapshot · 2026-12-26T20:27:40Z · 190 values (pinned) | no | Read-only | none (read-only) |
| `backup.last_verified` | derived / read-only / Derived status (read-only) | derived read-only | No committed transaction yet | no | Read-only | none (read-only) |
| `backup.journal` | derived / read-only / Derived status (read-only) | derived read-only | Clean — no incomplete transaction | no | Read-only | none (read-only) |
| `backup.retention` | derived / read-only / Derived status (read-only) | derived read-only | Max 40 automatic snapshots / ~10 MiB; adoption + manual snapshots never auto-deleted; user-only permissions | no | Read-only | none (read-only) |
| `backup.location` | derived / read-only / Derived status (read-only) | derived read-only | /tmp/opencode/inv-data/obsidian-settings | no | Read-only | none (read-only) |
