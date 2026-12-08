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

# siri2_build.sh — Host ASan/UBSan tests + zero-SDK cross-compile + DSC64/DSC32 verify
# Project SkeuSE — Round 21 Delegation 2, Area A (siri2)
set -euo pipefail

cd "$(dirname "$0")"
ROOT="$(cd ../.. && pwd)"
OUTDIR="$ROOT/deploy/siri2"
mkdir -p "$OUTDIR"

DSC64="$ROOT/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
DSC32="$ROOT/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"

T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

echo "=== [1/6] Host ASan+UBSan unit tests: siri2_sa_mapper.c (all 8 domains) ==="
clang -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
    -DSIRI2_SA_MAPPER_TEST -framework CoreFoundation \
    siri2_sa_mapper.c -o "$T/test_siri2_sa_mapper"
"$T/test_siri2_sa_mapper"

echo "=== [2/6] Host ASan+UBSan unit test: siri2_audio32.c (CAF writer + endpointing) ==="
clang -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
    -DSIRI2_AUDIO32_HOST_TEST -framework CoreFoundation \
    siri2_audio32.c -lm -o "$T/test_siri2_audio32"
"$T/test_siri2_audio32"

echo "=== [3/6] Host ASan+UBSan self-test: siri2_bridge.m (DKMessage CFXPC + dictation + 8-domain mapper) ==="
clang -Wall -Wextra -O1 -g -fobjc-arc -fsanitize=address,undefined \
    -Wno-deprecated-declarations \
    -framework CoreFoundation -framework Foundation \
    siri2_bridge.m siri2_sa_mapper.c -o "$T/test_siri2_bridge"
"$T/test_siri2_bridge" --self-test

# Helper script: extracts exports (following LC_REEXPORT_DYLIB) from a DSC image,
# writes exact .tbd stubs for a set of undefined symbols, and verifies 100% coverage.
cat > "$T/dsc_tbd.py" <<'PY'
import struct, sys, os

def load_dsc_exports(dsc_path, target_dylibs):
    with open(dsc_path, "rb") as f:
        dsc = f.read()

    magic, mapOff, mapCnt, imgOff, imgCnt = struct.unpack_from("<16sIIII", dsc, 0)
    is64 = b"arm64" in magic
    mappings = [struct.unpack_from("<QQQII", dsc, mapOff + i * 32) for i in range(mapCnt)]

    def va2off(va):
        for addr, sz, foff, mp, ip in mappings:
            if addr <= va < addr + sz:
                return foff + (va - addr)
        return None

    images = {}
    for i in range(imgCnt):
        addr, mtime, inode, pathOff, pad = struct.unpack_from("<QQQII", dsc, imgOff + i * 32)
        end = dsc.index(b"\0", pathOff)
        path = dsc[pathOff:end].decode("utf-8", errors="ignore")
        images[path] = addr

    def read_uleb(pos):
        res = shift = 0
        while True:
            b = dsc[pos]; pos += 1
            res |= (b & 0x7f) << shift
            if not (b & 0x80):
                break
            shift += 7
        return res, pos

    def parse_trie(base, off, prefix, out):
        term_sz, pos = read_uleb(base + off)
        if term_sz > 0:
            out.add(prefix)
            pos += term_sz
        nchild = dsc[pos]; pos += 1
        for _ in range(nchild):
            end = dsc.index(0, pos)
            edge = dsc[pos:end].decode("ascii", errors="ignore")
            pos = end + 1
            child_off, pos = read_uleb(pos)
            parse_trie(base, child_off, prefix + edge, out)

    cache_exports = {}

    def get_image_exports(path, visited=None):
        if path in cache_exports:
            return cache_exports[path]
        if visited is None:
            visited = set()
        if path in visited or path not in images:
            return set()
        visited.add(path)

        mh_va = images[path]
        off = va2off(mh_va)
        if off is None:
            return set()

        if is64:
            _, _, _, _, ncmds, _, _, _ = struct.unpack_from("<8I", dsc, off)
            p = off + 32
        else:
            _, _, _, _, ncmds, _, _ = struct.unpack_from("<7I", dsc, off)
            p = off + 28

        export_off = export_sz = 0
        reexports = []
        for _ in range(ncmds):
            cmd, cmdsize = struct.unpack_from("<II", dsc, p)
            if cmd in (0x22, 0x80000022):
                export_off, export_sz = struct.unpack_from("<II", dsc, p + 40)
            elif cmd == 0x8000001f:
                name_off = struct.unpack_from("<I", dsc, p + 8)[0]
                end = dsc.index(b"\0", p + name_off)
                reexports.append(dsc[p + name_off:end].decode("utf-8", errors="ignore"))
            p += cmdsize

        syms = set()
        if export_off and export_sz:
            parse_trie(export_off, 0, "", syms)
        for rx in reexports:
            syms |= get_image_exports(rx, visited)

        cache_exports[path] = syms
        return syms

    return {d: get_image_exports(d) for d in target_dylibs}

def main():
    mode = sys.argv[1]
    dsc_path = sys.argv[2]
    target_triple = sys.argv[3]
    undef_file = sys.argv[4]
    out_dir = sys.argv[5]
    dylibs = sys.argv[6:]

    undef = [l.strip() for l in open(undef_file) if l.strip()]
    exports_map = load_dsc_exports(dsc_path, dylibs)

    missing = []
    assigned = {d: [] for d in dylibs}
    for s in undef:
        matched = False
        for d in dylibs:
            if s in exports_map[d]:
                assigned[d].append(s)
                matched = True
                break
        if not matched:
            missing.append(s)

    if missing:
        print(f"ERROR: {len(missing)} unresolved symbol(s) NOT found in {os.path.basename(dsc_path)}:", file=sys.stderr)
        for m in missing:
            print(f"  MISSING: {m}", file=sys.stderr)
        sys.exit(1)

    if mode == "verify":
        print(f"DSC VERIFY OK ({os.path.basename(dsc_path)}): all {len(undef)} imported symbols verified!")
        for d in dylibs:
            if assigned[d]:
                print(f"  {d}: {len(assigned[d])} symbols")
        return

    lib_sys = "/usr/lib/libSystem.B.dylib"
    if lib_sys in assigned and "dyld_stub_binder" not in assigned[lib_sys]:
        assigned[lib_sys].append("dyld_stub_binder")

    tbd_paths = []
    for idx, d in enumerate(dylibs):
        syms = sorted(set(assigned[d]))
        if not syms:
            continue
        objc_classes = []
        regular_syms = []
        for s in syms:
            if s.startswith("_OBJC_CLASS_$_"):
                objc_classes.append(s[len("_OBJC_CLASS_$_"):])
            elif s.startswith("_OBJC_METACLASS_$_"):
                objc_classes.append(s[len("_OBJC_METACLASS_$_"):])
            else:
                regular_syms.append(s)
        objc_classes = sorted(set(objc_classes))

        tbd_path = os.path.join(out_dir, f"stub_{idx}.tbd")
        lines = [
            "--- !tapi-tbd",
            "tbd-version: 4",
            f"targets: [ {target_triple} ]",
            f"install-name: {d}",
            "exports:",
            f"  - targets: [ {target_triple} ]",
        ]
        if regular_syms:
            lines.append("    symbols: [ " + ", ".join(regular_syms) + " ]")
        if objc_classes:
            lines.append("    objc-classes: [ " + ", ".join(objc_classes) + " ]")
        lines.append("...")
        with open(tbd_path, "w") as out:
            out.write("\n".join(lines) + "\n")
        tbd_paths.append(tbd_path)

    print(" ".join(tbd_paths))

if __name__ == "__main__":
    main()
PY

echo "=== [4/6] Cross-compiling deploy/siri2/skeuse_siribridge2 (arm64-apple-ios10.0) ==="
xcrun clang -target arm64-apple-ios10.0 -O1 -fblocks -fno-stack-protector -Wall -Wextra \
    -c siri2_sa_mapper.c -o "$T/siri2_sa_mapper.o" 2>&1 \
    | grep -v "incompatible-sysroot\|using sysroot" || true

xcrun clang -target arm64-apple-ios10.0 -O1 -fobjc-arc -fno-objc-msgsend-selector-stubs \
    -fblocks -fno-stack-protector \
    -Wall -Wextra -Wno-unguarded-availability-new -Wno-deprecated-declarations \
    -c siri2_bridge.m -o "$T/siri2_bridge.o" 2>&1 \
    | grep -v "incompatible-sysroot\|using sysroot" || true

nm -u "$T/siri2_sa_mapper.o" "$T/siri2_bridge.o" | awk '/^[[:space:]]+U / || /^_/ {print $NF}' | sort -u > "$T/undef64_all.txt"
nm -g --defined-only "$T/siri2_sa_mapper.o" "$T/siri2_bridge.o" 2>/dev/null | awk '{print $NF}' | sort -u > "$T/def64.txt" || true
comm -23 "$T/undef64_all.txt" "$T/def64.txt" > "$T/undef64.txt"

mkdir -p "$T/tbd64"
TBDS64=$(python3 "$T/dsc_tbd.py" gen "$DSC64" arm64-ios "$T/undef64.txt" "$T/tbd64" \
    /usr/lib/libSystem.B.dylib \
    /usr/lib/libobjc.A.dylib \
    /System/Library/Frameworks/CoreFoundation.framework/CoreFoundation \
    /System/Library/Frameworks/Foundation.framework/Foundation)

xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main \
    -o "$OUTDIR/skeuse_siribridge2" "$T/siri2_bridge.o" "$T/siri2_sa_mapper.o" $TBDS64

python3 - "$OUTDIR/skeuse_siribridge2" <<'PY'
import struct, sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
n = struct.unpack_from("<I", b, 16)[0]
off = 32
for _ in range(n):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0xe:
        no = struct.unpack_from("<I", b, off + 8)[0]
        new = b"/usr/lib/dyld64\0"
        assert b[off + no:off + no + 14] == b"/usr/lib/dyld\0"
        b[off + no:off + sz] = new.ljust(sz - no, b"\0")
        break
    off += sz
else:
    sys.exit("no LC_LOAD_DYLINKER")
open(p, "wb").write(b)
PY

codesign -f -s - --entitlements "$OUTDIR/siribridge2.entitlements.plist" "$OUTDIR/skeuse_siribridge2"

echo "=== [5/6] Cross-compiling deploy/siri2/skeuse_siri_audio32_2 (armv7s-apple-ios6.0) ==="
xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fno-stack-protector -Wall -Wextra \
    -c siri2_audio32.c -o "$T/siri2_audio32.o" 2>&1 \
    | grep -v "incompatible-sysroot\|using sysroot" || true

nm -u "$T/siri2_audio32.o" | sed 's/^ *//' | sort -u > "$T/undef32.txt"

mkdir -p "$T/tbd32"
TBDS32=$(python3 "$T/dsc_tbd.py" gen "$DSC32" armv7s-ios "$T/undef32.txt" "$T/tbd32" \
    /usr/lib/libSystem.B.dylib \
    /System/Library/Frameworks/CoreFoundation.framework/CoreFoundation \
    /System/Library/Frameworks/AudioToolbox.framework/AudioToolbox)

xcrun ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main \
    -o "$OUTDIR/skeuse_siri_audio32_2" "$T/siri2_audio32.o" $TBDS32

codesign -f -s - "$OUTDIR/skeuse_siri_audio32_2"

echo "=== [6/6] Verifying 100% of imported symbols against DSC64 & DSC32 ==="
nm -u "$OUTDIR/skeuse_siribridge2" | sed 's/^ *//' | sort -u > "$T/final_undef64.txt"
python3 "$T/dsc_tbd.py" verify "$DSC64" arm64-ios "$T/final_undef64.txt" "$T" \
    /usr/lib/libSystem.B.dylib \
    /usr/lib/libobjc.A.dylib \
    /System/Library/Frameworks/CoreFoundation.framework/CoreFoundation \
    /System/Library/Frameworks/Foundation.framework/Foundation

nm -u "$OUTDIR/skeuse_siri_audio32_2" | sed 's/^ *//' | sort -u > "$T/final_undef32.txt"
python3 "$T/dsc_tbd.py" verify "$DSC32" armv7s-ios "$T/final_undef32.txt" "$T" \
    /usr/lib/libSystem.B.dylib \
    /System/Library/Frameworks/CoreFoundation.framework/CoreFoundation \
    /System/Library/Frameworks/AudioToolbox.framework/AudioToolbox

echo "=== Build outputs (built, not verified on device) ==="
ls -la "$OUTDIR/skeuse_siribridge2" "$OUTDIR/skeuse_siri_audio32_2"
otool -l "$OUTDIR/skeuse_siribridge2" | grep -A2 LC_LOAD_DYLINKER
file "$OUTDIR/skeuse_siribridge2" "$OUTDIR/skeuse_siri_audio32_2"
