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

# Round 4 on-phone fixes for iOS 6 (TODO.md). Run on the Mac while the phone is in the
# iOS 14.8 SSH ramdisk and a control socket is open:
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket>}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }

R /bin/sh -s <<'EOF'
set -e
ROOT=/dev/disk0s2; MNT=/mnt1
/sbin/fsck_hfs -fy $ROOT || true
:
/sbin/mount_hfs $ROOT $MNT
B=$MNT/.skeuse_backup/round4
/bin/mkdir -p $B $MNT/.skeuse_backup/disabled_daemons
C=$MNT/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s
# bytes at 0x2db5176 (+0), 0x2db518e, 0x2db5196: stock 40 / 0b / 0b, patched 43 / 0d / 0d
get() { /usr/bin/xxd -s $1 -l 1 -p $C; }
echo "QuartzCore before: $(get 47927670) $(get 47927694) $(get 47927702)"
[ -f $B/qc_shmem_0x2db5170.bin ] || /bin/dd if=$C of=$B/qc_shmem_0x2db5170.bin bs=16 skip=2995479 count=3 2>/dev/null
for off in 47927670 47927694 47927702; do
  v=$(get $off)
  case "$off:$v" in
    47927670:40|47927670:43|47927694:0b|47927694:0d|47927702:0b|47927702:0d) ;;
    *) echo "UNEXPECTED byte $v at $off - aborting"; /sbin/umount $MNT; exit 1;;
  esac
done
printf '\103' | /bin/dd of=$C bs=1 seek=47927670 count=1 conv=notrunc 2>/dev/null
printf '\015' | /bin/dd of=$C bs=1 seek=47927694 count=1 conv=notrunc 2>/dev/null
printf '\015' | /bin/dd of=$C bs=1 seek=47927702 count=1 conv=notrunc 2>/dev/null
echo "QuartzCore after : $(get 47927670) $(get 47927694) $(get 47927702)  (want 43 0d 0d)"
U=$MNT/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist
[ -f $B/USBDeviceConfiguration.plist ] || /bin/cp -p $U $B/
I=$MNT/System/Library/LaunchDaemons/com.apple.itdbprep.server.plist
[ -f $I ] && /bin/mv -f $I $MNT/.skeuse_backup/disabled_daemons/ && echo "itdbprep parked"
EOF

R "/bin/cat > /mnt1/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist" \
  < "$REPO/work/se_staging_rootfs/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist"
echo "USB config written ($(R /bin/ls -l /mnt1/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist))"

R /bin/sh -s <<'EOF'
/usr/sbin/chown 0:0 /mnt1/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist
/bin/chmod 644 /mnt1/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist
/bin/sync
/sbin/umount /mnt1 && echo unmounted
/bin/sync
EOF
echo "Rebooting the ramdisk cleanly (writes persist)..."
R /sbin/reboot || true
