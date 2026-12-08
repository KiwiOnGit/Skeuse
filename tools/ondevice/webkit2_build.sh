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

# Builds Round 21B WebKit2 artifacts (built, not verified on device):
# 1. deploy/webkit2/webkit2_webd         (arm64-apple-ios10.0, /usr/lib/dyld64)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$ROOT/tools/ondevice"
OUT="$ROOT/deploy/webkit2"
mkdir -p "$OUT"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

build_arm64_bin() {
    local src_c="$1"
    local out_bin="$2"
    local base
    base=$(basename "$out_bin")

    echo "=== Building $base (arm64-apple-ios10.0) ==="
    xcrun clang -target arm64-apple-ios10.0 -O1 -fblocks -fno-stack-protector -Wall -Wextra \
      -I"$SRC" -c "$src_c" -o "$T/${base}.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true

    nm -u "$T/${base}.o" | sed 's/^ *//' | sort -u > "$T/${base}_undef.txt"
    python3 - "$T" "$base" <<'PY'
import sys
T, base = sys.argv[1], sys.argv[2]
syms = [l.strip() for l in open(f"{T}/{base}_undef.txt") if l.strip()]
cf = [s for s in syms if s.startswith(("_CF", "_kCF", "___CF"))]
sy = [s for s in syms if s not in cf] + ["dyld_stub_binder"]
def w(name, install, ss):
    open(f"{T}/{name}.tbd", "w").write(
        "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\n"
        f"install-name: {install}\nexports:\n  - targets: [ arm64-ios ]\n"
        f"    symbols: [ {', '.join(ss)} ]\n...\n"
    )
w(f"{base}_libSystem64", "/usr/lib/libSystem.B.dylib", sy)
if cf:
    w(f"{base}_CoreFoundation64", "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", cf)
PY

    xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main \
      -o "$out_bin" "$T/${base}.o" "$T/${base}_libSystem64.tbd" \
      $( [ -f "$T/${base}_CoreFoundation64.tbd" ] && echo "$T/${base}_CoreFoundation64.tbd" )

    # Patch LC_LOAD_DYLINKER -> /usr/lib/dyld64
    python3 - "$out_bin" <<'PY'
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
    codesign -f -s - "$out_bin"
}

build_arm64_bin "$SRC/webkit2_webd.c"  "$OUT/webkit2_webd"
build_arm64_bin "$SRC/webkit2_smoke.c" "$OUT/webkit2_smoke"

echo "=== Building webkit2_safari.dylib (armv7s-apple-ios6.0) ==="
xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fblocks -fno-stack-protector -Wall -Wextra \
  -I"$SRC" -c "$SRC/webkit2_safari.c" -o "$T/webkit2_safari.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true

nm -u "$T/webkit2_safari.o" | sed 's/^ *//' | sort -u > "$T/safari_undef.txt"
python3 - "$T" <<'PY'
import sys
T = sys.argv[1]
syms = [l.strip() for l in open(f"{T}/safari_undef.txt") if l.strip()]
cf = [s for s in syms if s.startswith(("_CF", "_kCF", "___CF"))]
sy = [s for s in syms if s not in cf] + ["dyld_stub_binder"]
def w(name, install, ss):
    open(f"{T}/{name}.tbd", "w").write(
        "--- !tapi-tbd\ntbd-version: 4\ntargets: [ armv7s-ios ]\n"
        f"install-name: {install}\nexports:\n  - targets: [ armv7s-ios ]\n"
        f"    symbols: [ {', '.join(ss)} ]\n...\n"
    )
w("libSystem32", "/usr/lib/libSystem.B.dylib", sy)
if cf:
    w("CoreFoundation32", "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", cf)
PY

xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
  -install_name /usr/lib/webkit2_safari.dylib -compatibility_version 1.0 -current_version 1.0 \
  -o "$OUT/webkit2_safari.dylib" "$T/webkit2_safari.o" "$T/libSystem32.tbd" \
  $( [ -f "$T/CoreFoundation32.tbd" ] && echo "$T/CoreFoundation32.tbd" )
codesign -f -s - "$OUT/webkit2_safari.dylib"

echo "=== Built artifacts ==="
ls -la "$OUT/webkit2_webd" "$OUT/webkit2_safari.dylib" "$OUT/webkit2_smoke"
file "$OUT/webkit2_webd" "$OUT/webkit2_safari.dylib" "$OUT/webkit2_smoke"
