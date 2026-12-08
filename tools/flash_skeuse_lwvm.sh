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

# Flash SkeuSE (iOS 6.1.4) into the LwVM slices left by a tethered 10.2.1 restore (turdus_merula -o):
# disk0s1s1 = root (3.4 GiB)    disk0s1s2 = /private/var (11 GiB). No partition table is written.
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--yes]}"
YES="${2:-}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
IMG="$REPO/work/flash"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
for t in root.tar data.tar manifest.txt; do [ -f "$IMG/$t" ] || { echo "missing $IMG/$t: run tools/build_flash_image.py"; exit 1; }; done

R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' \
  || { echo "not the iOS 14 SSH ramdisk (no /dev/rdisk0 or wrong version)"; exit 1; }

[ "$YES" = "--yes" ] || { read -r -p "This ERASES THE WHOLE PHONE. Type ERASE: " a; [ "$a" = ERASE ] || exit 1; }
R '[ -b /dev/disk0s1s1 ] && [ -b /dev/disk0s1s2 ]' || { echo "no LwVM slices disk0s1s1/disk0s1s2"; exit 1; }
if R /sbin/mount | grep -qE 'disk0s'; then echo "a phone volume is mounted in the ramdisk; reboot the ramdisk"; exit 1; fi
NROOT=$(awk '/^root.tar/{sub("entries=","",$2); print $2}' "$IMG/manifest.txt")
NDATA=$(awk '/^data.tar/{sub("entries=","",$2); print $2}' "$IMG/manifest.txt")
R /bin/sh -s <<'EOF'
set -e
if /bin/ls /dev/disk1s1 >/dev/null 2>&1; then echo "an APFS container is attached; reboot the ramdisk"; exit 1; fi
for m in /mnt1 /mnt2; do /sbin/umount $m 2>/dev/null || true; [ -d $m ] || /bin/mkdir $m; done
/bin/dd if=/dev/zero of=/dev/rdisk0s1s1 bs=1048576 count=8 2>/dev/null
/bin/dd if=/dev/zero of=/dev/rdisk0s1s2 bs=1048576 count=8 2>/dev/null
/sbin/newfs_hfs -s -v SkeuSE_Root /dev/rdisk0s1s1
/sbin/newfs_hfs -s -J -v Data /dev/rdisk0s1s2
/sbin/mount_hfs /dev/disk0s1s1 /mnt1
/sbin/mount_hfs /dev/disk0s1s2 /mnt2
EOF
echo "writing root.tar ($(du -h "$IMG/root.tar" | cut -f1))..."
gzip -1 -c "$IMG/root.tar" | R "cd /mnt1 && /usr/bin/gunzip -c | /usr/bin/tar --numeric-owner -xpf -"
echo "writing data.tar..."
gzip -1 -c "$IMG/data.tar" | R "cd /mnt2 && /usr/bin/gunzip -c | /usr/bin/tar --numeric-owner -xpf -"

R /bin/sh -s "$NROOT" "$NDATA" <<'EOF'
set -e
X='^\./(\.journal|\.journal_info_block|\.fseventsd|\.Trashes)(/|$)'
a=$(cd /mnt1 && /usr/bin/find . | /usr/bin/grep -vE "$X"| /usr/bin/wc -l)
b=$(cd /mnt2 && /usr/bin/find . | /usr/bin/grep -vE "$X"| /usr/bin/wc -l)
echo "root entries $a (tar $1), data entries $b (tar $2)"
[ "$a" -eq "$1" ] && [ "$b" -eq "$2" ] || { echo "ENTRY COUNT MISMATCH"; exit 1; }
chk() { v=$(/usr/bin/stat -f '%u:%g' "$1"); echo "  $1 $v"; [ "$v" = "$2" ] || { echo "WRONG OWNER (want $2)"; exit 1; }; }
chk /mnt1/sbin/launchd 0:0
chk /mnt1/System/Library/LaunchDaemons/com.apple.SpringBoard.plist 0:0
chk /mnt1/Applications 0:80
chk /mnt2/mobile 501:501
chk /mnt2/Keychains 64:0
chk /mnt2/wireless 25:25
C=/mnt1/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s
want() { v=$(/usr/bin/xxd -s $1 -l $2 -p $C); echo "  cache @$1: $v"; [ "$v" = "$3" ] || { echo "UNEXPECTED CACHE BYTES (want $3)"; exit 1; }; }
want 47927670 1 43                              # round 4 QuartzCore Shmem
want 154776048 4 00207047                       # round 5 _sandbox_check
want 154531576 4 0000a0e1                       # round 5 gettimeofday
want 153753784 12 48f6b820c0f2b71078447047      # round 6 NXGetLocalArchInfo
want 48822790 4 002000bf                        # round 6 SecTask
want 2639952 2 0ad1                             # round 6 IOHIDLib
printf '/dev/disk0s1s1 / hfs rw 0 1\n/dev/disk0s1s2 /private/var hfs rw,nosuid,nodev 0 2\n' > /mnt1/private/etc/fstab
/usr/bin/grep -q '^/dev/disk0s1s2 /private/var hfs' /mnt1/private/etc/fstab || { echo "fstab write failed"; exit 1; }
/bin/sync
/sbin/umount /mnt2 && /sbin/umount /mnt1 && echo unmounted || { echo "umount failed; do NOT reboot"; exit 1; }
/bin/sync
# Verify both volumes read-only after umount (fsck_hfs -n never writes). verified
# volume-header bit via xxd/tr; shortcut: skipped, those binaries are not known to exist on the ramdisk.
for dev in /dev/rdisk0s1s1 /dev/rdisk0s1s2; do
  /sbin/fsck_hfs -n "$dev" || { echo "FSCK VERIFY FAILED on $dev"; exit 1; }
done
EOF
echo "Flashed. Rebooting the ramdisk; then boot with tools/boot_skeuse_se.sh"
R /sbin/reboot || true
