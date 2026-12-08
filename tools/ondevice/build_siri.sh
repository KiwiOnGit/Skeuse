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

# Builds Siri Stage 1 arm64 artifacts into tools/ondevice/out/:
# 1. libSkeuSESiri10Shim.dylib  (LC_ID_DYLIB = /usr/lib/libSkeuSESiri10Shim.dylib)
set -euo pipefail

cd "$(dirname "$0")"
ROOT="$(cd ../.. && pwd)"
OUT="$PWD/out"
mkdir -p "$OUT"

T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

DSC64="$ROOT/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
SRC_ASSISTANTD="$ROOT/work/mnt_ios10/System/Library/PrivateFrameworks/AssistantServices.framework/assistantd"
ENT_ASSISTANTD="$ROOT/deploy/siri/assistantd10.entitlements.plist"

gen_tbds() {
    local obj="$1"
    local dir="$2"
    rm -f "$dir"/*.tbd "$dir/undef.txt"
    nm -u "$obj" | sed 's/^ *//' | sort -u > "$dir/undef.txt"
    python3 - "$dir" <<'PY'
import sys

T = sys.argv[1]
syms = [l.strip() for l in open(f"{T}/undef.txt") if l.strip()]

cf = [s for s in syms if s.startswith(("_CF", "_kCF", "___CF"))]
sec = [s for s in syms if s.startswith(("_SecItem", "_kSec"))]
objc = [s for s in syms if s.startswith(("_objc_", "_sel_", "_class_", "_method_", "_object_"))]
other = [s for s in syms if s not in cf and s not in sec and s not in objc]
if "dyld_stub_binder" not in other:
    other.append("dyld_stub_binder")

def write_tbd(name, install_name, sym_list):
    if not sym_list:
        return
    with open(f"{T}/{name}.tbd", "w") as f:
        f.write("--- !tapi-tbd\n")
        f.write("tbd-version: 4\n")
        f.write("targets: [ arm64-ios ]\n")
        f.write(f"install-name: {install_name}\n")
        f.write("exports:\n")
        f.write("  - targets: [ arm64-ios ]\n")
        f.write("    symbols: [ " + ", ".join(sym_list) + " ]\n")
        f.write("...\n")

write_tbd("libSystem", "/usr/lib/libSystem.B.dylib", other)
write_tbd("CoreFoundation", "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", cf)
write_tbd("libobjc", "/usr/lib/libobjc.A.dylib", objc)
write_tbd("Security", "/System/Library/Frameworks/Security.framework/Security", sec)
PY
}

patch_dylinker64() {
    local bin="$1"
    python3 - "$bin" <<'PY'
import struct, sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
assert struct.unpack_from("<I", b, 0)[0] == 0xfeedfacf, f"{p}: not 64-bit Mach-O"
ncmds = struct.unpack_from("<I", b, 16)[0]
off = 32
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0xe:  # LC_LOAD_DYLINKER
        no = struct.unpack_from("<I", b, off + 8)[0]
        cur = b[off + no:off + sz].split(b"\0", 1)[0]
        new = b"/usr/lib/dyld64\0"
        assert cur in (b"/usr/lib/dyld", b"/usr/lib/dyld64"), f"unexpected dylinker: {cur!r}"
        assert no + len(new) <= sz, f"LC_LOAD_DYLINKER too small ({sz})"
        b[off + no:off + sz] = new.ljust(sz - no, b"\0")
        break
    off += sz
else:
    sys.exit(f"{p}: no LC_LOAD_DYLINKER")
open(p, "wb").write(b)
PY
}

echo "=== [1/4] Building libSkeuSESiri10Shim.dylib ==="
xcrun clang -target arm64-apple-ios10.0 -O1 -fblocks -fno-stack-protector -Wall -Wextra \
    -c libSkeuSESiri10Shim.m -o "$T/libSkeuSESiri10Shim.o" 2>"$T/clang1.err"
grep -v "incompatible-sysroot\|using sysroot" "$T/clang1.err" >&2 || true
gen_tbds "$T/libSkeuSESiri10Shim.o" "$T"
xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -dylib \
    -not_for_dyld_shared_cache -no_warn_inits \
    -install_name /usr/lib/libSkeuSESiri10Shim.dylib \
    -bind_at_load \
    -o "$OUT/libSkeuSESiri10Shim.dylib" \
    "$T/libSkeuSESiri10Shim.o" "$T"/*.tbd
codesign -f -s - "$OUT/libSkeuSESiri10Shim.dylib"

echo "=== [2/4] Building skeuse_siri_cli ==="
xcrun clang -target arm64-apple-ios10.0 -O1 -fblocks -fno-stack-protector -Wall -Wextra \
    -c skeuse_siri_cli.m -o "$T/skeuse_siri_cli.o" 2>"$T/clang2.err"
grep -v "incompatible-sysroot\|using sysroot" "$T/clang2.err" >&2 || true
gen_tbds "$T/skeuse_siri_cli.o" "$T"
xcrun ld -arch arm64 -platform_version ios 10.0 10.0 \
    -bind_at_load -e _main \
    -o "$OUT/skeuse_siri_cli" \
    "$T/skeuse_siri_cli.o" "$T"/*.tbd
patch_dylinker64 "$OUT/skeuse_siri_cli"
codesign -f -s - "$OUT/skeuse_siri_cli"

echo "=== [3/4] Staging skeuse_assistantd10 ==="
if [ -f "$SRC_ASSISTANTD" ]; then
    cp -f "$SRC_ASSISTANTD" "$OUT/skeuse_assistantd10"
    chmod 755 "$OUT/skeuse_assistantd10"
    patch_dylinker64 "$OUT/skeuse_assistantd10"
    codesign -f -s - --entitlements "$ENT_ASSISTANTD" "$OUT/skeuse_assistantd10"
    echo "Staged and signed $OUT/skeuse_assistantd10"
else
    echo "WARNING: $SRC_ASSISTANTD not found; skipping skeuse_assistantd10 staging"
fi

echo "=== [4/4] Verifying imported symbols against dyld_shared_cache_arm64 ==="
if [ -f "$DSC64" ]; then
    python3 - "$DSC64" "$OUT/libSkeuSESiri10Shim.dylib" "$OUT/skeuse_siri_cli" <<'PY'
import mmap, struct, subprocess, sys

dsc_path = sys.argv[1]
bins = sys.argv[2:]

with open(dsc_path, "rb") as f:
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)

    # Parse dyld_cache_header
    magic = mm[0:16].split(b"\0", 1)[0].decode("ascii", "replace")
    mapping_off, mapping_cnt, images_off, images_cnt = struct.unpack_from("<IIII", mm, 16)
    mappings = []
    for i in range(mapping_cnt):
        addr, size, foff, maxp, initp = struct.unpack_from("<QQQII", mm, mapping_off + i * 32)
        mappings.append((addr, addr + size, foff))

    def va_to_off(va):
        for start, end, foff in mappings:
            if start <= va < end:
                return foff + (va - start)
        return None

    images = {}
    for i in range(images_cnt):
        addr, mtime, inode, path_off, pad = struct.unpack_from("<QQQII", mm, images_off + i * 32)
        end = mm.find(b"\0", path_off)
        path = mm[path_off:end].decode("utf-8", "replace")
        images[path] = addr

    def read_uleb128(buf, pos):
        val = 0
        shift = 0
        while True:
            b = buf[pos]
            pos += 1
            val |= (b & 0x7f) << shift
            if not (b & 0x80):
                break
            shift += 7
        return val, pos

    export_cache = {}
    reexport_cache = {}

    def get_image_exports(path):
        if path in export_cache:
            return export_cache[path], reexport_cache[path]
        va = images.get(path)
        if va is None:
            export_cache[path] = set()
            reexport_cache[path] = []
            return set(), []
        off = va_to_off(va)
        ncmds = struct.unpack_from("<I", mm, off + 16)[0]
        cur = off + 32
        exp_off = exp_sz = 0
        reexports = []
        for _ in range(ncmds):
            cmd, sz = struct.unpack_from("<II", mm, cur)
            if cmd in (0x22, 0x80000022):  # LC_DYLD_INFO / LC_DYLD_INFO_ONLY
                exp_off, exp_sz = struct.unpack_from("<II", mm, cur + 40)
            elif cmd == 0x8000001f:  # LC_REEXPORT_DYLIB
                no = struct.unpack_from("<I", mm, cur + 8)[0]
                s = mm[cur + no:cur + sz].split(b"\0", 1)[0].decode("utf-8", "replace")
                reexports.append(s)
            cur += sz

        syms = set()
        if exp_off and exp_sz:
            trie = mm[exp_off:exp_off + exp_sz]
            stack = [(0, "")]
            while stack:
                node_off, prefix = stack.pop()
                term_sz, p = read_uleb128(trie, node_off)
                if term_sz > 0:
                    syms.add(prefix)
                p = node_off + 1 + term_sz if term_sz < 128 else p + term_sz
                # Properly advance past terminal info:
                t_sz, t_pos = read_uleb128(trie, node_off)
                p = t_pos + t_sz
                if p >= len(trie):
                    continue
                child_cnt = trie[p]
                p += 1
                for _ in range(child_cnt):
                    nul = trie.find(b"\0", p)
                    edge = trie[p:nul].decode("utf-8", "replace")
                    p = nul + 1
                    child_off, p = read_uleb128(trie, p)
                    stack.append((child_off, prefix + edge))

        export_cache[path] = syms
        reexport_cache[path] = reexports
        return syms, reexports

    def resolve_symbol(dylib_path, sym, visited=None):
        if visited is None:
            visited = set()
        if dylib_path in visited:
            return None
        visited.add(dylib_path)
        syms, reexports = get_image_exports(dylib_path)
        if sym in syms:
            return dylib_path
        for sub in reexports:
            found = resolve_symbol(sub, sym, visited)
            if found:
                return found
        return None

    all_ok = True
    for bpath in bins:
        # Parse two-level namespace imports via nm -m
        out = subprocess.check_output(["nm", "-m", "-u", bpath], text=True)
        # Also get otool -L
        ot = subprocess.check_output(["otool", "-L", bpath], text=True)
        dylibs = []
        for line in ot.splitlines()[1:]:
            line = line.strip()
            if not line:
                continue
            d = line.split(" (", 1)[0]
            if d == "/usr/lib/libSkeuSESiri10Shim.dylib":
                continue
            dylibs.append(d)

        print(f"\nChecking {bpath} against {magic} ({len(images)} images):")
        # Build basename->fullpath map from otool -L
        by_base = {}
        for d in dylibs:
            by_base[d.rsplit("/", 1)[-1]] = d
            # strip .dylib
            bname = d.rsplit("/", 1)[-1]
            if bname.endswith(".dylib"):
                by_base[bname[:-6]] = d
            by_base[bname.split(".", 1)[0]] = d

        total = 0
        missing = []
        for line in out.splitlines():
            line = line.strip()
            if not line or "(from " not in line:
                continue
            lhs, rhs = line.split("(from ", 1)
            sym = lhs.split()[-1]
            frm = rhs.split(")", 1)[0]
            dylib = by_base.get(frm)
            total += 1
            if not dylib:
                # fallback search across linked dylibs
                found = None
                for d in dylibs:
                    found = resolve_symbol(d, sym)
                    if found:
                        break
            else:
                found = resolve_symbol(dylib, sym)
            if found:
                print(f"  OK   {sym} <- {found}")
            else:
                print(f"  MISS {sym} (expected from {frm})")
                missing.append((sym, frm))
                all_ok = False
        print(f"Summary for {bpath}: {total - len(missing)}/{total} symbols verified in DSC64")

    if not all_ok:
        sys.exit(1)
PY
else
    echo "WARNING: $DSC64 not found; skipping DSC64 verification"
fi

echo ""
echo "=== Build outputs ==="
ls -la "$OUT/libSkeuSESiri10Shim.dylib" "$OUT/skeuse_siri_cli" "$OUT/skeuse_assistantd10" 2>/dev/null || true
