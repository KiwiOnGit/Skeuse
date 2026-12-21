#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone 6s (N71AP).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.

# Builds libSkeuSEZoom.dylib (armv7s): hardware-scaled Display Zoom (640x1136 ->
# 750x1334) injected only into com.apple.backboardd on iPhone 6s.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
OUT=${1:-ondevice/out/libSkeuSEZoom.dylib}
mkdir -p "$(dirname "$OUT")"
xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector -Wall \
  -c ondevice/skeuse_6s_zoom.c -o "$T/z.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
  -install_name /usr/lib/libSkeuSEZoom.dylib \
  -compatibility_version 1.0 -current_version 1.0 \
  -o "$OUT" "$T/z.o" compat_tbd/libSystem.tbd
codesign -f -s - "$OUT"
echo "built $OUT"
