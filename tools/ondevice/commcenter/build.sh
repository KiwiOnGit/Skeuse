#!/bin/sh
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
# Optional MobileSubstrate extensions. Use an iOS 6 SDK and armv7s compiler.
set -eu
cd "$(dirname "$0")"
out=../out/commcenter
mkdir -p "$out"
for src in SkeuseCTShared.m SkeuseCTSignal.c; do
    name=${src%.*}
    "${CC:-clang}" -target armv7s-apple-ios6.0 -isysroot "${SDKROOT:?set SDKROOT to the iOS 6 SDK}" \
        -marm -O2 -fblocks -dynamiclib -framework Foundation -framework CoreTelephony \
        -framework CoreFoundation -lobjc -install_name "/Library/MobileSubstrate/DynamicLibraries/$name.dylib" \
        -o "$out/$name.dylib" "$src"
    ldid -S "$out/$name.dylib"
    cp "$name.plist" "$out/"
done
