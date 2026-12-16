#!/bin/bash
# Emulator disk for the iOS 7 port: phone "clean" layout (disk0s2 = root 4 GiB, disk0s1 = Data), root copied from the
# built IPSW's OS dmg (work/ios7/ipsw_build/058-67114-028.dmg), Data from work/ios7/flash/data.tar. Run tools/run_emu.sh
# with EMU_DISK=work/ios7/emu/ios7.img. Never touches the iOS 6 emulator images.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"; cd "$REPO"
DMG=work/ios7/ipsw_build/058-67114-028.dmg
OUT=work/ios7/emu/ios7.img; G=work/ios7/emu/gpt
mkdir -p work/ios7/emu
[ -e "$OUT" ] && { echo "$OUT exists; remove it first"; exit 1; }
RAW=work/ios7/emu/os.raw
[ -e "$RAW" ] || hdiutil convert "$DMG" -format UDTO -o work/ios7/emu/os >/dev/null && mv -f work/ios7/emu/os.cdr "$RAW"
dd if="$RAW" of=work/ios7/emu/root.hfs bs=512 skip=409640 count=6689520 2>/dev/null
head -c 24576 work/se_boot/gpt_backup_orig/primary_32k.bin > work/ios7/emu/head.bin
python3 tools/skeuse_gpt.py build work/ios7/emu/head.bin clean "$G" --root-mib 4096 >/dev/null
truncate -s $((3906250*4096)) "$OUT"
dd if=work/se_boot/gpt_backup_orig/primary_32k.bin of="$OUT" bs=4096 count=1 conv=notrunc 2>/dev/null
dd if="$G/primary.bin" of="$OUT" bs=4096 seek=1 conv=notrunc 2>/dev/null
dd if="$G/backup.bin" of="$OUT" bs=4096 seek=3906245 conv=notrunc 2>/dev/null
python3 tools/gpt4k_to_512.py to512 "$OUT"
ODEV=$(hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage "$OUT" | awk '/GUID_partition_scheme/{print $1; exit}')
echo "out=$ODEV"; diskutil list "$ODEV" | tail -4
dd if=work/ios7/emu/root.hfs of="/dev/r${ODEV#/dev/}s2" bs=1m 2>&1 | tail -1
newfs_hfs -s -J -v Data "/dev/r${ODEV#/dev/}s1" >/dev/null
mkdir -p work/ios7/emu/mnt_root work/ios7/emu/mnt_data
diskutil mount -mountPoint "$REPO/work/ios7/emu/mnt_data" "${ODEV}s1" >/dev/null
diskutil mount -mountPoint "$REPO/work/ios7/emu/mnt_root" "${ODEV}s2" >/dev/null
COPYFILE_DISABLE=1 tar -xpf work/ios7/flash/data.tar -C work/ios7/emu/mnt_data 2>&1 | tail -2 || true
printf '/dev/disk0s2 / hfs rw 0 1\n/dev/disk0s1 /private/var hfs rw,nosuid,nodev 0 2\n' > work/ios7/emu/mnt_root/private/etc/fstab
sync
diskutil unmount work/ios7/emu/mnt_root >/dev/null; diskutil unmount work/ios7/emu/mnt_data >/dev/null
hdiutil detach "$ODEV" >/dev/null
python3 tools/gpt4k_to_512.py to4k "$OUT"
rm -f work/ios7/emu/root.hfs
ls -lsh "$OUT"
