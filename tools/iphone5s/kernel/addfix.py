p="port_kernel_n51.py"; s=open(p).read(); m='open("kernels/n51.skeuse.raw","wb").write(O)\n'
assert s.count(m)==1 and "page_shift_user32" not in s
s=s.replace(m,'''# The A7 kernel uses 4K pages, but on <=1GB devices stock iOS 10 still gives 32-bit tasks 16K maps
# (page_shift_user32=14). iOS 6 expects 4K: _create_scalable_zone mprotects 0x44 bytes, which was
# rounded to 16K and made its own zone read-only (launchd SIGBUS). Use 12, as -use_hwpagesize does.
f=v2f(segT,0xfffffff007185b4c);assert struct.unpack_from("<3I",T,f-4)==(0x52800189,0x528001c8,0x9a898109) or struct.unpack_from("<I",T,f)[0]==0x528001c8;put(f,0x52800188,"page_shift_user32")
'''.replace('struct.unpack_from("<3I",T,f-4)==(0x52800189,0x528001c8,0x9a898109) or ','')+m)
open(p,"w").write(s)
