#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.

# From the iOS 14 SSH ramdisk: recreate /private/var (disk0s1s2) as a plain, unprotected journaled HFS volume
# and extract work/flash/data.tar onto it. The IPSW restore makes the data volume data-protected ("protect"
# mount, CP root xattr); iOS 6 userland then stalls on /var under the live SEP. Root (disk0s1s1) is not touched.
# Never mounts the old protected volume (reads of it hang the ramdisk).
#   tools/ramdisk_recreate_var.sh <control-socket> --yes
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> --yes}"; [ "${2:-}" = "--yes" ] || { echo "pass --yes: this ERASES /private/var"; exit 1; }
REPO="$(cd "$(dirname "$0")/.." && pwd)"; IMG="$REPO/work/flash"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
for t in data.tar manifest.txt; do [ -f "$IMG/$t" ] || { echo "missing $IMG/$t: run tools/build_flash_image.py"; exit 1; }; done

R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' || { echo "not the iOS 14 SSH ramdisk"; exit 1; }
R '[ -b /dev/disk0s1s2 ] && [ -c /dev/rdisk0s1s2 ]' || { echo "no disk0s1s2"; exit 1; }
if R /sbin/mount | grep -qE 'disk0s'; then echo "a phone volume is mounted in the ramdisk; reboot the ramdisk"; exit 1; fi
NDATA=$(awk '/^data.tar/{sub("entries=","",$2); print $2}' "$IMG/manifest.txt")

R /bin/sh -s <<'EOF'
set -e
[ -d /mnt2 ] || /bin/mkdir /mnt2
/bin/dd if=/dev/zero of=/dev/rdisk0s1s2 bs=1048576 count=8 2>/dev/null
/sbin/newfs_hfs -s -J -v Data /dev/rdisk0s1s2
/sbin/mount_hfs /dev/disk0s1s2 /mnt2
/sbin/mount | /usr/bin/grep mnt2
EOF
R /sbin/mount | grep 'mnt2' | grep -q protect && { echo "new /var is still mounted with protect"; exit 1; } || true
echo "writing data.tar..."
gzip -1 -c "$IMG/data.tar" | R "cd /mnt2 && /usr/bin/gunzip -c | /usr/bin/tar --numeric-owner -xpf -"
R /bin/sh -s "$NDATA" <<'EOF'
set -e
X='^\./(\.journal|\.journal_info_block|\.fseventsd|\.Trashes)(/|$)'
b=$(cd /mnt2 && /usr/bin/find . | /usr/bin/grep -vE "$X"| /usr/bin/wc -l)
echo "data entries $b (tar $1)"; [ "$b" -eq "$1" ] || { echo "ENTRY COUNT MISMATCH"; exit 1; }
chk() { v=$(/usr/bin/stat -f '%u:%g' "$1"); echo "  $1 $v"; [ "$v" = "$2" ] || { echo "WRONG OWNER (want $2)"; exit 1; }; }
chk /mnt2/mobile 501:501
chk /mnt2/Keychains 64:0
chk /mnt2/wireless 25:25
# fstab mountpoint; the restore's fixup_var makes it, data.tar lacks it. Missing -> launchd halts at mount.
/bin/mkdir -p /mnt2/wireless/baseband_data && /usr/sbin/chown 25:25 /mnt2/wireless/baseband_data && /bin/chmod 0755 /mnt2/wireless/baseband_data
chk /mnt2/wireless/baseband_data 25:25
/bin/sync
/sbin/mount | /usr/bin/grep mnt2
/sbin/umount /mnt2
echo "var recreated and unmounted"
EOF
echo "Now reboot the ramdisk cleanly: ssh ... '/sbin/reboot'"
