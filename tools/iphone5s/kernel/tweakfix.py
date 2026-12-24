#!/usr/bin/env python3
"""Let Cydia tweaks and script-launched apps run (iPhone 5s, iOS 10.2.1 kernel). Port of tools/patch_kernelcache_p30.py.
Per-app container profiles are separate and still apply.
usage: tweakfix.py in.raw out.raw"""
import sys,struct
a=bytearray(open(sys.argv[1],"rb").read())
def off(v):
    n=struct.unpack_from("<I",a,16)[0]; o=32
    for _ in range(n):
        c,s=struct.unpack_from("<2I",a,o)
        if c==0x19:
            vm,vs,fo,fs=struct.unpack_from("<4Q",a,o+24)
            if fs and vm<=v<vm+fs: return v-vm+fo
        o+=s
f=off(0xfffffff00651dc9c); w=struct.unpack_from("<I",a,f)[0]
assert w in(0x320003f5,0x52800015),hex(w)
struct.pack_into("<I",a,f,0x52800015); print("AMFI proc_check_inherit_ipc_ports %08x -> 52800015"%w)
f=off(0xfffffff006388600); assert a[f:f+10].hex()=="0000fa000300fb000000" and a[f+0x7c8:f+0x7d0].hex()=="0100000000000000"
for op,old,name in((13,0xee,"file-map-executable"),(94,0xb6,"process-exec*"),(95,0xb4,"process-exec-interpreter")):
    o=f+10+2*op; w=struct.unpack_from("<H",a,o)[0]; assert w in(old,0xf9),(op,hex(w))
    struct.pack_into("<H",a,o,0xf9); print("platform profile op %d %s %02x -> f9"%(op,name,w))
open(sys.argv[2],"wb").write(a)
