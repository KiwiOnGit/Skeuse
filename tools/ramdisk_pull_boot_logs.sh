#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.

# Read-only: from the iOS 14 SSH ramdisk, mount the phone's root (disk0s1s1) and var (disk0s1s2) read-only
# and copy boot logs, crash reports and a recent-files listing to work/logs/ramdisk_<time>/.
#   tools/ramdisk_pull_boot_logs.sh <control-socket>      (socket opened by the user: ssh -M -S <sock> -fN -p2222 root@localhost)
# Nothing is written to the phone. Reboot the ramdisk cleanly afterwards (reboot in the ramdisk shell).
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket>}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$REPO/work/logs/ramdisk_$(date +%H%M%S)"; mkdir -p "$OUT"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }

R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' \
  || { echo "not the iOS 14 SSH ramdisk"; exit 1; }
R /bin/sh -s <<'EOF'
for m in /mnt1 /mnt2; do /sbin/umount $m 2>/dev/null || true; [ -d $m ] || /bin/mkdir $m; done
/sbin/mount_hfs -o rdonly /dev/disk0s1s1 /mnt1
/sbin/mount_hfs -o rdonly /dev/disk0s1s2 /mnt2
/sbin/mount | /usr/bin/grep -E 'mnt[12]'
EOF

# Files touched by the boot (var), newest first: shows which daemons got as far as writing.
R '/usr/bin/find /mnt2 -xdev -type f 2>/dev/null | /usr/bin/xargs /usr/bin/stat -f "%m %z %N" 2>/dev/null' | sort -rn | head -150 > "$OUT/recent_var_files.txt" || true   # ramdisk has no sort
R '/bin/ls -la /mnt2 /mnt2/log /mnt2/keybags /mnt2/mobile/Library/Logs /mnt2/mobile/Library/Logs/CrashReporter /mnt2/root/Library/Logs 2>&1' > "$OUT/ls_var.txt" || true
R '/usr/bin/stat -f "%Sm %N" /mnt1/sbin/launchd /mnt1/usr/libexec/lockdownd /mnt1/System/Library/Caches/com.apple.kernelcaches/kernelcache 2>&1' > "$OUT/root_stamps.txt" || true

# Logs and crash reports, size-capped.
R 'cd /mnt2 && /usr/bin/find log mobile/Library/Logs root/Library/Logs wireless/Library/Logs logs run tmp -type f -size -3000k 2>/dev/null | /usr/bin/tar -cf - -T - 2>/dev/null' \
  | tar -xf - -C "$OUT" 2>/dev/null || true
R '/sbin/umount /mnt1; /sbin/umount /mnt2' || true
echo "pulled to $OUT"; ls "$OUT"
