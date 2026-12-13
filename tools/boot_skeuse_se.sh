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

set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TOOLS="$ROOT/work/se_tools/SSHRD_Script/Darwin"
BOOT="$ROOT/work/se_boot"
# Optional kernel variant: tools/boot_skeuse_se.sh p28s_seatbelt  -> kernelcache.skeuse.n69.p28s_seatbelt.img4
# (no argument = kernelcache.skeuse.n69.img4, the current default)
KC="$BOOT/kernelcache.skeuse.n69${1:+.$1}.img4"
[ -f "$KC" ] || { echo "no such kernel: $KC"; exit 1; }

echo "=== Project Skeuse Tethered Boot (iPhone SE n69ap) ==="
"$TOOLS/irecovery" -q | grep -E "PRODUCT|MODEL|MODE|CPID"
"$TOOLS/gaster" pwn
"$TOOLS/gaster" reset

echo "[1/4] Sending patched iOS 10.2.1 iBSS..."
"$TOOLS/irecovery" -f "$BOOT/iBSS.n69.img4"
sleep 2

echo "[2/4] Sending patched iOS 10.2.1 iBEC (rd=disk0s2 -v)..."
"$TOOLS/irecovery" -f "${IBEC:-$BOOT/iBEC.n69.img4}"
sleep 2

echo "[3/4] Sending n69ap DeviceTree..."
"$TOOLS/irecovery" -f "$BOOT/DeviceTree.n69ap.img4"
"$TOOLS/irecovery" -c devicetree

echo "[4/4] Sending $(basename "$KC") and executing bootx..."
"$TOOLS/irecovery" -f "$KC"
"$TOOLS/irecovery" -c bootx

echo "=== bootx sent! Watch the iPhone SE screen for verbose boot! ==="
