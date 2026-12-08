#!/bin/sh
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

# jailbreak_compat_hook.sh — Opt-in APT/dpkg & launchd hook for 16KB Mach-O segalign patching
# Project SkeuSE — BUILT, NOT VERIFIED ON DEVICE.
# Uses ONLY full binary paths and POSIX /bin/sh built-ins (NO grep/sed/awk).
# Off-switch: touch /private/var/tmp/skeuse_no_jb_segalign

[ -f /private/var/tmp/skeuse_no_jb_segalign ] && exit 0

SEG_TOOL=""
if [ -x /usr/local/bin/jailbreak_compat_segalign32 ]; then
    SEG_TOOL="/usr/local/bin/jailbreak_compat_segalign32"
elif [ -x /usr/local/bin/jailbreak_compat_segalign ]; then
    SEG_TOOL="/usr/local/bin/jailbreak_compat_segalign"
else
    exit 0
fi

# 1. Pattern-patch SubstrateLoader.dylib (both 32-bit armv6 and 64-bit arm64 slices)
SL="/Library/Frameworks/CydiaSubstrate.framework/Libraries/SubstrateLoader.dylib"
if [ -f "$SL" ]; then
    "$SEG_TOOL" --patch-substrate --quiet "$SL" || true
fi

# 2. Losslessly realign 4K fat slice offsets & __LINKEDIT segments on newly installed tweaks/bundles
for d in \
    /Library/MobileSubstrate/DynamicLibraries \
    /Library/PreferenceBundles \
    /Library/Switches \
    /Library/WeeLoader/Plugins
do
    [ -d "$d" ] || continue
    "$SEG_TOOL" --dir --quiet "$d" || true
done

exit 0
