#!/usr/bin/env bash
# Obsidian — Copilot key launcher: open a new GNOME Terminal running Zsh,
# where the startup fragment shows the command and launches opencode.
set -euo pipefail
exec /usr/bin/gnome-terminal --window --title=opencode -- \
  /usr/bin/env OBSIDIAN_AUTORUN_OPENCODE=1 /usr/bin/zsh -i
