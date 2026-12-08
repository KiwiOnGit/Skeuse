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

# cellular2_build.sh — Cross-compile cellular2_ccbridge (armv7s iOS 6.0) and
# cellular2_probe (arm64 iOS 10.0, /usr/lib/dyld64) with -Wall -Wextra,
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
OUT_DIR="$REPO_ROOT/deploy/cellular2"
DSC_IOS6="$REPO_ROOT/work/mnt_ios6/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"
DSC_IOS10="$REPO_ROOT/work/mnt_ios10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"

mkdir -p "$OUT_DIR"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

cd "$SCRIPT_DIR"

# ---------------------------------------------------------------------------
# Helper: Verify undefined symbols against a dyld_shared_cache (32-bit or 64-bit)
# ---------------------------------------------------------------------------
verify_dsc() {
    local dsc_path="$1"
    local undef_file="$2"
    local label="$3"
    if [ ! -f "$dsc_path" ]; then
        echo "  WARNING: DSC not found at $dsc_path (skipping $label check)"
        return 0
    fi
    python3 - "$dsc_path" "$undef_file" "$label" <<'PY'
import struct, sys

dsc_path, undef_path, label = sys.argv[1], sys.argv[2], sys.argv[3]
want = [l.strip() for l in open(undef_path) if l.strip()]

with open(dsc_path, "rb") as f:
    hdr = f.read(128)
    mapping_off, mapping_cnt, img_off, img_cnt = struct.unpack_from("<IIII", hdr, 16)
    f.seek(mapping_off)
    mappings = [struct.unpack("<QQQII", f.read(32)) for _ in range(mapping_cnt)]

    def va_to_off(va):
        for addr, size, foff, _, _ in mappings:
            if addr <= va < addr + size:
                return foff + (va - addr)
        return None

    f.seek(img_off)
    images = [struct.unpack("<QQQII", f.read(32)) for _ in range(img_cnt)]

    target_prefixes = ("/usr/lib/libSystem.B.dylib", "/usr/lib/system/")
    found = {}

    def walk_trie(trie, node_off, prefix, out_set):
        p = node_off
        term = 0; shift = 0
        while True:
            b = trie[p]; p += 1
            term |= (b & 0x7f) << shift
            if not (b & 0x80): break
            shift += 7
        if term != 0:
            out_set.add(prefix)
            p += term
        child_cnt = trie[p]; p += 1
        for _ in range(child_cnt):
            end = trie.index(0, p)
            edge = trie[p:end].decode("ascii", errors="ignore")
            p = end + 1
            child_off = 0; shift = 0
            while True:
                b = trie[p]; p += 1
                child_off |= (b & 0x7f) << shift
                if not (b & 0x80): break
                shift += 7
            walk_trie(trie, child_off, prefix + edge, out_set)

    for addr, _, _, path_off, _ in images:
        f.seek(path_off)
        raw = f.read(256).split(b"\0", 1)[0].decode("ascii", errors="ignore")
        if not raw.startswith(target_prefixes):
            continue
        moff = va_to_off(addr)
        if moff is None:
            continue
        f.seek(moff)
        mh = f.read(32)
        magic = struct.unpack_from("<I", mh, 0)[0]
        if magic == 0xfeedfacf:
            _, _, _, _, ncmds, sizeofcmds, _, _ = struct.unpack("<IIIIIIII", mh)
            cmds = f.read(sizeofcmds)
        elif magic == 0xfeedface:
            _, _, _, _, ncmds, sizeofcmds, _ = struct.unpack("<IIIIIII", mh[:28])
            f.seek(moff + 28)
            cmds = f.read(sizeofcmds)
        else:
            continue
        off = 0
        export_off = export_size = 0
        for _ in range(ncmds):
            cmd, sz = struct.unpack_from("<II", cmds, off)
            if cmd in (0x22, 0x80000022):  # LC_DYLD_INFO(_ONLY)
                export_off, export_size = struct.unpack_from("<II", cmds, off + 40)
                break
            off += sz
        if export_off and export_size:
            f.seek(export_off)
            trie = f.read(export_size)
            syms = set()
            walk_trie(trie, 0, "", syms)
            for s in want:
                if s in syms and s not in found:
                    found[s] = raw

missing = [s for s in want if s not in found]
print(f"  [{label}] Verified {len(found)}/{len(want)} symbols in DSC libSystem/system/*")
if missing:
    print(f"  [{label}] MISSING SYMBOLS:", ", ".join(missing))
    sys.exit(1)
PY
}

# ===========================================================================
# 1. Build cellular2_ccbridge (armv7s-apple-ios6.0)
# ===========================================================================
echo "[1/4] Compiling cellular2_ccbridge (armv7s-apple-ios6.0)..."
V7_SRCS=(cellular2_pdp.c cellular2_ct_state.c cellular2_ccbridge.c)
V7_OBJS=()
for src in "${V7_SRCS[@]}"; do
    obj="$T/v7_${src%.c}.o"
    xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fblocks -fno-stack-protector -Wall -Wextra \
        -c "$src" -o "$obj" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
    V7_OBJS+=("$obj")
done

nm -u "${V7_OBJS[@]}" | sed 's/^ *//' | grep -v '^$' | grep -v ':$' | sort -u > "$T/v7_undef.txt"
python3 - "$T" "${V7_OBJS[@]}" <<'PY'
import subprocess, sys
T = sys.argv[1]
objs = sys.argv[2:]
syms = [l.strip() for l in open(T + "/v7_undef.txt") if l.strip()]
out = subprocess.check_output(["nm", "-g", "--defined-only"] + objs, text=True)
defined = {line.split()[-1] for line in out.splitlines() if len(line.split()) >= 3}
ext = sorted(set(s for s in syms if s not in defined))
open(T + "/v7_ext.txt", "w").write("\n".join(ext) + "\n")
sy = ext + ["dyld_stub_binder"]
open(T + "/libSystem_v7.tbd", "w").write(
    "--- !tapi-tbd\n"
    "tbd-version: 4\n"
    "targets: [ armv7s-ios ]\n"
    "install-name: /usr/lib/libSystem.B.dylib\n"
    "exports:\n"
    "  - targets: [ armv7s-ios ]\n"
    "    symbols: [ %s ]\n"
    "...\n" % ", ".join(sy)
)
print(f"  armv7s external undefined symbols ({len(ext)})")
PY

xcrun ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main \
    -o "$OUT_DIR/cellular2_ccbridge" "${V7_OBJS[@]}" "$T/libSystem_v7.tbd"
codesign -f -s - "$OUT_DIR/cellular2_ccbridge"
verify_dsc "$DSC_IOS6" "$T/v7_ext.txt" "iOS 6.1.4 armv7s"

# ===========================================================================
# 2. Build cellular2_probe (arm64-apple-ios10.0, LC_LOAD_DYLINKER -> /usr/lib/dyld64)
# ===========================================================================
echo "[2/4] Compiling cellular2_probe (arm64-apple-ios10.0 / dyld64)..."
A64_OBJ="$T/a64_cellular2_probe.o"
xcrun clang -target arm64-apple-ios10.0 -O1 -fno-stack-protector -Wall -Wextra \
    -c cellular2_probe.c -o "$A64_OBJ" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true

nm -u "$A64_OBJ" | sed 's/^ *//' | grep -v '^$' | grep -v ':$' | sort -u > "$T/a64_ext.txt"
python3 - "$T" <<'PY'
import sys
T = sys.argv[1]
ext = [l.strip() for l in open(T + "/a64_ext.txt") if l.strip()]
sy = ext + ["dyld_stub_binder"]
open(T + "/libSystem_a64.tbd", "w").write(
    "--- !tapi-tbd\n"
    "tbd-version: 4\n"
    "targets: [ arm64-ios ]\n"
    "install-name: /usr/lib/libSystem.B.dylib\n"
    "exports:\n"
    "  - targets: [ arm64-ios ]\n"
    "    symbols: [ %s ]\n"
    "...\n" % ", ".join(sy)
)
print(f"  arm64 external undefined symbols ({len(ext)})")
PY

xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main \
    -o "$OUT_DIR/cellular2_probe" "$A64_OBJ" "$T/libSystem_a64.tbd"

python3 - "$OUT_DIR/cellular2_probe" <<'PY'
import struct, sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
ncmds = struct.unpack_from("<I", b, 16)[0]
off = 32
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0xe:  # LC_LOAD_DYLINKER
        no = struct.unpack_from("<I", b, off + 8)[0]
        new = b"/usr/lib/dyld64\0"
        assert b[off + no:off + no + 14] == b"/usr/lib/dyld\0", "unexpected dylinker"
        b[off + no:off + sz] = new.ljust(sz - no, b"\0")
        break
    off += sz
else:
    sys.exit("no LC_LOAD_DYLINKER")
open(p, "wb").write(b)
PY

codesign -f -s - "$OUT_DIR/cellular2_probe"
verify_dsc "$DSC_IOS10" "$T/a64_ext.txt" "iOS 10.2.1 arm64"

echo "[3/4] Built artifacts:"
ls -lh "$OUT_DIR/cellular2_ccbridge" "$OUT_DIR/cellular2_probe"
otool -l "$OUT_DIR/cellular2_probe" | grep -A2 LC_LOAD_DYLINKER

# ===========================================================================
# 3. Optional Host ASan/UBSan Unit Tests
# ===========================================================================
if [ "${1:-}" = "--test" ]; then
    echo "[4/4] Compiling & running host ASan/UBSan unit tests..."
    xcrun clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra \
        -I"$SCRIPT_DIR" \
        "$REPO_ROOT/work/team/r21b_cellular2/test_cellular2.c" \
        "$SCRIPT_DIR/cellular2_pdp.c" \
        "$SCRIPT_DIR/cellular2_ct_state.c" \
        -o "$T/test_cellular2"
    "$T/test_cellular2"
else
    echo "[4/4] Done (pass --test to run host ASan/UBSan unit tests)."
fi
