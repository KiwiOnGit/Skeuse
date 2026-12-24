"""Move LC_SYMTAB's string table to the end of the file: ldid places the signature right after it and drops anything later."""
import struct,sys
for f in sys.argv[1:]:
    d=bytearray(open(f,"rb").read());o=28
    for _ in range(struct.unpack_from("<I",d,16)[0]):
        k,s=struct.unpack_from("<2I",d,o)
        assert k!=0x1d,"already signed"
        if k==2: sy=o
        if k==1 and d[o+8:o+18]==b"__LINKEDIT": le=o
        o+=s
    so,sn=struct.unpack_from("<2I",d,sy+16)
    while len(d)%16: d.append(0)
    n=len(d); d+=d[so:so+sn]
    while len(d)%16: d.append(0)
    struct.pack_into("<2I",d,sy+16,n,len(d)-n)
    va,vs,fo,fs=struct.unpack_from("<4I",d,le+24); fs=len(d)-fo
    struct.pack_into("<4I",d,le+24,va,max(vs,(fs+0x4000+0x3fff)&~0x3fff),fo,fs)
    open(f,"wb").write(d); print(f.split("/")[-1],"strings moved to",hex(n))
