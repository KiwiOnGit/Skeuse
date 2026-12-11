#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.

# From the iOS 14 SSH ramdisk: park (or restore, with --undo) the iOS 6 keybagd LaunchDaemon on the root volume
# (disk0s1s1). keybagd is suspected of rebooting the phone at kb_load against the live iOS 10 AppleSEPKeyStore.
# Only the root is mounted; /var (disk0s1s2) is never touched. Reboot the ramdisk cleanly afterwards.
#   tools/ramdisk_park_keybagd.sh <control-socket> [--undo]
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--undo]}"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' || { echo "not the iOS 14 SSH ramdisk"; exit 1; }
if R /sbin/mount | grep -qE 'disk0s'; then echo "a phone volume is mounted in the ramdisk; reboot the ramdisk"; exit 1; fi
R /bin/sh -s "${2:-}" <<'EOF2'
set -e
P=/mnt1/System/Library/LaunchDaemons/com.apple.mobile.keybagd.plist
[ -d /mnt1 ] || /bin/mkdir /mnt1
/sbin/mount_hfs /dev/disk0s1s1 /mnt1
if [ "$1" = "--undo" ]; then [ -f "$P.disabled" ] && /bin/mv "$P.disabled" "$P"
else [ -f "$P" ] && /bin/mv "$P" "$P.disabled"; fi
/bin/ls -l "$P" "$P.disabled" 2>&1 || true
/bin/sync
/sbin/umount /mnt1
echo done
EOF2
echo "Now: ssh -S $SOCK -p2222 root@localhost /sbin/reboot   (clean reboot, then DFU + boot stage)"
