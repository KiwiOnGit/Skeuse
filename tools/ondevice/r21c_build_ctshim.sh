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

set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
work="$root/work/team/r21c_ctshim"
source_file="$root/tools/ondevice/r21c_ctshim.c"
cache="$root/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"
plist="$root/deploy/r21c_ctshim/com.skeuse.r21c.ctshim.plist"
scratch="$(mktemp -d "$work/build.XXXXXXXX")"
trap 'rm -rf "$scratch"' EXIT

if [[ $# -gt 1 || ( $# -eq 1 && "$1" != "--test" ) ]]; then
    echo "Usage: $0 [--test]" >&2
    exit 2
fi

xcrun clang -target armv7s-apple-ios6.0 -isysroot / -marm -ffreestanding \
    -fblocks -fno-stack-protector -Os -Wall -Wextra -Werror -DR21C_IOS6 \
    -c "$source_file" -o "$scratch/ctshim.o"
python3 "$work/verify_exports.py" "$cache" "$scratch/ctshim.o" "$scratch/libSystem.tbd"
xcrun ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main \
    -o "$scratch/r21c_ctshim" "$scratch/ctshim.o" "$scratch/libSystem.tbd"
codesign --force -s - --digest-algorithm=sha1,sha256 "$scratch/r21c_ctshim"
codesign --verify --strict "$scratch/r21c_ctshim"
file "$scratch/r21c_ctshim"
otool -L "$scratch/r21c_ctshim"
plutil -lint "$plist"

if [[ $# -eq 1 ]]; then
    xcrun clang -fblocks -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        "$work/test_ctshim.c" -o "$scratch/test_ctshim"
    UBSAN_OPTIONS=halt_on_error=1 "$scratch/test_ctshim"
fi

# Publish only after the build, verification and any requested tests succeed.
mv "$scratch/r21c_ctshim" "$work/r21c_ctshim"
echo "$work/r21c_ctshim (built, not verified on device)"
