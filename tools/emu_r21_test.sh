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

# Round 21 emulator load test (copy-only; never touches skeuse_hybrid.img, phones, DFU or work/flash).
# tools/emu_r21_test.sh prep     copy hybrid -> r21_test.img, install r21 pieces from work/se_staging_rootfs
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"; cd "$REPO"
IMG=work/emu_disk/r21_test.img; S=work/se_staging_rootfs; OUT=work/team/r21_emu
RT=work/mnt_r21_root; DT=work/mnt_r21_data
attach() {  # $1 = rw|ro
  python3 tools/gpt_mode.py 512 "$IMG" >/dev/null
  DEV=$(hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage "$IMG" | awk '/GUID_partition_scheme/{print $1; exit}')
  mkdir -p $RT $DT
  diskutil mount ${1/ro/readOnly} -mountPoint "$REPO/$RT" "${DEV}s2" >/dev/null 2>&1 || diskutil mount -mountPoint "$REPO/$RT" "${DEV}s2" >/dev/null
  diskutil mount -mountPoint "$REPO/$DT" "${DEV}s3" >/dev/null
}
detach() {
  sync; diskutil unmount $RT >/dev/null; diskutil unmount $DT >/dev/null
  hdiutil detach "$DEV" >/dev/null; python3 tools/gpt_mode.py 4k "$IMG" >/dev/null
}
case "${1:-}" in
prep)
  [ -e "$IMG" ] && { echo "$IMG exists"; exit 1; }
  mkdir -p $OUT; cp work/emu_disk/skeuse_hybrid.img "$IMG"; cp work/emu_disk/skeuse_hybrid.img.gpt512.bak "$IMG.gpt512.bak"
  attach rw; R=$RT
  rm -rf $R/private/var/mobile/Library/PreinstalledAssets $R/Applications/Compass.app \
     $R/System/Library/PrivateFrameworks/{VoiceServices,SportsWorkout,CoreHandwriting}.framework \
     $R/System/Library/{LinguisticData,TextInput} $R/usr/share/mecabra $R/usr/standalone/update $R/Library/Wallpaper
  chmod 755 $R/usr/libexec/ftp-proxy
  mv $R/usr/libexec/ftp-proxy $R/usr/libexec/skeuse_bbd;   mv $R/usr/libexec/hostapd $R/usr/libexec/skeuse_webd
  mv $R/usr/libexec/bootpd    $R/usr/libexec/skeuse_gsad;  mv $R/usr/libexec/dhcpd   $R/usr/lib/dyld64
  mv $R/usr/libexec/gamed     $R/usr/lib/libSkeuSECompat.dylib
  L=$R/System/Library/LaunchDaemons
  mv $L/com.apple.ftp-proxy-embedded.plist $L/com.skeuse.bbd.plist; mv $L/com.apple.wifi.hostapd.plist $L/com.skeuse.webd.plist
  mv $L/com.apple.weibod.plist $L/com.skeuse.gsad.plist;            mv $L/com.apple.twitterd.plist $L/com.apple.imagent.plist
  for f in usr/lib/libSkeuSECompat.dylib usr/libexec/skeuse_bbd usr/libexec/skeuse_webd usr/libexec/skeuse_gsad usr/lib/dyld64 \
     System/Library/LaunchDaemons/com.skeuse.{bbd,webd,gsad}.plist System/Library/LaunchDaemons/com.apple.{imagent,mediaserverd,itunesstored}.plist \
     Applications/{MobileSafari,Preferences,Setup}.app/Info.plist; do cat $S/$f > $R/$f; done
  chmod 755 $R/usr/lib/libSkeuSECompat.dylib $R/usr/lib/dyld64 $R/usr/libexec/skeuse_*; chmod 644 $L/com.skeuse.*.plist $L/com.apple.imagent.plist
  C=$R/System/Library/Caches/com.apple.dyld; chmod 755 $C
  cp $S/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64 $C/; chmod 644 $C/dyld_shared_cache_arm64; chmod 555 $C
  detach ;;
boot)
  mkdir -p $OUT; EMU_DISK="$REPO/$IMG" exec timeout "${2:-900}" tools/run_emu.sh > $OUT/boot.log 2>&1 ;;
logs)
  attach ro; mkdir -p $OUT/guest_logs
  cp -R $DT/tmp/skeuse_* $OUT/guest_logs/ 2>/dev/null || true
  cp -R $DT/mobile/Library/Logs $OUT/guest_logs/Logs 2>/dev/null || true
  cp -R $DT/log $OUT/guest_logs/varlog 2>/dev/null || true
  detach ;;
*) echo "usage: $0 prep|boot [secs]|logs"; exit 1 ;;
esac
