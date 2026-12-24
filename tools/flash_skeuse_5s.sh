#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone 5s (A7, N51AP).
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

# iPhone 5s port of tools/flash_skeuse.sh.  Differences from the SE original:
#   - the SSH ramdisk may be iOS 12/13/14/15 (the SE flow pinned iOS 14); the 5s
#     ramdisk Legacy iOS Kit builds for N51AP is iOS 12.0.  /dev/rdisk0 and the
#     HFS+ tooling the script needs are present on all of them.
#   - ssh runs through Legacy iOS Kit's own client (dropbear host keys need
#     +ssh-rsa, which Debian 13's stock ssh refuses).
#   - GPT work uses the unmodified upstream tools/skeuse_gpt.py; the 5s GPT has
#     the same 4096-byte blocks and the same stock single-APFS-container shape
#     the SE has, so that tool needs no porting.
# Everything else - layout, erase guard, read-back check and every post-extract
# verification - is upstream's, unchanged.
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--yes]}"
YES="${2:-}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
IMG="$REPO/work/flash"
W="$REPO/work/flash_gpt"
mkdir -p "$W"
LK="$HOME/Legacy-iOS-Kit"
SSHBIN="$LK/bin/linux/x86_64/ssh"
export LD_LIBRARY_PATH="$LK/bin/linux/x86_64/lib"
R() { "$SSHBIN" -F "$LK/resources/ssh_config" -S "$SOCK" -p2222 root@localhost "$@"; }
GPT() { python3 "$REPO/tools/skeuse_gpt.py" "$@"; }
for t in root.tar data.tar manifest.txt; do [ -f "$IMG/$t" ] || { echo "missing $IMG/$t: run tools/build_flash_image.py"; exit 1; }; done

R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -qE '^(12|13|14|15)\.' \
  || { echo "not a supported SSH ramdisk (no /dev/rdisk0 or wrong version)"; exit 1; }

read_gpt() {
  R "/bin/dd if=/dev/rdisk0 bs=4096 count=6 2>/dev/null" > "$W/head.bin"
  ALT=$(python3 -c 'import struct,sys;print(struct.unpack_from("<Q",open(sys.argv[1],"rb").read(),4096+32)[0])' "$W/head.bin")
  R "/bin/dd if=/dev/rdisk0 bs=4096 skip=$((ALT - 4)) count=5 2>/dev/null" > "$W/tail.bin"
}
read_gpt
STATE=$(GPT state "$W/head.bin" "$W/tail.bin")
GPT show "$W/head.bin"
echo "GPT state: $STATE"

case "$STATE" in
stock|dualboot|replaced)
  if R /sbin/mount | grep -qE 'disk0s|disk1s'; then echo "a phone volume is mounted in the ramdisk; unmount it first"; exit 1; fi
  TS=$(date +%Y%m%d-%H%M%S)
  cp "$W/head.bin" "$W/gpt_${STATE}_${TS}_head.bin"; cp "$W/tail.bin" "$W/gpt_${STATE}_${TS}_tail.bin"
  GPT build "$W/head.bin" clean "$W/new" --root-mib 3072
  if [ "$YES" != "--yes" ]; then
    echo; echo "This ERASES THE WHOLE PHONE (every OS and all data) and makes it iOS 6 only."
    read -r -p "Type ERASE to continue: " ans; [ "$ans" = ERASE ] || { echo "cancelled"; exit 1; }
  fi
  R "/bin/dd of=/dev/rdisk0 ibs=4096 obs=4096 seek=1 conv=notrunc 2>/dev/null" < "$W/new/primary.bin"
  R "/bin/dd of=/dev/rdisk0 ibs=4096 obs=4096 seek=$((ALT - 4)) conv=notrunc 2>/dev/null" < "$W/new/backup.bin"
  R /bin/sync
  read_gpt
  cmp -s <(tail -c +4097 "$W/head.bin" | head -c 20480) "$W/new/primary.bin" && cmp -s "$W/tail.bin" "$W/new/backup.bin" \
    || { echo "READ-BACK MISMATCH; old GPT is in $W/gpt_${STATE}_${TS}_*.bin. Do not reboot."; exit 1; }
  echo "clean GPT written and read back. Rebooting; then DFU -> SSH ramdisk -> socket -> run this again."
  R /sbin/reboot || true
  exit 0;;
clean) ;;
*) echo "unknown GPT layout; refusing"; exit 1;;
esac

NROOT=$(awk '/^root.tar/{sub("entries=","",$2); print $2}' "$IMG/manifest.txt")
NDATA=$(awk '/^data.tar/{sub("entries=","",$2); print $2}' "$IMG/manifest.txt")
R /bin/sh -s <<'EOF'
set -e
[ -c /dev/rdisk0s1 ] && [ -c /dev/rdisk0s2 ] || { echo "disk0s1/disk0s2 missing: reboot the ramdisk after run 1"; exit 1; }
if /bin/ls /dev/disk1s1 >/dev/null 2>&1; then echo "an APFS container is attached; reboot the ramdisk"; exit 1; fi
for m in /mnt1 /mnt2; do /sbin/umount $m 2>/dev/null || true; [ -d $m ] || /bin/mkdir $m; done
/bin/dd if=/dev/zero of=/dev/rdisk0s2 bs=1048576 count=8 2>/dev/null
/bin/dd if=/dev/zero of=/dev/rdisk0s1 bs=1048576 count=8 2>/dev/null
/sbin/newfs_hfs -s -v SkeuSE_Root /dev/rdisk0s2
/sbin/newfs_hfs -s -J -v Data /dev/rdisk0s1
/sbin/mount_hfs /dev/disk0s2 /mnt1
/sbin/mount_hfs /dev/disk0s1 /mnt2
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
/usr/bin/grep -q '^/dev/disk0s1 /private/var hfs' /mnt1/private/etc/fstab || { echo "fstab is not the clean layout"; exit 1; }
/bin/sync
/sbin/umount /mnt2 && /sbin/umount /mnt1 && echo unmounted || { echo "umount failed; do NOT reboot"; exit 1; }
/bin/sync
for dev in /dev/rdisk0s2 /dev/rdisk0s1; do
  /sbin/fsck_hfs -n "$dev" || { echo "FSCK VERIFY FAILED on $dev"; exit 1; }
done
EOF
echo "Flashed. Rebooting the ramdisk; then boot with port/tools/boot_skeuse_5s.sh"
R /sbin/reboot || true
