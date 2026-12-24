cd ~/skeuse5s/glc; B=~/skeuse5s/tc/linux/iphone/bin
cat > sys6.tbd <<'T'
--- !tapi-tbd
tbd-version: 4
targets: [ armv7s-ios ]
install-name: /usr/lib/libSystem.B.dylib
exports:
  - targets: [ armv7s-ios ]
    symbols: [ _socket, _connect, _close, _read, _write, _malloc, _free, _setsockopt, _memcpy, _memset, _xpc_dictionary_create, _xpc_dictionary_get_data,
               _xpc_dictionary_get_uint64, _xpc_dictionary_set_data, _xpc_dictionary_set_bool, dyld_stub_binder ]
...
T
$B/ld -arch armv7s -dylib -platform_version ios 6.0 6.0 -install_name /usr/lib/libSkeuSEGLC.dylib -compatibility_version 1.0 -current_version 1.0 -o libSkeuSEGLC.dylib c.o sys6.tbd 2>&1 | grep -v "not found for option"
$B/ldid -S libSkeuSEGLC.dylib; python3 -I /tmp/deps.py libSkeuSEGLC.dylib; nm libSkeuSEGLC.dylib 2>/dev/null | grep " [TDSC] " | wc -l
cd ~/skeuse5s; . ./env.sh; cd work/gpu_A7gl; export PATH=$PWD/bin:$PATH; rm -rf deploy
python3 -I - <<'P'
import re
C='''    ("/System/Library/PrivateFrameworks/AGXCompilerConnection.framework/AGXCompilerConnection",
     "deploy/se_hardware/System/Library/PrivateFrameworks/AGXCompilerConnection.framework/AGXCompilerConnection"),
'''
for p,k in(("tools/extract_gles10.py","GLES10_TARGETS = [\n"),("tools/rebuild_gpu_dyld_info.py","\nTARGETS = [\n")):
    s=open(p).read()
    if "AGXCompilerConnection" not in s: assert s.count(k)==1; s=s.replace(k,k+C); open(p,"w").write(s)
p="tools/link_se_gpu_compat.py"; s=open(p).read()
i=s.index("COMPAT_PATH ="); j=s.index("}\n",i)+2
s=s[:i]+'''COMPAT_PATH = b"/usr/lib/libSkeuSEGLC.dylib"
COMPAT_SYMS = {b"_xpc_connection_create", b"_xpc_connection_set_event_handler", b"_xpc_connection_resume", b"_xpc_connection_cancel",
    b"_xpc_connection_send_message_with_reply_sync", b"__os_activity_create", b"__os_activity_current", b"_os_activity_scope_enter",
    b"_os_activity_scope_leave", b"__os_trace_with_buffer", b"_MGGetBoolAnswer", b"_fscache_open_with_key", b"_fscache_get_cache_keys", b"_fscache_maps_async"}
'''+s[j:]; open(p,"w").write(s)
P
D=deploy/se_hardware/System/Library
mkdir -p $D/{Extensions/AGXGLDriver.bundle,PrivateFrameworks/{GPUSupport,AGXCompilerConnection,IOAccelerat10,GPUCompiler}.framework,Frameworks/Metal.framework}
F="$D/Extensions/AGXGLDriver.bundle/AGXGLDriver $D/PrivateFrameworks/GPUSupport.framework/libGPUSupportMercur1.dylib $D/PrivateFrameworks/AGXCompilerConnection.framework/AGXCompilerConnection"
python3 tools/extract_gles10.py && python3 tools/link_se_gpu_compat.py $F && python3 tools/rebuild_gpu_dyld_info.py && python3 tools/compact_gpu_dylib.py $F || exit 1
~/skeuse5s/venv/bin/python tools/cpfix.py $F; python3 -I tools/strlast.py $F; for f in $F; do $B/ldid -S $f; done; ls -l $F; python3 -I /tmp/bind.py $F
M=~/skeuse5s/work/mnt_ios10_5s/System/Library; cp $M/Extensions/AGXGLDriver.bundle/Info.plist $D/Extensions/AGXGLDriver.bundle/; cp $M/PrivateFrameworks/AGXCompilerConnection.framework/Info.plist $D/PrivateFrameworks/AGXCompilerConnection.framework/
cmp $M/PrivateFrameworks/AGXCompilerCore.framework/AGXCompilerCore ~/skeuse5s/work/stage/System/Library/PrivateFrameworks/AGXCompilerCore.framework/AGXCompilerCore && echo "stage has the 5s compiler core"

