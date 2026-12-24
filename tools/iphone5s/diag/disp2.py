import re,struct,importlib.util
from capstone import *
s=importlib.util.spec_from_file_location("pk","repo_parent/Skeuse/tools/port_kernel_n71.py");pk=importlib.util.module_from_spec(s);s.loader.exec_module(pk)
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM);md.skipdata=True;K=0xfffffff000000000
class I:
    def __init__(s,p): s.d=open(p,"rb").read(); s.g=pk.segments(s.d)
    def f(s,v): return next((v-vm+fo for n,vm,vs,fo,fs in s.g if fs and vm<=v<vm+fs),None)
    def v(s,f): return next((vm+f-fo for n,vm,vs,fo,fs in s.g if fs and fo<=f<fo+fs),None)
    def cs(s,v):
        f=s.f(v)
        if f is None: return None
        e=s.d.find(b"\0",f,f+90); t=s.d[f:e] if e>0 else b""
        return t.decode() if len(t)>3 and all(32<=c<127 or c==10 for c in t) else None
    def dis(s,a,b):
        reg={}
        f=s.f(a)
        for i in md.disasm(s.d[f:f+b-a],a):
            c=""
            o=i.op_str.split(", ")
            if i.mnemonic in("adrp","adr"): reg[o[0]]=int(o[1][1:],16); c=s.cs(reg[o[0]]) if i.mnemonic=="adr" else ""
            elif i.mnemonic=="add" and len(o)==3 and o[1] in reg and o[2][0]=="#": reg[o[0]]=reg[o[1]]+int(o[2][1:],16); c=s.cs(reg[o[0]])
            print("  %x %-6s %s%s"%(i.address-K,i.mnemonic,i.op_str.replace("0xfffffff00","0x"),"   ; %r"%c if c else ""))
    def xref(s,t):
        r=[]
        for n,vm,vs,fo,fs in s.g:
            if n not in("__TEXT_EXEC","__PLK_TEXT_EXEC"): continue
            W=struct.unpack_from("<%dI"%(fs//4),s.d,fo)
            for i,w in enumerate(W):
                if w&0x1f000000!=0x10000000: continue
                imm=((w>>5)&0x7ffff)<<2|(w>>29)&3; imm-=(imm>>20)<<21; a=vm+4*i
                if w>>31==0:
                    if a+imm==t: r.append(a)
                elif (a&~0xfff)+(imm<<12)==t&~0xfff:
                    for j in range(i+1,min(i+6,len(W))):
                        x=W[j]
                        if x&0xffc00000==0x91000000 and (x>>5)&31==w&31 and (x>>10)&0xfff==t&0xfff: r.append(vm+4*j)
        return r
A,T=I("kernels/n69.raw"),I("kernels/n51.raw")
for n,k in(("n69",A),("n51",T)):
    for name in(b"iomfb_pa",):
        i=-1
        while (i:=k.d.find(b"\0"+name+b"\0",i+1))>=0:
            q=k.v(i+1); x=k.xref(q); print(n,name,"%x"%(q-K),[hex(z-K) for z in x])
            if n=="n51":
                for z in x: k.dis(z-0x2c,z+0xb0); print("  ----")
# where is that flag consumed? find `mov wN,#off` for flag offset in both
def flag(k,z):
    f=k.f(z)
    for i in md.disasm(k.d[f:f+0x60],z):
        if i.mnemonic=="strb": return i
q=T.d.find(b"\0iomfb_pa\0")
# IOMFB user client swap_end + translator caves on n51 patched kernel
O=I("kernels/n51.skeuse.raw")
print("== n51 swap_end (patched)"); O.dis(K+0x6967b20,K+0x6967c00)
print("== n51 cave 68688c0"); O.dis(K+0x6e688c0,K+0x6e689d4)
print("== n51 sel3/vsync region"); O.dis(K+0x6967ad8,K+0x6967b20)
P=bytearray(A.d)
for o,x in pk.runs(open("release/skeuse-kernel.delta","rb").read()): P[o:o+len(x)]=x
A.d=bytes(P)
print("== n69 cave 6e528c0"); A.dis(K+0x6e528c0,K+0x6e529d4)
