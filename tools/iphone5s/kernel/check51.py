# Independent check of the finished kernel: control flow of every changed instruction.
import json,struct,importlib.util,re
from capstone import *
sp=importlib.util.spec_from_file_location("pk","repo_parent/Skeuse/tools/port_kernel_n71.py");pk=importlib.util.module_from_spec(sp);sp.loader.exec_module(pk)
T=open("kernels/n51.raw","rb").read();O=open("kernels/n51.skeuse.raw","rb").read();g=pk.segments(T);_,r=pk.kext_map(T)
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
def f2v(f):
    for n,vm,vs,fo,fs in g:
        if fs and fo<=f<fo+fs:return n,vm+f-fo
    return None,None
def v2f(v):
    for n,vm,vs,fo,fs in g:
        if fs and vm<=v<vm+fs:return n,v-vm+fo
    return None,None
ch=[i for i in range(0,len(T)-3,4) if T[i:i+4]!=O[i:i+4]]
bad=0;br=0;und=0;caves_hit=set();cv=[i for i in ch if T[i:i+4]==b"\0\0\0\0" and f2v(i)[0] in("__TEXT_EXEC","__PLK_TEXT_EXEC")]
for i in ch:
    s,v=f2v(i)
    if s not in("__TEXT_EXEC","__PLK_TEXT_EXEC"):continue
    ins=next(md.disasm(O[i:i+4],v),None)
    if not ins:und+=1;print("undecodable",hex(v),O[i:i+4].hex());continue
    m=re.search(r"#(0xfffffff0[0-9a-f]+)$",ins.op_str)
    if m and ins.mnemonic!="adrp":
        t=int(m[1],16);ts,tf=v2f(t);br+=1
        if tf is None or(ins.mnemonic[0] in"bct" and (ts not in("__TEXT_EXEC","__PLK_TEXT_EXEC") or O[tf:tf+4]==b"\0\0\0\0")):
            bad+=1;print("BAD target",hex(v),ins.mnemonic,ins.op_str,pk.owner(r,i)[0])
print("changed words",len(ch),"cave words",len(cv),"branches/adr checked",br,"bad",bad,"undecodable",und)
