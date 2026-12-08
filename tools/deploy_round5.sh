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

# Round 5 on-phone fixes. Phone in the SSH ramdisk, control socket open:
# ssh -M -S <sock> -fN -p2222 root@localhost ;  tools/deploy_round5.sh <sock>
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket>}"
ssh -S "$SOCK" -p2222 root@localhost /bin/sh -s <<'EOS'
set -e
MNT=/mnt1
/sbin/fsck_hfs -fy /dev/disk0s2 >/dev/null 2>&1 || true
/sbin/mount_hfs /dev/disk0s2 $MNT
B=$MNT/.skeuse_backup/round5; /bin/mkdir -p $B $MNT/.skeuse_backup/disabled_daemons
C=$MNT/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s
cur=$(/usr/bin/xxd -s 154776048 -l 4 -p $C)
echo "_sandbox_check before: $cur"
case $cur in
  81b090b5) /bin/dd if=$C of=$B/sandbox_check_0x939b1f0.bin bs=1 skip=154776048 count=4 2>/dev/null
            printf '\000\040\160\107' | /bin/dd of=$C bs=1 seek=154776048 count=4 conv=notrunc 2>/dev/null ;;
  00207047) echo "already applied" ;;
  *) echo "UNEXPECTED bytes - not touching the cache"; /sbin/umount $MNT; exit 1 ;;
esac
echo "_sandbox_check after : $(/usr/bin/xxd -s 154776048 -l 4 -p $C)  (want 00207047)"
g=$(/usr/bin/xxd -s 154531576 -l 4 -p $C)
echo "___gettimeofday stm before: $g"
case $g in
  030083e8) printf '\000\000\240\341' | /bin/dd of=$C bs=1 seek=154531576 count=4 conv=notrunc 2>/dev/null ;;
  0000a0e1) echo "already applied" ;;
  *) echo "UNEXPECTED gettimeofday bytes - skipped" ;;
esac
echo "___gettimeofday stm after : $(/usr/bin/xxd -s 154531576 -l 4 -p $C)  (want 0000a0e1)"
for p in com.apple.BTServer.plist com.apple.BTServer.avrcp.plist com.apple.BTServer.map.plist com.apple.BlueTool.plist; do
  f=$MNT/System/Library/LaunchDaemons/$p
  [ -f $f ] && /bin/mv -f $f $MNT/.skeuse_backup/disabled_daemons/ && echo "parked $p"
done
/bin/sync; /sbin/umount $MNT && echo unmounted; /bin/sync
EOS
echo "Rebooting the ramdisk cleanly..."
ssh -S "$SOCK" -p2222 root@localhost /sbin/reboot || true
