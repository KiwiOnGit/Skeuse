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

# SkeuSE IPSW restore + tethered boot, one stage at a time, each logged to work/logs/.
#   deploy/sep/restore_and_boot.sh [restore|blocks|boot|all]
# Run it in a real Terminal: turdusra1n needs DFU re-entry (power+home 4 s, home 10 s) before every stage.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TM="${TM_DIR:-$(ls -d "$HOME"/Downloads/turdus_m3rula_*/ | head -1)}"; TM="${TM%/}"
IPSW="${IPSW:-$ROOT/work/ipsw/SkeuSE_iPhoneSE_iOS6_14D27.ipsw}"
KPF="${KPF:-$ROOT/work/tm_mods/kpf_noop.bin}"
ECID=7153268442800678
LOG="$ROOT/work/logs"; mkdir -p "$LOG"; TS=$(date +%H%M%S)
cd "$TM"
dfu() { read -r -p ">> Put the phone in DFU, then press Enter: " _; }
stage_restore() {
  dfu; ./bin/turdusra1n -D 2>&1 | tee "$LOG/$TS-1-pwn.log"
  SHC="block/${ECID}-iPhone8,4-10.2.1-restore-shcblock2.bin"
  [ -f "$SHC" ] || { echo "no $SHC: run ./bin/turdus_merula --get-shcblock <ipsw> first"; return 1; }
  ./bin/turdus_merula -o --load-shcblock "$SHC" "$IPSW" 2>&1 | tee "$LOG/$TS-2-restore.log"
}
stage_blocks() {
  dfu; ./bin/turdusra1n -g 2>&1 | tee "$LOG/$TS-3-shc.log"
  SHC=$(ls -t block/${ECID}-iPhone8,4-current-shcblock2.bin | head -1)
  dfu; ./bin/turdusra1n -g -i "image4/${ECID}-iPhone8,4-signed-SEP.img4" -C "$SHC" 2>&1 | tee "$LOG/$TS-4-pte.log"
}
stage_boot() {
  PTE=$(ls -t block/${ECID}-iPhone8,4-current-pteblock2.bin | head -1)
  dfu; ./bin/turdusra1n -TP "$PTE" -K "$KPF" -V 2>&1 | tee "$LOG/$TS-5-boot.log"
}
case "${1:-all}" in
  restore) stage_restore;; blocks) stage_blocks;; boot) stage_boot;;
  all) stage_restore && stage_blocks && stage_boot;;
  *) echo "usage: $0 [restore|blocks|boot|all]"; exit 2;;
esac
