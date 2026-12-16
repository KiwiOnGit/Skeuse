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

# Turn the live-SEP loader (com.skeuse.seploader) off or on in the installed system, from Legacy iOS Kit's SSH
# ramdisk (root@127.0.0.1:6414, password alpine). Off is for booting without the live SEP (gaster + irecovery,
# tools/boot_skeuse_6s.sh): the loader sends the 10.2.1 sepOS, the SEP ROM refuses it without the SEPROM exploit,
# and the kernel panics ("SEP ROM boot panic"). With the loader off, boot goes on to USB/sshd but there is no UI
# (AppleKeyStore calls hang). "off" moves the plist to LaunchDaemons.skeuse-off/; "on" moves it back. Nothing else changes.
#
#   tools/ramdisk_seploader_toggle.sh status|off|on
set -euo pipefail
TOOLS="${TOOLS:?set TOOLS to Legacy iOS Kit bin/macos (for sshpass)}"
LD=/mnt1/System/Library/LaunchDaemons
OFF=/mnt1/System/Library/LaunchDaemons.skeuse-off
P=com.skeuse.seploader.plist
ssh_rd() {
    "$TOOLS/sshpass" -p alpine ssh -p 6414 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
        -o LogLevel=ERROR root@127.0.0.1 "$@"
}
MOUNT="export PATH=/usr/bin:/bin:/usr/sbin:/sbin:\$PATH; mkdir -p /mnt1; mount | grep -q ' on /mnt1 ' || /sbin/mount_hfs /dev/disk0s1s1 /mnt1; mount | grep ' on /mnt1 ' || { echo 'could not mount the system volume'; exit 1; }"
STATUS="echo '--- loader state ---'; ls -la $LD/$P $OFF/$P 2>&1 | grep -v 'No such'; true"
case "${1:-}" in
status) ssh_rd "$MOUNT; $STATUS" ;;
off)    ssh_rd "$MOUNT; [ -f $LD/$P ] || { echo 'already off (or not installed)'; $STATUS; exit 0; }; mkdir -p $OFF && mv $LD/$P $OFF/$P && sync && echo 'seploader OFF'; $STATUS; umount /mnt1" ;;
on)     ssh_rd "$MOUNT; [ -f $OFF/$P ] || { echo 'already on (or not installed)'; $STATUS; exit 0; }; mv $OFF/$P $LD/$P && sync && echo 'seploader ON'; $STATUS; umount /mnt1" ;;
*)      sed -n '/^# Turn the live/,/^set -euo/p' "$0" | sed '$d'; exit 1 ;;
esac
