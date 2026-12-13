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
[ "${KPF-x}" = default ] && KPF= || KPF="${KPF:-$ROOT/work/tm_mods/kpf_noop.bin}"   # KPF=default -> turdusra1n's own kpf
# -V sends pongo "xfb" (framebuffer) so the kernel can draw on screen; without it the screen stays on the pongo log. VERBOSE="" disables.
# noop kpf leaves AMFI on, which SIGKILLs the iOS 6 init; these args are what every working boot used.
BOOTARGS="${BOOTARGS:-debug=0x14e wdt=-1 amfi_get_out_of_my_way=1 cs_enforcement_disable=1}"
ECID=${ECID:?set ECID to the phone ECID (decimal)}
LOG="$ROOT/work/logs"; mkdir -p "$LOG"; TS=$(date +%H%M%S)
cd "$TM"
# script(1) gives turdusra1n a pty: live output (piped through tee it was buffered and lost on Ctrl-C).
dfu() { read -r -p ">> Put the phone in DFU, then press Enter: " _; }
stage_restore() {
  dfu; script -q "$LOG/$TS-1-pwn.log" ./bin/turdusra1n -D
  SHC="block/${ECID}-iPhone8,4-10.2.1-restore-shcblock2.bin"
  [ -f "$SHC" ] || { echo "no $SHC: run ./bin/turdus_merula --get-shcblock <ipsw> first"; return 1; }
  script -q "$LOG/$TS-2-restore.log" ./bin/turdus_merula -o --load-shcblock "$SHC" "$IPSW"
}
stage_blocks() {
  dfu; script -q "$LOG/$TS-3-shc.log" ./bin/turdusra1n -g
  SHC=$(ls -t block/${ECID}-iPhone8,4-current-shcblock2.bin | head -1)
  dfu; script -q "$LOG/$TS-4-pte.log" ./bin/turdusra1n -g -i "image4/${ECID}-iPhone8,4-signed-SEP.img4" -C "$SHC"
}
stage_boot() {
  PTE=$(ls -t block/${ECID}-iPhone8,4-current-pteblock2.bin | head -1)
  dfu; script -q "$LOG/$TS-5-boot.log" ./bin/turdusra1n -TP "$PTE" ${KPF:+-K "$KPF"} ${VERBOSE--V} -e "$BOOTARGS"
}
case "${1:-all}" in
  restore) stage_restore;; blocks) stage_blocks;; boot) stage_boot;;
  all) stage_restore && stage_blocks && stage_boot;;
  *) echo "usage: $0 [restore|blocks|boot|all]"; exit 2;;
esac
