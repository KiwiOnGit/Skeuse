import struct,sys
def ul(b,p):
    r=s=0
    while 1:
        c=b[p];p+=1;r|=(c&127)<<s;s+=7
        if c<128:return r,p
for f in sys.argv[1:]:
    d=open(f,"rb").read();o=28
    for _ in range(struct.unpack_from("<I",d,16)[0]):
        k,s=struct.unpack_from("<2I",d,o)
        if k in(0x22,0x80000022): di=struct.unpack_from("<10I",d,o+8)
        o+=s
    b=d[di[2]:di[2]+di[3]];p=0;log=[];print(f.split("/")[-1],"bind",di[2:4],"len",len(d))
    while p<len(b):
        q=p;c=b[p];p+=1;op,im=c&0xf0,c&15
        if op==0: log.append((q,"done"));break
        elif op in(0x10,0x30,0x50): a=im
        elif op==0x20: a,p=ul(b,p)
        elif op==0x40: e=b.index(0,p);a=b[p:e];p=e+1
        elif op in(0x60,0x70,0x80,0xa0): a,p=ul(b,p)
        elif op==0x90: a=""
        elif op==0xb0: a=im
        elif op==0xc0: a,p=ul(b,p);x,p=ul(b,p);a=(a,x)
        else: print("  BAD",hex(c),"at",q,"after",log[-8:],b[q-24:q+16].hex());break
        log.append((q,hex(c),a))
    else: print("  ok to end")
    print("  ends",log[-3:])
