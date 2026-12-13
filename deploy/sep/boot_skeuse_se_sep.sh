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

# Project Skeuse — Tethered Boot Wrapper with Live iOS 10.2.1 SEP (PongoOS + Blackbird)
# Target: iPhone SE (1st gen, iPhone8,4, N69AP, Apple A9 S8003, CPID: 0x8003)

set -euo pipefail

# ---------------------------------------------------------------------------
# 1. Hard safety guard: refuse ANY destructive / restore-engine argument
# ---------------------------------------------------------------------------
SKIP_NEXT_GUARD=0
for arg in "$@"; do
    if [ "$SKIP_NEXT_GUARD" -eq 1 ]; then
        SKIP_NEXT_GUARD=0
        continue
    fi
    if [ "$arg" = "--boot-args" ]; then
        SKIP_NEXT_GUARD=1
        continue
    fi
    arg_lc="$(printf '%s' "$arg" | tr '[:upper:]' '[:lower:]')"
    case "$arg_lc" in
        *restore*|*idevicerestore*|*turdus_merula*|*futurerestore*|*erase*|*wipe*|*flash*|*downgrade*|*repartition*|-r|-w|--restore|--erase|--wipe|--flash|--downgrade)
            echo "SAFETY BLOCK: Refusing potentially destructive argument: '$arg'" >&2
            echo "This script performs tethered RAM-only PongoOS/Blackbird boot (zero NAND writes)." >&2
            echo "NEVER run turdus_merula restore / idevicerestore on Skeuse NAND!" >&2
            exit 99
            ;;
    esac
done

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
if [ -d "$SCRIPT_DIR/../../work/se_boot" ] || [ -d "$SCRIPT_DIR/../../ipsw" ]; then
    ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
elif [ -d "$SCRIPT_DIR/../work/se_boot" ] || [ -d "$SCRIPT_DIR/../ipsw" ]; then
    ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
else
    echo "ERROR: Cannot locate Project Skeuse repo root from $SCRIPT_DIR" >&2
    exit 1
fi

BOOT="$ROOT/work/se_boot"
IRECOVERY="$ROOT/work/se_tools/SSHRD_Script/Darwin/irecovery"
TM_DIR="${TM_DIR:-$(ls -d "$HOME"/Downloads/turdus_m3rula_*/ 2>/dev/null | head -1)}"   # needs ./bin/turdusra1n, block/, image4/
TURDUSRA1N="${TURDUSRA1N:-${TM_DIR:+${TM_DIR%/}/bin/}turdusra1n}"
[ -n "$TM_DIR" ] || TURDUSRA1N="$ROOT/work/se_tools/turdus_merula/turdusra1n"
PONGOTERM="${PONGOTERM:-$ROOT/work/se_tools/turdus_merula/pongoterm}"

SEP_IM4P="$BOOT/sep-firmware.n69.RELEASE.im4p"
SEP_EXPECTED_SIZE=4952207
SEP_EXPECTED_SHA256="f25dfd18e56842968b8bcfdfe514f8b3f9feec1b9de3d0c07ea7a4b628bcbde4"

SHCBLOCK="$BOOT/sep_blocks/shcblock.n69.bin"
PTEBLOCK="$BOOT/sep_blocks/${ECID:?set ECID}-iPhone8,4-current-pteblock2.bin"  # post-restore, reusable
DEVICETREE="${DEVICETREE:-$BOOT/DeviceTree.n69ap.img4}"

VARIANT=""
BOOT_ARGS="rd=disk0s1s1 -v"
DRY_RUN=0
PROBE=0
ALLOW_NON_LIVESEP=0

while [ $# -gt 0 ]; do
    case "$1" in
        --boot-args)
            shift
            [ $# -gt 0 ] || { echo "ERROR: --boot-args requires a value" >&2; exit 2; }
            BOOT_ARGS="$1"
            ;;
        --dry-run)
            DRY_RUN=1
            ;;
        --allow-non-livesep-kc)
            ALLOW_NON_LIVESEP=1
            ;;
        -h|--help)
            sed -n '2,27p' "$0"
            exit 0
            ;;
        --probe) PROBE=1 ;;
        -*)
            echo "Unknown option: $1" >&2
            exit 2
            ;;
        *)
            if [ -z "$VARIANT" ]; then
                VARIANT="$1"
            else
                echo "Unexpected positional argument: $1" >&2
                exit 2
            fi
            ;;
    esac
    shift
done

if [ -z "$VARIANT" ]; then
    echo "Usage: $(basename "$0") <kernel_variant> [--boot-args \"rd=disk0s1s1 -v\"] [--dry-run]" >&2
    echo "Example: $(basename "$0") p29_r21_livesep" >&2
    exit 2
fi

KC="$BOOT/kernelcache.skeuse.n69.${VARIANT}.img4"
KC_RAW="$BOOT/raw/${VARIANT}.raw"

# ---------------------------------------------------------------------------
# 2. Pre-flight checks on all binaries and boot artifacts
# ---------------------------------------------------------------------------
echo "=== Project Skeuse Tethered Boot + Live iOS 10.2.1 SEP (N69AP / S8003) ==="

reject_if_restore_binary() {
    local label="$1"
    local path="$2"
    local base real_path real_base
    base="$(basename "$path" | tr '[:upper:]' '[:lower:]')"
    real_path="$path"
    if [ -e "$path" ]; then
        real_path="$(python3 -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$path")"
    fi
    real_base="$(basename "$real_path" | tr '[:upper:]' '[:lower:]')"
    for candidate in "$base" "$real_base"; do
        case "$candidate" in
            *idevicerestore*|*turdus_merula*|*futurerestore*|*restore*)
                echo "SAFETY BLOCK: $label points to restore engine '$path' (resolved: '$real_path')!" >&2
                echo "NEVER invoke idevicerestore / turdus_merula restore on Skeuse NAND!" >&2
                exit 99
                ;;
        esac
    done
}

# 2a. Verify TURDUSRA1N and PONGOTERM are NOT restore tools (even via symlink)
reject_if_restore_binary "TURDUSRA1N" "$TURDUSRA1N"
reject_if_restore_binary "PONGOTERM" "$PONGOTERM"

if [ -e "$ROOT/work/se_tools/turdus_merula/idevicerestore" ]; then
    echo "[WARN] idevicerestore detected in work/se_tools/turdus_merula/ — remove it to prevent accidental NAND wipe." >&2
fi

if [ ! -x "$TURDUSRA1N" ]; then
    echo "ERROR: Missing turdusra1n binary at: $TURDUSRA1N" >&2
    echo "Stage macOS turdusra1n from sep.lol into $ROOT/work/se_tools/turdus_merula/." >&2
    exit 1
fi

if [ ! -x "$PONGOTERM" ]; then
    echo "ERROR: Missing PongoOS USB loader (pongoterm) at: $PONGOTERM" >&2
    echo "Stage pongoterm (or set PONGOTERM=/path/to/pongoterm) for PongoOS -> Skeuse XNU handoff." >&2
    exit 1
fi

# 2b. Verify local 10.2.1 SEP firmware (size + SHA-256)
if [ ! -f "$SEP_IM4P" ]; then
    echo "ERROR: Missing SEP firmware: $SEP_IM4P" >&2
    echo "Run: deploy/sep/capture_sep_blocks.sh --extract-only" >&2
    exit 1
fi
SEP_SZ="$(stat -f%z "$SEP_IM4P")"
SEP_SHA="$(shasum -a 256 "$SEP_IM4P" | awk '{print $1}')"
if [ "$SEP_SZ" != "$SEP_EXPECTED_SIZE" ] || [ "$SEP_SHA" != "$SEP_EXPECTED_SHA256" ]; then
    echo "ERROR: SEP firmware verification failed for $SEP_IM4P" >&2
    echo "  expected: size=$SEP_EXPECTED_SIZE sha256=$SEP_EXPECTED_SHA256" >&2
    echo "  got:      size=$SEP_SZ sha256=$SEP_SHA" >&2
    exit 1
fi
echo "[OK] SEP firmware:  $(basename "$SEP_IM4P") ($SEP_SZ B, SHA-256 verified)"

# 2c. Verify one-time captured A9 Blackbird blocks
for blk in "$SHCBLOCK" "$PTEBLOCK"; do
    if [ ! -s "$blk" ]; then
        echo "ERROR: Missing captured A9 Blackbird block: $blk" >&2
        echo "Run one-time capture first: deploy/sep/capture_sep_blocks.sh" >&2
        exit 1
    fi
done
echo "[OK] Blackbird blocks: $(basename "$SHCBLOCK"), $(basename "$PTEBLOCK")"

# 2d. Verify DeviceTree and kernelcache
[ -s "$DEVICETREE" ] || { echo "ERROR: Missing DeviceTree: $DEVICETREE" >&2; exit 1; }
[ -s "$KC" ]         || { echo "ERROR: Missing kernelcache: $KC" >&2; exit 1; }
echo "[OK] DeviceTree:    $(basename "$DEVICETREE")"
echo "[OK] Kernelcache:   $(basename "$KC")"
echo "[OK] Boot args:     $BOOT_ARGS"

# 2e. Guard against accidentally booting a p27-stubbed / aks_wrap kernelcache with live SEP.
#     Verifies AppleKeyStoreUserClient::externalMethod (0xfffffff006b03fac..0xfffffff006b03fb4)
#     in the companion raw kernel has stock 10.2.1 prologue (0xa9ba6ffc, 0xa90167fa, 0xa9025ff8).
if [ -f "$KC_RAW" ] && [ "$ALLOW_NON_LIVESEP" -eq 0 ]; then
    python3 - "$KC_RAW" <<'PYEOF'
import struct, sys
p = sys.argv[1]
b = open(p, "rb").read()
ncmds = struct.unpack_from("<I", b, 16)[0]
off, segs = 32, []
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0x19:
        name = b[off+8:off+24].rstrip(b"\0").decode()
        vm, vs, fo, fs = struct.unpack_from("<QQQQ", b, off+24)
        segs.append((name, vm, vs, fo))
    off += sz
def fo(va):
    for name, vm, vs, f in segs:
        if name != "__TEXT" and vm <= va < vm + vs:
            return f + va - vm
    raise ValueError(f"VA {va:#x} not mapped")
w0 = struct.unpack_from("<I", b, fo(0xfffffff006b03fac))[0]
w1 = struct.unpack_from("<I", b, fo(0xfffffff006b03fb0))[0]
w2 = struct.unpack_from("<I", b, fo(0xfffffff006b03fb4))[0]
stock = (0xa9ba6ffc, 0xa90167fa, 0xa9025ff8)
if (w1, w2) != stock[1:] or not (w0 == stock[0] or (w0 >> 26) == 5):
    print(f"ERROR: {p} does NOT have stock 10.2.1 AppleKeyStoreUserClient::externalMethod!", file=sys.stderr)
    print(f"  0xfffffff006b03fac..fb4 = ({w0:#010x}, {w1:#010x}, {w2:#010x})", file=sys.stderr)
    print(f"  expected stock (--live-sep): ({stock[0]:#010x}, {stock[1]:#010x}, {stock[2]:#010x})", file=sys.stderr)
    print("  Rebuild with: tools/build_kernel_se.sh <variant> --live-sep [--arm64ul ...]", file=sys.stderr)
    print("  (Or override with --allow-non-livesep-kc for debugging only.)", file=sys.stderr)
    sys.exit(1)
print("[OK] Kernel AKS check: stock 10.2.1 AppleKeyStoreUserClient::externalMethod verified (--live-sep).")
PYEOF
elif [ ! -f "$KC_RAW" ]; then
    echo "[WARN] Companion raw kernel $KC_RAW not found; skipping --live-sep AKS prologue verification."
fi

# ---------------------------------------------------------------------------
# 3. DFU device check (CPID 0x8003 / N69AP)
# ---------------------------------------------------------------------------
if [ "$DRY_RUN" -eq 0 ] && [ -x "$IRECOVERY" ]; then
    INFO="$("$IRECOVERY" -q 2>&1)" || {
        echo "ERROR: No device in DFU mode detected via irecovery." >&2
        exit 1
    }
    echo "$INFO" | grep -E "PRODUCT|MODEL|MODE|CPID" || true
    if ! echo "$INFO" | grep -qi "MODE: DFU"; then
        echo "ERROR: Device is not in DFU mode." >&2
        exit 1
    fi
    if ! echo "$INFO" | grep -qi "CPID: 0x8003"; then
        echo "ERROR: Expected Apple A9 S8003 (CPID: 0x8003, N69AP)." >&2
        exit 1
    fi
fi

# ---------------------------------------------------------------------------
# 4. Stage 1: DFU (checkm8) -> PongoOS + Blackbird + 10.2.1 sepOS in tz0
#    UNVERIFIED ON DEVICE: turdusra1n -T -X (SEPROM exploit only, leaves PongoOS up) -P pteblock -p sep.im4p, from its --help; untested here.
# ---------------------------------------------------------------------------
echo ""
echo "[1/2] Booting PongoOS + Blackbird (loading iOS 10.2.1 sepOS into tz0)..."
STAGE1_CMD=(
    "$TURDUSRA1N"
    -T
    -X
    -P "$PTEBLOCK"
)

if [ "$DRY_RUN" -eq 1 ]; then
    echo "[DRY-RUN] Stage 1 command:"
    printf '  %q' "${STAGE1_CMD[@]}"
    echo ""
else
    ( [ -z "$TM_DIR" ] || cd "$TM_DIR"; "${STAGE1_CMD[@]}" )
fi

# 5. Stage 2: PongoOS USB -> Skeuse DeviceTree + --live-sep kernelcache -> bootx
# UNVERIFIED ON DEVICE: Exact pongoterm/PongoOS USB upload syntax (`devicetree`,
echo ""
echo "[2/2] Handing off Skeuse DeviceTree + $(basename "$KC") over PongoOS USB..."
if [ "$DRY_RUN" -eq 1 ]; then
    echo "[DRY-RUN] Stage 2 PongoOS handoff via $PONGOTERM:"
    echo "  /send $DEVICETREE"
    echo "  devicetree"
    echo "  /send $KC"
    echo "  xargs $BOOT_ARGS"
    echo "  xfb"
    echo "  bootx"
    echo "=== [DRY-RUN] All pre-flight checks passed. No USB/DFU actions executed. ==="
    exit 0
fi

if [ "$PROBE" -eq 1 ]; then
    echo "[PROBE] PongoOS command list (nothing is sent):"
    printf 'help\n' | timeout 20 "$PONGOTERM" 2>&1 | head -80
    exit 0
fi
sleep 2
"$PONGOTERM" <<EOF
/send $DEVICETREE
devicetree
/send $KC
xargs $BOOT_ARGS
xfb
bootx
EOF

echo "=== bootx sent with live iOS 10.2.1 SEP! Watch the iPhone SE screen for verbose boot! ==="
