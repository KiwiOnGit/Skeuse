#!/bin/bash
# Build the iPhone 6s-only iOS 6 layout corrections.
# Output is generated locally from source and is not committed.
set -euo pipefail
cd "$(dirname "$0")"
OUT="${1:-../deploy/layoutfix6s}"
mkdir -p "$OUT"
if [ -z "${THEOS:-}" ]; then
    echo "THEOS must point to a Theos installation with an iOS 9.3 SDK" >&2
    exit 1
fi

make -C layoutfix6s THEOS="$THEOS" TARGET_CODESIGN="${TARGET_CODESIGN:-codesign}" \
    TARGET_CODESIGN_FLAGS="${TARGET_CODESIGN_FLAGS:---force -s -}" all
cp layoutfix6s/.theos/obj/debug/Skeuse6sLayoutFix.dylib "$OUT/"
cp Skeuse6sLayoutFix.plist "$OUT/"
echo "built $OUT/Skeuse6sLayoutFix.dylib + Skeuse6sLayoutFix.plist"
