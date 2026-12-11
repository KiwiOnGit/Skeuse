#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.

# From the iOS 14 SSH ramdisk: create the fstab mountpoint /private/var/wireless/baseband_data (25:25 0755) on
# disk0s1s2 if missing. Without it the baseband_data mount fails and iOS 6 launchd halts right after mounting /var.
#   tools/ramdisk_fix_var_mountpoints.sh <control-socket>    (then /sbin/reboot the ramdisk)
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket>}"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' || { echo "not the iOS 14 SSH ramdisk"; exit 1; }
if R /sbin/mount | grep -qE 'disk0s'; then echo "a phone volume is mounted in the ramdisk; reboot the ramdisk"; exit 1; fi
R /bin/sh -s <<'EOF2'
set -e
[ -d /mnt2 ] || /bin/mkdir /mnt2
/sbin/mount_hfs /dev/disk0s1s2 /mnt2
/sbin/mount | /usr/bin/grep mnt2 | /usr/bin/grep -q protect && { echo "var is protected; not touching it"; /sbin/umount /mnt2; exit 1; }
D=/mnt2/wireless/baseband_data
/bin/mkdir -p $D && /usr/sbin/chown 25:25 $D && /bin/chmod 0755 $D
/bin/ls -ld /mnt2/wireless $D
/bin/sync
/sbin/umount /mnt2
echo done
EOF2
