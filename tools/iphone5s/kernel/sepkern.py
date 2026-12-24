"""One-off n51 kernel: AppleSEPUserClient call 7 (boot-time loader) sleeps; call 8 = plain restore-mode load."""
exec(open("disp2.py").read().split('for n,k in((')[0])
import struct
src=open("kernels/n51.skeuse.raw","rb").read(); O=bytearray(src)
IOSLEEP=K+0x74652e0; b=lambda a,t:0x14000000|(((t-a)>>2)&0x3ffffff)
def ins(a): 
    f=T.f(a); i=next(md.disasm(src[f:f+4],a)); return i.mnemonic+" "+i.op_str
P=[(K+0x657552c,"ldr x0, [x0, #0xd8]",0x12B00000),(K+0x6575530,"ldr x1, [x2, #0x40]",b(K+0x6575530,IOSLEEP)),(K+0x6575550,"mov w3, #1",0x52800003),(K+0x6579e88,"bl #"+hex(K+0x65822ec),0xD503201F)]
for a,want,w in P:
    got=ins(a); assert got==want or (want.startswith("mov") and got in("mov w3, #1","orr w3, wzr, #1")),(hex(a),got)
    struct.pack_into("<I",O,T.f(a),w)
d=[i for i in range(0,len(src),4) if src[i:i+4]!=bytes(O[i:i+4])]; assert len(d)==4 and len(O)==len(src)
open("kernels/n51.sep.raw","wb").write(O)
for a,l in((K+0x657552c,16),(K+0x6575540,24),(K+0x6579e7c,48)):
    for i in md.disasm(bytes(O[T.f(a):T.f(a)+l]),a): print("  %x %s %s"%(i.address-K,i.mnemonic,i.op_str))
