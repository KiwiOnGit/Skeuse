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

# Round 8: jailbreak bootstrap (Cydia 1.1.30 + OpenSSH + base tools, 35 Telesphoreo debs) and wifid
# debug logging. Run on the Mac while the phone is in the iOS 14.8 SSH ramdisk with a control socket:
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--no-reboot]}"
REBOOT=1; [ "${2:-}" = "--no-reboot" ] && REBOOT=0
REPO="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$REPO/work/jb/out"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
PUT() { R "/bin/cat > '$2'" < "$1"; }
[ -f "$OUT/root.tar" ] && [ -f "$OUT/data.tar" ] || { echo "run tools/build_jb_bootstrap.py first"; exit 1; }

R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' || { echo "not the iOS 14 SSH ramdisk"; exit 1; }
R '[ -x /usr/bin/tar ]' || { echo "ramdisk has no /usr/bin/tar"; exit 1; }

DEV=$(R /bin/sh -s <<'EOF'
/sbin/umount /mnt1 2>/dev/null; /sbin/umount /mnt2 2>/dev/null
/sbin/mount_hfs -o rdonly /dev/disk0s2 /mnt1 || exit 1
/usr/bin/sed -n 's#^\(/dev/disk0s[0-9]*\)[[:space:]]*/private/var.*#\1#p' /mnt1/private/etc/fstab
/sbin/umount /mnt1
EOF
)
case "$DEV" in /dev/disk0s1|/dev/disk0s3) ;; *) echo "unexpected /private/var device '$DEV'"; exit 1;; esac
echo "Data partition: $DEV"

# Space: 44 MB of files on root, plus headroom. The ramdisk has no df: read the HFS+ volume header
# (blockSize +0x28, freeBlocks +0x30, big-endian) with dd (xxd may not open raw devices), before mounting.
HDR=$(R "/bin/dd if=/dev/rdisk0s2 bs=4096 count=1 2>/dev/null | /usr/bin/xxd -s 1024 -l 64 -p" | tr -d '\n')
[ "${HDR:0:4}" = "482b" ] || [ "${HDR:0:4}" = "4858" ] || { echo "disk0s2 is not HFS+ ($HDR)"; exit 1; }
FREE=$(( 16#${HDR:80:8} * 16#${HDR:96:8} / 1024 ))
echo "root volume free: ${FREE} KB"
[ "$FREE" -gt 80000 ] || { echo "not enough space on root"; exit 1; }

R /bin/sh -s "$DEV" <<'EOF'
set -e
/sbin/fsck_hfs -fy /dev/rdisk0s2 >/dev/null 2>&1 || true
/sbin/fsck_hfs -fy "/dev/r${1#/dev/}" >/dev/null 2>&1 || true
/sbin/mount_hfs /dev/disk0s2 /mnt1
/sbin/mount_hfs "$1" /mnt2
/bin/mkdir -p /mnt1/.skeuse_backup/round8 /mnt2/.skeuse_backup_round8
EOF


# Manifests (for rollback) and a no-overwrite check against the phone itself, not only staging.
tar -tf "$OUT/root.tar" | grep -v '/$' > "$REPO/work/jb/out/root_files.txt"
tar -tf "$OUT/data.tar" | grep -v '/$' > "$REPO/work/jb/out/data_files.txt"
PUT "$REPO/work/jb/out/root_files.txt" /mnt1/.skeuse_backup/round8/root_files.txt
PUT "$REPO/work/jb/out/data_files.txt" /mnt2/.skeuse_backup_round8/data_files.txt
R /bin/sh -s <<'EOF'
cd /mnt1; n=0
while IFS= read -r f; do [ -e "$f" ] || [ -L "$f" ] && { echo "EXISTS on phone: /$f"; n=$((n+1)); }; done < /mnt1/.skeuse_backup/round8/root_files.txt
cd /mnt2
while IFS= read -r f; do [ -e "$f" ] || [ -L "$f" ] && { echo "EXISTS on phone: /private/var/$f"; n=$((n+1)); }; done < /mnt2/.skeuse_backup_round8/data_files.txt
[ $n = 0 ] || { echo "$n paths already exist: already installed? Not touching anything."; exit 1; }
echo "no existing paths would be overwritten"
EOF

PUT "$OUT/root.tar" /mnt1/.skeuse_backup/round8/root.tar
PUT "$OUT/data.tar" /mnt2/.skeuse_backup_round8/data.tar
# The ramdisk has no hash tool: read both uploads back and hash them here.
for f in "root.tar /mnt1/.skeuse_backup/round8/root.tar" "data.tar /mnt2/.skeuse_backup_round8/data.tar"; do
  set -- $f
  [ "$(shasum -a 256 < "$OUT/$1")" = "$(R "/bin/cat $2" | shasum -a 256)" ] || { echo "$1 upload corrupted"; exit 1; }
done
echo "uploads verified"

R /bin/sh -s <<'EOF'
set -e
cd /mnt1 && /usr/bin/tar -xpf /mnt1/.skeuse_backup/round8/root.tar --numeric-owner
cd /mnt2 && /usr/bin/tar -xpf /mnt2/.skeuse_backup_round8/data.tar --numeric-owner
/bin/rm -f /mnt1/.skeuse_backup/round8/root.tar /mnt2/.skeuse_backup_round8/data.tar
/usr/bin/stat -f '%Sp %u:%g %N' /mnt1/usr/libexec/cydia/cydo /mnt1/bin/su /mnt1/Applications/Cydia.app/Cydia /mnt1/usr/sbin/sshd /mnt1/bin/bash
/usr/bin/stat -f '%Sp %u:%g %N' /mnt2/lib/dpkg/status /mnt2/mobile/Library/Cydia "/mnt2/Managed Preferences/mobile/com.apple.MobileWiFi.debug.plist"
echo "packages in dpkg status: $(/usr/bin/grep -c '^Package:' /mnt2/lib/dpkg/status)"
EOF

R '/bin/sync; /sbin/umount /mnt2 && /sbin/umount /mnt1 && echo unmounted; /bin/sync'
if [ $REBOOT = 1 ]; then
  echo "Rebooting the ramdisk cleanly (writes persist). Then: tools/boot_skeuse_se.sh p28e_scaneio"
  R /sbin/reboot || true
else
  echo "Volumes unmounted; NOT rebooted. Run /sbin/reboot over ssh before entering DFU or the writes are lost."
fi
