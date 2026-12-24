exec(open("gl1.py").read().split('for nm,c in((')[0])
def syms(c,n):
    d,off,I,M=c; h=off(I[n]); nc=struct.unpack_from("<I",d,h+16)[0]; o=h+28; st=dy=None; dep=[]
    for _ in range(nc):
        k,s=struct.unpack_from("<2I",d,o)
        if k==2: st=struct.unpack_from("<4I",d,o+8)
        if k==0xb: dy=struct.unpack_from("<18I",d,o+8)
        if k in(0xc,0x80000018,0x8000001f,0x23): x=o+struct.unpack_from("<I",d,o+8)[0]; dep.append(d[x:d.find(b"\0",x)].decode())
        o+=s
    so,ns,sto,_=st; ex=set(); im={}
    def nm(i): x=struct.unpack_from("<I",d,so+12*i)[0]; e=d.find(b"\0",sto+x); return d[sto+x:e].decode()
    for i in range(dy[2],dy[2]+dy[3]): ex.add(nm(i))
    for i in range(dy[4],dy[4]+dy[5]):
        ord_=struct.unpack_from("<H",d,so+12*i+6)[0]>>8; im[nm(i)]=dep[ord_-1] if 0<ord_<=len(dep) else str(ord_)
    return ex,im
C6=cache("work/mnt_ios6/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s")
have=set()
for n in C6[2]:
    try: have|=syms(C6,n)[0]
    except Exception as e: pass
print("ios6 exports",len(have))
new=["AGXGLDriver.bundle/AGXGLDriver","AGXCompilerConnection","libGPUSupportMercury.dylib","OpenGLES.framework/GLEngine.bundle/GLEngine"]
F={k:[n for n in A7[2] if n.endswith(k)][0] for k in new}
for k,n in F.items():
    ex,im=syms(A7,n); print("=====",k,"exports",len(ex),"imports",len(im))
    if len(ex)<140 and "Engine" not in k: print("  exports:"," ".join(sorted(ex))[:2500])
    by={}
    for s,l in im.items(): by.setdefault(l.split("/")[-1],[]).append(s)
    for l,v in sorted(by.items()):
        miss=[s for s in v if s not in have]
        print("  %-26s %3d missing in iOS 6: %s"%(l,len(v)," ".join(sorted(miss))[:900]))
