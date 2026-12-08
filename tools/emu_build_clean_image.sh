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

# Build work/emu_disk/skeuse_clean16.img: an emulator disk with exactly the phone's "clean" iOS 6-only
# layout (16 GB SE geometry, 4K GPT from tools/skeuse_gpt.py, disk0s2 = root at LBA 6, disk0s1 = Data
# filling the rest, journaled case-sensitive HFS+). Root is copied block-for-block from the current
# emulator image's root partition; Data is a fresh newfs_hfs volume filled from its Data partition.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"; cd "$REPO"
SRC=work/emu_disk/skeuse_hybrid.img
OUT=work/emu_disk/skeuse_clean16.img
G=work/emu_disk/gpt_clean16
[ -e "$OUT" ] && { echo "$OUT exists; remove it first"; exit 1; }
head -c 24576 work/se_boot/gpt_backup_orig/primary_32k.bin > /tmp/skeuse_stock_head.bin
python3 tools/skeuse_gpt.py build /tmp/skeuse_stock_head.bin clean "$G" >/dev/null
rm -f /tmp/skeuse_stock_head.bin
truncate -s $((3906250*4096)) "$OUT"
# lay down the phone GPT (LBA0 MBR from the stock dump, primary, backup)
dd if=work/se_boot/gpt_backup_orig/primary_32k.bin of="$OUT" bs=4096 count=1 conv=notrunc 2>/dev/null
dd if="$G/primary.bin" of="$OUT" bs=4096 seek=1 conv=notrunc 2>/dev/null
dd if="$G/backup.bin" of="$OUT" bs=4096 seek=3906245 conv=notrunc 2>/dev/null
python3 tools/gpt4k_to_512.py to512 "$OUT"
# source emulator image -> 512 mode, attach
python3 tools/gpt_mode.py 512 "$SRC" >/dev/null
SDEV=$(hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage "$SRC" | awk '/GUID_partition_scheme/{print $1; exit}')
ODEV=$(hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage "$OUT" | awk '/GUID_partition_scheme/{print $1; exit}')
echo "src=$SDEV out=$ODEV"; diskutil list "$ODEV" | tail -3
# root: raw copy of the source root volume into disk0s2 (LBA 6)
dd if="/dev/r${SDEV#/dev/}s2" of="/dev/r${ODEV#/dev/}s2" bs=1m 2>&1 | tail -1
# data: fresh journaled case-sensitive HFS+ on disk0s1
newfs_hfs -s -J -v Data "/dev/r${ODEV#/dev/}s1"
mkdir -p work/mnt_cs_root work/mnt_cs_data work/mnt_src_data
diskutil mount -mountPoint "$REPO/work/mnt_cs_data" "${ODEV}s1" >/dev/null
diskutil mount -mountPoint "$REPO/work/mnt_src_data" "${SDEV}s3" >/dev/null
diskutil mount -mountPoint "$REPO/work/mnt_cs_root" "${ODEV}s2" >/dev/null
rsync -a --exclude=.Trashes --exclude=.fseventsd --exclude=.Spotlight-V100 work/mnt_src_data/ work/mnt_cs_data/ || true   # a few root-only logs are unreadable to the Mac user
cp work/mnt_cs_root/private/etc/fstab work/mnt_cs_root/private/etc/fstab.dualboot
printf '/dev/disk0s2 / hfs rw 0 1\n/dev/disk0s1 /private/var hfs rw,nosuid,nodev 0 2\n' > work/mnt_cs_root/private/etc/fstab
touch work/mnt_cs_data/.skeuse_clean16_marker
echo "data used: $(du -sh work/mnt_cs_data | cut -f1)"; cat work/mnt_cs_root/private/etc/fstab
sync
diskutil unmount work/mnt_cs_root >/dev/null; diskutil unmount work/mnt_cs_data >/dev/null; diskutil unmount work/mnt_src_data >/dev/null
hdiutil detach "$ODEV" >/dev/null; hdiutil detach "$SDEV" >/dev/null
python3 tools/gpt_mode.py 4k "$SRC" >/dev/null
python3 tools/gpt4k_to_512.py to4k "$OUT"
python3 - "$OUT" <<'PY'
import sys,subprocess
img=sys.argv[1]; f=open(img,'rb'); h=f.read(6*4096); f.seek(-5*4096,2); t=f.read()
open('/tmp/skeuse_h.bin','wb').write(h); open('/tmp/skeuse_t.bin','wb').write(t)
PY
python3 tools/skeuse_gpt.py check /tmp/skeuse_h.bin /tmp/skeuse_t.bin; rm -f /tmp/skeuse_h.bin /tmp/skeuse_t.bin
ls -lsh "$OUT"
