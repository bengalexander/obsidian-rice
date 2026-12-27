#!/usr/bin/env bash
# Obsidian — Copilot key launcher: open a new Kitty window running Zsh,
# where the managed startup fragment shows the command and launches opencode.
set -euo pipefail
exec /usr/bin/kitty --title opencode \
  /usr/bin/env OBSIDIAN_AUTORUN_OPENCODE=1 /usr/bin/zsh -i
