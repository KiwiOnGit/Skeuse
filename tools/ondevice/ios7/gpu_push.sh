#!/bin/bash
# iOS 7: stages the arm64 Metal compiler bridge from the (read-only) iOS 6 build outputs and iOS 10 files; the 830 MB arm64 dyld cache goes on /private/var and is symlinked into the system cache dir.
set -e
REPO="$(cd "$(dirname "$0")/../../.." && pwd)"; HW="$REPO/deploy/se_hardware"; I10="$REPO/work/mnt_ios10"; OD="$REPO/tools/ondevice/out"; P="$REPO/work/ios7/put.sh"
sh_() { (printf '%s\n' "$1"; sleep ${2:-2}; printf 'exit\n') | nc 127.0.0.1 2323 | tr -cd '\11\12\15\40-\176'; }
lipo "$I10/usr/lib/dyld" -thin arm64 -output /tmp/dyld64
dirs="/private/var/skeuse64 /System/Library/PrivateFrameworks/AGXCompilerCore.framework /System/Library/Frameworks/Metal.framework /System/Library/Extensions/AGXMetalA9.bundle /System/Library/PrivateFrameworks/IOAccelerat10.framework /System/Library/PrivateFrameworks/GPUCompiler.framework"
sh_ "mkdir -p $dirs" >/dev/null
put() { "$P" "$1" "$2" "${3:-644}" >/dev/null; echo "  $2"; }
put /tmp/dyld64 /usr/lib/dyld64 755
put "$OD/skeuse_mtlcd" /usr/libexec/skeuse_mtlcd 755
put "$OD/skeuse_gputest" /private/var/root/skeuse_gputest 755
(cd "$I10/System/Library/PrivateFrameworks" && find AGXCompilerCore.framework -type f) | while read -r f; do
  m=644; [ -x "$I10/System/Library/PrivateFrameworks/$f" ] && m=755
  d=$(dirname "$f"); sh_ "mkdir -p '/System/Library/PrivateFrameworks/$d'" 1 >/dev/null
  put "$I10/System/Library/PrivateFrameworks/$f" "/System/Library/PrivateFrameworks/$f" $m </dev/null
done
put "$HW/usr/lib/libSkeuSECompat.dylib" /usr/lib/libSkeuSECompat.dylib 755
put "$HW/System/Library/Frameworks/Metal.framework/Metal" /System/Library/Frameworks/Metal.framework/Metal 755
put "$HW/System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9" /System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9 755
put "$HW/System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10" /System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10 755
put "$HW/System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib" /System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib 755
