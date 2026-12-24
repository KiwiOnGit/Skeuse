import re,sys,struct,mmap,bisect
B=0x30000000; F=open("/tmp/img_x/cache.bin","rb"); d=mmap.mmap(F.fileno(),0,access=mmap.ACCESS_READ)
u=lambda o,n=1,m=None:struct.unpack_from("<%dI"%n,m or d,o)
cs=lambda m,o:m[o:m.find(b"\0",o)].decode("latin1")
def syms(m,o,base):
    r=[];c=o+28
    for _ in range(u(o+16,1,m)[0]):
        cmd,sz=u(c,2,m)
        if cmd==2:
            so,ns,st,_=u(c+8,4,m)
            for i in range(ns):
                sx,ty,se,de,v=struct.unpack_from("<IBBHI",m,so+12*i)
                if ty&0xe==0xe and not ty&0xe0 and v:
                    n=cs(m,st+sx)
                    r.append((v&~1,n))
        c+=sz
    return sorted(r)
imgs=[]
io,ic=u(24,2)
for i in range(ic):
    a,_,_,_,_,_,p,_=u(io+32*i,8); o=a-B;c=o+28
    for _ in range(u(o+16)[0]):
        cmd,sz=u(c,2)
        if cmd==1 and d[c+8:c+15]==b"__TEXT\0": imgs.append((a,a+u(c+28)[0],cs(d,p),o))
        c+=sz
cache={}
extra={}
def name(v,L):
    v&=~1
    if v>=B:
        for a,e,p,o in imgs:
            if a<=v<e:
                S=cache.setdefault(p,syms(d,o,a)); S2=[x for x in S if x[1]!="<redacted>"]
                k=bisect.bisect_right([x[0] for x in S2],v)-1; red=[x for x in S if x[0]<=v]
                return "%s: %s+0x%x"%(p.split("/")[-1],S2[k][1] if k>=0 else "?",v-(S2[k][0] if k>=0 else a))
        return hex(v)
    b=[x for x in L if x[0]<=v]
    if not b: return hex(v)
    a,p=max(b); s=""
    if p.split("/")[-1] in extra:
        m,S=extra[p.split("/")[-1]]; t=next((0x4000 if ft==2 else 0) for ft in [u(12,1,m)[0]]); q=v-a+t
        k=bisect.bisect_right([x[0] for x in S],q)-1; s=" "+(S[k][1]+"+0x%x"%(q-S[k][0]) if k>=0 else "")
    return "%s+0x%x%s"%(p.split("/")[-1],v-a,s)
for p in sys.argv[2:]:
    m=open(p,"rb").read()
    if u(0,1,m)[0]==0xfeedface: extra[p.split("/")[-1]]=(m,syms(m,0,0))
L=[]
for l in open(sys.argv[1]):
    if l.startswith("== "): print(l.strip()); L=[]
    elif l.startswith("img "): _,a,p=l.split(); L.append((int(a,16),p))
    elif re.match(r"T\d+ ",l):
        t=l.split(); g=dict(zip(t[1::2],t[2::2])); print(t[0],"pc",name(int(g["pc"],16),L),"| r0-3",g["r0"],g["r1"],g["r2"],g["r3"],"sys",g["r12"])
        for x in ["%s"%g["lr"]]+l.split(" bt")[1].split(): print("     ",x,name(int(x,16),L))
