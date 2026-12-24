set -e; cd ~/skeuse5s; . ./env.sh; P=venv/bin/pyimg4; W=work/diag
[ -f port_kernel_n51.py.bak ] || cp port_kernel_n51.py port_kernel_n51.py.bak
grep -q page_shift_user32 port_kernel_n51.py || venv/bin/python -I addfix.py
set -o pipefail; time venv/bin/python port_kernel_n51.py | tail -9
venv/bin/python -I - <<"E"
import struct
a=open("kernels/n51.skeuse.raw.prevf","rb").read();b=open("kernels/n51.skeuse.raw","rb").read()
d=[i for i in range(0,len(a),4) if a[i:i+4]!=b[i:i+4]]; print("words changed vs old kernel:",[(hex(i),a[i:i+4].hex(),b[i:i+4].hex()) for i in d]); assert len(a)==len(b) and len(d)==1
E
venv/bin/python -I vfhook4.py kernels/n51.skeuse.raw | head -20
mk(){ # raw outdir tag
 venv/bin/python -I -c 'import sys;k=open("kernels/n51.kpp","rb").read();d=open(sys.argv[1],"rb").read();assert d.endswith(k);open(sys.argv[2],"wb").write(d[:-len(k)])' $1 $W/$3.body
 $P im4p create -i $W/$3.body -o $W/$3.im4p -f rkrn -d KernelCacheBuilder-1162.30.1 --lzss --extra kernels/n51.kpp >/dev/null 2>&1
 $P img4 create -p $W/$3.im4p -m skeuse_boot_gpt/ticket.im4m -o $W/$3.img4 >/dev/null 2>&1
 $P img4 extract -i $W/$3.img4 --im4p $W/$3.rt4 >/dev/null 2>&1; $P im4p extract -i $W/$3.rt4 -o $W/$3.rt >/dev/null 2>&1
 cmp $W/$3.rt $1 && cp $W/$3.img4 $2/Kernelcache.img4 && echo "$3 installed in $2, roundtrip OK"; }
mk kernels/n51.skeuse.raw skeuse_boot_gpt clean & A=$!; mk kernels/n51.diag.raw skeuse_boot_diag diag & B=$!
wait $A; wait $B
