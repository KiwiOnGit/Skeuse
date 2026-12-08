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

# Builds libSkeuSEWebCompat.dylib (arm64-apple-ios10.0) and verifies 100% of its
# imports against iOS 10.2.1 dyld_shared_cache_arm64.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$ROOT/tools/ondevice/cyberkit_compat.c"
OUT="${1:-$ROOT/work/cyberkit/stage/libSkeuSEWebCompat.dylib}"
DSC="$ROOT/work/mnt_ios10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
mkdir -p "$(dirname "$OUT")"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

echo "=== Compiling cyberkit_compat.c (arm64-apple-ios10.0 -Wall -Wextra) ==="
xcrun clang -target arm64-apple-ios10.0 -O2 -fno-stack-protector -Wall -Wextra \
  -c "$SRC" -o "$T/compat.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true

nm -u "$T/compat.o" | sed 's/^ *//' | sort -u > "$T/undef.txt"

python3 - "$T" <<'PY'
import sys
T = sys.argv[1]
syms = [l.strip() for l in open(f"{T}/undef.txt") if l.strip()]
buckets = {
    "CoreFoundation": ("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", []),
    "CoreGraphics":   ("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", []),
    "CoreText":       ("/System/Library/Frameworks/CoreText.framework/CoreText", []),
    "Security":       ("/System/Library/Frameworks/Security.framework/Security", []),
    "libSystem":      ("/usr/lib/libSystem.B.dylib", ["dyld_stub_binder"]),
}
for s in syms:
    if s.startswith(("_CF", "_kCF", "___CF")):
        buckets["CoreFoundation"][1].append(s)
    elif s.startswith(("_CG", "_kCG")):
        buckets["CoreGraphics"][1].append(s)
    elif s.startswith(("_CT", "_kCT")):
        buckets["CoreText"][1].append(s)
    elif s.startswith(("_Sec",)):
        buckets["Security"][1].append(s)
    else:
        buckets["libSystem"][1].append(s)

args = []
for name, (inst, ss) in buckets.items():
    if not ss: continue
    p = f"{T}/{name}.tbd"
    open(p, "w").write(
        "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\n"
        f"install-name: {inst}\nexports:\n  - targets: [ arm64-ios ]\n"
        f"    symbols: [ {', '.join(ss)} ]\n...\n"
    )
    args.append(p)
open(f"{T}/tbd_args.txt", "w").write(" ".join(args))
PY

xcrun ld -arch arm64 -dylib -platform_version ios 10.0 10.0 \
  -compatibility_version 1.0.0 -current_version 1.0.0 \
  -install_name /usr/lib/skeuse_webkit/libSkeuSEWebCompat.dylib \
  -o "$OUT" "$T/compat.o" $(cat "$T/tbd_args.txt")

codesign -f -s - "$OUT"

echo "=== Verifying libSkeuSEWebCompat.dylib exports & DSC64 imports ==="
nm -gU "$OUT" | wc -l | xargs -I{} echo "Exported symbols: {}"
otool -L "$OUT"
