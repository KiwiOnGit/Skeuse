import struct,sys
for p in sys.argv[1:]:
    d=open(p,"rb").read(); print(p.split("/")[-1],len(d)); o=28
    for _ in range(struct.unpack_from("<I",d,16)[0]):
        k,s=struct.unpack_from("<2I",d,o)
        if k in(0xc,0xd,0x80000018,0x8000001f,0x23): x=o+struct.unpack_from("<I",d,o+8)[0]; print("  ",hex(k),d[x:d.find(b"\0",x)].decode())
        if k==1: print("   seg",d[o+8:o+24].rstrip(b"\0").decode(),[hex(v) for v in struct.unpack_from("<4I",d,o+24)])
        o+=s
