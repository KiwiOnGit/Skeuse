#!/bin/bash
# Skeuse - iOS 6.1.4 on the iPhone 6s family (A9).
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

# Builds the SkeuseTorchFix CydiaSubstrate tweak (armv7s) + its filter plist: lets the video-recording
# LED torch work on the 6s family by answering the thermal-level query Celestial's torch gate makes.
# Installed by tools/port_rootfs_6s.py. See skeuse_torchfix.c.
#
#   tools/build_torchfix.sh [OUTDIR]   # default OUTDIR: ../deploy/torchfix
set -e
cd "$(dirname "$0")"
OUT="${1:-../deploy/torchfix}"
mkdir -p "$OUT"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT

xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fno-stack-protector -fno-builtin -D_FORTIFY_SOURCE=0 \
    -Wall -Wno-incompatible-sysroot -c skeuse_torchfix.c -o "$T/skeuse_torchfix.o"

xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
    -install_name /Library/MobileSubstrate/DynamicLibraries/SkeuseTorchFix.dylib \
    -compatibility_version 1.0 -current_version 1.0 \
    -o "$OUT/SkeuseTorchFix.dylib" "$T/skeuse_torchfix.o" -undefined dynamic_lookup compat_tbd/libSystem.tbd
codesign -f -s - "$OUT/SkeuseTorchFix.dylib"

# Substrate filter: mediaserverd only (Celestial's capture stack and the H6ISP plugin live there).
printf '{ Filter = { Executables = ( "mediaserverd" ); }; }\n' > "$OUT/SkeuseTorchFix.plist"

echo "built $OUT/SkeuseTorchFix.dylib + SkeuseTorchFix.plist"
