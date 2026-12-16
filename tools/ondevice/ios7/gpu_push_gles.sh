#!/bin/bash
# iOS 7: stages the iOS 10 OpenGL ES-on-Metal stack (relinked OpenGLE1 + AppleMetalGLRenderer) next to the Metal bridge from gpu_push.sh.
set -e
REPO="$(cd "$(dirname "$0")/../../.." && pwd)"; HW="$REPO/deploy/se_hardware"; I10="$REPO/work/mnt_ios10"; OD="$REPO/tools/ondevice/out"; P="$REPO/work/ios7/put.sh"
sh_() { (printf '%s\n' "$1"; sleep ${2:-2}; printf 'exit\n') | nc 127.0.0.1 2323 | tr -cd '\11\12\15\40-\176'; }
sh_ "mkdir -p /System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle /System/Library/Extensions/AppleMetalGLRenderer.bundle" >/dev/null
put() { "$P" "$1" "$2" "${3:-644}" >/dev/null; echo "  $2"; }
F=/System/Library/Frameworks/OpenGLE1.framework
put "$HW/$F/OpenGLE1" $F/OpenGLE1 755
put "$HW/$F/Info.plist" $F/Info.plist 644
put "$HW/$F/GLEngin1.bundle/GLEngin1" $F/GLEngin1.bundle/GLEngin1 755
put "$HW/$F/libGFXShar10.dylib" $F/libGFXShar10.dylib 755
put "$HW/$F/libGLProgrammabilit1.dylib" $F/libGLProgrammabilit1.dylib 755
B=/System/Library/Extensions/AppleMetalGLRenderer.bundle
put "$HW/$B/AppleMetalGLRenderer" $B/AppleMetalGLRenderer 755
put "$HW/$B/default.metallib" $B/default.metallib 644
[ -f "$I10$B/Info.plist" ] && put "$I10$B/Info.plist" $B/Info.plist 644
put "$OD/skeuse_glestest" /private/var/root/skeuse_glestest 755
