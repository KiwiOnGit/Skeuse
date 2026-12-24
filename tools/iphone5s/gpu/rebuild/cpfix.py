"""Redirect iOS 10 commpage reads (0xffff4000) to where iOS 6 has it (0xffff1000). Usage: cpfix.py [-n] files"""
import struct,sys
from capstone import *
dry="-n" in sys.argv; md=Cs(CS_ARCH_ARM,CS_MODE_THUMB); md.skipdata=True
for f in [a for a in sys.argv[1:] if a!="-n"]:
    d=bytearray(open(f,"rb").read()); o=28; txt=[]
    for _ in range(struct.unpack_from("<I",d,16)[0]):
        k,s=struct.unpack_from("<2I",d,o)
        if k==1:
            for j in range(struct.unpack_from("<I",d,o+48)[0]):
                z=o+56+68*j
                if d[z:z+16].rstrip(b"\0")==b"__text": txt.append(struct.unpack_from("<3I",d,z+32))
        o+=s
    n=0
    for a,sz,fo in txt:
        lo={}
        for i in md.disasm(bytes(d[fo:fo+sz]),a):
            if i.mnemonic=="movw": r,v=i.op_str.split(", #"); lo[r]=(int(v,0),i.address)
            elif i.mnemonic=="movt":
                r,v=i.op_str.split(", #")
                if int(v,0)==0xffff and r in lo and 0x4000<=lo[r][0]<0x5000 and i.address-lo[r][1]<64:
                    q=fo+lo[r][1]-a; h1,h2=struct.unpack_from("<2H",d,q); assert (h1&0xfbf0)==0xf240 and h1&15==4
                    print("  ",f.split("/")[-1],hex(lo[r][1]),r,hex(lo[r][0]),"-> 0x1%03x"%(lo[r][0]&0xfff)); struct.pack_into("<H",d,q,(h1&~15)|1); n+=1
        for q in range(fo,fo+sz-3,2):
            v=struct.unpack_from("<I",d,q)[0]
            if v>>12==0xffff4 and q%4==0: print("  ",f.split("/")[-1],"literal?",hex(a+q-fo),hex(v))
    print(f.split("/")[-1],n,"sites"); 
    if n and not dry: open(f,"wb").write(d)
