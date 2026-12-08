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

# Builds the on-device arm64 tools (iOS 10 userland: run with /usr/lib/dyld64 + dyld_shared_cache_arm64,
# kernel group arm64ul). LC_LOAD_DYLINKER is pointed at /usr/lib/dyld64 so iOS 6's /usr/lib/dyld stays.
set -e
cd "$(dirname "$0")"; mkdir -p out
for t in skeuse_mtlcd; do
  xcrun clang -target arm64-apple-ios10.0 -O1 -fblocks -fno-stack-protector -Wall -c $t.c -o out/$t.o 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
  xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main -o out/$t out/$t.o tbd64/*.tbd
  python3 - out/$t <<'PY'
import struct, sys
p = sys.argv[1]; b = bytearray(open(p, "rb").read())
assert struct.unpack_from("<I", b, 0)[0] == 0xfeedfacf
ncmds = struct.unpack_from("<I", b, 16)[0]; off = 32
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0xe:  # LC_LOAD_DYLINKER
        name_off = struct.unpack_from("<I", b, off + 8)[0]
        new = b"/usr/lib/dyld64\0"
        assert b[off + name_off:off + name_off + 14] == b"/usr/lib/dyld\0" and name_off + len(new) <= sz
        b[off + name_off:off + sz] = new.ljust(sz - name_off, b"\0")
        break
    off += sz
else:
    sys.exit("no LC_LOAD_DYLINKER")
open(p, "wb").write(b)
PY
  codesign -f -s - out/$t
done
ls -la out
