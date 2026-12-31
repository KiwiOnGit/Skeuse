#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone 6s (N71AP).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.

# Builds libSkeuSE6sVibe.dylib (armv7s): bridges mediaserverd vibration calls to
# the iPhone 6s Taptic Engine (audio-actuator / CS35L19/CS35L21).
set -e
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
OUT=${1:-ondevice/out/libSkeuSE6sVibe.dylib}
mkdir -p "$(dirname "$OUT")"
xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector -Wall \
  -c ondevice/skeuse_6s_vibe.c -o "$T/v.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
  -install_name /usr/lib/libSkeuSE6sVibe.dylib \
  -compatibility_version 1.0 -current_version 1.0 \
  -o "$OUT" "$T/v.o" compat_tbd/libSystem.tbd compat_tbd/CoreFoundation.tbd compat_tbd/CoreMedia.tbd
codesign -f -s - "$OUT"
echo "built $OUT"
