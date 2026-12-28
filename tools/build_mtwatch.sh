#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.

# Builds skeuse_mtwatch (armv7s), the touch controller power helper. Same recipe as ondevice/build.sh, alone, so
# port_rootfs_6s.py can build it. Usage: tools/build_mtwatch.sh [OUT]
set -e
cd "$(dirname "$0")/ondevice"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
OUT=${1:-out/skeuse_mtwatch}
mkdir -p "$(dirname "$OUT")"
xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fno-builtin -fno-stack-protector -D_FORTIFY_SOURCE=0 \
  -c skeuse_mtwatch.c -o "$T/m.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
xcrun ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main -o "$OUT" "$T/m.o" tbd/*.tbd
codesign -f -s - "$OUT"
echo "built $OUT"
