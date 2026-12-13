#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.

# Builds deploy/se_hardware/usr/lib/libSkeuSELockdownShim.dylib (armv7s): forces
# MobileGestalt ShouldHactivate=true so iOS 6 lockdownd locally activates via its
# own short-circuit. Injected only into com.apple.mobile.lockdown by
# prepare_se_rootfs.sh. Same link recipe as build_compat.sh.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
OUT=${1:-../deploy/se_hardware/usr/lib/libSkeuSELockdownShim.dylib}
xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fblocks -fno-stack-protector -Wall \
  -c ondevice/skeuse_lockdownd_shim.c -o "$T/s.o" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
  -install_name /usr/lib/libSkeuSELockdownShim.dylib \
  -compatibility_version 1.0 -current_version 1.0 \
  -o "$OUT" "$T/s.o" compat_tbd/*.tbd
codesign -f -s - "$OUT"
echo "built $OUT"
