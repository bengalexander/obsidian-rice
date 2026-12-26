#!/usr/bin/env bash
# Obsidian rice — read-only preflight inventory.
set -u

echo "########## SYSTEM ##########"
. /etc/os-release && echo "OS: $PRETTY_NAME"
echo "Kernel: $(uname -r)"
echo "GNOME Shell: $(gnome-shell --version 2>&1)"
echo "Session: ${XDG_SESSION_TYPE:-unknown}"
echo "Hostname: $(hostname)"
echo "User: $(id -un)"
echo "Login shell: $(getent passwd "$(id -un)" | cut -d: -f7)"
echo "Secure Boot: $(mokutil --sb-state 2>/dev/null || echo 'mokutil unavailable (read-only check skipped)')"

echo
echo "########## ENABLED EXTENSIONS ##########"
gnome-extensions list --enabled 2>/dev/null

echo
echo "########## KEYBINDINGS (relevant) ##########"
gsettings list-recursively org.gnome.desktop.wm.keybindings 2>/dev/null | grep -E "switch-to-workspace-[1-5]|move-to-workspace-[1-5]|close|toggle-fullscreen|show-desktop" || true
gsettings list-recursively org.gnome.shell.keybindings 2>/dev/null | grep -E "toggle-application-view|toggle-overview|show-screenshot-ui" || true
gsettings list-recursively org.gnome.desktop.wm.preferences 2>/dev/null | grep -E "num-workspaces|button-layout" || true
gsettings list-recursively org.gnome.mutter 2>/dev/null | grep -E "dynamic-workspaces|workspaces-only-on-primary" || true
gsettings list-recursively org.gnome.settings-daemon.plugins.media-keys 2>/dev/null | grep -E "screensaver|logout|terminal|home|www" || true

echo
echo "########## PACKAGES ##########"
for p in kitty cava playerctl fastfetch linuxlogo zsh starship git fonts-jetbrains-mono fonts-inter sassc flatpak; do
  printf "%-28s %s\n" "$p" "$(dpkg-query -W -f='${Version}' "$p" 2>/dev/null || echo 'not installed')"
done
flatpak list --columns=application,name,version,origin 2>/dev/null || true

echo
echo "########## COMMANDS ##########"
for c in kitty cava playerctl fastfetch linux_logo zsh starship git gjs glib-compile-schemas gnome-extensions flatpak wpctl; do
  printf "%-20s %s\n" "$c" "$(command -v "$c" || echo missing)"
done

echo
echo "########## AUDIO ##########"
wpctl status 2>/dev/null | sed -n '1,25p'

echo
echo "########## DISPLAY / APPEARANCE ##########"
echo "color-scheme: $(gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null)"
echo "gtk-theme:    $(gsettings get org.gnome.desktop.interface gtk-theme 2>/dev/null)"
echo "icon-theme:   $(gsettings get org.gnome.desktop.interface icon-theme 2>/dev/null)"
echo "wallpaper:    $(gsettings get org.gnome.desktop.background picture-uri 2>/dev/null)"
