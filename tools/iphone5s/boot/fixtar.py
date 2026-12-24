import tarfile
p=__import__("os").path.expanduser("~/skeuse5s/port/work/flash/root.tar"); n="./System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"
t=tarfile.open(p,"r:")
for m in t:
    if m.name==n: break
else: raise SystemExit("not found")
print(n,m.size,"data at",m.offset_data); assert m.size==244601807
S=[(0x51b4224,"0109a0e31eff2fe1","04c09fe50cc08fe0"),(0x2db5176,"43f6ff7a","40f6ff7a"),(0x2db518c,"6ff30d02","6ff30b02"),(0x2db5194,"6ff30d06","6ff30b06")]
with open(p,"r+b") as f:
    def rd(o,l): f.seek(m.offset_data+o); return f.read(l).hex()
    cur=[rd(o,len(a)//2) for o,a,b in S]; print("before",cur); assert cur==[a for o,a,b in S],"unexpected bytes, nothing written"
    for o,a,b in S: f.seek(m.offset_data+o); f.write(bytes.fromhex(b))
    f.flush(); print("after",[rd(o,len(b)//2) for o,a,b in S])
