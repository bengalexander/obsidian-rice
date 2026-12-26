# Rollback, recovery and rollback-safe operation

Obsidian Settings is designed for reversible, reviewed, per-setting changes. It never performs a blanket GNOME/dconf reset and never modifies unrelated user files.

## What the app owns

Local application data under `$XDG_DATA_HOME/obsidian-settings` (normally `~/.local/share/obsidian-settings`), mode `0700`:

| Path | Contents | Mode |
|---|---|---|
| `snapshots/<id>.json` | Versioned snapshot manifests (`version: 1`): id, label, timestamp, kind (`adoption`, `manual`, `transaction`), note, pinned flag, app version, rice revision, created_ms, items `{id,title,scope,backend,schema,key,path,value,was_set}` | `0600` files, dir `0700` |
| `commits/<tx>.json` | Commit records: id, timestamp, kind (`apply`, `undo`, `reset`, `restore`, `import`, `recover`), status (`committed`, `rolledback`, `recovery_required`), label, snapshot id, message, before/after changes | `0600` |
| `journal.json` | In-progress transaction before-state; present only while applying or when rollback could not be verified | `0600` |
| `adoption.id` | Pointer to the protected initial adoption snapshot | `0600` |
| `install.json` | App-owned install metadata (`repo_path`, `revision`); written by `scripts/install.sh` only | `0600` |

Imported wallpapers are copied to `$XDG_DATA_HOME/backgrounds/obsidian-rice/wallpaper-<ms>.<ext>` (mode `0644`, so the desktop session can read them); old wallpaper files are **never deleted** by the app. Exports/shortcut references are written `0600` only to the path explicitly chosen in the native file chooser.

The app does not write to GNOME extensions, shell prompt files, Kitty/CAVA configs, `/etc`, `/usr`, system extensions or dconf database files directly. The initial install and first launch were verified (AT-01/AT-49) to leave all observed live GSettings sections byte-for-byte identical.

## Initial adoption baseline (BK-02)

On first launch `obs_new()` creates the protected **Initial adoption snapshot** (`kind=adoption`, `pinned=true`) for all managed descriptors and discoverable shortcut keys, capturing explicit-override vs default (`was_set`) state. It is created before any mutation, contains no secrets/personal files, is excluded from automatic retention pruning and cannot be deleted from the app. On this machine it contains 190 values and is stored at `~/.local/share/obsidian-settings/snapshots/adoption-*.json`. "Reset section…" and "Reset all…" restore from this captured baseline; they are not generic GNOME defaults. Every reset, restore, import and recovery requires a diff review and explicit confirmation.

## Transaction flow and rollback (TX-01…TX-09)

1. **Draft → Validated → Planned**: edits are staged in Blood state; validation runs at edit and again before apply. Changing the workspace count updates only `num-workspaces`; no shortcuts are derived or overwritten (extra workspaces are click-only via numbered panel pills/overview, and shortcuts can be assigned manually in Shortcuts).
2. **Snapshot + journal before first write**: immediately before writing, current live values/explicit-set state are re-read, an automatic rollback snapshot (`kind=transaction`, label `Before <plan/apply>`) is written, then `journal.json` is written with the before-state.
3. **Apply + verify**: each GSettings/volatile operation is written through the typed adapter and read back; GSettings writes are checked against the normalized staged value (or `!user_set` for reset). A subprocess profile change is verified by reading the active profile back from power-profiles-daemon. Success is never inferred from a zero exit code alone.
4. **Commit**: on success `journal.json` is removed, a `CommitRecord` is written with before/after changes and scopes, automatic snapshots are pruned (≤40 automatic transaction snapshots and ~10 MiB total; adoption/manual snapshots never pruned), and the UI reports **Applied and verified** with changed items/scopes.
5. **Failure / rollback**: applied operations are restored in reverse (reset if previously unset, otherwise old value), and each restoration is verified. If rollback verifies, the journal is cleared and a `rolledback` commit record is recorded; pending drafts stay available for correction. If rollback cannot be verified, the transaction becomes **RecoveryRequired**: the journal is retained with before-state and the UI returns explicit instructions; no further conflicting writes are made by that transaction.
6. **Interrupted apply / crash**: on next launch, the journal is detected but **never replayed automatically**. Overview/Backup report the incomplete transaction. `Backup → Recover interrupted transaction` shows a diff review; confirming restores only the recorded before-state through the normal verified transaction path and clears the journal only after verification.

Cross-backend steps are compensating transactions, not ACID. No Shell restart is attempted under Wayland; scope labels distinguish live, next media overlay open, new terminal, next login/extension reload and reviewed actions.

## Undo and history

- Every committed transaction (apply/undo/reset/restore/import/recover) appears in **View change history** with timestamp, kind, status, transaction id, label, changed ids and note.
- **Undo last change** (Backup page or main menu) derives restoration of the latest committed transaction from its `before` items, checks current live values against the recorded `after` state (including explicit-set state and volatile power profile when present), and if any external change is detected shows the conflicting items and **does not overwrite** until the user explicitly chooses **Force undo anyway**. A forced undo still goes through snapshot/journal/verify/commit as a new transaction; a one-click undo is itself undoable from history.
- The latest commit selection uses a millisecond `created_ms` ordering (not second-resolution timestamps or unstable file order), so undo targets the actual latest commit even for rapid successive operations.

## Snapshot manager

- **Create named snapshot…** captures the same managed items/state (`kind=manual`), with optional label (default timestamped label). Manual snapshots are never auto-deleted.
- **Details** shows label, timestamp, kind, app/rice metadata and each managed item value (sanitised/truncated for display; full manifest on disk). Snapshot contains managed setting values only (no secrets, commands, tokens, clipboard, music or personal files; custom shortcut command strings are excluded).
- **Restore…** builds a diff plan against current live values (per-item enabled/disabled with notes for missing files/custom paths/invalid values), shows the review dialog, and applies only selected enabled items. Restoring unset keys uses `g_settings_reset`; explicit overrides are restored as explicit.
- **Delete** requires a confirmation dialog. Adoption/pinned snapshots cannot be deleted. If a snapshot is the only recovery point the confirmation says so; deletion is irreversible.
- **Export settings manifest…** writes a portable versioned JSON manifest (`format: obsidian-settings-export`, `version: 1`) of managed setting IDs/values (custom shortcuts, volatile power state and personal files excluded; wallpaper references restricted to managed/system background locations). No commands, tokens, absolute destinations or whole dconf dumps. **Import settings manifest…** never writes directly: it validates size (≤2 MiB), format/version, duplicates, allowed IDs, value types/ranges, wallpaper path policy, protected/machine-local custom shortcuts, conflict warnings, then shows a selective diff review. Unknown IDs and unsafe wallpaper paths are skipped with explicit warnings; malformed JSON/version/duplicates are rejected. No code execution, arbitrary file writes, commands or D-Bus method names can come from a manifest.

## Operator recovery procedures

Primary path (normal):

1. Launch Obsidian Settings.
2. For a failed/interrupted apply: inspect Overview/Backup, choose **Recover interrupted transaction** → review diff → Confirm. Verify outcome dialog says **Applied and verified** and Backup journal says “Clean — no incomplete transaction”.
3. For unwanted changes: **Backup → Restore…** the automatic snapshot labelled `Before <transaction>` or the Initial adoption snapshot; select only desired items; review; Confirm. Or **Undo last change** (explicitly confirm Force undo if an external edit is reported).
4. For a single section: **Reset section…** on that page reviews restoring that section to the captured adoption baseline.
5. Always check the outcome dialog: `Applied and verified`, `Change rolled back`, `Recovery required`, or a concrete error. Scopes in the dialog state if a login/extension reload/new terminal/media open is needed for the new value to be observed.

If the app cannot run (emergency manual recovery):

- Snapshots/commit records are plain JSON at the paths above; inspect them with any text reader. Do not delete them.
- Restore one GSettings value with `gsettings`, e.g.:

```sh
# Native schema -> key, value taken from the snapshot's "value" field (only if "was_set": true; otherwise reset):
gsettings set org.gnome.desktop.interface color-scheme 'prefer-dark'
gsettings reset org.gnome.desktop.wm.preferences num-workspaces

# Discovered Obsidian extension schema (schema directory comes from the extension metadata):
GSETTINGS_SCHEMA_DIR="$HOME/.local/share/gnome-shell/extensions/<discovered-obsidian-uuid>/schemas" \
  gsettings set org.gnome.shell.extensions.obsidian cava-bars 40

# Relocatable GNOME Terminal profile (default profile id discovered via org.gnome.Terminal.ProfilesList default):
TP="$(gsettings get org.gnome.Terminal.ProfilesList default | tr -d "'")"
gsettings set "org.gnome.Terminal.Legacy.Profile:/org/gnome/terminal/legacy/profiles:/:$TP/" font 'JetBrains Mono 11'
```

- GSettings `strv` values (`['<Super>m']`) and strings use their native `gsettings` literal syntax; the JSON snapshot stores strv items newline-joined in the app protocol (for example `<Super>x\n<Alt>F4`) — convert to a GVariant/gsettings list when editing manually, or prefer restoring through the app. Do not perform an indiscriminate `dconf reset -f /` or reset all GNOME settings.
- **Power profile** is volatile and not in snapshots; restore with the system control (`powerprofilesctl set balanced` or GNOME Settings → Power).
- Imported wallpaper assets can be left on disk; to switch back use Appearance → Choose wallpaper… or set `org.gnome.desktop.background picture-uri-dark`/`picture-uri` to the previous path from the snapshot.
- Lock screen/GDM wallpapers and extension stylesheets are not managed by snapshots; they were never modified by this app.

## Removing the app

- `scripts/uninstall.sh` removes `~/.local/bin/obsidian-settings`, `~/.local/share/applications/org.obsidian.Settings.desktop`, and `~/.local/share/icons/hicolor/scalable/apps/org.obsidian.Settings.svg`. It leaves all app data/snapshots intact by default for recovery.
- `scripts/uninstall.sh --remove-data` additionally deletes `$XDG_DATA_HOME/obsidian-settings` (snapshots, commits, journal, install metadata) and is irreversible; it never touches the rice, GNOME extensions, wallpapers, terminal profile, custom shortcuts or Blood toolchain.
- Uninstall was tested (real default and isolated `--remove-data` paths): unrelated `.desktop` files and rice configuration remain intact; reinstalling preserves existing snapshots. No settings are reset by install or uninstall.
