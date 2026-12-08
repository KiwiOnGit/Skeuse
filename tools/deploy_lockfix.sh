#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

# Let SpringBoard lock again now that the Home button works (Dec 6 device test: Home/volume OK,
# Power only shows "slide to power off" because SBDontLockEver blocks every lock, AssistiveTouch
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--no-reboot]}"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
DEV=$(R /bin/sh -s <<'EOF'
/sbin/umount /mnt1 2>/dev/null; /sbin/umount /mnt2 2>/dev/null
/sbin/mount_hfs -o rdonly /dev/disk0s2 /mnt1 || exit 1
/usr/bin/sed -n 's#^\(/dev/disk0s[0-9]*\)[[:space:]]*/private/var.*#\1#p' /mnt1/private/etc/fstab
/sbin/umount /mnt1
EOF
)
case "$DEV" in /dev/disk0s1|/dev/disk0s3) ;; *) echo "unexpected /private/var device '$DEV'"; exit 1;; esac
echo "Data partition: $DEV"
P=/mnt2/mobile/Library/Preferences/com.apple.springboard.plist
R /bin/sh -s "$DEV" <<'EOF'
set -e
/sbin/fsck_hfs -fy "/dev/r${1#/dev/}" >/dev/null 2>&1 || true
/sbin/mount_hfs "$1" /mnt2
/bin/mkdir -p /mnt2/.skeuse_backup_lockfix
P=/mnt2/mobile/Library/Preferences/com.apple.springboard.plist
[ -f /mnt2/.skeuse_backup_lockfix/com.apple.springboard.plist ] || /bin/cp -p $P /mnt2/.skeuse_backup_lockfix/
/usr/bin/stat -f 'prefs before: %Su:%Sg %Sp %z bytes' $P
EOF
R "/bin/cat $P" > "$T/sb.plist"
python3 - "$T/sb.plist" <<'EOF'
import plistlib, sys
p = sys.argv[1]
with open(p, "rb") as f:
    raw = f.read()
fmt = plistlib.FMT_BINARY if raw.startswith(b"bplist") else plistlib.FMT_XML
d = plistlib.loads(raw)
for k in ("SBDontLockEver", "SBDontDimOrLockOnAC", "SBDisableIdleSleep", "SBDisableAutoDim", "SBDontLockAfterCrash"):
    print(f"  {k}: {d.pop(k, '(absent)')} -> removed")
print("  kept:", {k: d[k] for k in sorted(d) if k.startswith("SB")})
with open(p, "wb") as f:
    plistlib.dump(d, f, fmt=fmt)
EOF
R "/bin/cat > $P.new" < "$T/sb.plist"
R /bin/sh -s <<'EOF'
set -e
P=/mnt2/mobile/Library/Preferences/com.apple.springboard.plist
/bin/mv -f $P.new $P
/usr/sbin/chown 501:501 $P
/bin/chmod "$(/usr/bin/stat -f %Lp /mnt2/.skeuse_backup_lockfix/com.apple.springboard.plist)" $P
/usr/bin/stat -f 'prefs after : %Su:%Sg %Sp %z bytes' $P
/bin/sync; /sbin/umount /mnt2 && echo unmounted; /bin/sync
EOF
[ "${2:-}" = --no-reboot ] && { echo "volumes unmounted; not rebooting (--no-reboot)"; exit 0; }
echo "Rebooting the ramdisk cleanly..."
R /sbin/reboot || true
