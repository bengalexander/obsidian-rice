#!/usr/bin/env bash
# Obsidian rice — install JetBrainsMono Nerd Font v3.5.1 for the current user.
#
# Downloads the official Nerd Fonts release, verifies its SHA-256, installs the
# "JetBrainsMono Nerd Font" and "JetBrainsMono Nerd Font Mono" families under
# ~/.local/share/fonts, and registers a weak fontconfig fallback so JetBrains
# Mono keeps its original letter spacing while Nerd glyphs render when used.
set -euo pipefail

VERSION="v3.5.1"
SHA256="fab782a66f7d3019da64f6572db9fc5d3a4bcb19f9fa13e2d8a62e3693d6396e"
URL="https://github.com/ryanoasis/nerd-fonts/releases/download/${VERSION}/JetBrainsMono.zip"
FONT_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/fonts/JetBrainsMonoNerdFont"
FONTCONF_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/fontconfig/conf.d"
FONTCONF="$FONTCONF_DIR/60-nerd-symbols-fallback.conf"

if [ ! -f "$FONT_DIR/JetBrainsMonoNerdFont-Regular.ttf" ]; then
  TMP="$(mktemp -d)"
  trap 'rm -rf "$TMP"' EXIT
  echo "==> Downloading Nerd Fonts ${VERSION} (JetBrainsMono.zip)..."
  curl -fL --retry 3 -o "$TMP/JetBrainsMono.zip" "$URL"
  echo "${SHA256}  ${TMP}/JetBrainsMono.zip" | sha256sum -c -
  mkdir -p "$FONT_DIR"
  unzip -j -o "$TMP/JetBrainsMono.zip" \
    'JetBrainsMonoNerdFont-*.ttf' 'JetBrainsMonoNerdFontMono-*.ttf' \
    -d "$FONT_DIR" >/dev/null
  fc-cache -f "$FONT_DIR" >/dev/null 2>&1 || true
  echo "==> Installed $(find "$FONT_DIR" -maxdepth 1 -name '*.ttf' | wc -l) TTF files to $FONT_DIR"
else
  echo "==> Nerd Fonts already installed in $FONT_DIR"
fi

mkdir -p "$FONTCONF_DIR"
cat > "$FONTCONF" <<'XML'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<fontconfig>
  <!-- Keep JetBrains Mono metrics/letter spacing, fall back to Nerd Fonts
       for private-use Nerd glyphs when a prompt/banner uses them. -->
  <match target="pattern">
    <test qual="any" name="family">
      <string>JetBrains Mono</string>
    </test>
    <edit name="family" mode="append" binding="weak">
      <string>JetBrainsMono Nerd Font</string>
    </edit>
  </match>
</fontconfig>
XML
fc-cache -f >/dev/null 2>&1 || true
echo "==> Fontconfig fallback written: $FONTCONF"
fc-match 'JetBrains Mono' -f 'Primary: %{family} (%{file})\n'
fc-match 'JetBrainsMono Nerd Font' -f 'Nerd:    %{family} (%{file})\n'
