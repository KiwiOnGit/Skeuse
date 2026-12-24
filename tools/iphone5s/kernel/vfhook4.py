#!/usr/bin/env python3
"""Diagnostic n51 kernel: report every fatal user data abort with registers.
Replaces `bl exception_triage` at 0x718ca8c (user abort handler's only raise site;
its return address is in the panic backtrace) with a cave that panics.
Input: clean kernel. Output: kernels/n51.diag.raw (clean kernel is not touched)."""
import sys
sys.path.insert(0,__import__("os").path.expanduser("~/skeuse5s/sysroot/usr/lib/python3/dist-packages"))
import importlib.util,struct
from capstone import *
s=importlib.util.spec_from_file_location("pk","repo_parent/Skeuse/tools/port_kernel_n71.py")
pk=importlib.util.module_from_spec(s); s.loader.exec_module(pk)
K=0xfffffff000000000
SITE,TRIAGE,PANIC,CAVE=K+0x718ca8c,K+0x70abf10,K+0x70aac30,K+0x74fc76c
O=bytearray(open(sys.argv[1],"rb").read()); g=pk.segments(bytes(O)); clean=bytes(O)
def v2f(v):
    for n,vm,vs,fo,fs in g:
        if fs and vm<=v<vm+fs: return v-vm+fo
    raise SystemExit("bad va")
bl=lambda a,t:0x94000000|(((t-a)>>2)&0x3ffffff)
ldur=lambda rt,rn,o:0xF8400000|((o&0x1ff)<<12)|(rn<<5)|rt
ldrw=lambda rt,rn,o:0xB9400000|((o//4)<<10)|(rn<<5)|rt
strx=lambda rt,o:0xF9000000|((o//8)<<10)|(31<<5)|rt
# saved state32: r0..r12 @8, sp 3c, lr 40, pc 44, cpsr 48, far 4c, esr 50
fields=[0x50,0x4c,0x44,0x40,0x3c,0x48]+[8+4*i for i in range(13)]
FMT=(b"SKEUSE ABORT code=0x%llx esr=0x%llx\nfar=0x%llx pc=0x%llx lr=0x%llx\n"
     b"sp=0x%llx cpsr=0x%llx\nr0-3 %llx %llx %llx %llx\nr4-7 %llx %llx %llx %llx\n"
     b"r8-12 %llx %llx %llx %llx %llx\n\0")
assert FMT.count(b"%llx")==len(fields)+1
PID=K+0x73992e0
pre=[0xD100C3FF,0xA9000000|(1<<10)|(31<<5)|30]
pre.append(bl(CAVE+8,PID))
pre+=[0xA9400000|(1<<10)|(31<<5)|30,0x9100C3FF,0x7100041F,0x54000000|(5<<5),0x52800020,0x52800042,0xD538D083]
pre.append(0x14000000|(((TRIAGE-(CAVE+40))>>2)&0x3ffffff))
c=pre+[0xD1000000|(0xa0<<10)|(31<<5)|31, ldur(9,29,-8), ldur(10,29,-0x68), strx(10,0)]
for i,o in enumerate(fields): c+= [ldrw(10,9,o), strx(10,8*(i+1))]
n=len(c)+2; d=(n-len(c))*4
c.append(0x10000000|((d>>2)<<5)); c.append(bl(CAVE+4*len(c),PANIC))
blob=b"".join(struct.pack("<I",w) for w in c)+FMT
cf,sf=v2f(CAVE),v2f(SITE)
assert not any(O[cf:cf+len(blob)]),"cave in use"
assert struct.unpack_from("<I",O,sf)[0]==bl(SITE,TRIAGE),"unexpected site"
O[cf:cf+len(blob)]=blob; O[sf:sf+4]=struct.pack("<I",bl(SITE,CAVE))
open("kernels/n51.diag.raw","wb").write(O)
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
for a,l in ((SITE,4),(CAVE,4*n)):
    for i in md.disasm(bytes(O[v2f(a):v2f(a)+l]),a): print("  %x %-5s %s"%(i.address-K,i.mnemonic,i.op_str))
print(FMT.decode())
diff=[i for i in range(len(O)) if O[i]!=clean[i]]
assert all(cf<=i<cf+len(blob) or sf<=i<sf+4 for i in diff); print("only site+cave changed:",len(diff),"bytes")
