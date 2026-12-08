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

# Round 8b: fixes on top of round 8 (run from the iOS 14.8 SSH ramdisk, control socket open):
# - Cydia + cydo: armv6-only (the fat arm64 slice was picked by the 64-bit kernel -> instant SIGKILL)
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--no-reboot]}"
REBOOT=1; [ "${2:-}" = "--no-reboot" ] && REBOOT=0
REPO="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$REPO/work/jb/out"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
PUT() { R "/bin/cat > '$2'" < "$1"; }
ROOT_FILES="Applications/Cydia.app/Cydia usr/libexec/cydia/cydo System/Library/LaunchDaemons/com.openssh.sshd.plist System/Library/LaunchDaemons/com.saurik.Cydia.Startup.plist"
DATA_FILES="Managed Preferences/mobile/com.apple.MobileWiFi.debug.plist"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT

R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' || { echo "not the iOS 14 SSH ramdisk"; exit 1; }

# Update tars holding only the changed entries (owner/mode/setuid kept from the full build).
python3 - "$OUT" "$T" "$ROOT_FILES" "$DATA_FILES" <<'EOF'
import sys, tarfile
out, t, rootf, dataf = sys.argv[1], sys.argv[2], sys.argv[3].split(), [sys.argv[4]]
for src, names, dst in (("root.tar", rootf, "upd_root.tar"), ("data.tar", dataf, "upd_data.tar")):
    s = tarfile.open(f"{out}/{src}"); d = tarfile.open(f"{t}/{dst}", "w", format=tarfile.PAX_FORMAT)
    for n in names:
        m = s.getmember(n); d.addfile(m, s.extractfile(m)); print(dst, oct(m.mode), m.uid, m.gid, n)
    d.close()
EOF
tar -xOf "$T/upd_root.tar" Applications/Cydia.app/Cydia > "$T/Cydia.chk"   # lipo needs a seekable file
[ "$(lipo -archs "$T/Cydia.chk")" = "armv6" ] || { echo "Cydia is not armv6-only"; exit 1; }

DEV=$(R /bin/sh -s <<'EOF'
/sbin/umount /mnt1 2>/dev/null; /sbin/umount /mnt2 2>/dev/null
/sbin/mount_hfs -o rdonly /dev/disk0s2 /mnt1 || exit 1
/usr/bin/sed -n 's#^\(/dev/disk0s[0-9]*\)[[:space:]]*/private/var.*#\1#p' /mnt1/private/etc/fstab
/sbin/umount /mnt1
EOF
)
case "$DEV" in /dev/disk0s1|/dev/disk0s3) ;; *) echo "unexpected /private/var device '$DEV'"; exit 1;; esac

R /bin/sh -s "$DEV" <<'EOF'
set -e
/sbin/fsck_hfs -fy /dev/rdisk0s2 >/dev/null 2>&1 || true
/sbin/fsck_hfs -fy "/dev/r${1#/dev/}" >/dev/null 2>&1 || true
/sbin/mount_hfs /dev/disk0s2 /mnt1
/sbin/mount_hfs "$1" /mnt2
[ -f /mnt1/Applications/Cydia.app/Cydia ] || { echo "round 8 is not installed"; exit 1; }
B=/mnt1/.skeuse_backup/round8b; /bin/mkdir -p $B /mnt2/.skeuse_backup_round8b
[ -f $B/Cydia ] || /bin/cp -p /mnt1/Applications/Cydia.app/Cydia $B/
[ -f $B/cydo ] || /bin/cp -p /mnt1/usr/libexec/cydia/cydo $B/
P="/mnt2/Managed Preferences/mobile/com.apple.MobileWiFi.debug.plist"
[ -f /mnt2/.skeuse_backup_round8b/com.apple.MobileWiFi.debug.plist ] || /bin/cp -p "$P" /mnt2/.skeuse_backup_round8b/
echo "mounted; backups in place"
EOF

PUT "$T/upd_root.tar" /mnt1/.skeuse_backup/round8b/upd_root.tar
PUT "$T/upd_data.tar" /mnt2/.skeuse_backup_round8b/upd_data.tar
for f in "upd_root.tar /mnt1/.skeuse_backup/round8b/upd_root.tar" "upd_data.tar /mnt2/.skeuse_backup_round8b/upd_data.tar"; do
  set -- $f
  [ "$(shasum -a 256 < "$T/$1")" = "$(R "/bin/cat $2" | shasum -a 256)" ] || { echo "$1 upload corrupted"; exit 1; }
done
echo "uploads verified"

R /bin/sh -s <<'EOF'
set -e
cd /mnt1 && /usr/bin/tar -xpf /mnt1/.skeuse_backup/round8b/upd_root.tar --numeric-owner
cd /mnt2 && /usr/bin/tar -xpf /mnt2/.skeuse_backup_round8b/upd_data.tar --numeric-owner
/usr/bin/stat -f '%Sp %u:%g %z %N' /mnt1/Applications/Cydia.app/Cydia /mnt1/usr/libexec/cydia/cydo /mnt1/System/Library/LaunchDaemons/com.openssh.sshd.plist /mnt1/System/Library/LaunchDaemons/com.saurik.Cydia.Startup.plist
/usr/bin/grep -c WiFiManagerLoggingEnabled "/mnt2/Managed Preferences/mobile/com.apple.MobileWiFi.debug.plist"
EOF

R '/bin/sync; /sbin/umount /mnt2 && /sbin/umount /mnt1 && echo unmounted; /bin/sync'
if [ $REBOOT = 1 ]; then
  echo "Rebooting the ramdisk cleanly (writes persist). Then: tools/boot_skeuse_se.sh p28e_scaneio"
  R /sbin/reboot || true
else
  echo "Volumes unmounted; NOT rebooted. Run /sbin/reboot over ssh before entering DFU or the writes are lost."
fi
