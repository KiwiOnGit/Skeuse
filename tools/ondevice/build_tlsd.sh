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

# Builds out/skeuse_tlsd (arm64, iOS 10 ABI, runs under /usr/lib/dyld64): skeuse_tlsd.c + BearSSL (tools/ondevice/bearssl, MIT).
# Links only libSystem (stub tbd generated from the undefined symbols, as build_r21.sh). Built, not verified on device.
set -e
cd "$(dirname "$0")"; mkdir -p out
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
for f in $(find bearssl/src -name "*.c"); do
  xcrun clang -target arm64-apple-ios10.0 -O2 -w -fno-stack-protector -Ibearssl/src -Ibearssl/inc -c "$f" -o "$T/$(echo $f | tr / _).o"
done
xcrun clang -target arm64-apple-ios10.0 -O1 -Wall -fno-stack-protector -c skeuse_tlsd.c -o $T/skeuse_tlsd.o 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
nm -u $T/*.o | grep -v ":$" | sed 's/^ *//' | sort -u > $T/undef_all.txt
nm -g --defined-only $T/*.o | awk 'NF==3{print $3}' | sort -u > $T/def.txt
comm -23 $T/undef_all.txt $T/def.txt > $T/undef.txt
python3 - "$T" <<'PY'
import sys
T=sys.argv[1]; sy=[l.strip() for l in open(T+"/undef.txt") if l.strip()]+["dyld_stub_binder"]
open(T+"/libSystem.tbd","w").write("--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\ninstall-name: /usr/lib/libSystem.B.dylib\nexports:\n  - targets: [ arm64-ios ]\n    symbols: [ %s ]\n...\n"%", ".join(sy))
PY
xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main -o out/skeuse_tlsd $T/*.o $T/libSystem.tbd
python3 - out/skeuse_tlsd <<'PY'
import struct, sys
p=sys.argv[1]; b=bytearray(open(p,"rb").read()); n=struct.unpack_from("<I",b,16)[0]; off=32
for _ in range(n):
    cmd,sz=struct.unpack_from("<II",b,off)
    if cmd==0xe:
        no=struct.unpack_from("<I",b,off+8)[0]; new=b"/usr/lib/dyld64\0"
        assert b[off+no:off+no+14]==b"/usr/lib/dyld\0"; b[off+no:off+sz]=new.ljust(sz-no,b"\0"); break
    off+=sz
else: sys.exit("no LC_LOAD_DYLINKER")
open(p,"wb").write(b)
PY
codesign -f -s - out/skeuse_tlsd
ls -la out/skeuse_tlsd; otool -L out/skeuse_tlsd
