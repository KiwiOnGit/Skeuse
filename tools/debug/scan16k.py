# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

import os,struct,sys
root=sys.argv[1]; P=0x4000
def segs(b,off=0):
    magic=struct.unpack_from('<I',b,off)[0]
    if magic!=0xfeedface: return None
    cpu,sub,ft,ncmds,sz,fl=struct.unpack_from('<iiIIII',b,off+4)
    o=off+28; out=[]
    for _ in range(ncmds):
        cmd,cs=struct.unpack_from('<II',b,o)
        if cmd==1:
            name=b[o+8:o+24].split(b'\0')[0].decode(); vm,vs,fo,fs,mp,ip=struct.unpack_from('<IIIIii',b,o+24)
            out.append((name,vm,vs,ip))
        o+=cs
    return ft,out
res=[]
for dp,dn,fn in os.walk(root):
    for f in fn:
        p=os.path.join(dp,f)
        if os.path.islink(p): continue
        try:
            with open(p,'rb') as fh: h=fh.read(65536)
        except: continue
        if len(h)<32: continue
        m=struct.unpack_from('>I',h)[0]; off=None
        if m==0xcafebabe:
            n=struct.unpack_from('>I',h,4)[0]
            for i in range(n):
                ct,cs,o,sz,al=struct.unpack_from('>iiIII',h,8+i*20)
                if ct==12: off=o
            if off is None: continue
            with open(p,'rb') as fh: fh.seek(off); h=fh.read(65536); off=0
        elif struct.unpack_from('<I',h)[0]==0xfeedface: off=0
        else: continue
        try: r=segs(h,0)
        except Exception: continue
        if not r: continue
        ft,ss=r
        if ft not in (6,8): continue   # dylib, bundle (main execs are loaded by kernel)
        bad=False
        for a in ss:
            for b in ss:
                if a is b or a[2]==0 or b[2]==0: continue
                if (a[3]&4) and (b[3]&2) and not (a[3]&2):
                    pa=set(range(a[1]//P,(a[1]+a[2]-1)//P+1)); pb=set(range(b[1]//P,(b[1]+b[2]-1)//P+1))
                    if pa&pb: bad=True
        if bad: res.append(os.path.relpath(p,root))
for r in sorted(res): print(r)
print(len(res),'affected',file=sys.stderr)
