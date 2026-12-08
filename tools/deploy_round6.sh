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

# Round 6 on-phone fixes. Run on the Mac while the phone is in the
# iOS 14.8 SSH ramdisk with a control socket open:
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--no-reboot]}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
PUT() { R "/bin/cat > '$2'" < "$1"; }

"$REPO/tools/ondevice/build.sh" >/dev/null
printf '\x48\xf6\xb8\x20\xc0\xf2\xb7\x10\x78\x44\x70\x47' > /tmp/skeuse_r6_nx.bin
printf '\x00\x20\x00\xbf' > /tmp/skeuse_r6_sectask.bin
printf '\x0a\xd1' > /tmp/skeuse_r6_hidlib.bin

R /bin/sh -s <<'EOF'
set -e
/sbin/fsck_hfs -fy /dev/disk0s2 >/dev/null 2>&1 || true
/sbin/fsck_hfs -fy /dev/disk0s3 >/dev/null 2>&1 || true
/sbin/mount_hfs /dev/disk0s2 /mnt1
/sbin/mount_hfs /dev/disk0s3 /mnt2
/bin/mkdir -p /mnt1/.skeuse_backup/round6 /mnt2/.skeuse_backup_round6
C=/mnt1/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s
cur=$(/usr/bin/xxd -s 153753784 -l 12 -p $C)
echo "libmacho NXGetLocalArchInfo before: $cur"
case "$cur" in
  b0b502af8db00c20009003f0|48f6b820c0f2b71078447047) ;;
  *) echo "UNEXPECTED bytes - aborting"; /sbin/umount /mnt2; /sbin/umount /mnt1; exit 1;;
esac
st=$(/usr/bin/xxd -s 48822790 -l 4 -p $C)
echo "SecTask AMFI open before: $st"
case "$st" in
  28f010eb|002000bf) ;;
  *) echo "UNEXPECTED SecTask bytes - aborting"; /sbin/umount /mnt2; /sbin/umount /mnt1; exit 1;;
esac
hl=$(/usr/bin/xxd -s 2639952 -l 2 -p $C)
echo "IOHIDLib start bne before: $hl"
case "$hl" in
  1dd1|0ad1) ;;
  *) echo "UNEXPECTED IOHIDLib bytes - aborting"; /sbin/umount /mnt2; /sbin/umount /mnt1; exit 1;;
esac
[ -f /mnt1/.skeuse_backup/round6/hidlib_0x284850.bin ] || /bin/dd if=$C of=/mnt1/.skeuse_backup/round6/hidlib_0x284850.bin bs=2 skip=1319976 count=1 2>/dev/null
[ -f /mnt1/.skeuse_backup/round6/sectask_0x2e8fa06.bin ] || /bin/dd if=$C of=/mnt1/.skeuse_backup/round6/sectask_0x2e8fa06.bin bs=2 skip=24411395 count=2 2>/dev/null
[ -f /mnt1/.skeuse_backup/round6/nx_0x92a18b8.bin ] || /bin/dd if=$C of=/mnt1/.skeuse_backup/round6/nx_0x92a18b8.bin bs=4 skip=38438446 count=3 2>/dev/null
VA=/mnt1/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio
[ -f /mnt1/.skeuse_backup/round6/VirtualAudio ] || /bin/cp -p $VA /mnt1/.skeuse_backup/round6/VirtualAudio
echo "VirtualAudio before: $(/usr/bin/xxd -s 2151385 -l 4 -p $VA) $(/usr/bin/xxd -s 533868 -l 2 -p $VA) (stock 4e343200 90b5)"
[ -f /mnt1/.skeuse_backup/round6/com.apple.wifiFirmwareLoader.plist ] || /bin/cp -p /mnt1/System/Library/LaunchDaemons/com.apple.wifiFirmwareLoader.plist /mnt1/.skeuse_backup/round6/
/usr/bin/stat -f "Keychains before: %Su:%Sg %Sp" /mnt2/Keychains > /mnt2/.skeuse_backup_round6/owners.txt
/usr/bin/stat -f "Assets before: %Su:%Sg %Sp" /mnt2/mobile/Library/Assets >> /mnt2/.skeuse_backup_round6/owners.txt
/bin/cat /mnt2/.skeuse_backup_round6/owners.txt
EOF

PUT /tmp/skeuse_r6_nx.bin /mnt1/.skeuse_backup/round6/nx_new.bin
PUT /tmp/skeuse_r6_sectask.bin /mnt1/.skeuse_backup/round6/sectask_new.bin
PUT /tmp/skeuse_r6_hidlib.bin /mnt1/.skeuse_backup/round6/hidlib_new.bin
PUT "$REPO/tools/ondevice/out/skeuse_usbprobe" /mnt1/usr/libexec/skeuse_usbprobe
PUT "$REPO/tools/ondevice/out/skeuse_wifiloader" /mnt1/usr/libexec/skeuse_wifiloader
PUT "$REPO/work/se_staging_rootfs/System/Library/LaunchDaemons/com.apple.wifiFirmwareLoader.plist" /mnt1/System/Library/LaunchDaemons/com.apple.wifiFirmwareLoader.plist
PUT "$REPO/tools/ondevice/com.skeuse.usbprobe.plist" /mnt1/System/Library/LaunchDaemons/com.skeuse.usbprobe.plist

R /bin/sh -s <<'EOF'
set -e
C=/mnt1/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s
/bin/dd if=/mnt1/.skeuse_backup/round6/nx_new.bin of=$C bs=4 seek=38438446 count=3 conv=notrunc 2>/dev/null
echo "libmacho NXGetLocalArchInfo after : $(/usr/bin/xxd -s 153753784 -l 12 -p $C)  (want 48f6b820c0f2b71078447047)"
/bin/dd if=/mnt1/.skeuse_backup/round6/sectask_new.bin of=$C bs=2 seek=24411395 count=2 conv=notrunc 2>/dev/null
echo "SecTask AMFI open after : $(/usr/bin/xxd -s 48822790 -l 4 -p $C)  (want 002000bf)"
/bin/dd if=/mnt1/.skeuse_backup/round6/hidlib_new.bin of=$C bs=2 seek=1319976 count=1 conv=notrunc 2>/dev/null
echo "IOHIDLib start bne after : $(/usr/bin/xxd -s 2639952 -l 2 -p $C)  (want 0ad1)"
/usr/sbin/chown 0:0 /mnt1/usr/libexec/skeuse_usbprobe /mnt1/System/Library/LaunchDaemons/com.skeuse.usbprobe.plist
/bin/chmod 755 /mnt1/usr/libexec/skeuse_usbprobe
/usr/sbin/chown 0:0 /mnt1/usr/libexec/skeuse_wifiloader /mnt1/System/Library/LaunchDaemons/com.apple.wifiFirmwareLoader.plist
/bin/chmod 755 /mnt1/usr/libexec/skeuse_wifiloader; /bin/chmod 644 /mnt1/System/Library/LaunchDaemons/com.apple.wifiFirmwareLoader.plist
VA=/mnt1/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio
/usr/sbin/chown 0:0 $VA; /bin/chmod 755 $VA
echo "VirtualAudio after : $(/usr/bin/xxd -s 2151385 -l 4 -p $VA) $(/usr/bin/xxd -s 533868 -l 2 -p $VA) (stock 4e343200 90b5; the patch is no longer deployed)" 
/bin/chmod 644 /mnt1/System/Library/LaunchDaemons/com.skeuse.usbprobe.plist
/usr/sbin/chown 64:64 /mnt2/Keychains
/usr/sbin/chown -R 501:501 /mnt2/mobile/Library/Assets
[ -f /mnt2/mobile/Library/Caches/Checkpoint.plist ] && /usr/sbin/chown 501:501 /mnt2/mobile/Library/Caches/Checkpoint.plist
/usr/bin/stat -f "Keychains after: %Su:%Sg %Sp" /mnt2/Keychains
/usr/bin/stat -f "Assets after: %Su:%Sg %Sp" /mnt2/mobile/Library/Assets
/bin/ls -l /mnt1/usr/libexec/skeuse_usbprobe /mnt1/usr/libexec/skeuse_wifiloader /mnt1/System/Library/LaunchDaemons/com.skeuse.usbprobe.plist
/bin/sync
/sbin/umount /mnt2 && /sbin/umount /mnt1 && echo unmounted
/bin/sync
EOF
rm -f /tmp/skeuse_r6_nx.bin /tmp/skeuse_r6_sectask.bin /tmp/skeuse_r6_hidlib.bin
if [ "${2:-}" != "--no-reboot" ]; then
  echo "Rebooting the ramdisk cleanly (writes persist)..."
  R /sbin/reboot || true
fi
