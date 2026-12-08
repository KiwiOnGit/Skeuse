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

# GPU M4 dyld_shared_cache_armv7s byte patches, written in place from the iOS 14.8 SSH ramdisk (the live
# system partition has no room for a second copy of the 245 MB cache). Idempotent: sites already patched
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [revert] [--no-reboot]}"
MODE=push; [ "${2:-}" = revert ] && MODE=revert
NOREBOOT=0; for a in "$@"; do [ "$a" = --no-reboot ] && NOREBOOT=1; done
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }

# offset(hex):stock(hex):patched(hex) -> "dec:stock:patched:stock_octal:patched_octal"
SITES=$(python3 - <<'EOF'
sites = [(0x2df87d6, "33d1", "33e0"), (0x2df8852, "0529", "0121"),
         (0x4fe52d8, "0e21", "0c21"), (0x4fe610e, "1921", "1621"), (0x4fe6084, "1821", "1521"),
         (0x4fe5f78, "0721", "0521"), (0x4fe6008, "0a21", "0821"), (0x4fe4fec, "0421", "0221"),
         (0x4fe508c, "0521", "0321")]
octal = lambda h: "".join("\\%03o" % b for b in bytes.fromhex(h))
print(" ".join(f"{o}:{s}:{p}:{octal(s)}:{octal(p)}" for o, s, p in sites))
EOF
)

{ echo "MODE=$MODE"; echo "SITES='$SITES'"; cat <<'EOF'
set -e
C=/mnt1/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s
BK=/mnt1/.skeuse_backup/gpu_m4_frontbuf
/sbin/umount /mnt1 2>/dev/null || true      # a mount left by an earlier failed run
/sbin/fsck_hfs -fy /dev/disk0s2 >/dev/null 2>&1 || true
/sbin/mount_hfs /dev/disk0s2 /mnt1
fail() { echo "$1 - nothing written"; /sbin/umount /mnt1; exit 1; }
[ -f $C ] || fail "no cache at $C"
for s in $SITES; do
  IFS=:; set -- $s; IFS=' '; off=$1; stock=$2; pat=$3; so=$4; po=$5
  cur=$(/usr/bin/xxd -s $off -l 2 -p $C)
  echo "offset $off before: $cur (stock $stock, patched $pat)"
  [ "$cur" = "$stock" ] || [ "$cur" = "$pat" ] || fail "UNEXPECTED bytes at $off"
done
/bin/mkdir -p $BK
for s in $SITES; do
  IFS=:; set -- $s; IFS=' '; off=$1; stock=$2; pat=$3; so=$4; po=$5
  want=$pat; oct=$po; [ "$MODE" = revert ] && { want=$stock; oct=$so; }
  [ "$(/usr/bin/xxd -s $off -l 2 -p $C)" = "$want" ] && { echo "offset $off already $want"; continue; }
  [ -f $BK/orig_$off.hex ] || /usr/bin/xxd -s $off -l 2 -p $C > $BK/orig_$off.hex
  printf "$oct" > $BK/new.bin
  [ "$(/usr/bin/xxd -p $BK/new.bin)" = "$want" ] || { echo "byte file wrong for $want"; /sbin/umount /mnt1; exit 1; }
  /bin/dd if=$BK/new.bin of=$C bs=1 seek=$off count=2 conv=notrunc 2>/dev/null
  got=$(/usr/bin/xxd -s $off -l 2 -p $C)
  echo "offset $off after : $got (want $want)"
  [ "$got" = "$want" ] || { echo "READBACK MISMATCH at $off"; /bin/sync; /sbin/umount /mnt1; exit 1; }
done
/bin/rm -f $BK/new.bin
/bin/sync
/sbin/umount /mnt1 && echo unmounted
/bin/sync
EOF
} | R /bin/sh -s
if [ $NOREBOOT = 0 ]; then
  echo "Rebooting the ramdisk cleanly (writes persist); then boot SkeuSE the usual way."
  R /sbin/reboot || true
fi
