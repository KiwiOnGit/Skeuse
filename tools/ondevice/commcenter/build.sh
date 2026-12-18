#!/bin/sh
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
# Build with the same armv7s stubs on Xcode and Linux (clang, cctools ld, ldid).
set -eu
cd "$(dirname "$0")"
out=../out/commcenter
stubs=$(cd ../tbd && pwd)
mkdir -p "$out"
case $(uname -s) in
    Darwin) compile() { xcrun clang "$@"; }
            link_ios() { xcrun ld "$@"; }
            sign_ios() { codesign -f -s - "$1"; } ;;
    Linux)  compile() { "${CC:-clang}" "$@"; }
            link_ios() { "${IOS_LD:-ld}" "$@"; }
            sign_ios() { ldid -S "$1"; } ;;
    *) echo "Unsupported build host" >&2; exit 1 ;;
esac
for src in SkeuseCTShared.m SkeuseCTSignal.c SkeuseCTSMS.c; do
    name=${src%.*}
    compile -target armv7s-apple-ios6.0 -marm -O2 -ffreestanding -fblocks \
        -Wall -Wextra -Werror -Wno-incompatible-sysroot -c "$src" -o "$out/$name.o"
    # Keep CoreTelephony loaded for the constructors' RTLD_NOLOAD lookups.
    link_ios -arch armv7s -platform_version ios 6.0 6.0 -dylib \
        -install_name "/Library/MobileSubstrate/DynamicLibraries/$name.dylib" \
        -o "$out/$name.dylib" "$out/$name.o" Foundation.tbd CoreTelephony.tbd \
        "$stubs/CoreFoundation.tbd" libobjc.tbd "$stubs/libSystem.tbd"
    sign_ios "$out/$name.dylib"
    cp "$name.plist" "$out/"
done

compile -target armv7s-apple-ios6.0 -marm -O2 -ffreestanding -fblocks \
    -Wall -Wextra -Werror -Wno-incompatible-sysroot -c skeuse_data.c -o "$out/skeuse_data.o"
link_ios -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main \
    -o "$out/skeuse_data" "$out/skeuse_data.o" SystemConfiguration.tbd \
    "$stubs/CoreFoundation.tbd" "$stubs/libSystem.tbd"
sign_ios "$out/skeuse_data"
