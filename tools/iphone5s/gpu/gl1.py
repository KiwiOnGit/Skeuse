import struct,sys,re,mmap
def cache(p):
    f=open(p,"rb"); d=mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ)
    mo,mc,io,ic=struct.unpack_from("<4I",d,16)
    M=[struct.unpack_from("<QQQII",d,mo+32*i) for i in range(mc)]
    def off(v):
        for a,s,o,_,_ in M:
            if a<=v<a+s: return v-a+o
    I={}
    for i in range(ic):
        a,_,_,po,_=struct.unpack_from("<QQQII",d,io+32*i); n=d[po:d.find(b"\0",po)].decode(); I[n]=a
    return d,off,I,M
def info(c,n):
    d,off,I,M=c; h=off(I[n]); m,_,_,_,nc,_,_=struct.unpack_from("<7I",d,h); o=h+28; deps=[];u="";segs=[]
    for _ in range(nc):
        k,s=struct.unpack_from("<2I",d,o)
        if k in(0xc,0x80000018,0x8000001f,0x23): x=o+struct.unpack_from("<I",d,o+8)[0]; deps.append(d[x:d.find(b"\0",x)].decode())
        if k==0x1b: u=d[o+8:o+24].hex()
        if k==1:
            nm=d[o+8:o+24].rstrip(b"\0").decode(); va,vs,fo,fs=struct.unpack_from("<4I",d,o+24); segs.append((nm,hex(va),vs))
        o+=s
    return u,deps,segs
W="work/mnt_ios10%s/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"
A7=cache(W%"_5s"); A9=cache(W%"")
rx=re.compile(r"AGX|OpenGLES|GLEngine|GFXShared|GLProgramm|IOAccelerator|Metal|GPUComp|CVM|GLVM|LLVM|libGPU",re.I)
for nm,c in(("5s",A7),("SE",A9)):
    print("=====",nm); 
    for n in sorted(c[2]):
        if rx.search(n): print(info(c,n)[0][:8],hex(c[2][n]),n)
print("== deps")
for n in sorted(A7[2]):
    if re.search(r"AGXGLDriver|AGXCompilerConn|OpenGLES.framework/(OpenGLES|GLEngine|libGFX|libGLP)|IOAccelerator$",n):
        u,dep,seg=info(A7,n); print(n,u); print("   segs",seg); [print("    ",x) for x in dep]
