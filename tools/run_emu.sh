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
ROOT="/Users/elywright/SkeuSE"
QEMU="$ROOT/emu/Inferno/build/qemu-system-aarch64-unsigned"
DISK_DIR="$ROOT/work/emu_disk"
BOOT_ARGS="${BOOT_ARGS:-rd=disk0s2 debug=0x14e serial=3 -v keepsyms=1 wdt=-1 amfi_get_out_of_my_way=1 cs_enforcement_disable=1}"

exec "$QEMU" \
  -M s8000,kaslr-off=true,boot-mode=exit_recovery -smp 1 -m 2G \
  -kernel "$ROOT/work/ios10_se/kernelcache.release.n69u" \
  -dtb "$ROOT/work/ios10_se/Firmware/all_flash/all_flash.n69uap.production/DeviceTree.n69uap.im4p" \
  -append "$BOOT_ARGS" \
  -drive file="${EMU_DISK:-$DISK_DIR/skeuse_hybrid.img}",format=raw,if=none,id=drive.0 \
  -device nvme-ns,drive=drive.0,bus=nvme-bus.0,nsid=1,nstype=1,id=ns1,logical_block_size=4096,physical_block_size=4096 \
  -drive file="$DISK_DIR/ns2_fw.bin",format=raw,if=none,id=drive.2 \
  -device nvme-ns,drive=drive.2,bus=nvme-bus.0,nsid=2,nstype=2,id=ns2,logical_block_size=4096,physical_block_size=4096 \
  -drive file="$DISK_DIR/ns3_syscfg.bin",format=raw,if=none,id=drive.3 \
  -device nvme-ns,drive=drive.3,bus=nvme-bus.0,nsid=3,nstype=3,id=ns3,logical_block_size=4096,physical_block_size=4096 \
  -drive file="$DISK_DIR/ns4_panic.bin",format=raw,if=none,id=drive.4 \
  -device nvme-ns,drive=drive.4,bus=nvme-bus.0,nsid=4,nstype=4,id=ns4,logical_block_size=4096,physical_block_size=4096 \
  -drive file="$DISK_DIR/nvram_8k.bin",format=raw,if=none,id=nvram_drive \
  -device apple-nvram,drive=nvram_drive,bus=nvme-bus.0,nsid=5,nstype=5,id=nvram,logical_block_size=4096,physical_block_size=4096 \
  -drive file="$DISK_DIR/ns6_efface.bin",format=raw,if=none,id=drive.6 \
  -device nvme-ns,drive=drive.6,bus=nvme-bus.0,nsid=6,nstype=6,id=ns6,logical_block_size=4096,physical_block_size=4096 \
  -drive file="$DISK_DIR/ns7_cal.bin",format=raw,if=none,id=drive.7 \
  -device nvme-ns,drive=drive.7,bus=nvme-bus.0,nsid=7,nstype=7,id=ns7,logical_block_size=4096,physical_block_size=4096 \
  -display none -serial stdio "$@"
