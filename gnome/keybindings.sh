#!/usr/bin/env bash
# Obsidian rice — Phase 1: authoritative keyboard workflow (native GSettings part).
#
# Native bindings handled here:
#   Super+1..5          switch to workspace 1..5
#   Super+Shift+1..5    move active window to workspace 1..5
#   Super+Page_Up/Down  previous/next workspace (on this laptop: Fn+Up/Down)
#   Super+Alt+Left/Right previous/next workspace (alternate)
#   Super+X             close focused window (normal close request)
#   Super+D             native GNOME application grid (toggle-application-view)
#   Super+F             toggle fullscreen
#   Super+L             lock screen (preserved; native screensaver binding untouched)
#   Super alone         Activities overview (preserved; overlay-key untouched)
#
# Super+Q (GNOME Terminal), Super+S (Spotify), Super+E (Files), Super+M (media
# dashboard) and Super+H (keyboard-shortcut help overlay) are registered by the
# Obsidian Shell extension using native Shell.AppSystem / Main.wm keybindings
# so an existing window is focused rather than duplicated.
set -euo pipefail

WM="org.gnome.desktop.wm.keybindings"
SHELL_KB="org.gnome.shell.keybindings"

for i in 1 2 3 4 5; do
  gsettings set "$WM" "switch-to-workspace-$i" "['<Super>$i']"
  gsettings set "$WM" "move-to-workspace-$i" "['<Super><Shift>$i']"
done

# Adjacent workspace switching. On the IdeaPad Slim 3 14IPH11, PgUp/PgDn are
# Fn+Up / Fn+Down; Super+Alt+Left/Right is the simpler laptop alternative.
gsettings set "$WM" switch-to-workspace-left "['<Super>Page_Up', '<Super><Alt>Left', '<Control><Alt>Left']"
gsettings set "$WM" switch-to-workspace-right "['<Super>Page_Down', '<Super><Alt>Right', '<Control><Alt>Right']"

# GNOME's default Super+1..9 app-switcher shortcuts collide with the workspace
# bindings above (Shell's switch-to-application-N intercepts Super+N). Clear
# 1..5 so Super+1..5 always switch workspaces.
for i in 1 2 3 4 5; do
  gsettings set "$SHELL_KB" "switch-to-application-$i" "@as []"
done

# Super+X closes the focused window; keep Alt+F4 as a familiar alternative.
gsettings set "$WM" close "['<Super>x', '<Alt>F4']"

# Super+F and F11 toggle fullscreen for every application (GNOME hides the
# top bar for fullscreen windows, so the window covers the Obsidian bar).
gsettings set "$WM" toggle-fullscreen "['<Super>f', 'F11']"

# Super+D opens/toggles the native GNOME application grid (was Super+A).
gsettings set "$SHELL_KB" toggle-application-view "['<Super>d']"

# Super+M is reassigned to the Obsidian media dashboard, so drop it from the
# message tray binding (Super+V remains).
gsettings set "$SHELL_KB" toggle-message-tray "['<Super>v']"

# Super+H opens the Obsidian keyboard-shortcut help overlay (registered by the
# extension), so free it from GNOME's default Super+H minimize binding.
gsettings set "$WM" minimize "@as []"

echo "Keybindings configured:"
for i in 1 2 3 4 5; do
  printf "  Super+%s          -> %s\n" "$i" "$(gsettings get "$WM" "switch-to-workspace-$i")"
  printf "  Super+Shift+%s    -> %s\n" "$i" "$(gsettings get "$WM" "move-to-workspace-$i")"
done
printf "  switch left        -> %s\n" "$(gsettings get "$WM" switch-to-workspace-left)"
printf "  switch right       -> %s\n" "$(gsettings get "$WM" switch-to-workspace-right)"
printf "  close              -> %s\n" "$(gsettings get "$WM" close)"
printf "  toggle-fullscreen  -> %s\n" "$(gsettings get "$WM" toggle-fullscreen)"
printf "  app grid           -> %s\n" "$(gsettings get "$SHELL_KB" toggle-application-view)"
for i in 1 2 3 4 5; do
  printf "  switch-to-application-%s cleared -> %s\n" "$i" "$(gsettings get "$SHELL_KB" "switch-to-application-$i")"
done
printf "  message tray       -> %s\n" "$(gsettings get "$SHELL_KB" toggle-message-tray)"
printf "  minimize cleared   -> %s\n" "$(gsettings get "$WM" minimize)"
