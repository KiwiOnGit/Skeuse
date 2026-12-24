#!/usr/bin/env python3
# Port the Skeuse n69 (A9, 16K pages) kernel patch to iPhone 5S n51 (A7, 4K pages), site by site.
# Derived from Skeuse tools/port_kernel_n71.py. GPL-2.0-or-later.
import sys,struct,json,collections,importlib.util
import numpy as np
sp=importlib.util.spec_from_file_location("pk","repo_parent/Skeuse/tools/port_kernel_n71.py");pk=importlib.util.module_from_spec(sp);sp.loader.exec_module(pk)
S=open("kernels/n69.raw","rb").read();T=open("kernels/n51.raw","rb").read()
SI=json.load(open("sites.json"));P=bytearray(S)
for o,x in pk.runs(open("release/skeuse-kernel.delta","rb").read()):P[o:o+len(x)]=x
segS,segT=pk.segments(S),pk.segments(T)
def f2v(g,f):
    for n,vm,vs,fo,fs in g:
        if fs and fo<=f<fo+fs:return vm+f-fo
def v2f(g,v):
    for n,vm,vs,fo,fs in g:
        if fs and vm<=v<vm+fs:return v-vm+fo
def seg(g,f):return next((n for n,vm,vs,fo,fs in g if fs and fo<=f<fo+fs),None)
wS,mS=pk.masked(S);wT,mT=pk.masked(T);dm=pk.build_map(mS,mT);NONE=np.iinfo(np.int64).min
# 16K-only workarounds, wrong or harmful on a 4K kernel:
DROP={12:"16K user_stack align",18:"mmap fourk",19:"mmap misphase",20:"mmap 4K fixed addr",21:"mmap fourk hook",22:"sub-16K mprotect no-op",42:"fourk cave",
# A9-only hardware:
67:"AppleH8ADBE0",89:"AOP RTBuddy decode",90:"AOP firmware wait",91:"AppleSPU",120:"A9 scaler sel4",121:"A9 scaler sel4",60:"A9 scaler",61:"A9 scaler",62:"A9 scaler",111:"A9 scaler cave",
# cosmetic / handled separately:
6:"commpage mirror (16K only)",44:"commpage mirror cave",41:"commpage/mprotect/stack caves (16K only)",37:"halt patch (cosmetic, BSS ref)",38:"halt patch (cosmetic, BSS ref)",126:"UUID byte",1:"executable_path (by string)",3:"commpage (4K version)",4:"commpage (4K version)",5:"commpage offset (not needed at 4K)"}
word2site={}
for n,s in enumerate(SI):
    for w in range(s["a"],s["b"]):word2site[w]=n
def cstr(f):
    a=S.rfind(b"\0",0,f)+1;e=S.find(b"\0",f);s=S[a:e]
    if len(s)<4 or any(c not in b"\n\t\r" and not 32<=c<127 for c in s):return None
    h=[];i=-1
    while True:
        i=T.find(b"\0"+s+b"\0",i+1)
        if i<0:break
        h.append(i+1+(f-a))
    return h
def fmap(f):
    """n69 file offset -> (n51 file offset, confidence, how)"""
    w=f//4
    if w in word2site:
        s=SI[word2site[w]];return f+s["d"]*4,s["score"],"site"
    sg=seg(segS,f)
    if sg in("__TEXT","__PRELINK_TEXT"):
        h=cstr(f)
        if h and len(h)==1:return h[0],1.0,"string"
        if h:return h[0],.5,"string x%d"%len(h)
    c=collections.Counter()
    for rad in(8,32,128,1024,8192):
        d=dm[max(0,w-rad):w+rad];d=d[d!=NONE]
        for k,v in collections.Counter(d.tolist()).most_common(3):c[k]+=v*8192//rad
    if not c:return None,0,"none"
    def sc(d):
        a,b=max(0,w-4),w+12
        return (mS[a:b]==mT[a+d:b+d]).mean() if 0<=a+d and b+d<=len(mT) else -1
    d=max(c,key=lambda k:(round(sc(k),2),c[k]));return f+d*4,float(sc(d)),"code"
def sx(v,b):return v-(1<<b) if v>>(b-1) else v
def dec(w,pc):
    if w&0x7c000000==0x14000000:return"b",pc+sx(w&0x3ffffff,26)*4
    if w&0x9f000000==0x90000000:return"adrp",((pc>>12)+sx(((w>>5)&0x7ffff)<<2|((w>>29)&3),21))<<12
    if w&0x9f000000==0x10000000:return"adr",pc+sx(((w>>5)&0x7ffff)<<2|((w>>29)&3),21)
    if w&0xff000010==0x54000000 or w&0x7e000000==0x34000000 or w&0x3b000000==0x18000000:return"i19",pc+sx((w>>5)&0x7ffff,19)*4
    if w&0x7e000000==0x36000000:return"t14",pc+sx((w>>5)&0x3fff,14)*4
    return None,None
def enc(w,k,pc,t):
    if k=="b":d=(t-pc)//4;assert abs(d)<1<<25;return(w&0xfc000000)|(d&0x3ffffff)
    if k in("adrp","adr"):
        d=(t>>12)-(pc>>12) if k=="adrp" else t-pc;assert abs(d)<1<<20;return(w&0x9f00001f)|((d&3)<<29)|(((d>>2)&0x7ffff)<<5)
    d=(t-pc)//4
    if k=="i19":assert abs(d)<1<<18;return(w&0xff00001f)|((d&0x7ffff)<<5)
    assert abs(d)<1<<13;return(w&0xfff8001f)|((d&0x3fff)<<5)
def lo12(w):
    if w&0xffc00000==0x91000000:return 1
    if w&0x3b000000==0x39000000:
        z=w>>30;v=(w>>26)&1;o=(w>>22)&3;return 1<<(z|((o&2)<<1)) if v and z==0 and o&2 else 1<<z
O=bytearray(T);issues=[];done=0;written={}
def put(f,b,why):
    O[f:f+4]=struct.pack("<I",b);written[f]=why
for n,s in enumerate(SI):
    if n in DROP:continue
    a,b,d=s["a"],s["b"],s["d"];cave=s["st"].startswith("cave")
    if s["st"].startswith("FAIL"):issues.append((n,"site unresolved"));continue
    if cave and any(wT[a+d:b+d]):issues.append((n,"cave occupied"));continue
    code=seg(segS,a*4) in("__TEXT_EXEC","__PLK_TEXT_EXEC")
    pend={}
    for w in s["words"]:
        pw=struct.unpack_from("<I",P,w*4)[0];pc,pc2=f2v(segS,w*4),f2v(segT,(w+d)*4);nw=pend.pop(w,pw)
        if code:
            k,t=dec(pw,pc)
            if k:
                tgt=t;pair=None
                if k=="adrp":
                    for j in range(1,8):
                        w2=struct.unpack_from("<I",P,(w+j)*4)[0]
                        if lo12(w2) and(w2>>5)&31==pw&31:pair=(w+j,w2,lo12(w2));tgt=t+((w2>>10)&0xfff)*pair[2];break
                if a*4<=(v2f(segS,tgt) or -1)<b*4:t2,cf,how=f2v(segT,v2f(segS,tgt)+d*4),1,"self"
                else:
                    ft=v2f(segS,tgt)
                    if ft is None:issues.append((n,f"{k} at {pc:#x} -> {tgt:#x} zero-fill data"));continue
                    if word2site.get(ft//4) in DROP and k!="adrp":issues.append((n,f"{k} at {pc:#x} targets dropped site {word2site[ft//4]}"))
                    f2,cf,how=fmap(ft);t2=f2v(segT,f2) if f2 else None
                    if t2 is None:issues.append((n,f"{k} at {pc:#x} -> {tgt:#x} unmapped"));continue
                    if cf<.7:issues.append((n,f"{k} at {pc:#x} -> {tgt:#x} mapped {t2:#x} low confidence {cf:.2f} {how}"))
                try:nw=enc(pw,k,pc2,t2)
                except AssertionError:issues.append((n,"range"));continue
                if pair:
                    pw2=(pair[1]&~(0xfff<<10))|(((t2&0xfff)//pair[2])<<10)
                    if pair[0] in s["words"]:pend[pair[0]]=pw2
                    elif pw2!=struct.unpack_from("<I",T,(pair[0]+d)*4)[0]:issues.append((n,f"adrp pair outside site at {pc:#x}"))
        put((w+d)*4,nw,n)
    # kernel pointers in data (dispatch tables)
    if not code or cave:
        for q in range((a*4+7)&~7,b*4-7,8):
            v=struct.unpack_from("<Q",P,q)[0]
            if v>>32==0xfffffff0:
                ft=v2f(segS,v);f2,cf,how=fmap(ft) if ft else(None,0,"");t2=f2v(segT,f2) if f2 else None
                if t2 is None or cf<.7:issues.append((n,f"pointer {v:#x} conf {cf:.2f}"));continue
                struct.pack_into("<Q",O,q+d*4,t2)
    done+=1
# pointer words whose high half did not change (one-word sites in tables)
for n in(2,123):
    s=SI[n];q=s["a"]*4&~7;v=struct.unpack_from("<Q",P,q)[0];f2,cf,how=fmap(v2f(segS,v));struct.pack_into("<Q",O,q+s["d"]*4,f2v(segT,f2));print("table pointer site",n,hex(v),"->",hex(f2v(segT,f2)),f"{cf:.2f}",how)
# 4K commpage: map the page at 0xffff1000, where iOS 6 reads it
for n in(3,4):
    f=(SI[n]["a"]+SI[n]["d"])*4;assert struct.unpack_from("<I",T,f)[0]==0x1297ffe1,n;put(f,0x129dffe1,"commpage4k")
i=T.find(b"executable_path=\0");assert T.count(b"executable_path=\0")==1;O[i]=0
# The A7 kernel uses 4K pages, but on <=1GB devices stock iOS 10 still gives 32-bit tasks 16K maps
# (page_shift_user32=14). iOS 6 expects 4K: _create_scalable_zone mprotects 0x44 bytes, which was
# rounded to 16K and made its own zone read-only (launchd SIGBUS). Use 12, as -use_hwpagesize does.
f=v2f(segT,0xfffffff007185b4c);assert struct.unpack_from("<I",T,f)[0]==0x321f0be8;put(f,0x52800188,"page_shift_user32")
open("kernels/n51.skeuse.raw","wb").write(O)
print("sites applied",done,"dropped",len(DROP),"bytes changed",sum(x!=y for x,y in zip(T,O)),"size same",len(O)==len(T))
print("issues",len(issues))
for x in issues:print("  ",x)
