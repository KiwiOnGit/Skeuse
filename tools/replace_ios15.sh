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

# Remove iOS 15 from the dual-boot SE and give its space to iOS 6 as /private/var.
# ssh -M -S <sock> -fN -p2222 root@localhost        (phone in the iOS 14.8 SSH ramdisk)
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--yes]}"
YES="${2:-}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
W="$REPO/work/replace_ios15"
mkdir -p "$W"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
GPT() { python3 "$REPO/tools/skeuse_gpt.py" "$@"; }

R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' \
  || { echo "not the iOS 14 SSH ramdisk (no /dev/rdisk0 or wrong version)"; exit 1; }

read_gpt() {   # -> $W/head.bin, $W/tail.bin
  R "/bin/dd if=/dev/rdisk0 bs=4096 count=6 2>/dev/null" > "$W/head.bin"
  local alt
  alt=$(python3 -c 'import struct,sys;print(struct.unpack_from("<Q",open(sys.argv[1],"rb").read(),4096+32)[0])' "$W/head.bin")
  R "/bin/dd if=/dev/rdisk0 bs=4096 skip=$((alt - 4)) count=5 2>/dev/null" > "$W/tail.bin"
  ALT=$alt
}
read_gpt
STATE=$(GPT state "$W/head.bin" "$W/tail.bin")
GPT show "$W/head.bin"
echo "GPT state: $STATE"

if [ "$STATE" = dualboot ]; then
  # ---------------- run 1: rewrite the GPT ----------------
  cmp -s <(tail -c +4097 "$W/head.bin" | head -c 20480) "$REPO/work/se_boot/gpt_dualboot/primary_lba1_5.bin" \
    && cmp -s "$W/tail.bin" "$REPO/work/se_boot/gpt_dualboot/backup_lba3906245_3906249.bin" \
    || { echo "the phone's GPT is not byte-identical to work/se_boot/gpt_dualboot; stopping"; exit 1; }
  if R /sbin/mount | grep -qE 'disk0s1|disk1s'; then
    echo "an APFS volume is mounted in the ramdisk; unmount it first"; exit 1
  fi
  TS=$(date +%Y%m%d-%H%M%S)
  cp "$W/head.bin" "$W/gpt_dualboot_${TS}_head.bin"; cp "$W/tail.bin" "$W/gpt_dualboot_${TS}_tail.bin"
  GPT build "$W/head.bin" replace "$W/new"
  if [ "$YES" != "--yes" ]; then
    echo; echo "This removes iOS 15 (disk0s1, 12.5 GB) for good. iOS 6 root and data stay as they are."
    read -r -p "Type ERASE to continue: " ans; [ "$ans" = ERASE ] || { echo "cancelled"; exit 1; }
  fi
  # ibs/obs (not bs) makes dd re-block the ssh stream into whole 4096-byte writes
  R "/bin/dd of=/dev/rdisk0 ibs=4096 obs=4096 seek=1 conv=notrunc 2>/dev/null" < "$W/new/primary.bin"
  R "/bin/dd of=/dev/rdisk0 ibs=4096 obs=4096 seek=$((ALT - 4)) conv=notrunc 2>/dev/null" < "$W/new/backup.bin"
  R /bin/sync
  read_gpt
  cmp -s <(tail -c +4097 "$W/head.bin" | head -c 20480) "$W/new/primary.bin" && cmp -s "$W/tail.bin" "$W/new/backup.bin" \
    || { echo "READ-BACK MISMATCH. Old GPT saved as $W/gpt_dualboot_${TS}_*.bin; do not reboot, ask for help"; exit 1; }
  echo "new GPT written and read back: $(GPT state "$W/head.bin" "$W/tail.bin")"
  echo "Rebooting the ramdisk. Then: DFU -> SSH ramdisk -> socket -> run this script again."
  R /sbin/reboot || true
  exit 0
fi

[ "$STATE" = replaced ] || { echo "nothing to do for GPT state '$STATE'"; exit 1; }

# ---------------- run 2: format, copy, switch fstab ----------------
R /bin/sh -s <<'EOF'
set -e
[ -c /dev/rdisk0s1 ] && [ -c /dev/rdisk0s3 ] || { echo "disk0s1/disk0s3 missing: did the ramdisk reboot after run 1?"; exit 1; }
if /bin/ls /dev/disk1s1 >/dev/null 2>&1; then echo "an APFS container is still attached; reboot the ramdisk"; exit 1; fi
for m in /mnt1 /mnt2 /mnt3; do /sbin/umount $m 2>/dev/null || true; [ -d $m ] || /bin/mkdir $m; done
/sbin/fsck_hfs -fy /dev/rdisk0s2 >/dev/null 2>&1 || true
/sbin/fsck_hfs -fy /dev/rdisk0s3 >/dev/null 2>&1 || true
/sbin/mount_hfs /dev/disk0s2 /mnt1
/sbin/mount_hfs -o rdonly /dev/disk0s3 /mnt2
echo "fstab now:"; /bin/cat /mnt1/private/etc/fstab
DONE=0
if /sbin/mount_hfs /dev/disk0s1 /mnt3 2>/dev/null; then
  [ -f /mnt3/.skeuse_data_copy_complete ] && DONE=1
  [ $DONE = 1 ] || /sbin/umount /mnt3
fi
if [ $DONE = 0 ]; then
  echo "formatting disk0s1 (journaled case-sensitive HFS+, Data)..."
  /bin/dd if=/dev/zero of=/dev/rdisk0s1 bs=1048576 count=8 2>/dev/null
  /sbin/newfs_hfs -s -J -v Data /dev/rdisk0s1
  /sbin/mount_hfs /dev/disk0s1 /mnt3
  echo "copying /private/var (disk0s3 -> disk0s1)..."
  # bsdtar packs xattrs through copyfile(3), which needs a writable TMPDIR; the ramdisk has no /tmp
  /bin/mkdir -p /mnt3/.skeuse_tmp
  cd /mnt2 && TMPDIR=/mnt3/.skeuse_tmp /usr/bin/tar -cf - . | (cd /mnt3 && TMPDIR=/mnt3/.skeuse_tmp /usr/bin/tar --numeric-owner -xpf -)
  /bin/rm -rf /mnt3/.skeuse_tmp
  a=$(cd /mnt2 && /usr/bin/find . ! -type s | /usr/bin/grep -vE '^\./(\.journal|\.journal_info_block|\.fseventsd|\.Trashes)(/|$)' | /usr/bin/wc -l)
  b=$(cd /mnt3 && /usr/bin/find . ! -type s | /usr/bin/grep -vE '^\./(\.journal|\.journal_info_block|\.fseventsd|\.Trashes)(/|$)' | /usr/bin/wc -l)
  sa=$(/usr/bin/du -sk /mnt2 | /usr/bin/cut -f1); sb=$(/usr/bin/du -sk /mnt3 | /usr/bin/cut -f1)
  echo "entries (sockets excluded: tar skips them, iOS recreates them): old $a new $b; KB: old $sa new $sb"
  [ "$a" -eq "$b" ] || { echo "ENTRY COUNT MISMATCH; fstab not changed"; exit 1; }
  for p in Keychains mobile wireless mobile/Library/Preferences root; do
    o=$(/usr/bin/stat -f '%u:%g %p' "/mnt2/$p"); n=$(/usr/bin/stat -f '%u:%g %p' "/mnt3/$p")
    echo "  $p: $o -> $n"; [ "$o" = "$n" ] || { echo "OWNER/MODE MISMATCH on $p"; exit 1; }
  done
  /usr/bin/touch /mnt3/.skeuse_data_copy_complete
fi
/bin/mkdir -p /mnt1/.skeuse_backup/replace
[ -f /mnt1/.skeuse_backup/replace/fstab.dualboot ] || /bin/cp -p /mnt1/private/etc/fstab /mnt1/.skeuse_backup/replace/fstab.dualboot
/usr/bin/sed 's#^/dev/disk0s3[[:space:]]*/private/var#/dev/disk0s1 /private/var#' /mnt1/.skeuse_backup/replace/fstab.dualboot > /mnt1/private/etc/fstab
echo "fstab new:"; /bin/cat /mnt1/private/etc/fstab
/usr/bin/grep -q '^/dev/disk0s1 /private/var hfs' /mnt1/private/etc/fstab || { echo "fstab rewrite failed; restoring"; /bin/cp -p /mnt1/.skeuse_backup/replace/fstab.dualboot /mnt1/private/etc/fstab; exit 1; }
/bin/sync
EOF

echo "pulling the root volume to $REPO/work/flash/phone_root.tar (for the flashable image)..."
mkdir -p "$REPO/work/flash"
R "cd /mnt1 && /usr/bin/tar --exclude ./.skeuse_backup -cf - ." > "$REPO/work/flash/phone_root.tar.part"
mv "$REPO/work/flash/phone_root.tar.part" "$REPO/work/flash/phone_root.tar"
tar -tvf "$REPO/work/flash/phone_root.tar" --numeric-owner | awk '{print $2}' | sort | uniq -c | sort -rn | head -5

R /bin/sh -s <<'EOF'
/bin/sync
/sbin/umount /mnt3; /sbin/umount /mnt2; /sbin/umount /mnt1 && echo unmounted
/bin/sync
EOF
echo "Done. Rebooting the ramdisk; then boot iOS 6 with tools/boot_skeuse_se.sh"
R /sbin/reboot || true
