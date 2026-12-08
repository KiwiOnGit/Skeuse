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

# Project SkeuSE — Non-Destructive One-Time A9 Blackbird SEP Block Capture Wrapper
# Target: iPhone SE (1st gen, iPhone8,4, N69AP, Apple A9 S8003, CPID: 0x8003)

set -euo pipefail

# ---------------------------------------------------------------------------
# 1. Hard safety guard: refuse ANY destructive / restore-engine argument
# ---------------------------------------------------------------------------
for arg in "$@"; do
    arg_lc="$(printf '%s' "$arg" | tr '[:upper:]' '[:lower:]')"
    case "$arg_lc" in
        *restore*|*idevicerestore*|*turdus_merula*|*futurerestore*|*erase*|*wipe*|*flash*|*downgrade*|*repartition*|-r|-w|--restore|--erase|--wipe|--flash|--downgrade)
            echo "SAFETY BLOCK: Refusing potentially destructive argument: '$arg'" >&2
            echo "This script ONLY performs read-only SEP block capture (--get-shcblock / --get-pteblock)." >&2
            echo "NEVER run turdus_merula restore / idevicerestore on SkeuSE NAND!" >&2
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
    echo "ERROR: Cannot locate Project SkeuSE repo root from $SCRIPT_DIR" >&2
    exit 1
fi

IPSW="$ROOT/ipsw/iPhoneSE_10.2.1_14D27_Restore.ipsw"
SEP_ZIP_MEMBER="Firmware/all_flash/all_flash.n69ap.production/sep-firmware.n69.RELEASE.im4p"
SEP_EXPECTED_SIZE=4952207
SEP_EXPECTED_SHA256="f25dfd18e56842968b8bcfdfe514f8b3f9feec1b9de3d0c07ea7a4b628bcbde4"

BOOT_DIR="$ROOT/work/se_boot"
SEP_OUT="$BOOT_DIR/sep-firmware.n69.RELEASE.im4p"
BLOCKS_DIR="$BOOT_DIR/sep_blocks"
SHC_OUT="$BLOCKS_DIR/shcblock.n69.bin"
PTE_OUT="$BLOCKS_DIR/pteblock.n69.bin"

TURDUSRA1N="${TURDUSRA1N:-$ROOT/work/se_tools/turdus_merula/turdusra1n}"
IRECOVERY="$ROOT/work/se_tools/SSHRD_Script/Darwin/irecovery"

MODE="all"
DRY_RUN=0
SKIP_BACKUP_CHECK=0

while [ $# -gt 0 ]; do
    case "$1" in
        --extract-only)
            MODE="extract"
            ;;
        --shcblock)
            MODE="shcblock"
            ;;
        --pteblock)
            MODE="pteblock"
            ;;
        --all)
            MODE="all"
            ;;
        --dry-run)
            DRY_RUN=1
            ;;
        --skip-backup-check)
            SKIP_BACKUP_CHECK=1
            ;;
        -h|--help)
            sed -n '2,28p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 2
            ;;
    esac
    shift
done

# ---------------------------------------------------------------------------
# 2. Hard-refuse any restore engine binary (by basename AND resolved symlink)
# ---------------------------------------------------------------------------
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
                echo "NEVER invoke idevicerestore / turdus_merula restore on SkeuSE NAND!" >&2
                exit 99
                ;;
        esac
    done
}

validate_turdusra1n() {
    reject_if_restore_binary "TURDUSRA1N" "$TURDUSRA1N"
    if [ -e "$ROOT/work/se_tools/turdus_merula/idevicerestore" ]; then
        echo "[WARN] idevicerestore detected in work/se_tools/turdus_merula/ — remove it to prevent accidental NAND wipe." >&2
    fi
    if [ ! -x "$TURDUSRA1N" ]; then
        echo "ERROR: Missing executable turdusra1n binary at:" >&2
        echo "  $TURDUSRA1N" >&2
        echo "" >&2
        echo "Stage the macOS turdusra1n binary from sep.lol into:" >&2
        echo "  $ROOT/work/se_tools/turdus_merula/turdusra1n" >&2
        echo "(Or pass TURDUSRA1N=/path/to/turdusra1n; NEVER stage/invoke idevicerestore.)" >&2
        exit 1
    fi
}

# ---------------------------------------------------------------------------
# 3. Verify Mac-side NAND backups exist before any DFU operation
# ---------------------------------------------------------------------------
check_nand_backup() {
    if [ "$SKIP_BACKUP_CHECK" -eq 1 ]; then
        echo "[WARN] Skipping Mac-side NAND backup check (--skip-backup-check)."
        return 0
    fi
    local root_bak="$ROOT/work/flash/phone_root.tar"
    local root_alt="$ROOT/work/flash/root.tar"
    local data_bak="$ROOT/work/flash/data.tar"
    if [ ! -s "$root_bak" ] && [ ! -s "$root_alt" ]; then
        echo "ERROR: No Mac-side rootfs backup found at $root_bak or $root_alt." >&2
        echo "Verify your NAND backup before any DFU operation (or pass --skip-backup-check)." >&2
        exit 1
    fi
    echo "[OK] Mac-side NAND backup verified:"
    [ -s "$root_bak" ] && ls -lh "$root_bak"
    [ -s "$root_alt" ] && ls -lh "$root_alt"
    [ -s "$data_bak" ] && ls -lh "$data_bak"
}

# ---------------------------------------------------------------------------
# 4. Extract & verify sep-firmware.n69.RELEASE.im4p from local 10.2.1 IPSW
# ---------------------------------------------------------------------------
extract_and_verify_sep() {
    echo "=== [Stage 0] Verifying local iOS 10.2.1 N69AP SEP firmware ==="
    if [ ! -f "$IPSW" ]; then
        echo "ERROR: Missing local iOS 10.2.1 IPSW: $IPSW" >&2
        exit 1
    fi

    local need_extract=1
    if [ -f "$SEP_OUT" ]; then
        local cur_sz cur_sha
        cur_sz="$(stat -f%z "$SEP_OUT")"
        cur_sha="$(shasum -a 256 "$SEP_OUT" | awk '{print $1}')"
        if [ "$cur_sz" = "$SEP_EXPECTED_SIZE" ] && [ "$cur_sha" = "$SEP_EXPECTED_SHA256" ]; then
            echo "[OK] Already extracted and verified: $SEP_OUT ($cur_sz bytes)"
            need_extract=0
        else
            echo "[WARN] Existing $SEP_OUT failed verification (size=$cur_sz sha256=$cur_sha); re-extracting."
        fi
    fi

    if [ "$need_extract" -eq 1 ]; then
        if [ "$DRY_RUN" -eq 1 ]; then
            echo "[DRY-RUN] Would extract '$SEP_ZIP_MEMBER' from '$IPSW' -> '$SEP_OUT'"
            return 0
        fi
        mkdir -p "$BOOT_DIR"
        local tmp_sep="${SEP_OUT}.tmp.$$"
        unzip -p "$IPSW" "$SEP_ZIP_MEMBER" > "$tmp_sep"
        local got_sz got_sha
        got_sz="$(stat -f%z "$tmp_sep")"
        got_sha="$(shasum -a 256 "$tmp_sep" | awk '{print $1}')"
        if [ "$got_sz" != "$SEP_EXPECTED_SIZE" ] || [ "$got_sha" != "$SEP_EXPECTED_SHA256" ]; then
            rm -f "$tmp_sep"
            echo "ERROR: Extracted SEP firmware mismatch!" >&2
            echo "  expected: size=$SEP_EXPECTED_SIZE sha256=$SEP_EXPECTED_SHA256" >&2
            echo "  got:      size=$got_sz sha256=$got_sha" >&2
            exit 1
        fi
        mv "$tmp_sep" "$SEP_OUT"
        echo "[OK] Extracted & verified $SEP_OUT ($got_sz bytes, SHA-256 matched, no KBAG needed on A9)."
    fi
}

# ---------------------------------------------------------------------------
# 5. DFU pre-check via irecovery (confirm N69AP / S8003 in DFU)
# ---------------------------------------------------------------------------
check_dfu_n69() {
    if [ "$DRY_RUN" -eq 1 ]; then
        echo "[DRY-RUN] Would verify DFU device (CPID: 0x8003, MODE: DFU) via $IRECOVERY -q"
        return 0
    fi
    if [ -x "$IRECOVERY" ]; then
        local info
        if ! info="$("$IRECOVERY" -q 2>&1)"; then
            echo "ERROR: No device detected in DFU mode via irecovery." >&2
            echo "Put iPhone SE into DFU mode (USB-A-to-Lightning cable recommended) and retry." >&2
            exit 1
        fi
        echo "$info" | grep -E "PRODUCT|MODEL|MODE|CPID" || true
        if ! echo "$info" | grep -qi "MODE: DFU"; then
            echo "ERROR: Device is not in DFU mode." >&2
            exit 1
        fi
        if ! echo "$info" | grep -qi "CPID: 0x8003"; then
            echo "ERROR: Expected Apple A9 S8003 (CPID: 0x8003, N69AP). Refusing to proceed on wrong device." >&2
            exit 1
        fi
    else
        echo "[WARN] irecovery not found at $IRECOVERY; skipping DFU CPID pre-check."
    fi
}

# ---------------------------------------------------------------------------
# 6. DFU Entry #1: Capture shcblock (fwload race)
#    turdusra1n -g (flags from its --help; output file names unverified, newest file is picked up).
# ---------------------------------------------------------------------------
capture_shcblock() {
    echo ""
    echo "=== [Stage 1/2] One-Time A9 Blackbird shcblock Capture (DFU Entry #1) ==="
    echo "  Target IPSW: $IPSW"
    echo "  Output dir:  $BLOCKS_DIR"
    echo "  NOTE: May require 1-3 DFU retries if the A9 fwload race misses. Zero NAND writes."
    mkdir -p "$BLOCKS_DIR/block" "$BLOCKS_DIR/image4"

    if [ "$DRY_RUN" -eq 1 ]; then
        echo "[DRY-RUN] (cd \"$BLOCKS_DIR\" && \"$TURDUSRA1N\" -g)"
        echo "[DRY-RUN] Save resulting shcblock file to: $SHC_OUT"
        return 0
    fi

    read -r -p "Put iPhone SE (N69AP) into DFU mode (USB-A cable recommended), then press Enter..."
    check_dfu_n69

    (
        cd "$BLOCKS_DIR"
        "$TURDUSRA1N" -g
    )

    if [ ! -s "$SHC_OUT" ]; then
        local found
        found="$(ls -t "$BLOCKS_DIR"/*shcblock* 2>/dev/null | head -n 1 || true)"
        if [ -n "$found" ] && [ -s "$found" ] && [ "$found" != "$SHC_OUT" ]; then
            cp -p "$found" "$SHC_OUT"
            echo "[OK] Copied captured shcblock ($found) -> $SHC_OUT"
        else
            echo "WARN: turdusra1n exited 0, but $SHC_OUT was not found automatically." >&2
            echo "      Check $BLOCKS_DIR (or current directory) and copy the captured shcblock to:" >&2
            echo "      $SHC_OUT" >&2
            exit 1
        fi
    fi
    ls -lh "$SHC_OUT"
}

# ---------------------------------------------------------------------------
# 7. DFU Entry #2: Capture pteblock (boot_tz0 race)
#    turdusra1n -g -i sep.img4 -C shcblock (flags from its --help; output file names unverified).
# ---------------------------------------------------------------------------
capture_pteblock() {
    echo ""
    echo "=== [Stage 2/2] One-Time A9 Blackbird pteblock Capture (DFU Entry #2) ==="
    if [ "$DRY_RUN" -eq 0 ] && [ ! -s "$SHC_OUT" ]; then
        echo "ERROR: Missing $SHC_OUT. Run --shcblock first." >&2
        exit 1
    fi
    echo "  Input shcblock: $SHC_OUT"
    echo "  Output dir:     $BLOCKS_DIR"
    echo "  NOTE: Force-reboot into DFU (Power + Home) before continuing. Zero NAND writes."
    mkdir -p "$BLOCKS_DIR/block" "$BLOCKS_DIR/image4"

    if [ "$DRY_RUN" -eq 1 ]; then
        echo "[DRY-RUN] (cd \"$BLOCKS_DIR\" && \"$TURDUSRA1N\" -g -i sep.img4 -C \"$SHC_OUT\")"
        echo "[DRY-RUN] Save resulting pteblock file to: $PTE_OUT"
        return 0
    fi

    read -r -p "Force-reboot iPhone SE into DFU mode for Entry #2, then press Enter..."
    check_dfu_n69

    local pyimg4="$ROOT/tools/venv/bin/python"; [ -x "$pyimg4" ] || pyimg4=python3
    "$pyimg4" -m pyimg4 im4p extract -i "$SEP_OUT" -o "$BLOCKS_DIR/sep.raw" >/dev/null 2>&1 || true
    "$pyimg4" -m pyimg4 img4 create -p "$SEP_OUT" -m "$BOOT_DIR/IM4M" -o "$BLOCKS_DIR/sep.img4"
    (
        cd "$BLOCKS_DIR"
        "$TURDUSRA1N" -g -i sep.img4 -C "$SHC_OUT"
    )

    if [ ! -s "$PTE_OUT" ]; then
        local found
        found="$(ls -t "$BLOCKS_DIR"/*pteblock* 2>/dev/null | head -n 1 || true)"
        if [ -n "$found" ] && [ -s "$found" ] && [ "$found" != "$PTE_OUT" ]; then
            cp -p "$found" "$PTE_OUT"
            echo "[OK] Copied captured pteblock ($found) -> $PTE_OUT"
        else
            echo "WARN: turdusra1n exited 0, but $PTE_OUT was not found automatically." >&2
            echo "      Check $BLOCKS_DIR (or current directory) and copy the captured pteblock to:" >&2
            echo "      $PTE_OUT" >&2
            exit 1
        fi
    fi
    ls -lh "$PTE_OUT"
}

# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
case "$MODE" in
    extract)
        extract_and_verify_sep
        ;;
    shcblock)
        check_nand_backup
        extract_and_verify_sep
        validate_turdusra1n
        capture_shcblock
        ;;
    pteblock)
        check_nand_backup
        validate_turdusra1n
        capture_pteblock
        ;;
    all)
        check_nand_backup
        extract_and_verify_sep
        validate_turdusra1n
        capture_shcblock
        capture_pteblock
        echo ""
        echo "=== Block capture complete! ==="
        echo "  SEP firmware: $SEP_OUT"
        echo "  shcblock:     $SHC_OUT"
        echo "  pteblock:     $PTE_OUT"
        echo "Next: build a --live-sep kernel and boot with deploy/sep/boot_skeuse_se_sep.sh <variant>"
        ;;
esac
