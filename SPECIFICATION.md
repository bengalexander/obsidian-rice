# Obsidian — Debian GNOME Desktop Rice
## Implementation specification and OpenCode engineering brief

**Revision:** 2.0  
**Date:** 25 December 2026  
**Target:** Lenovo IdeaPad Slim 3i 14IPH11, Debian 13 (Trixie), GNOME / Wayland  
**Machine:** Whale (hostname), ben (existing local account)  
**Status:** Approved design direction; implementation and verification required on the actual laptop.

---

## 0. Instructions to OpenCode

You are acting as the implementation agent on the user's laptop. Your task is to inspect the current Debian GNOME installation, then build the **Obsidian** desktop configuration described in this document. This is an implementation specification, not a request to redesign the desktop or replace Debian.

Read the whole document before changing anything. Treat requirements marked **MUST** as required, **SHOULD** as preferred, and **MAY** as optional. Requirements with an ID are intended to be traceable to acceptance tests. Features marked *proposed default* are sensible starting values and may be adjusted to suit the actual display, GNOME Shell version, or user preferences.

### 0.1 Operating approach

1. Inspect and document what is actually installed and working. Do not rely on historical package versions as exact current state.
2. Establish a recoverable baseline. Back up existing configuration, GNOME settings, enabled extensions and any files you will overwrite.
3. Prepare a short implementation plan, identify dependency and shortcut conflicts, and confirm the approach for custom Shell extensions.
4. Implement in small, coherent stages. Verify each stage before advancing. Prefer a working minimal implementation over an ambitious broken one.
5. Use official Debian packages or existing trusted sources first. Check compatibility with the installed GNOME version before installing extensions.
6. Develop custom scripts and extensions using the ordinary user account. Use sudo only for narrowly scoped package installation when necessary. Never run the desktop, Spotify, Kitty, or an unreviewed installer as root.
7. Maintain a Git repository of configuration and source code; ensure changes can be re-applied and undone. Keep backups separate from the managed source.
8. Report precisely which requirements have been implemented, which have been tested, which remain unresolved, and which choices were made without explicit user guidance.
9. Ask before rebooting, logging out, overwriting existing unrelated configuration, installing an untrusted third-party package, or changing authentication, system firmware, boot or partition configuration.
10. Do not change the operating system distribution or replace GNOME. Do not remove any working kernel or alter graphics drivers unnecessarily.

The user's explicit preferences take priority over aesthetic defaults or convenience. If a preferred dependency is not compatible with this host, explain the problem and offer a compatible approach; do not silently abandon the requirement.

## 1. Context and baseline

This laptop has recently been configured with Debian 13 GNOME alongside Windows 11. Windows is retained as a fallback, not as part of the rice.

| Item | Last known context |
|---|---|
| Laptop | Lenovo IdeaPad Slim 3i 14IPH11 |
| Processor | Intel Panther Lake / Core Ultra Series 3; confirm exact model locally |
| GPU | Integrated Intel Panther Lake graphics; prior PCI ID b090, Xe driver |
| Wi-Fi | MediaTek MT7925; previously working |
| Storage | Kioxia NVMe SSD; Debian and Windows dual boot |
| BIOS | TTCN19WW (historical observation) |
| OS | Debian 13 Trixie, amd64 |
| Desktop | GNOME, intended to use Wayland |
| Kernels | Original 6.12 family and newer backports kernel historically installed |
| Graphics | Newer Intel firmware and Mesa backports installed during troubleshooting; user reported successful boot afterwards |
| Secure Boot | Previously disabled because enabling it caused the firmware to report Debian boot failed; verify current state read-only |
| Username | ben |
| Hostname | Whale |
| Locale | UK English / UK keyboard preferred |

**Important:** These facts are historical, not proof of current package versions or feature availability. The user has since performed additional setup. Do not repeat all hardware setup tasks if they are already done. Many features, including sound, webcam, graphics acceleration, and power management, may already be working.

Earlier, the standard 6.12 kernel booted but lacked a usable DRM graphics device; a newer kernel exposed the Xe graphics driver, but GDM initially failed. After upgrading Mesa from backports, the user reported that the new setup worked. Leave the functional kernel/Mesa/firmware stack alone. Do not attempt unrelated hardware fixes as part of this rice.

### 1.1 Prohibited collateral changes

- Do not erase, format, resize, or modify any disk partition.
- Do not alter the EFI system partition, Windows recovery partition, EFI boot entries, GRUB, TPM, BIOS or Secure Boot settings.
- Do not remove Windows or its boot manager.
- Do not upgrade the distribution to Testing/Unstable.
- Do not remove fallback kernels, change graphics firmware, alter kernel parameters or downgrade Mesa for presentation changes.
- Do not change PAM, Howdy, facial recognition, disk encryption, or login security. Preserve existing authentication.
- Do not weaken firewall, update, or existing security configuration.
- Do not enable root GUI sessions, remote-control listeners, unnecessary daemons, or privileged arbitrary command execution.
- Do not delete personal files. Do not upload local data, Spotify credentials, Wi-Fi details or configuration secrets.
- Do not install or activate unrelated extensions merely because they look fashionable.

If a platform issue genuinely blocks a feature, document it separately rather than using the rice as a reason to change core system configuration.

## 2. Design intent

**Name:** OBSIDIAN  
**Character:** Minimalist, monochrome, topographic, polished, functional, keyboard-driven.  
**Concept:** The visual simplicity and efficient workflow of a modern tiling-WM rice, while preserving GNOME's familiar native desktop, applications overview, system settings, accessibility and Wayland stability.

Combine these user-selected ideas:

- Pure black desktop and thin, white/grey topographic contour artwork.
- A separated floating status bar with actual usable controls.
- A top-right compact system indicator which opens a richer vertical control centre on hover.
- A rounded, unmistakable **Caffeine pill** in the control centre.
- A dedicated media dashboard with live audio spectrum bars, album artwork and music controls, triggered by Super+M.
- Kitty terminal with a proper packaged Debian text/ASCII logo and system information.
- Exactly five permanent workspaces, instantly accessible with Super+1 through Super+5.
- Native GNOME application grid, not Dmenu, Rofi or a substitute launcher.
- Spotify readily available with Super+S.
- Low visual clutter; colour only where content or functional status warrants it.

The design references supplied in conversation were Linux desktop screenshots, including a rounded control centre, monochrome topographic styling and an audio spectrum visualiser. Use them as inspiration, not as pixel-for-pixel copies. The intended appearance is original and coherent. The precise screenshots are not embedded in this Markdown; if supplied alongside it, use them as supplementary visual guidance.

### 2.1 Rules of visual hierarchy

- The desktop should look complete with no applications open. Do not fill empty space with meaningless badges, slogans, repeated labels or redundant data.
- The wallpaper is the visual anchor.
- Keep the status bar discreet even when the wallpaper is busy.
- The control centre and media dashboard are transient surfaces. Neither should permanently consume screen area.
- Use album art as an intentional exception to the monochrome palette; do not force all album covers into greyscale.
- Avoid rainbow terminal decorations, neon outlines, oversized shadows, heavy blur, fake glass highlights, or arbitrary accent colours.
- For ordinary desktop applications, favour a consistent native dark theme rather than breaking application rendering to force every element into custom styling.

## 3. Visual system

### 3.1 Design tokens

Use a shared palette for the Shell extension, Kitty, generated assets and ancillary styling.

| Token | Hex | Use |
|---|---|---|
| bg.base | #080808 | Wallpaper background, deepest surfaces |
| surface.primary | #151515 | Main overlays |
| surface.secondary | #191919 | Status bar islands |
| surface.widget | #242424 | Inactive controls and cards |
| surface.raised | #303030 | Hover cards, dividers, elevated controls |
| border.subtle | #383838 | Thin outlines when needed |
| text.muted | #A0A0A0 | Secondary text and labels |
| text.secondary | #CCCCCC | Supporting content |
| text.primary | #F5F5F5 | Primary content |
| control.active | #EEEEEE | Selected toggles, active workspaces |
| control.activeText | #111111 | Text and icons on light active states |
| visualizer.fill | #E8E8E8 | Audio bars |

Use native semantic colours sparingly for safety, warnings, errors and meaningful states (especially low battery). Do not rely on colour alone; combine icon, label or state indication.

### 3.2 Typography and spacing

| Element | Preferred configuration |
|---|---|
| GNOME interface | Inter or a compatible installed sans-serif |
| Terminal | JetBrains Mono Nerd Font; plain JetBrains Mono acceptable fallback |
| Status bar | JetBrains Mono or consistent UI sans-serif |
| Desktop clock | Inter Light, optional |
| Scale | Respect GNOME display/text scaling; use logical pixels |

Proposed default geometry:

- Spacing unit: 4 px; normal gaps 8, 12 and 16 px.
- Status bar height: 32–38 logical px, with 8–12 px screen-edge margin.
- Status island corner radius: approximately half its height.
- Dashboard edge margin: 8–12 px; exterior radius 18–24 px.
- Cards: 12–16 px radius; dense control pads: 8–12 px.
- Pills: fully rounded.
- Icons: generally 16–20 px; controls may use 20–24 px.
- Motion: 150–220 ms, short easing, non-distracting; respect reduced-motion preferences.
- Controls must meet readable, usable sizing on the laptop panel. Avoid clipping at the actual resolution, fractional scaling or on the lock screen.

These are proposed defaults, not a requirement to reproduce pixel dimensions regardless of monitor.

### 3.3 Wallpaper

**VIS-01 (MUST):** Apply an original or appropriately licensed high-resolution black/white topographic contour wallpaper.

- Near-black base with white or pale grey, thin organic contour lines.
- Irregular nested contours with believable topographic flow. Use restrained density and generous negative space, especially near the top bar.
- No text, brand watermark, or intrusive illustration.
- Produce or acquire a real image asset suitable for native display resolution and high-DPI use. Prefer a crisp raster image at 2x native resolution or an authored vector source rendered correctly.
- Preserve a local file in the dotfiles repository. Do not depend on a remote wallpaper URL, online service, or periodically downloading images.
- Set both light and dark wallpaper settings consistently where those keys are present.
- Apply a matching lock-screen image using a supported method if the current GNOME release permits it. Do not patch GDM or modify system resources merely to force a lock-screen background.

**VIS-02 (SHOULD):** Supply at least two contour variants (dense vs sparse), with one selected as default. Avoid clutter behind controls.

### 3.4 Application styling

**VIS-03 (MUST):** Use GNOME's dark appearance and consistent monochrome Shell styling while retaining application usability.

**VIS-04 (SHOULD):** Subtle blur/translucency when safe and available, including Kitty opacity. Blur must not cause visible rendering issues, text contrast problems, battery drain, extension instability or broken native dialogs.

**VIS-05 (SHOULD):** Monochrome symbolic icons for the Shell. A consistent icon theme for apps is desirable, but actual app icons can retain native recognition. Use an existing reputable icon theme or a small original icon set. Do not modify app binaries.

Native GTK 4/libadwaita applications may not honour arbitrary GTK themes. Prefer supported colour scheme, Shell styling and standard theming capabilities rather than forcibly applying unsupported GTK hacks. No broad replacement of system CSS.

## 4. Desktop and status bar

### 4.1 Layout overview

The user selected **separated** status bar styling over floating full-width or conventional bars. The intended primary desktop layout is:

```text
╭───────────────╮              ╭────────╮              ╭───────────────╮
│  1  2  3  4  5 │              │  10:42 │              │ network ▸  🔋 │
╰───────────────╯              ╰────────╯              ╰───────┬───────╯
                                                               │ hover
                                                   ╭───────────▼────────╮
                                                   │  System dashboard   │
                                                   │  (normally hidden)  │
                                                   ╰─────────────────────╯

                     Black topographic wallpaper

                No permanent dock / no desktop shortcuts
```

The icons in this diagram are illustrative only. Real Shell icons must be consistent monochrome SVG/symbolic icons, not colourful emoji.

**DES-01 (MUST):** Preserve GNOME Shell, Activities overview, application grid, notification handling, Quick Settings capabilities, and native window management.

**DES-02 (MUST):** Keep desktop icons and permanent dock hidden or disabled when not in overview. Do not remove useful native functionality just to remove visual clutter.

**DES-03 (MUST):** Three visually independent rounded islands positioned at left, centre and right of the top edge of the primary display. If fully independent fixed islands prove incompatible with the current GNOME Shell, achieve the same visual result using a transparent native panel with styled containers. An entirely opaque full-width taskbar is not the target.

**DES-04 (SHOULD):** The panel shall remain functional above windows and respect the desktop work area. Full-screen behaviour should match native GNOME (typically hidden); allow escape from full-screen normally. On external monitors, use a coherent layout without duplicating incompatible panel state.

**DES-05 (MAY):** A minimalist oversized desktop clock/date when no applications obscure it. This is optional and should be omitted if it interferes with wallpaper or adds a new desktop service.

### 4.2 Left island — workspaces

- Exactly five numbered indicators: 1, 2, 3, 4, 5.
- Active workspace is a light rounded pill with dark numeral.
- Inactive entries grey/white on dark background.
- A subtle dot MAY indicate an occupied inactive workspace.
- Clicking an indicator switches directly to that workspace.
- Workspace change updates instantly whether triggered by keyboard, native GNOME gestures, or click.
- Avoid long labels, titles and repeated app icons.
- No automatically rearranged numbers; workspace 3 always means workspace 3.

### 4.3 Centre island — clock

- A centred 24-hour clock, e.g. 16:42.
- UK locale, with date available via tooltip/popover.
- Preserve access to notification/calendar functionality through a native date menu or a documented equivalent; avoid duplicating alerts across popovers.
- Keep the centre island visually centred even when side widths differ.

### 4.4 Right island — compact status area

**SYS-01 (MUST):** Do not use a string such as "Wi-Fi VOL 65% BAT 91%" or a row of several permanent metrics. The user disliked that look.

Instead create a compact rounded dark island containing a small set of meaningful live icons:

- Network connection: Wi-Fi icon with signal, wired icon if applicable, disconnected state.
- Audio: volume or muted icon.
- Battery / charging state (compact icon; percentage optional if clean and readable).
- Small coffee cup icon when Caffeine is active.
- Optional understated expansion indicator (chevron), only if it improves discoverability.

The collapsed indicator must remain compact in all states. Do not show CPU/RAM, long device names, status prose or a permanently exposed slider. Put details in the hover dashboard. Provide accessible names and informative tooltips.

## 5. Hover-activated system dashboard

This is a core requested capability. The user explicitly requested the dashboard style from their visual reference, opening downwards on hover, in the monochrome colour scheme, with a Caffeine pill.

### 5.1 Structure and layout

Use an original panel composition inspired by rounded dashboard cards. Target a vertical floating panel attached to the top-right status island, not a modal window or a full-screen overlay.

```text
                     ╭─────────────────────────────────╮
                     │  (avatar) Ben         ⚙         │
                     │  Friday, 25 December            │
                     │                                 │
                     │  [ Wi-Fi       ] [ Bluetooth  ]  │
                     │  [ Connected   ] [ Enabled    ]  │
                     │                                 │
                     │  [ cup  Caffeine      OFF  ○ ]  │
                     │                                 │
                     │  Volume       ━━━━━━━●━━  65%   │
                     │  Brightness    ━━━━━●━━━━  80%   │
                     │                                 │
                     │  (CPU ring) (RAM ring) (BAT ring)│
                     │                                 │
                     │  [Lock] [Sleep] [Restart] [Off]  │
                     ╰─────────────────────────────────╯
```

The diagram is not a rigid pixel layout. An alternative arrangement can be used if it improves spacing, but Caffeine must remain prominent. Prefer useful content over redundant greetings: show the user name and date; a brief greeting is optional rather than mandatory filler.

- Proposed default width: 320–360 logical px, adapt to available screen width.
- Use a dark outer surface, two-column rounded toggle grid, a full-width rounded Caffeine pill, paired slider area and a three-column compact metrics row.
- Use the policy of light grey active controls with dark icon/text; charcoal inactive controls with white/grey icon/text. Clearly indicate on/off states.
- Ensure the dashboard fits within the work area. If height exceeds available screen space, permit vertical scrolling.
- Album art and audio spectrum belong to the *media* dashboard, not this system panel.

### 5.2 Opening, interaction and dismissal

**SYS-02 (MUST):** Hovering over the right indicator opens the dashboard with a smooth downward animation. Use an approximately 120–180 ms entry delay to avoid accidental openings when the pointer passes quickly over the panel (proposed default).

**SYS-03 (MUST):** Keep the dashboard open while the pointer is over its trigger, its interior, or the small transit gap between them. Treat the trigger and dashboard as a shared interaction region. Close only after pointer leaves that region for approximately 300 ms.

- Cancel pending hide if the pointer re-enters.
- No flicker or opening/closing loop on crossings.
- Keep open while dragging sliders or operating an internal menu, even if the pointer briefly leaves the geometry.
- Clicking the trigger should toggle/pin the menu; allow click outside and Escape to dismiss. When pinned, clicks inside keep it open.
- Provide keyboard accessibility via a focusable trigger and normal keyboard navigation. Keyboard opening must not require a hover.
- Clicking on the popup must not pass through and activate a window underneath.
- Do not steal keyboard focus merely from passive hover when no input is needed.
- On lock, suspend, session change, overview transition, monitor-layout change or extension disable, close safely and cancel pending timers.
- Repeated hover, click and rapid pointer movement must not spawn duplicate popup actors.

**SYS-04 (MUST):** The dashboard overlays existing windows without changing the active workspace, rescaling windows, or resizing the desktop. It must not appear over the lock screen in a way that bypasses authentication.

### 5.3 Dashboard controls

All controls shall reflect real machine state, not hard-coded example percentages or fake toggles. Use supported native GNOME system services, Shell integration points, or session D-Bus APIs. Prefer native services over subprocess spawning for every update.

| Requirement | Widget | Behaviour |
|---|---|---|
| SYS-05 | User/date | Show current local user and date; optional account avatar and Settings shortcut. Unavailable avatar falls back to symbolic person icon. |
| SYS-06 | Wi-Fi | Show current state and signal/connected status. Toggle Wi-Fi via the system service. Provide a deliberate way to access network selection/settings. Never display Wi-Fi passwords. |
| SYS-07 | Bluetooth | Show enabled/disabled and useful status; toggle through the native service; offer settings for pairing if useful. |
| SYS-08 | Volume | Live slider and mute toggle for system default output, synced with native GNOME and hardware volume keys. Update icon/state when muted or output device changes. |
| SYS-09 | Brightness | Live internal display brightness slider synced with hardware brightness keys. If unavailable (including an unsupported external monitor), disable with a clear indication. Do not write arbitrary sysfs paths. |
| SYS-10 | CPU | Small circular or linear usage indicator with actual sampled utilisation. Update around once per second while visible. |
| SYS-11 | RAM | Compact ring, actual used/total memory, consistent definition (e.g. total minus MemAvailable). Distinguish unavailable measurements from zero. |
| SYS-12 | Battery | Actual battery percentage and charging state; optionally estimated remaining time if UPower provides it. No invented estimates. |
| SYS-13 | Session and power | Clearly labelled or accessible icons for lock, suspend, restart and shutdown. Only deliberate click/keyboard activation may invoke these; preserve native confirmation and authorization where appropriate. |
| SYS-14 | Settings | Open the native GNOME Settings application; no separate imitation settings interface. |

Do not turn off network, mutate power state, or enable Caffeine simply by hovering. Every state-changing action must require explicit activation. The dashboard should degrade gracefully when an optional service is unavailable.

### 5.4 Caffeine pill (required)

**CAF-01 (MUST):** A prominent full-width rounded pill dedicated to Caffeine, positioned directly beneath the Wi-Fi/Bluetooth tiles and above the volume/brightness sliders (proposed default location).

Appearance:

- Inactive: charcoal background, white coffee icon, label **Caffeine**, small secondary state **Automatic sleep enabled**, switch at right.
- Active: light grey/white background, dark coffee icon and text, secondary state **Keeping Whale awake**, switch at right.
- A click anywhere on the pill changes the state once, with a brief animation.
- A monochrome cup appears in the collapsed status island while active.
- State must synchronise if the independent Caffeine extension or native inhibition control changes state externally.
- Tooltip clarifies what the inhibition does.

**CAF-02 (MUST):** Activating Caffeine must inhibit automatic idle blanking and idle-initiated suspension/locking for the current desktop session, to the extent supported by GNOME's native inhibition mechanisms. It must not disable authentication or permanently modify the user's idle timeout or lock settings. It must not prevent intentional manual lock or suspend.

**CAF-03 (MUST):** Default off for safety and battery conservation after a fresh login/reboot. No automatic enable at boot unless the user explicitly requests it. When switched off, release only the inhibitor acquired by this feature and preserve all other apps' inhibitors.

**CAF-04 (MUST):** Disabling/uninstalling the rice extension, ending the session, or encountering an error must not leave a stale inhibitor. Cleanly release resources. Display genuine state, not merely a boolean disconnected from effective inhibition.

**CAF-05 (SHOULD):** Reuse the established GNOME Caffeine extension if the installed version provides a compatible, reliable integration path. Do not duplicate its panel icon or acquire multiple inhibitors. If no stable integration API exists, implement the pill directly via supported GNOME session idle/suspend inhibition and document the API/version. Never manipulate unrelated session or security settings to simulate Caffeine.

**CAF-06 (MAY):** A secondary duration selector (15 min, 30 min, 1 h, indefinitely until toggled off) with countdown if useful. This is optional; the primary pill should remain simple and immediately usable.

## 6. Workspace and keyboard workflow

**WK-01 (MUST):** Disable dynamic workspaces and configure exactly five permanent workspaces. Do not automatically launch applications on or restrict applications to specific workspaces. Retain GNOME overview and gestures.

**WK-02 (MUST):** The following is the authoritative shortcut table. The user's choices supersede GNOME defaults and prior draft suggestions.

| Shortcut | Required action | Details |
|---|---|---|
| Super+1 | Switch to workspace 1 | Not first pinned application |
| Super+2 | Switch to workspace 2 | |
| Super+3 | Switch to workspace 3 | |
| Super+4 | Switch to workspace 4 | |
| Super+5 | Switch to workspace 5 | |
| Super+Shift+1–5 | Move active window to corresponding workspace | Do not accidentally open pinned apps |
| **Super+X** | Close focused application window | Normal close request, never force-kill process |
| **Super+Q** | Open Kitty | New terminal or standard launch behaviour |
| **Super+D** | Open/toggle native GNOME application grid | NOT GRUB, Dmenu, Rofi, show desktop, or a separate launcher |
| **Super+S** | Launch or focus Spotify | Use installed desktop application |
| **Super+M** | Open/close media dashboard | Not a normal Spotify window or a separate CAVA terminal |
| Super+E | Open file manager | Proposed supporting shortcut, Nautilus |
| Super+F | Toggle fullscreen | Proposed supporting shortcut |
| Super+L | Lock screen | Preserve existing secure behaviour |
| Super alone | GNOME Activities overview | Preserve |
| Alt+Tab | Switch applications | Preserve |
| Print Screen | Native GNOME screenshot UI | Preserve |

**WK-03 (MUST):** Audit keybindings before applying. GNOME, Mutter, media-key daemon, installed extensions and custom bindings can each reserve shortcuts. Resolve collisions narrowly; do not reset unrelated shortcuts. Super+D and Super+S, for example, may have existing meanings. Handle existing Super+1–5 application shortcuts. Preserve Super+Shift+number move bindings and ordinary keyboard accessibility.

Use GSettings or Shell's own keybinding facilities as appropriate. Verify key names actually exist on this machine before setting them. For example, common keys include org.gnome.mutter dynamic-workspaces and org.gnome.desktop.wm.preferences num-workspaces. The switch-to-workspace-N / move-to-workspace-N keys are commonly available in org.gnome.desktop.wm.keybindings. The normal application-grid shortcut may use org.gnome.shell.keybindings toggle-application-view. These are candidates to validate, not blindly applied commands.

Only modify the settings necessary to establish the requested workflow. For custom launches, use desktop application IDs, or executable commands that are known to exist. Do not depend on interactive shell aliases. If a desktop app is already open, focus or launch it using standard desktop behaviour.

**WK-04 (SHOULD):** Use the same workspace indicator state when changing via keyboard, pointer, gesture, or overview. Enable all five workspaces on the primary monitor according to GNOME behaviour. Do not reconfigure external-monitor workspace semantics without testing.

**WK-05 (MUST):** All required shortcuts must persist across logout/reboot and function without requiring a terminal to be open.

## 7. Kitty terminal and Debian branding

**TERM-01 (MUST):** Make Kitty the preferred terminal for interactive desktop use, launched with Super+Q. Set the appropriate default terminal where the GNOME/Debian release supports it. Do not uninstall GNOME Terminal or existing recovery tools.

### 7.1 Proposed Kitty configuration

Use these as starting values. Check the installed Kitty version supports each directive.

```ini
font_family JetBrains Mono
font_size 11.0
background #080808
foreground #f5f5f5
background_opacity 0.85
window_padding_width 14
cursor #ffffff
cursor_shape beam
cursor_blink_interval 0
selection_background #444444
selection_foreground #ffffff
enable_audio_bell no
hide_window_decorations yes
```

- Tune size and transparency at native resolution. Keep text readable; use ~90–95% opacity if the contour background is too distracting.
- Use a complete, readable monochrome/default terminal colour scheme. Preserve distinct ANSI semantic colours if necessary for git diff, errors and syntax highlighting. Do not set all 16 terminal colours to white indiscriminately.
- Minimal window decorations are preferred, but normal window controls and resizing must remain possible via GNOME.
- Respect reduced-motion needs and GPU driver stability.
- Provide a fallback profile without translucency if hardware/software requires it.
- Preserve normal terminal operations: selection/copy/paste, scrollback, Ctrl+C, resizing, Unicode and Unicode-width handling.

### 7.2 Shell and prompt

**TERM-02 (SHOULD):** Use Zsh and a restrained Starship prompt, with sensible fallback to current shell if the user has already chosen another one. Do not silently change login shell or delete existing shell startup files.

Prompt should be short, e.g. current user@host/path + simple prompt character. A Git branch/dirty indicator is useful inside repositories; hide unnecessary module clutter. Document shell configuration changes. Do not execute arbitrary external commands on every prompt redraw.

### 7.3 Debian text logo

**TERM-03 (MUST):** Display authentic-looking Debian ASCII/text branding using an installed, maintained or available package, not a hand-drawn mock logo. The user specifically wants the Debian text logo and was dissatisfied with an improvised graphic.

Potential packages to evaluate on the laptop: linuxlogo / linux_logo, Fastfetch, and Neofetch-compatible alternatives. Determine which package and logo option most closely matches the desired Debian logo; show the user or save actual terminal previews before finalising if choices are materially different. Package availability and binary names must be checked with apt and command -v rather than assumed. Prefer Debian-provided/default logo art and its supported monochrome/white configuration.

**TERM-04 (SHOULD):** Print a compact real system summary next to or below the logo on new interactive terminal sessions. Include useful data such as hostname, Debian release, actual kernel, GNOME/Wayland, CPU/GPU, memory and uptime. Keep branding dominant, avoid redundant, long output. The terminal remains interactive immediately after the summary.

- Display only in an appropriate interactive terminal startup path (ideally Kitty). Never emit fetch output during non-interactive scripts, SSH automation, SCP, or shell subprocesses.
- Do not call network services at terminal startup.
- Avoid fetching remote logos or shipping custom copies of unsupported proprietary assets.
- Make the fetch/banner easy to disable in a configuration file.

**TERM-05 (MUST):** Terminal and shell behaviour shall remain stable after reboot and with either GPU acceleration or the previously working fallback kernel.

## 8. Media dashboard and CAVA

This is the other signature feature of Obsidian. The user wants the actual live spectrum animation, in combination with a music player, not merely a media icon or a terminal command. It must feel like part of this desktop.

### 8.1 Visual composition

**MED-01 (MUST):** Build a compact floating monochrome media dashboard. Open and close it using **Super+M** on any workspace.

The preferred presentation is a centred overlay on the active display, above normal applications, with a dedicated rounded dark container. It should not be another permanently open terminal window, a full Spotify client, or a permanent desklet. It must not resize windows when shown. Placement may be adjusted based on the user's review, including a position near top/centre, but it must remain consistently accessible.

```text
          ╭────────────────────────────────────────────╮
          │  Now playing                        [×]    │
          │  ╭────────────╮                            │
          │  │            │  Track title               │
          │  │ Album art  │  Artist                    │
          │  │            │  Album                     │
          │  ╰────────────╯                            │
          │                                            │
          │      ▂  ▅▇  ▄       ▆█▇ ▃                  │
          │  ▂▃▅▇ ███▆▃▅  ▆▇▆  ███  ▃▅▂                │
          │  ██████████████████████████████            │
          │                                            │
          │  ━━━━━━━━━━━●━━━━━━━━━━━━━━━━━            │
          │  1:49                                4:32  │
          │       ⤨       ◀       ▶/Ⅱ       ▶      ↻   │
          │  volume    ━━━━━━━━━━●━━━━━━━              │
          ╰────────────────────────────────────────────╯
```

This schematic uses text symbols to communicate hierarchy, not the actual icon artwork. Use symbolic media icons and real control states.

Design defaults:

- Outer width 360–440 logical px; responsive to the available monitor size.
- Outer radius ~20 px; dark panel with optional subtle border.
- Album art square with 10–12 px corner radius, ~88–120 px wide.
- Track title visually dominant; artist, album and active source smaller.
- Visualiser full width beneath metadata, separated clearly from the seek slider.
- 36–48 monochrome vertical bars, roughly 40 by default, with consistent gaps.
- Compact elapsed and total time labels with tabular numerals and a functional seek track.
- Transport row with previous, play/pause, next. Shuffle and repeat/later controls if supported.
- Volume slider at the bottom; distinguish media-player volume from system volume.
- No decorative text when there is no information; use a useful empty state instead.

### 8.2 Media control requirements

| ID | Requirement |
|---|---|
| MED-02 | Super+M opens the dashboard if closed and dismisses it if open, regardless of active workspace or focused normal application. Repeated toggles must not create duplicate instances. |
| MED-03 | Show the active player's true playback state, title, artist and album when available. Update automatically on metadata/properties signals or a reasonable low-rate refresh. |
| MED-04 | Show album artwork from MPRIS-provided metadata. Handle missing, malformed or inaccessible artwork with a simple original monochrome fallback glyph. Do not invent track information. |
| MED-05 | Play/pause, previous and next issue commands to the selected MPRIS player. Buttons must reflect real capabilities such as CanPlay, CanPause, CanGoNext and CanGoPrevious. Disable controls when unsupported. |
| MED-06 | Display elapsed and total time when the player exposes position and duration. Support seeking only if CanSeek is true; use the correct TrackId or supported seeking API. Clamp values to valid range and avoid changing the slider while it is being dragged. |
| MED-07 | Volume control uses the selected player's MPRIS Volume where available. If unsupported, clearly label whether the chosen fallback controls system output volume; never pretend player volume changed. |
| MED-08 | Spotify is a first-class source, but the dashboard should also respond to other compatible MPRIS players such as a browser or VLC. |
| MED-09 | Choose the active/playing source sensibly. Prefer genuinely playing media over paused/stopped players; when multiple sources are active, prefer Spotify or the user's last explicit choice. Provide a small source picker if useful rather than silently controlling the wrong application. |
| MED-10 | If no player exists, show a concise "Nothing playing" state and optional Open Spotify action. No fabricated song, artist, progress, or audio bars. The layout should remain attractive. |
| MED-11 | Closing the dashboard stops its own visualisation/rendering work but does not pause, stop, restart, or terminate the media player. |
| MED-12 | Clicking outside or pressing Escape closes the dashboard; controls remain keyboard focusable. Restore previous window focus when appropriately dismissed. Do not open the dashboard over the securely locked desktop. |
| MED-13 | Super+S launches or focuses the existing Spotify desktop application independently of the dashboard. Use its actual installed launch mechanism, whether packaged or Flatpak. Do not read or store Spotify account credentials. |

Spotify support is via ordinary local desktop integration. Do not implement Spotify account OAuth or request API credentials solely for playback controls. Use existing MPRIS metadata and transport where available. Album artwork originating from the active app may be cached briefly to avoid repeated loads; treat artwork URIs as untrusted input. Support safe file URI or permitted HTTPS artwork retrieval without sending unrelated information, running arbitrary commands, or following unsafe file paths. Respect playback capabilities and do not bypass DRM or download music.

### 8.3 CAVA visualiser

**CAV-01 (MUST):** Live spectrum bars shall be computed from actual system audio by CAVA (or an explicitly approved compatible replacement). Do not simulate bars with random numbers or canned animations.

**CAV-02 (MUST):** Integrate the bars into the media dashboard surface. Running `kitty --title CAVA cava` is fine for initial testing, but is not the completed feature. The user expects both playback information and the real visualiser together.

Implementation guidance:

- Inspect CAVA version, supported input methods and raw output format using the installed docs/help/config examples. Confirm PipeWire native support or its PulseAudio compatibility interface.
- For a real visualiser use the monitor of the default playback sink (not a physical microphone). Prefer following changes to default sink. Do not require recording permission for microphone input.
- Run one dedicated CAVA instance for the dashboard when it is visible, with a separate config file under the project or user's XDG config directory. Avoid modifying any independent CAVA installation.
- Use raw output, e.g. ASCII with documented delimiters or an explicitly supported binary format. Parse it strictly; known bar count and finite numeric ranges. Verify the precise option names for this CAVA release.
- Target roughly 40 bars and a smooth 30–60 fps while open (proposed 60 fps upper target). Use a sane frequency range, auto sensitivity and smoothing suited to music.
- Provide original bar rendering in a canvas/actor or equivalent drawing surface. Prefer one redraw per animation frame rather than rebuilding the widget tree every frame.
- With silence, decay towards zero in a visually pleasing way; no fake movement. When the music stops, show actual silent/zero spectrum. Spectrum reflects audio output, and may respond to other system sounds even when Spotify is paused. Do not present it as a microphone or a Spotify-only isolated stream unless source isolation is actually implemented.
- When output volume is muted or sink monitor behaviour differs, accurately reflect available audio data; do not invent a spectrum.
- Support reasonable graceful fallback: on failure show "Visualiser unavailable", retain music controls, and provide one bounded retry. No infinite restart loops or hundreds of log messages.

**CAV-03 (MUST):** The dashboard's visualisation shall release audio-monitor subprocesses and rendering timers when hidden, disabled, locked, or the session exits. If using a helper process, implement clean termination and child reaping. Never leave a CAVA process running unnecessarily in the background. A short idle shutdown delay is acceptable if it improves repeated toggle experience and is documented.

**CAV-04 (SHOULD):** Keep animation/rendering decoupled from metadata updates. One monitor process may feed an internal stream; no per-frame shell invocation, file rewrite or repeated D-Bus polling. Do not block GNOME's main thread to read process output.

**CAV-05 (MUST):** When the visualiser cannot access the current output sink, the media dashboard remains operational with an explicit unavailable state. Handle headphone hotplug and Bluetooth audio changes gracefully.

## 9. Implementation architecture

### 9.1 Preferred approach

Use **one original, user-level GNOME Shell extension** for the integrated portions of Obsidian, supplemented by normal GNOME settings, Kitty configuration and standard packages. This is the recommended architecture rather than a fixed dependency if inspection identifies a safer equivalent.

The custom extension should own:

- The separated panel styling and workspace indicator presentation.
- Right status island, hover/open/close state machine and system dashboard.
- Caffeine pill and session inhibitor adapter (or documented bridge to compatible Caffeine extension).
- Media overlay and Super+M keybinding.
- Runtime bindings to native controls or services.
- Lifecycle management and consistent visual styling.

Use native GNOME capabilities wherever possible. Extend or style Shell components instead of replacing the entire Shell, input system or native service stack. Keep GNOME notifications, accessibility, security dialogs and Settings intact.

A GTK4/libadwaita application is an acceptable fallback for the separate media dashboard if Shell integration is not feasible, but only if its show/hide, focus, workspace and Wayland behaviour satisfy MED-01/02/12. Wayland deliberately restricts arbitrary window positioning, always-on-top and global hotkeys for normal apps: do not force X11, install unsafe compositor modules, or misrepresent a workaround as a fully integrated overlay.

### 9.2 Component boundaries

Recommended logical components (names are examples):

| Component | Responsibility |
|---|---|
| Extension lifecycle | Enable/disable order, cleanup, UUID, settings, feature flags |
| Theme and panel manager | Scoped stylesheet, native panel layout, visual tokens, workspace indicator |
| Popup controller | Hover timers, pin/unpin, focus, dismissal, overlay geometry |
| System status adapter | Native network, Bluetooth, audio, brightness, battery status and control |
| Metrics sampler | CPU, RAM, battery; bounded polling only as needed |
| Caffeine adapter | Acquire/release and verify session inhibitor |
| Media provider | MPRIS player discovery, selection, metadata, capability and command handling |
| Spectrum provider | Launch CAVA, parse sample frames, provide latest valid bar array, stop/reap |
| Media view | Artwork fallback, transport controls, slider state, spectrum draw |
| Preferences | User-adjustable margins, font/opacity/animations, bar count, hover timing and feature flags |
| Diagnostics | Low-rate useful log messages, readiness and explicit error states |

General architecture:

```text
GNOME / Wayland
    |
    +-- Obsidian Shell extension
    |     +-- native panel / workspace manager
    |     +-- hover system dashboard
    |     |     +-- native GNOME/system service adapters
    |     |     +-- session inhibitor (Caffeine)
    |     |     +-- local metrics
    |     +-- media overlay (Super+M)
    |           +-- MPRIS adapter <---- Spotify / other players
    |           +-- CAVA helper  <---- PipeWire playback monitor
    |
    +-- Native Activities, app grid, lock, notifications
    +-- GSettings workspace/keybinding configuration
    +-- Kitty, shell prompt and packaged Debian ASCII logo
```

### 9.3 GNOME Shell version and lifecycle requirements

**ENG-01 (MUST):** Identify the actual GNOME Shell version and supported extension format. Use the extension module/import style appropriate for the installed version, not a copied old example. Metadata must declare only GNOME Shell versions that have been tested or verified compatible. Choose a unique UUID such as obsidian@local.whale after checking it does not conflict.

**ENG-02 (MUST):** All event handlers, D-Bus subscriptions, signals, timers, keybindings, child processes, custom actors, inhibitor handles, stylesheet changes and native panel visibility changes must be released/restored in disable(). Handle partial enable failure by unwinding already-created resources. Re-enable must not register duplicate actors or duplicate callbacks.

**ENG-03 (MUST):** Do not patch GNOME Shell source files, fake extension compatibility checks, globally monkey-patch unrelated system services, or depend on forced X11 reload techniques. Prefer supported APIs, and isolate unavoidable version-specific internal Shell integrations behind small adapters.

**ENG-04 (MUST):** Avoid extension conflicts. Audit existing Blur My Shell, Dash to Panel, Caffeine, workspace indicators, custom launchers or other extensions. If Obsidian handles panel styling, do not enable a competing full panel replacement that breaks its layout. Preserve unrelated useful extensions unless incompatible. Disable only conflicts and record why.

**ENG-05 (SHOULD):** Optionally use a compatible version of Blur My Shell if it works cleanly with the custom panel and overlay. Blur must be independently switchable, and the desktop should remain attractive without it.

**ENG-06 (MUST):** Shell/main-thread operations must stay responsive. Use asynchronous operations for I/O, checked inputs, cancellable operations and bounded subscriptions. No busy polling or synchronous subprocess work on render path. Limit artwork dimensions/caching, and do not allow malformed metadata to crash GNOME.

**ENG-07 (MUST):** Provide simple feature toggles during development, at least for custom panel, hover dashboard, Caffeine, media overlay and optional blur. A failure in optional media features must not remove the native panel or break basic desktop navigation.

**ENG-08 (SHOULD):** Implement a local preferences interface or documented config for adjusting design defaults without requiring the user to edit application logic. Use GNOME Shell extension settings schema where appropriate. Include meaningful defaults, and validate settings ranges.

## 10. Dependency and configuration policy

Do not install this entire table blindly. First inventory installed packages, repository availability, exact desktop versions and software already selected by the user.

| Component | Preferred dependency / capability | Notes |
|---|---|---|
| Desktop | Existing GNOME Shell / Mutter / Wayland | Preserve |
| System services | GNOME native services, NetworkManager, UPower, PipeWire/WirePlumber | Use what is present |
| Terminal | Kitty | Debian package if available |
| Audio analysis | CAVA | Check compiled input/output support |
| Media controls | Native MPRIS D-Bus and/or playerctl | Use MPRIS directly when suitable; playerctl useful for diagnostic CLI |
| Media app | Existing Spotify desktop application | Detect native/Flatpak launch ID |
| Font | JetBrains Mono, preferably Nerd Font; Inter | Use locally available/licensed fonts; ask before installing outside trusted sources |
| Shell | Zsh (if desired) | Preserve current shell setup |
| Prompt | Starship | Optional if user prefers existing prompt |
| Debian logo | linuxlogo/linux_logo, Fastfetch or maintained Neofetch-compatible package | Evaluate actual logo appearance and package availability |
| Settings | gsettings/dconf, GNOME Extensions | Inventory and backup |
| Theme support | Native dark colour scheme | Do not globally hack libadwaita |
| Optional blur | Blur My Shell if compatible | Avoid competing styling |
| Caffeine | GNOME Caffeine extension or native session inhibition | Verify interoperability |
| Editor | User's current OpenCode and development tools | Do not reinstall unnecessarily |

Use read-only checks such as these before package decisions:

```bash
cat /etc/os-release
uname -r
gnome-shell --version
echo "$XDG_SESSION_TYPE"
gnome-extensions list --enabled
gsettings list-schemas
gsettings list-keys org.gnome.desktop.wm.keybindings
gsettings list-keys org.gnome.shell.keybindings
gsettings list-recursively org.gnome.desktop.wm.keybindings
apt-cache policy kitty cava playerctl fastfetch linuxlogo
command -v kitty cava playerctl fastfetch linux_logo linuxlogo zsh starship
wpctl status
playerctl -l
```

Check commands exist and handle unavailable utilities individually. These examples are intended to help inspection, not to indicate every dependency is already installed.

For APT changes, preview proposed changes or simulate installation first; inspect for major desktop package removal, kernel changes or unrelated upgrades. Do not perform another blanket backports upgrade to install a rice dependency. Do not add third-party repositories or execute curl-to-shell installers without explicit review.

## 11. Source layout, reproducibility and recovery

**OPS-01 (MUST):** Create a clean project directory, preferably `~/obsidian-rice` unless the user has an existing dotfiles repository. If one already exists, integrate without losing unrelated files; ask before rearranging it.

Suggested structure:

```text
obsidian-rice/
  README.md
  SPECIFICATION.md
  CHANGELOG.md
  INSTALLATION.md
  ROLLBACK.md
  TEST-REPORT.md
  assets/
    wallpapers/
    icons/
  kitty/
    kitty.conf
    themes/obsidian.conf
  shell/
    starship.toml
    obsidian-zsh-fragment.zsh
  cava/
    config
  gnome/
    workspace-settings.sh
    keybindings.sh
    appearance-settings.sh
  extensions/
    obsidian@local.whale/
      metadata.json
      extension.js
      stylesheet.css
      prefs.js                 # if implemented
      schemas/
      src/
  scripts/
    preflight.sh
    backup.sh
    install.sh
    verify.sh
    rollback.sh
  tests/
    test-plan.md
    fixtures/                   # synthetic metadata/sample arrays only
```

**OPS-02 (MUST):** Back up relevant GNOME settings before mutation (targeted dconf paths and/or original values per modified key), original Kitty/shell files, wallpaper settings, extension settings and enabled extension list. Back up complete existing files before editing. Keep the backup timestamped and separate from Git if it includes sensitive content.

Include a human-readable manifest with exact modified settings, prior values, file paths, timestamps, and extensions enabled/disabled. Do not commit secrets, credentials, entire home-directory backups, browsing histories, Wi-Fi data, or user files.

**OPS-03 (MUST):** Install by idempotent, documented steps. Re-running install should not endlessly append shell snippets, duplicate GSettings custom keybinding IDs, create repeated processes, or replace independent user changes without notice. Use explicit config files and small managed include blocks.

**OPS-04 (MUST):** Provide a rollback procedure that disables the Obsidian extension, restores only changed settings/files, restores prior extensions if needed, and leaves native GNOME functioning. Keep a simple one-command emergency disable instruction in the README based on the actual installed extension UUID, e.g. `gnome-extensions disable obsidian@local.whale` from a normal GNOME session. Test the procedure, then restore the rice. If a graphical session cannot load, document a safe recovery option using the user's session context; do not advise destructive resets. Do not change the bootloader.

**OPS-05 (MUST):** No forced logout or reboot in an automated installer. Ask the user before restarting their graphical session. Make scripts usable without mandatory root session or hard-coded username; infer XDG paths and HOME.

**OPS-06 (SHOULD):** Use Git commits per milestone with a concise description. Include screenshots of actual implementation (requested locally for review; do not publish them) and note any visual or functional deviations from the spec.

## 12. Performance, accessibility and reliability

These engineering requirements prevent a flashy rice from becoming a battery drain or unreliable daily desktop.

- **NFR-01 (MUST):** No perceptible delay switching workspaces or opening regular GNOME apps. A hover dashboard must not block ordinary desktop interactions.
- **NFR-02 (MUST):** When both dashboards are closed, do not continuously render the visualiser or poll high-rate system metrics. Subscribe to native change notifications for compact panel data where possible.
- **NFR-03 (SHOULD):** Target no more than roughly 1% average additional CPU usage at idle on an otherwise quiescent system, measured relatively to baseline over a sensible sample period; treat this as an engineering target, not a hardware guarantee. Record actual measurements. Avoid claiming an exact battery-life gain.
- **NFR-04 (SHOULD):** Visualiser target 30–60 fps on this hardware, with adaptive reduction if needed for heat, battery or responsiveness. No continuous activity when hidden.
- **NFR-05 (MUST):** Support HiDPI/fractional scale and available screen geometry. No cropped buttons, overlapping hidden controls or essential text below the panel edge.
- **NFR-06 (MUST):** Real state changes must be visible and accessible. Label icon-only controls with accessible names/tooltips. Ensure sufficient contrast, focus indication, keyboard activation, and reduced-motion behaviour.
- **NFR-07 (MUST):** Maintain functionality after suspend/resume, display connection changes, switching audio sinks, toggling Wi-Fi, alternate workspace changes and session reload.
- **NFR-08 (MUST):** No network requirement for the rice itself after installation, apart from media application activity or artwork already supplied via a network URL. Wallpaper, fonts, styling, workspaces and local controls must be usable offline.
- **NFR-09 (MUST):** Handle unavailable services gracefully, with explicit unavailable/disabled states rather than false or invented numbers.
- **NFR-10 (MUST):** Manual lock and session exit must continue to function even if Caffeine is active or a popup is open. Do not intercept authentication, system power confirmation dialogs or emergency access paths.

## 13. Implementation plan and milestones

Use this sequence unless existing implementation makes a different order clearly more efficient. At the start of each phase, check what is already complete. Do not redo functioning work gratuitously.

### Phase 0 — Preflight and backup

- [ ] Inspect GNOME version, display protocol, resolution/scaling, existing settings/shortcut mapping, active extensions, packages and Spotify/Kitty/CAVA availability.
- [ ] Record current successful kernel and graphics rendering state (read-only); record Secure Boot state only if necessary. No hardware/boot changes.
- [ ] Establish project repository and timestamped recoverable baseline.
- [ ] Identify competing panel extensions and choose implementation strategy.
- [ ] Save implementation plan and any genuine blockers.

### Phase 1 — Workspace and keyboard foundation

- [ ] Set five fixed workspaces.
- [ ] Implement Super+1–5 and Super+Shift+1–5.
- [ ] Implement exactly the requested close, Kitty, GNOME application grid and Spotify shortcuts.
- [ ] Keep a collision audit and original values.
- [ ] Verify native overview, lock and fullscreen behaviour.

### Phase 2 — Visual foundation and terminal

- [ ] Produce/select topographic wallpaper, set desktop appearance.
- [ ] Configure fonts and readable dark theme.
- [ ] Configure Kitty with opacity/padding/theme.
- [ ] Select the actual packaged Debian ASCII/text logo; demonstrate real output.
- [ ] Configure restrained shell prompt and optional real system info.
- [ ] Confirm the user's existing scripts and SSH automation are unaffected.

### Phase 3 — Status bar

- [ ] Create the separated left/centre/right rounded island design.
- [ ] Implement live five-workspace numbers and active state.
- [ ] Preserve date/calendar access and native notifications.
- [ ] Build compact right indicator with actual status icons.
- [ ] Check window work area, scaling and multi-monitor behaviour.

### Phase 4 — Hover system dashboard and Caffeine

- [ ] Implement popup state machine, hover delays, animation, clicking, keyboard and dismissal behaviour.
- [ ] Build dark rounded control tiles with actual system state.
- [ ] Wire Wi-Fi, Bluetooth, volume, brightness and Settings.
- [ ] Wire battery and sampled CPU/RAM readings.
- [ ] Implement full-width Caffeine pill, proper inhibitor and compact coffee icon.
- [ ] Add session/power actions with deliberate activation and native confirmations.
- [ ] Verify usability, resizes, focus handling and graceful unsupported states.

### Phase 5 — Media dashboard

- [ ] Install/detect CAVA and MPRIS tools, validate raw spectrum source.
- [ ] Implement media player discovery, selection, track/artwork/state display.
- [ ] Implement supported transport, seek and volume actions.
- [ ] Implement live spectrum renderer and process lifecycle.
- [ ] Integrate everything into a single overlay bound to Super+M.
- [ ] Test with Spotify, silence, pause, no player, and another available MPRIS player.
- [ ] Test audio output changes and CAVA failure behaviour.

### Phase 6 — Polish, documentation and verification

- [ ] Review visual quality with actual screenshot; tune opacity, bar radius, typography and panel fit if needed.
- [ ] Check extension errors, idle resource use, process cleanup, monitor handling and battery impact.
- [ ] Verify persistence after authorized logout/reboot.
- [ ] Verify rollback and reinstallation.
- [ ] Save source, configuration, setup/rollback docs, measured test report and current screenshots.
- [ ] Hand over remaining issues and elective refinements.

## 14. Acceptance test matrix

Run real tests on the user's laptop. Record PASS, FAIL, BLOCKED, or NOT TESTED, with observed evidence. Do not mark a feature passing purely because its source compiles or a mock-up looks plausible. For destructive power operations, test confirmation/dialog behaviour and ask before actually restarting/shutting down.

| Test | Procedure | Expected result |
|---|---|---|
| AT-01 Baseline | Check OS, desktop protocol and all original critical hardware after changes | Debian/GNOME/Wayland remain working; no partitions, boot settings, kernel or unrelated authentication changes |
| AT-02 Wallpaper | Inspect desktop at native resolution and common scaling | Black topo wallpaper crisp, no watermark, no clipping |
| AT-03 Panel | Open normal and maximised windows | Three distinct top islands; windows respect work area |
| AT-04 Fixed workspaces | Empty multiple workspaces, log out/in when authorised | Exactly five persist; no automatic sixth |
| AT-05 Workspace jump | Press Super+1, 2, 3, 4, 5 | Matching active workspace; status indicator updates each time; no app launch conflict |
| AT-06 Move windows | Move test window via Super+Shift+1–5 | Window moves to requested workspace; no data lost |
| AT-07 Close | Super+X in a safe test window | Normal close request; apps get chance to prompt for unsaved work |
| AT-08 Kitty | Super+Q from multiple workspaces | Kitty appears; chosen Debian logo, actual system info and prompt are readable |
| AT-09 Application grid | Super+D twice | Native GNOME app grid toggles; no external launcher or show-desktop conflict |
| AT-10 Spotify | Super+S with Spotify closed/open | Native Spotify opens or existing window focuses appropriately |
| AT-11 System pill | Inspect right island in network/muted/charging/active-Caffeine states | Compact live monochrome status icons only; no long telemetry string |
| AT-12 Hover | Enter trigger, move onto dashboard, leave then re-enter | Dropdown animates downward; stable while traversing; retracts after delay; no flicker |
| AT-13 Popup interaction | Click, use keyboard, Escape and drag sliders | Full usable controls; no premature close or pointer click-through |
| AT-14 Radio toggles | Toggle Wi-Fi/Bluetooth deliberately at local console; restore original state | Real state follows native settings; connected UI updates; no unsolicited toggles |
| AT-15 Volume | Adjust slider and hardware keys, mute/unmute | State and actual output synchronize bidirectionally |
| AT-16 Brightness | Adjust slider and laptop Fn keys | Actual screen brightness changes; no unsupported monitor writes |
| AT-17 Metrics | Compare CPU/RAM/battery display to real local readings | Plausible correct readings; charging state accurate; no hard-coded values |
| AT-18 Caffeine visuals | Toggle pill, collapse dashboard | Active light pill and cup icon appear; inactive state restores dark pill |
| AT-19 Caffeine behaviour | Compare session inhibition state off/on, temporarily observe permitted idle behaviour; restore any temporary test settings | Auto idle inhibited while active, released while off; manual lock available; no other inhibitors removed |
| AT-20 Caffeine cleanup | Disable extension with Caffeine on | Its inhibitor released, no stale coffee indicator; normal idle policy restored |
| AT-21 Media toggle | Super+M several times across workspaces | One overlay instance only; media app continues playing |
| AT-22 Metadata | Play song, change tracks, switch source | Real track/artist/artwork and active source update; long titles truncate/have tooltip |
| AT-23 Transport | Pause/play/next/previous on supported media | Controls affect correct player and update true state |
| AT-24 Seek and volume | Drag seek bar and player volume with compatible source | Actual position/volume follow; unsupported actions disabled |
| AT-25 Spectrum | Play audible music, pause, resume, play silence | Bars genuinely react to audio and decay at silence; not random fallback |
| AT-26 Source handling | Use another MPRIS player or multiple sources | Sensible active-player selection; no misdirected commands |
| AT-27 No media | Close all players; open dashboard | Clean idle state, no fabricated metadata; Spotify launch optional |
| AT-28 CAVA cleanup | Toggle media repeatedly, inspect process list | At most one owned CAVA child while open; no orphan or rendering while closed |
| AT-29 Fault isolation | Simulate unavailable CAVA/player/optional service with safe local test | Dashboard degrades visibly; desktop and native controls still work |
| AT-30 Sleep/resume | Suspend and reopen lid with user approval | Desktop/extension recover; audio/brightness/metrics remain usable; no hidden popup or stuck inhibitor |
| AT-31 Display handling | Connect external monitor if available; inspect at actual scaling | Correct anchoring and legibility; no inaccessible controls |
| AT-32 Accessibility | Keyboard-only navigate dashboard, test focus/escape | Controls reachable, named, operable; no lock-screen security regression |
| AT-33 Resource use | Compare idle baseline vs rice closed and dashboard open | Record CPU/memory/process behavior; no unbounded resource use |
| AT-34 Persistence | Authorized logout/reboot | All shortcuts and appearance persist; Caffeine defaults off |
| AT-35 Rollback | Disable extension and restore backed-up settings, then reapply | Native panel and controls return; no lost unrelated settings; reapply idempotent |
| AT-36 Final check | Review logs, existing app and hardware functionality | No critical new errors; any unresolved issues documented |

## 15. Delivery and reporting

At completion, deliver the following on the laptop:

1. Source repository (configuration, original assets, extension code and scripts).
2. User-friendly README with all shortcuts and how to use the system and media dashboards.
3. Installation/reinstallation steps and precise package list, with versions actually observed.
4. Backup manifest and rollback guide.
5. A test report mapped to the acceptance test IDs, including actual observed output for the important cases.
6. Actual screenshots of desktop, Kitty, hover dashboard (Caffeine off and on) and media dashboard while music is playing, if the user agrees to local capture.
7. A concise change summary, known issues and recommended optional refinements.
8. A confirmation that the existing dual boot, kernels, graphics drivers, and authentication settings were not modified by the rice.

Do not mark the project complete while any MUST requirement is unimplemented without explicitly flagging the blocker. Preserve the user's existing functioning system. If a feature cannot be implemented on the installed GNOME version without unsafe changes, leave its native equivalent functional, document the problem and propose a compatible solution for approval.

## 16. Decisions and open questions

### User selections (fixed)

- Monochrome black/white topographic visual direction.
- Kitty terminal and genuine packaged Debian text/ASCII logo.
- Five fixed workspaces via Super+1–5.
- Super+X closes, Super+Q opens Kitty, Super+D launches the **native GNOME application grid**, Super+S launches Spotify, and Super+M brings up the integrated media player and live visualiser.
- Separated status-bar styling.
- Top-right hover-activated rounded system dashboard in the same monochrome colour scheme.
- Caffeine pill included in the system dashboard.

### Proposed defaults, subject to review

- Top bar geometry, exact font size, padding, opacity, blur, animation timings and colours specified above.
- Zsh, Starship and particular Nerd Font are preferred, not confirmed existing user choices.
- Exact ASCII branding package is not chosen yet. Evaluate real output rather than inventing a logo.
- Exact wallpaper asset and optional sparse/dense variant; desktop clock optional.
- Power buttons and CPU/RAM rings are useful proposed components of the control centre; tune visual density in the actual implementation.
- Caffeine default-off policy and optional duration selector.
- Media overlay position and default size; CAVA target bar count and rendering rate.
- Supporting Super+E/F bindings; preserve existing functionality if the user prefers otherwise.
- Choice of compatible GNOME extension architecture after checking installed version.

### Priority order if trade-offs arise

1. Preserve system reliability, security, and rollback.
2. Fulfil the explicit shortcut, workspace, visual, hover dashboard, Caffeine, and media requirements.
3. Use actual working system state and native services; never fake interactions.
4. Preserve responsiveness, battery life and accessibility.
5. Polish the aesthetic without unnecessary dependencies or unsupported hacks.

## 17. First message / action for OpenCode

Read this specification in full and start with Phase 0. Inspect my existing setup before modifying it. Implement the complete rice in the order above, using the existing Debian 13 GNOME installation. Maintain a checklist and work in small reversible stages. Preserve everything that is currently working and ask before logging out, rebooting, changing boot/security/authentication settings, or making destructive modifications. If there are compatibility issues, explain them and propose a safe alternative. I want a genuinely functional polished desktop, not a static mock-up.

**End of specification.**
