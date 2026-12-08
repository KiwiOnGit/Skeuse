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

# Single-command reproducible kernel builder for Project SkeuSE (iPhone SE n69ap/n69uap).
# Usage:
set -euo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
BOOT="$REPO/work/se_boot"
PYIMG4_PY="$REPO/tools/venv/bin/python"
[ -x "$PYIMG4_PY" ] || PYIMG4_PY="python3"

VARIANT="${1:-p29_r10_aop_a64_aes}"
shift || true

ENABLE_GROUPS=""
DO_ARM64UL=0
FENCE_MS=""
FENCE_QUIET=""
DO_VSYNC=0
DO_HALT=1
DO_CAM=0
DO_CYDIA=0
DO_TOUCH=0
while [ $# -gt 0 ]; do
    case "$1" in
        --full)
            DO_ARM64UL=1
            ENABLE_GROUPS="${ENABLE_GROUPS:+${ENABLE_GROUPS},}aes_0x835,aes_bb8,aks_wrap,iosurf_accel,hw_jpeg,iomfb_gamma"
            FENCE_MS="2"
            FENCE_QUIET=quiet
            DO_CAM=1
            DO_CYDIA=1
            DO_TOUCH=1
            ;;
        --cam)
            DO_CAM=1
            ;;
        --cydia)
            DO_CYDIA=1
            ;;
        --touch)
            DO_TOUCH=1
            ;;
        --aes)
            ENABLE_GROUPS="${ENABLE_GROUPS:+${ENABLE_GROUPS},}aes_0x835,aes_bb8,aks_wrap"
            ;;
        --arm64ul)
            DO_ARM64UL=1
            ;;
        --fence-ms)
            shift
            FENCE_MS="$1"
            ;;
        --fence-quiet)
            FENCE_QUIET=quiet
            ;;
        --vsync)
            DO_VSYNC=1
            ;;
        --halt-hang)
            DO_HALT=0
            ;;
        --extra-enable)
            shift
            ENABLE_GROUPS="${ENABLE_GROUPS:+${ENABLE_GROUPS},}$1"
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 2
            ;;
    esac
    shift
done

BASE_RAW=""
FROM_STAGE=""
if [ -f "$BOOT/raw/p27.raw" ]; then
    BASE_RAW="$BOOT/raw/p27.raw"
    FROM_STAGE="p27"
elif [ -f "$BOOT/raw/kc.p25.raw" ]; then
    BASE_RAW="$BOOT/raw/kc.p25.raw"
    FROM_STAGE="p25"
else
    STOCK_KC="$BOOT/raw/kernelcache.n69.10.2.1.raw"
    [ -f "$STOCK_KC" ] || { echo "Missing $BOOT/raw/p27.raw (and $STOCK_KC)"; exit 1; }
    BASE_RAW="$BOOT/raw/kc.p25.raw"
    FROM_STAGE="p25"
    echo "[0/3] Running patch_kernelcache_se.py on stock kernel..."
    python3 "$REPO/tools/patch_kernelcache_se.py" "$STOCK_KC" "$BASE_RAW"
fi

[ -f "$BOOT/IM4M" ] || { echo "Missing $BOOT/IM4M"; exit 1; }
[ -f "$BOOT/extra.n69.bin" ] || { echo "Missing $BOOT/extra.n69.bin (49 KB KPP)"; exit 1; }

OUT_RAW="$BOOT/raw/${VARIANT}.raw"
OUT_IMG4="$BOOT/kernelcache.skeuse.n69.${VARIANT}.img4"

echo "[1/3] Applying patch_kernelcache_p28.py (--from $FROM_STAGE) -> $(basename "$OUT_RAW")"
P28_ARGS=(--from "$FROM_STAGE")
if [ -n "$ENABLE_GROUPS" ]; then
    P28_ARGS+=(--enable "$ENABLE_GROUPS")
fi
python3 "$REPO/tools/patch_kernelcache_p28.py" "$BASE_RAW" "$OUT_RAW" "${P28_ARGS[@]}"

if [ "$DO_ARM64UL" -eq 1 ]; then
    echo "[2/3] Applying patch_kernelcache_arm64ul.py (dual 32/64-bit userland)..."
    TMP_RAW="${OUT_RAW}.a64"
    python3 "$REPO/tools/patch_kernelcache_arm64ul.py" "$OUT_RAW" "$TMP_RAW"
    mv "$TMP_RAW" "$OUT_RAW"
else
    echo "[2/3] Skipping arm64ul (pass --arm64ul to enable)"
fi

if [ -n "$FENCE_MS" ]; then
    echo "[2b/3] Applying patch_kernelcache_fence.py (IOFence timeout ${FENCE_MS} ms)..."
    python3 "$REPO/tools/patch_kernelcache_fence.py" "$OUT_RAW" "${OUT_RAW}.fence" "$FENCE_MS" $FENCE_QUIET
    mv "${OUT_RAW}.fence" "$OUT_RAW"
fi

if [ "$DO_HALT" = 1 ]; then
    echo "[2c/3] Applying patch_kernelcache_halt.py (halt/restart power off, panic restart stock)..."
    python3 "$REPO/tools/patch_kernelcache_halt.py" "$OUT_RAW" "${OUT_RAW}.halt"
    mv "${OUT_RAW}.halt" "$OUT_RAW"
fi
if [ "$DO_VSYNC" = 1 ]; then
    echo "[2c/3] Applying patch_kernelcache_vsync.py (vsync notify on every vblank)..."
    python3 "$REPO/tools/patch_kernelcache_vsync.py" "$OUT_RAW" "${OUT_RAW}.vsync"
    mv "${OUT_RAW}.vsync" "$OUT_RAW"
fi
if [ "$DO_CAM" = 1 ]; then
    echo "[2d/3] Applying patch_kernelcache_p29.py (Camera IOSurfaceAccelerator sel=4 + sel=0)..."
    python3 "$REPO/tools/patch_kernelcache_p29.py" "$OUT_RAW" "${OUT_RAW}.p29"
    mv "${OUT_RAW}.p29" "$OUT_RAW"
fi
if [ "$DO_CYDIA" = 1 ]; then
    echo "[2e/3] Applying patch_kernelcache_p30.py (Cydia AMFI/Sandbox exec)..."
    python3 "$REPO/tools/patch_kernelcache_p30.py" "$OUT_RAW" "${OUT_RAW}.p30"
    mv "${OUT_RAW}.p30" "$OUT_RAW"
fi
if [ "$DO_TOUCH" = 1 ]; then
    echo "[2f/3] Applying patch_kernelcache_p31_touch.py (Multitouch DisablePowerForUILock)..."
    python3 "$REPO/tools/patch_kernelcache_p31_touch.py" "$OUT_RAW" "${OUT_RAW}.p31"
    mv "${OUT_RAW}.p31" "$OUT_RAW"
fi

echo "[3/3] Packing LZSS + 49 KB KPP + IM4M -> $(basename "$OUT_IMG4")"
TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT
EXTRA_SZ=$(stat -f%z "$BOOT/extra.n69.bin")
RAW_SZ=$(stat -f%z "$OUT_RAW")
BODY_SZ=$((RAW_SZ - EXTRA_SZ))
head -c "$BODY_SZ" "$OUT_RAW" > "$TMPDIR/body.raw"
"$PYIMG4_PY" -m pyimg4 im4p create -i "$TMPDIR/body.raw" -o "$TMPDIR/kc.im4p" \
    -f rkrn -d KernelCacheBuilder-1162.30.1 --lzss --extra "$BOOT/extra.n69.bin"
"$PYIMG4_PY" -m pyimg4 img4 create -p "$TMPDIR/kc.im4p" -m "$BOOT/IM4M" -o "$OUT_IMG4"
ls -lh "$OUT_IMG4"
echo "Done! Boot from DFU with: tools/boot_skeuse_se.sh $VARIANT"
