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

# Builds the SkeuseFullScreen CydiaSubstrate tweak (armv7s) + its filter plist: makes apps use the whole
# iPhone 6s panel (375x667pt) instead of the 640x960 letterbox. Stand-alone -- NOT a libSkeuSECompat
# module: that lib's injection does not reach SpringBoard-launched apps (verified), Substrate's
# com.apple.UIKit bundle filter does. 6s-only; installed by tools/port_rootfs_6s.py. See skeuse_fullscreen.c.
#
#   tools/build_fullscreen.sh [OUTDIR]   # default OUTDIR: ../deploy/fullscreen
set -e
cd "$(dirname "$0")"
OUT="${1:-../deploy/fullscreen}"
mkdir -p "$OUT"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT

# -fno-builtin + -D_FORTIFY_SOURCE=0: no printf->puts / __snprintf_chk rewrites (compat_tbd has neither).
for src in skeuse_fullscreen.c skeuse_respring.m skeuse_weather_layout.m skeuse_lockbar_layout.m skeuse_setup_layout.m skeuse_keyboard_layout.m skeuse_wallpaper_heal.m; do
    xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fno-stack-protector -fno-builtin -D_FORTIFY_SOURCE=0 \
        -Wall -Wno-incompatible-sysroot -c "$src" -o "$T/${src%.*}.o"
done

xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
    -install_name /Library/MobileSubstrate/DynamicLibraries/SkeuseFullScreen.dylib \
    -compatibility_version 1.0 -current_version 1.0 \
    -o "$OUT/SkeuseFullScreen.dylib" "$T/skeuse_fullscreen.o" "$T/skeuse_respring.o" "$T/skeuse_weather_layout.o" "$T/skeuse_lockbar_layout.o" "$T/skeuse_setup_layout.o" "$T/skeuse_keyboard_layout.o" "$T/skeuse_wallpaper_heal.o" -undefined dynamic_lookup compat_tbd/*.tbd
codesign -f -s - "$OUT/SkeuseFullScreen.dylib"

# Substrate filter: inject into every UIKit process (the swizzle is a no-op where UIScreen is already full,
# e.g. SpringBoard; Calculator and Notes keep their 568pt layouts).
printf '{ Filter = { Bundles = ( "com.apple.UIKit" ); }; }\n' > "$OUT/SkeuseFullScreen.plist"

echo "built $OUT/SkeuseFullScreen.dylib + SkeuseFullScreen.plist"
