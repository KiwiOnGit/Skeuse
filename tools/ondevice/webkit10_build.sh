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

# Builds Round 22b webkit10_webd2 (arm64-apple-ios10.0, /usr/lib/dyld64) into
# work/team/r22b_safari2/webkit10_webd2 (built, not verified on device) and
# verifies 100% of its undefined symbols against iOS 10.2.1 dyld_shared_cache_arm64.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$ROOT/tools/ondevice"
OUT="${1:-$ROOT/work/team/r22b_safari2/webkit10_webd2}"
DSC="$ROOT/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
mkdir -p "$(dirname "$OUT")"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

echo "=== Compiling webkit10_webd2.c (arm64-apple-ios10.0 -Wall -Wextra) ==="
xcrun clang -target arm64-apple-ios10.0 -O1 -fblocks -fno-stack-protector -Wall -Wextra \
  -I"$SRC" -c "$SRC/webkit10_webd2.c" -o "$T/webkit10_webd2.o" 2>&1 \
  | grep -v "incompatible-sysroot\|using sysroot" || true

nm -u "$T/webkit10_webd2.o" | sed 's/^ *//' | sort -u > "$T/undef.txt"

python3 - "$T" <<'PY'
import sys
T = sys.argv[1]
syms = [l.strip() for l in open(f"{T}/undef.txt") if l.strip()]
cf = [s for s in syms if s.startswith(("_CF", "_kCF", "___CF"))]
sy = [s for s in syms if s not in cf] + ["dyld_stub_binder"]
def w(name, install, ss):
    open(f"{T}/{name}.tbd", "w").write(
        "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\n"
        f"install-name: {install}\nexports:\n  - targets: [ arm64-ios ]\n"
        f"    symbols: [ {', '.join(ss)} ]\n...\n"
    )
w("libSystem64", "/usr/lib/libSystem.B.dylib", sy)
if cf:
    w("CoreFoundation64", "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", cf)
print(f"Stubbed {len(sy)} libSystem symbols and {len(cf)} CoreFoundation symbols")
PY

xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main \
  -o "$OUT" "$T/webkit10_webd2.o" "$T/libSystem64.tbd" \
  $( [ -f "$T/CoreFoundation64.tbd" ] && echo "$T/CoreFoundation64.tbd" )

# Patch LC_LOAD_DYLINKER -> /usr/lib/dyld64
python3 - "$OUT" <<'PY'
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

codesign -f -s - "$OUT"

echo "=== Verifying 100% of undefined symbols against DSC64 ==="
nm -u "$OUT" | sed 's/^ *//' | sort -u > "$T/bin_undef.txt"
python3 - "$DSC" "$T/bin_undef.txt" <<'PY'
import mmap, struct, sys

dsc_path, undef_path = sys.argv[1], sys.argv[2]
want = [l.strip() for l in open(undef_path) if l.strip()]

f = open(dsc_path, "rb")
mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
map_off, map_cnt, img_off, img_cnt = struct.unpack_from("<IIII", mm, 16)
mappings = [struct.unpack_from("<QQQII", mm, map_off + i*32)[:3] for i in range(map_cnt)]

def va_to_foff(va):
    va &= 0x0000000fffffffff
    for addr, size, foff in mappings:
        if addr <= va < addr + size:
            return foff + (va - addr)
    return None

images = {}
for i in range(img_cnt):
    addr, _, _, path_off, _ = struct.unpack_from("<QQQII", mm, img_off + i*32)
    path = mm[path_off:mm.find(b'\0', path_off)].decode('utf-8', 'replace')
    images[path] = addr

def read_uleb(buf, pos):
    val, shift = 0, 0
    while True:
        b = buf[pos]; pos += 1
        val |= (b & 0x7f) << shift
        if not (b & 0x80): break
        shift += 7
    return val, pos

def parse_export_trie(trie_bytes):
    exports = set()
    def walk(node_off, prefix):
        term_sz, pos = read_uleb(trie_bytes, node_off)
        if term_sz:
            exports.add(prefix)
            pos += term_sz
        child_cnt = trie_bytes[pos]; pos += 1
        for _ in range(child_cnt):
            end = trie_bytes.index(0, pos)
            edge = trie_bytes[pos:end].decode('ascii', 'replace')
            pos = end + 1
            child_off, pos = read_uleb(trie_bytes, pos)
            walk(child_off, prefix + edge)
    if trie_bytes:
        walk(0, "")
    return exports

def collect_exports_recursive(path, seen):
    if path in seen or path not in images:
        return set()
    seen.add(path)
    fo = va_to_foff(images[path])
    ncmds = struct.unpack_from("<I", mm, fo + 16)[0]
    off = fo + 32
    ex = set()
    reexports = []
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", mm, off)
        if cmd in (0x22, 0x80000022): # LC_DYLD_INFO(_ONLY)
            export_off, export_size = struct.unpack_from("<II", mm, off + 40)
            if export_off and export_size:
                ex |= parse_export_trie(mm[export_off:export_off + export_size])
        elif cmd == 0x8000001f: # LC_REEXPORT_DYLIB
            str_off = struct.unpack_from("<I", mm, off + 8)[0]
            rpath = mm[off + str_off:mm.find(b'\0', off + str_off)].decode('utf-8', 'replace')
            reexports.append(rpath)
        off += cmdsize
    for rp in reexports:
        ex |= collect_exports_recursive(rp, seen)
    return ex

sys_ex = collect_exports_recursive("/usr/lib/libSystem.B.dylib", set())
cf_ex  = collect_exports_recursive("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", set())

missing = []
for s in want:
    if s.startswith(("_CF", "_kCF", "___CF")):
        if s not in cf_ex:
            missing.append(("CoreFoundation", s))
    else:
        if s not in sys_ex:
            missing.append(("libSystem.B.dylib", s))

print(f"DSC64 export check: {len(want) - len(missing)}/{len(want)} symbols verified")
if missing:
    for lib, s in missing:
        print(f"  MISSING in {lib}: {s}")
    sys.exit(1)
PY

otool -l "$OUT" | grep -A2 LC_LOAD_DYLINKER
ls -la "$OUT"
file "$OUT"
