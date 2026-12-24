#!/bin/bash
# shot.sh <outdir>: wake the phone's screen if off, dump screen buffers, convert to PNG
O=$1; rm -rf "$O"; mkdir -p "$O"
timeout 25 ~/ip.sh "cd /private/var/root; rm -f /private/var/tmp/s[0-9]*.ppm; dmesg | grep lcdEnable: | tail -1 | grep -q 'enable: 0' && ./hidkey 12 48; sleep 1; ./surf"
timeout 20 ~/ip.sh "cd /private/var/tmp; tar cf - s[0-9]*.ppm 2>/dev/null" | tar xf - -C "$O"; cd "$O"; python3 -I - <<"P"
import zlib,struct,glob
c=lambda t,b:struct.pack(">I",len(b))+t+b+struct.pack(">I",zlib.crc32(t+b)&0xffffffff)
for f in glob.glob("*.ppm"):
    p=open(f,"rb").read().split(b"\n",3); w,h=map(int,p[1].split()); x=p[3]
    open(f[:-3]+"png","wb").write(b"\x89PNG\r\n\x1a\n"+c(b"IHDR",struct.pack(">2I5B",w,h,8,2,0,0,0))+c(b"IDAT",zlib.compress(b"".join(b"\0"+x[y*w*3:(y+1)*w*3] for y in range(h))))+c(b"IEND",b""))
P
