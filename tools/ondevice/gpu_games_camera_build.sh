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

# Cross-compiles all Round 21B Area F (gpu_games_camera) binaries with -Wall -Wextra,
# zero-SDK stub .tbd generation, ad-hoc codesigning, and /usr/lib/dyld64 patching for arm64.
# All outputs go to deploy/gpu_games_camera/ and are explicitly: BUILT, NOT VERIFIED ON DEVICE.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$REPO/tools/ondevice"
OUT="$REPO/deploy/gpu_games_camera"
mkdir -p "$OUT"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

gen_tbd() {
  local arch="$1" plat="$2" obj="$3" dir="$4"
  nm -u "$obj" | sed 's/^ *//' | sort -u > "$dir/undef.txt"
  python3 - "$arch" "$plat" "$dir" <<'PY'
import sys
arch, plat, d = sys.argv[1], sys.argv[2], sys.argv[3]
syms = [l.strip() for l in open(d + "/undef.txt") if l.strip()]
cf = [s for s in syms if s.startswith(("_CF", "_kCF", "___CF"))]
sy = [s for s in syms if s not in cf] + ["dyld_stub_binder"]
def w(name, inst, ss):
    open(f"{d}/{name}.tbd", "w").write(
        "--- !tapi-tbd\ntbd-version: 4\ntargets: [ %s-%s ]\ninstall-name: %s\n"
        "exports:\n  - targets: [ %s-%s ]\n    symbols: [ %s ]\n...\n"
        % (arch, plat, inst, arch, plat, ", ".join(ss))
    )
w("libSystem", "/usr/lib/libSystem.B.dylib", sy)
if cf:
    w("CoreFoundation", "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", cf)
PY
}

patch_dyld64() {
  python3 - "$1" <<'PY'
import struct, sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
assert struct.unpack_from("<I", b, 0)[0] == 0xfeedfacf
ncmds = struct.unpack_from("<I", b, 16)[0]
off = 32
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0xe:
        no = struct.unpack_from("<I", b, off + 8)[0]
        new = b"/usr/lib/dyld64\0"
        assert b[off + no:off + no + 14] == b"/usr/lib/dyld\0" and no + len(new) <= sz
        b[off + no:off + sz] = new.ljust(sz - no, b"\0")
        break
    off += sz
else:
    sys.exit("no LC_LOAD_DYLINKER")
open(p, "wb").write(b)
PY
}

# 1. armv7s CLI probes: gpu_games_camera_gles_probe, gpu_games_camera_appstore_probe
for bin in gpu_games_camera_gles_probe gpu_games_camera_appstore_probe; do
  echo "=== Building $bin (armv7s iOS 6.0) ==="
  rm -f "$T"/*.tbd "$T/undef.txt"
  xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector -D_FORTIFY_SOURCE=0 \
    -Wall -Wextra -Werror -Wno-incompatible-sysroot -c "$SRC/$bin.c" -o "$T/$bin.o" \
    2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
  gen_tbd armv7s ios "$T/$bin.o" "$T"
  xcrun ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main \
    -o "$OUT/$bin" "$T/$bin.o" "$T/libSystem.tbd" $( [ -f "$T/CoreFoundation.tbd" ] && echo "$T/CoreFoundation.tbd" )
  codesign -f -s - "$OUT/$bin"
done

# 2. armv7s dylib: libSkeuSEAppStoreV3.dylib (standalone enhanced copy of skeuse_appstore.c)
echo "=== Building libSkeuSEAppStoreV3.dylib (armv7s iOS 6.0) ==="
rm -f "$T"/*.tbd "$T/undef.txt"
xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fno-stack-protector -D_FORTIFY_SOURCE=0 \
  -Wall -Wextra -Werror -Wno-incompatible-sysroot -c "$SRC/gpu_games_camera_appstore_v3.c" -o "$T/appstore_v3.o" \
  2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
gen_tbd armv7s ios "$T/appstore_v3.o" "$T"
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
  -install_name /usr/lib/libSkeuSEAppStoreV3.dylib \
  -compatibility_version 1.0 -current_version 1.0 \
  -o "$OUT/libSkeuSEAppStoreV3.dylib" "$T/appstore_v3.o" "$T/libSystem.tbd" \
  $( [ -f "$T/CoreFoundation.tbd" ] && echo "$T/CoreFoundation.tbd" )
codesign -f -s - "$OUT/libSkeuSEAppStoreV3.dylib"

# 3. armv7s VideoToolbox plugin: H264H2.videoencoder (HW AppleAVEH8 client + I_PCM fallback)
echo "=== Building H264H2.videoencoder (armv7s iOS 6.0) ==="
rm -f "$T"/*.tbd "$T/undef.txt"
xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector -D_FORTIFY_SOURCE=0 \
  -Wall -Wextra -Werror -Wno-incompatible-sysroot -c "$SRC/gpu_games_camera_h264h2_enc.c" -o "$T/h264h2_enc.o" \
  2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
gen_tbd armv7s ios "$T/h264h2_enc.o" "$T"
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
  -install_name /System/Library/VideoEncoders/H264H2.videoencoder \
  -exported_symbol _H264H2EncoderRegister \
  -o "$OUT/H264H2.videoencoder" "$T/h264h2_enc.o" "$T/libSystem.tbd" \
  $( [ -f "$T/CoreFoundation.tbd" ] && echo "$T/CoreFoundation.tbd" )
codesign -f -s - "$OUT/H264H2.videoencoder"

# 4. arm64 iOS 10.0 daemon: gpu_games_camera_vtd (AppleAVEH8 / AppleD5500 HW VideoToolbox daemon)
echo "=== Building gpu_games_camera_vtd (arm64 iOS 10.0, /usr/lib/dyld64) ==="
rm -f "$T"/*.tbd "$T/undef.txt"
xcrun clang -target arm64-apple-ios10.0 -O2 -fno-stack-protector -D_FORTIFY_SOURCE=0 \
  -Wall -Wextra -Werror -Wno-incompatible-sysroot -c "$SRC/gpu_games_camera_vtd.c" -o "$T/vtd.o" \
  2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
gen_tbd arm64 ios "$T/vtd.o" "$T"
xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main \
  -o "$OUT/gpu_games_camera_vtd" "$T/vtd.o" "$T/libSystem.tbd" \
  $( [ -f "$T/CoreFoundation.tbd" ] && echo "$T/CoreFoundation.tbd" )
patch_dyld64 "$OUT/gpu_games_camera_vtd"
codesign -f -s - "$OUT/gpu_games_camera_vtd"

echo "=== Build complete (BUILT, NOT VERIFIED ON DEVICE) ==="
ls -la "$OUT"
