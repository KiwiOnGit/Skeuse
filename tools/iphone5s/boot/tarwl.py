import tarfile
p=__import__("os").path.expanduser("~/skeuse5s/port/work/flash/root.tar"); new=open(__import__("os").path.expanduser("~/skeuse5s/tools5s/skeuse_wifiloader"),"rb").read()
for m in tarfile.open(p,"r:"):
    if m.name=="./usr/libexec/skeuse_wifiloader": break
else: raise SystemExit("not found")
assert m.size==len(new)==52992
with open(p,"r+b") as f:
    f.seek(m.offset_data); old=f.read(m.size); assert b"prepareImageMap" in old
    f.seek(m.offset_data); f.write(new); f.flush(); f.seek(m.offset_data); print("root.tar loader updated:",f.read(m.size)==new)
