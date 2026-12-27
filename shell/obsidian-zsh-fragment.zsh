# Obsidian rice — managed Zsh interactive fragment (sourced from ~/.zshrc).
# Only runs for interactive shells. Does not affect bash or non-interactive use.

if [[ -o interactive ]]; then
  # Silence terminal bell / backspace pop feedback from zsh.
  setopt NO_BEEP 2>/dev/null || true
  # opencode is installed under ~/.opencode/bin; make it available in all terminals.
  export PATH="$HOME/.opencode/bin:$PATH"
  export STARSHIP_CONFIG="${XDG_CONFIG_HOME:-$HOME/.config}/starship.toml"
  if command -v starship >/dev/null 2>&1; then
    eval "$(starship init zsh)"
  fi

  # Coloured Debian ASCII banner + compact real system summary in GNOME Terminal
  # (VTE) and Kitty. Disable with: export OBSIDIAN_BANNER=0
  if [[ -t 1 && -z "${OBSIDIAN_BANNER:-}" && -z "${SSH_CONNECTION:-}" ]] \
     && [[ -n "${VTE_VERSION:-}${KITTY_WINDOW_ID:-}" || "${TERM:-}" == "xterm-kitty" ]] \
     && [[ -r "$HOME/.config/fastfetch/obsidian.jsonc" ]] \
     && command -v fastfetch >/dev/null 2>&1; then
    fastfetch --config "$HOME/.config/fastfetch/obsidian.jsonc"
  fi

  # Copilot key launcher: show the command and launch opencode automatically.
  if [[ -n "${OBSIDIAN_AUTORUN_OPENCODE:-}" ]]; then
    unset OBSIDIAN_AUTORUN_OPENCODE
    print -r -- $'\e[38;2;160;160;160m$ opencode\e[0m'
    command opencode
  fi
fi
