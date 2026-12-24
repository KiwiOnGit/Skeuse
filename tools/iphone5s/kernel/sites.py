# Map every changed word of the SE patch separately, by its own surrounding code.
import struct,importlib.util,json,collections
import numpy as np
from capstone import *
sp=importlib.util.spec_from_file_location("pk","repo_parent/Skeuse/tools/port_kernel_n71.py");pk=importlib.util.module_from_spec(sp);sp.loader.exec_module(pk)
S=open("kernels/n69.raw","rb").read();T=open("kernels/n51.raw","rb").read()
R=pk.runs(open("release/skeuse-kernel.delta","rb").read());Q=pk.runs(open("kernels/n51.auto.delta","rb").read())
P=bytearray(S)
for o,x in R:P[o:o+len(x)]=x
_,rs=pk.kext_map(S);_,rt=pk.kext_map(T)
wS,mS=pk.masked(S);wT,mT=pk.masked(T);dm=pk.build_map(mS,mT);NONE=np.iinfo(np.int64).min
wP=np.frombuffer(bytes(P[:len(P)//4*4]),dtype="<u4")
ch=np.nonzero(wP!=wS)[0]
cl=[]
for w in ch.tolist():
    if cl and w-cl[-1][-1]<=4: cl[-1].append(w)
    else: cl.append([w])
auto={}
for (o,x),(o2,_) in zip(R,Q):
    for w in range(o//4,(o+len(x)+3)//4): auto[w]=(o2-o)
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
def va(b,f):
    for n,vm,vs,fo,fs in pk.segments(b):
        if fs and fo<=f<fo+fs:return vm+f-fo
def dis(b,w):
    i=next(md.disasm(b[w*4:w*4+4],va(b,w*4) or 0),None);return f"{i.mnemonic} {i.op_str}" if i else b[w*4:w*4+4].hex()
res=collections.Counter();out=[]
for c in cl:
    a,b=c[0],c[-1]+1
    cave=all(wS[w]==0 for w in c)
    best=None
    cands=collections.Counter()
    for rad in (12,32,96,400):
        d=dm[max(0,a-rad):b+rad];d=d[d!=NONE]
        for k,v in collections.Counter(d.tolist()).most_common(3):cands[k]+=v*(1000//rad)
    if a in auto:cands[auto[a]//4]+=1
    def score(d):
        l=max(0,a-10);h=b+10
        if l+d<0 or h+d>len(mT):return -1
        return (mS[l:h]==mT[l+d:h+d]).mean()
    if cands:best=max(cands,key=lambda d:(round(score(d),2),cands[d]))
    s=score(best) if best is not None else -1
    exact=best is not None and (mS[a:b]==mT[a+best:b+best]).all()
    same=best is not None and best*4==auto.get(a)
    st=("cave" if cave else "ok" if exact and s>=.85 else "weak" if exact else "FAIL")+("" if same else "+porter-wrong")
    res[st]+=1
    out.append(dict(a=a,b=b,words=c,d=best,st=st,score=float(s)))
    if st not in("ok","cave"):
        print(f"{st:20s} {pk.owner(rs,a*4)[0].split('.')[-1]:26s} n69 {va(S,a*4) or 0:#x} -> n51 {(va(T,(a+best)*4) or 0) if best is not None else 0:#x} score {s:.2f} words {len(c)} | n69: {dis(S,a)} | patch: {dis(P,a)} | n51 there: {dis(T,a+best) if best is not None else '-'}")
print(dict(res),"clusters",len(cl))
json.dump(out,open("sites.json","w"))
