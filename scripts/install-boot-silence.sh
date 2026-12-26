#!/usr/bin/env bash
# Obsidian rice — silent boot + custom Plymouth boot screen.
#
# What it does (all reversible; does NOT touch the EFI partition, EFI boot
# entries, BIOS, Secure Boot, Windows partitions, or the recovery kernels):
#   1. Installs the generated Obsidian Plymouth theme into
#      /usr/share/plymouth/themes/obsidian and selects it.
#   2. Sets hidden GRUB timeout (2 s, silent; hold Esc for the menu) and
#      silence-focused kernel parameters.
#   3. Regenerates /boot/grub/grub.cfg (keeping all kernels + Windows entries).
#   4. Rebuilds initramfs for every installed kernel so all kernels keep working.
#
# Run with: sudo bash scripts/install-boot-silence.sh
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
  echo "Run as root: sudo bash scripts/install-boot-silence.sh" >&2
  exit 1
fi

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
THEME_SRC="$REPO/assets/boot/obsidian"
THEME_DST="/usr/share/plymouth/themes/obsidian"
USER_HOME="$(getent passwd "${SUDO_USER:-ben}" | cut -d: -f6)"
STAMP="$(date +%Y%m%d-%H%M%S)"
BACKUP="$USER_HOME/obsidian-rice-backups/boot-$STAMP"
mkdir -p "$BACKUP"
cp -a /etc/default/grub "$BACKUP/grub.default.bak"
cp -a /boot/grub/grub.cfg "$BACKUP/grub.cfg.bak"
cp -a /etc/plymouth/plymouthd.conf "$BACKUP/plymouthd.conf.bak"
echo "==> Boot config backup: $BACKUP"

# --- 1. Plymouth theme -------------------------------------------------------
if [ ! -f "$THEME_SRC/obsidian.plymouth" ]; then
  python3 "$REPO/scripts/generate-boot-theme.py"
fi
mkdir -p "$THEME_DST"
cp -a "$THEME_SRC/." "$THEME_DST/"
cat > /etc/plymouth/plymouthd.conf <<'EOF'
# Managed by obsidian-rice (scripts/install-boot-silence.sh)
[Daemon]
Theme=obsidian
ShowDelay=0
EOF
echo "==> Installed Plymouth theme 'obsidian'"

# --- 2. Silent GRUB + kernel command line ------------------------------------
CMDLINE="quiet splash loglevel=3 vt.global_cursor_default=0 systemd.show_status=false rd.systemd.show_status=false udev.log_level=3 rd.udev.log_level=3"
python3 - "$CMDLINE" <<'PY'
import re, sys
path = '/etc/default/grub'
cmdline = sys.argv[1]
lines = open(path).read().splitlines()
wanted = {
    # GRUB 2.12 parses the timeout variable as an integer (fractions are truncated);
    # 1 s is the nearest whole-second value to 1.5 s.
    'GRUB_TIMEOUT': '1',
    'GRUB_TIMEOUT_STYLE': 'hidden',
    'GRUB_CMDLINE_LINUX_DEFAULT': f"'{cmdline}'",
}
seen = set()
out = []
for line in lines:
    m = re.match(r'^([A-Z_]+)=', line)
    if m and m.group(1) in wanted:
        key = m.group(1)
        if key not in seen:
            out.append(f'{key}={wanted[key]}')
            seen.add(key)
        continue
    out.append(line)
for key, val in wanted.items():
    if key not in seen:
        out.append(f'{key}={val}')
open(path, 'w').write('\n'.join(out) + '\n')
PY
echo "==> /etc/default/grub updated: hidden timeout 2s + silent cmdline"

# --- 3. Regenerate GRUB config (preserves Windows + recovery entries) --------
update-grub

# --- 4. Rebuild initramfs for all kernels (so 6.12 recovery kernels also work) -
update-initramfs -u -k all

echo "==> Silent boot + Obsidian boot theme installed."
echo "    Note: hold Esc during the (invisible) 2 s GRUB timeout to show the GRUB"
echo "    menu for Windows or recovery kernels; Lenovo F12 boot menu also works."
