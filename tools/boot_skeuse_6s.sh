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

# Tethered boot of Skeuse on an iPhone 6s (N71AP, experimental) the old way, without turdusra1n:
# gaster (checkm8) -> patched 10.2.1 iBSS -> patched iBEC (boot args) -> n71ap DeviceTree -> Skeuse kernel -> bootx.
# No live SEP (like tools/boot_skeuse_se.sh). For phones where `turdusra1n -g` / `-T` hang after "Checkmate?".
#
#   tools/boot_skeuse_6s.sh keys    # phone in DFU: decrypt the iBSS/iBEC KBAGs with the phone's GID key (once)
#   tools/boot_skeuse_6s.sh make    # no phone: decrypt, patch (iBoot64Patcher) and pack iBSS/iBEC (once)
#   tools/boot_skeuse_6s.sh boot    # phone in DFU: tethered verbose boot (every power-off)
#
# Inputs in work/boot_6s/ (BOOT=...): iBSS.n71.RELEASE.im4p, iBEC.n71.RELEASE.im4p, DeviceTree.n71ap.im4p from
# iPhone_4.7_10.2.1_14D27_Restore.ipsw; kernelcache.skeuse.n71 (krnl IM4P from the Skeuse 6s IPSW); IM4M9 (any A9
# IM4M: Legacy iOS Kit's resources/sshrd/IM4M9; gaster's pwned ROM and the patched iBoots skip the signature).
# Tools (TOOLS=...): gaster, img4, iBoot64Patcher, irecovery, e.g. Legacy iOS Kit's bin/macos.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BOOT="${BOOT:-$ROOT/work/boot_6s}"
TOOLS="${TOOLS:?set TOOLS to a folder with gaster, img4, iBoot64Patcher and irecovery}"
BOOTARGS="${BOOTARGS:-rd=disk0s1s1 debug=0x14e wdt=-1 amfi_get_out_of_my_way=1 cs_enforcement_disable=1 -v}"
cd "$BOOT"

dfu_check() {
    local q
    q="$("$TOOLS/irecovery" -q 2>&1 || true)"
    echo "$q" | grep -E "^(MODE|MODEL|CPID|BDID):" || true
    echo "$q" | grep -q "MODE: DFU" || { echo "The phone is not in DFU mode. Put it in DFU and run this again."; exit 1; }
    echo "$q" | grep -qi "MODEL: n71ap" || { echo "This is not an iPhone 6s N71AP; refusing."; exit 1; }
}

kbag() {  # PRODUCTION IV+Key of an IM4P, 96 hex chars
    python3 - "$1" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
# IM4P KBAG: SEQUENCE { SEQUENCE { INTEGER 1, OCTET STRING (16) IV, OCTET STRING (32) KEY }, ... }; type 1 = PRODUCTION
i = d.find(b"\x02\x01\x01\x04\x10")
if i < 0: sys.exit("no PRODUCTION keybag in " + sys.argv[1])
iv = d[i + 5:i + 21]
assert d[i + 21:i + 23] == b"\x04\x20", "unexpected keybag layout"
print((iv + d[i + 23:i + 55]).hex())
PY
}

case "${1:-}" in
keys)
    dfu_check
    "$TOOLS/gaster" pwn
    : > keys.txt
    for c in iBSS iBEC; do
        k="$(kbag "$c.n71.RELEASE.im4p")"
        out="$("$TOOLS/gaster" decrypt_kbag "$k" 2>&1)"
        echo "$out"
        iv="$(echo "$out" | grep -oiE 'iv:? *[0-9a-f]{32}' | grep -oiE '[0-9a-f]{32}$' | head -1)"
        key="$(echo "$out" | grep -oiE 'key:? *[0-9a-f]{64}' | grep -oiE '[0-9a-f]{64}$' | head -1)"
        [ -n "$iv" ] && [ -n "$key" ] || { echo "Could not read the $c key from gaster's output (saved above)."; exit 1; }
        echo "$c $iv$key" >> keys.txt
    done
    echo "Keys saved to $BOOT/keys.txt. Reset the phone into DFU before 'boot'."
    ;;
make)
    [ -s keys.txt ] || { echo "Run '$0 keys' first."; exit 1; }
    for c in iBSS iBEC; do
        lc="$(echo "$c" | tr '[:upper:]' '[:lower:]')"
        ivkey="$(awk -v c="$c" '$1 == c {print $2}' keys.txt)"
        "$TOOLS/img4" -i "$c.n71.RELEASE.im4p" -o "$c.dec" -k "$ivkey"
        strings "$c.dec" | grep -q "iBoot-3406" || { echo "$c did not decrypt to iBoot (wrong key?)"; exit 1; }
        if [ "$c" = iBEC ]; then
            "$TOOLS/iBoot64Patcher" "$c.dec" "$c.patched" -b "$BOOTARGS"
        else
            "$TOOLS/iBoot64Patcher" "$c.dec" "$c.patched"
        fi
        "$TOOLS/img4" -i "$c.patched" -o "$c.n71.img4" -M IM4M9 -T "$lc" -A
    done
    [ -f DeviceTree.n71ap.img4 ] || "$TOOLS/img4" -i DeviceTree.n71ap.im4p -o DeviceTree.n71ap.img4 -M IM4M9 -T rdtr
    [ -f kernelcache.skeuse.n71.img4 ] || "$TOOLS/img4" -i kernelcache.skeuse.n71 -o kernelcache.skeuse.n71.img4 -M IM4M9 -T rkrn
    ls -l iBSS.n71.img4 iBEC.n71.img4 DeviceTree.n71ap.img4 kernelcache.skeuse.n71.img4
    echo "boot args: $BOOTARGS"
    ;;
boot)
    for f in iBSS.n71.img4 iBEC.n71.img4 DeviceTree.n71ap.img4 kernelcache.skeuse.n71.img4; do
        [ -f "$f" ] || { echo "missing $BOOT/$f: run '$0 make' first"; exit 1; }
    done
    echo "=== Skeuse tethered boot (iPhone 6s n71ap, gaster + irecovery, no live SEP) ==="
    dfu_check
    "$TOOLS/gaster" pwn
    "$TOOLS/gaster" reset
    echo "[1/4] iBSS"
    "$TOOLS/irecovery" -f iBSS.n71.img4
    sleep 3
    echo "[2/4] iBEC ($BOOTARGS)"
    "$TOOLS/irecovery" -f iBEC.n71.img4
    echo "Waiting for iBEC (Recovery mode). If nothing happens in 10 seconds, unplug and replug the Lightning cable."
    for i in $(seq 1 90); do
        "$TOOLS/irecovery" -q 2>/dev/null | grep -q "MODE: Recovery" && break
        sleep 1
        [ "$i" = 90 ] && { echo "iBEC did not come up."; exit 1; }
    done
    sleep 2
    echo "[3/4] DeviceTree"
    "$TOOLS/irecovery" -f DeviceTree.n71ap.img4
    "$TOOLS/irecovery" -c devicetree
    echo "[4/4] Kernel, bootx"
    "$TOOLS/irecovery" -f kernelcache.skeuse.n71.img4
    "$TOOLS/irecovery" -c bootx
    echo "=== bootx sent. Watch the phone for verbose boot. ==="
    ;;
*)
    sed -n '/^# Tethered boot/,/^set -euo/p' "$0" | sed '$d'
    exit 1
    ;;
esac
