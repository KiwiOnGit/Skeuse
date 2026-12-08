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

# Builds Phase 2 hardened WebKit artifacts (built, not verified on device):
#   1. tools/ondevice/out/webkit_webd2         (arm64-apple-ios10.0, /usr/lib/dyld64)
#   2. tools/ondevice/out/webkit_safari2.dylib (armv7s-apple-ios6.0, /usr/lib/webkit_safari2.dylib)
# No iOS SDK required: generates minimal stub .tbd files from undefined symbols.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

echo "=== Building webkit_webd2 (arm64-apple-ios10.0) ==="
xcrun clang -target arm64-apple-ios10.0 -O1 -fblocks -fno-stack-protector -Wall -Wextra \
  -c webkit_webd2.c -o "$T/webkit_webd2.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true

nm -u "$T/webkit_webd2.o" | sed 's/^ *//' | sort -u > "$T/webd2_undef.txt"
python3 - "$T" <<'PY'
import sys
T = sys.argv[1]
syms = [l.strip() for l in open(T + "/webd2_undef.txt") if l.strip()]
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
PY

xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main \
  -o out/webkit_webd2 "$T/webkit_webd2.o" "$T/libSystem64.tbd" \
  $( [ -f "$T/CoreFoundation64.tbd" ] && echo "$T/CoreFoundation64.tbd" )

# Patch LC_LOAD_DYLINKER -> /usr/lib/dyld64
python3 - out/webkit_webd2 <<'PY'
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
codesign -f -s - out/webkit_webd2

echo "=== Building webkit_safari2.dylib (armv7s-apple-ios6.0) ==="
xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fblocks -fno-stack-protector -Wall -Wextra \
  -c webkit_safari2.c -o "$T/webkit_safari2.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true

nm -u "$T/webkit_safari2.o" | sed 's/^ *//' | sort -u > "$T/safari2_undef.txt"
python3 - "$T" <<'PY'
import sys
T = sys.argv[1]
syms = [l.strip() for l in open(T + "/safari2_undef.txt") if l.strip()]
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
  -install_name /usr/lib/webkit_safari2.dylib -compatibility_version 1.0 -current_version 1.0 \
  -o out/webkit_safari2.dylib "$T/webkit_safari2.o" "$T/libSystem32.tbd" \
  $( [ -f "$T/CoreFoundation32.tbd" ] && echo "$T/CoreFoundation32.tbd" )
codesign -f -s - out/webkit_safari2.dylib

echo "=== Built artifacts ==="
ls -la out/webkit_webd2 out/webkit_safari2.dylib
file out/webkit_webd2 out/webkit_safari2.dylib
