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

# Builds the r20-draft arm64 daemons (skeuse_bbd, skeuse_gsad, skeuse_webd) into tools/ondevice/out.
# No iOS SDK here, so stub .tbd files are generated from each object's undefined symbols (CF*/kCF* ->
# CoreFoundation, everything else -> libSystem). shortcut: symbol->dylib mapping is a guess, verify against the
# iOS 10.2.1 arm64 DSC (work/team/r21_cover.md) before trusting it on a phone; upgrade when we have a real SDK.
set -e
cd "$(dirname "$0")"; mkdir -p out
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
for t in ${SKEUSE_ONLY:-skeuse_bbd skeuse_gsad skeuse_webd}; do
  xcrun clang -target arm64-apple-ios10.0 -O1 -fblocks -fno-stack-protector -Wall -c $t.c -o $T/$t.o 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
  nm -u $T/$t.o | sed 's/^ *//' | sort -u > $T/undef.txt
  python3 - "$T" <<'PY'
import sys
T=sys.argv[1]; syms=[l.strip() for l in open(T+"/undef.txt") if l.strip()]
cf=[s for s in syms if s.startswith(("_CF","_kCF","___CF"))]; sy=[s for s in syms if s not in cf]+["dyld_stub_binder"]
def w(n,i,ss):
    open(f"{T}/{n}.tbd","w").write("--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\ninstall-name: %s\nexports:\n  - targets: [ arm64-ios ]\n    symbols: [ %s ]\n...\n"%(i,", ".join(ss)))
w("libSystem","/usr/lib/libSystem.B.dylib",sy)
if cf: w("CoreFoundation","/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation",cf)
PY
  xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main -o out/$t $T/$t.o $T/libSystem.tbd $( [ -f $T/CoreFoundation.tbd ] && echo $T/CoreFoundation.tbd )
  python3 - out/$t <<'PY'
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
  rm -f $T/CoreFoundation.tbd
  if [ $t = skeuse_gsad ]; then
    cat > $T/gsad.ent <<'EOF'
<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd"><plist version="1.0"><dict><key>com.apple.authkit.client.internal</key><true/><key>adi-client</key><string>572356293</string></dict></plist>
EOF
    codesign -f -s - --entitlements $T/gsad.ent out/$t
  else codesign -f -s - out/$t; fi
done
ls -la out/skeuse_bbd out/skeuse_gsad out/skeuse_webd
