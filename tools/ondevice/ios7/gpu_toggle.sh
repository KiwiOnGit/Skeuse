#!/bin/bash
# gpu_toggle.sh on|off: flips the iOS 7 shared cache between its stock OpenGLES image and the on-disk Metal-backed OpenGLES stack (staged by
# gpu_push.sh + gpu_push_gles.sh). "on" renames the cache's OpenGLES LC_ID path (OpenGLES -> OpenGL6S, 2 bytes at file offsets 58070809 and
# 58070828 of the stock 7.1.2 iPhone5,1 cache) so dyld loads /System/Library/Frameworks/OpenGLES.framework/OpenGLES from disk. A running
# system keeps its mapped cache: the change takes effect per process with DYLD_SHARED_REGION=private, and for every process after the next boot.
set -e
c=6; [ "$1" = off ] && c=E
[ "$1" = on ] || [ "$1" = off ] || { sed -n 2,6p "$0"; exit 1; }
(printf 'C=/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s; for o in 58070809 58070828; do printf %s | dd of=$C bs=1 seek=$o count=1 conv=notrunc 2>/dev/null; dd if=$C bs=1 skip=$o count=1 2>/dev/null; echo; done; sync\n' "$c"; sleep 4; printf 'exit\n') | nc 127.0.0.1 2323 | tr -cd '\11\12\15\40-\176'
