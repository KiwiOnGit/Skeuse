import sys,types,importlib.util,struct
import numpy as np
sp=importlib.util.spec_from_file_location("pk","repo_parent/Skeuse/tools/port_kernel_n71.py");pk=importlib.util.module_from_spec(sp);sp.loader.exec_module(pk)
from capstone import *
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
S=open("kernels/n69.raw","rb").read();T=open("kernels/n51.raw","rb").read()
R=pk.runs(open("release/skeuse-kernel.delta","rb").read());Q=pk.runs(open("kernels/n51.auto.delta","rb").read())
_,rs=pk.kext_map(S);_,rt=pk.kext_map(T)
wS,mS=pk.masked(S);wT,mT=pk.masked(T)
assert len(R)==len(Q)
def f2v(b,f):
    for n,vm,vs,fo,fs in pk.segments(b):
        if fs and fo<=f<fo+fs:return vm+f-fo
bad=0
for (o,x),(o2,y) in zip(R,Q):
    n=len(x);z=S[o:o+n].count(0)>=0.9*n and n>=16
    a,b=o//4,(o+n+3)//4;d=(o2-o)//4
    c=16
    inside=(mS[a:b]==mT[a+d:b+d]).mean() if (o2-o)%4==0 else -1
    ctx=np.r_[mS[a-c:a],mS[b:b+c]]==np.r_[mT[a+d-c:a+d],mT[b+d:b+d+c]] if (o2-o)%4==0 else np.array([0])
    ks,kt=pk.owner(rs,o),pk.owner(rt,o2)
    zt=T[o2:o2+n].count(0)/n
    ok=(ks==kt) and ((z and zt>=0.99) or (inside==1 and ctx.mean()>=0.8))
    bad+=not ok
    print(f"{'ok ' if ok else 'BAD'} {o:#9x}->{o2:#9x} len {n:6d} {'cave' if z else 'code'} inside {inside:.2f} ctx {ctx.mean():.2f} zeroT {zt:.2f} {ks[0].split('.')[-1]}/{ks[1]} -> {kt[0].split('.')[-1]}/{kt[1]} va {f2v(T,o2) or 0:#x}")
print("runs",len(R),"suspect",bad)
