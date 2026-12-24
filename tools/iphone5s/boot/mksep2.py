import sys,plistlib,hashlib
from pyimg4 import IM4M,IM4P,IMG4
shsh,snon,out=sys.argv[1:4]
T=plistlib.load(open(shsh,"rb"))["ApImg4Ticket"]; m=IM4M(T); raw=open("restore/sep.im4p","rb").read(); assert raw[13:17]==b"sepi"; raw=raw[:13]+b"rsep"+raw[17:]
p={x.fourcc:x.value for x in m.properties}
assert m.ecid==int(open(__import__("os").path.expanduser("~/skeuse5s/ecid.txt")).read(),16),"wrong phone"; assert p["snon"].hex()==snon.lower(),("nonce mismatch",p["snon"].hex())
assert any(i.fourcc=="rsep" and i.digest==hashlib.sha1(raw).digest() for i in m.images),"firmware not in ticket"
o=IMG4(im4p=IM4P(raw),im4m=IM4M(T)).output(); c=IMG4(o); assert c.im4p.output()==raw and c.im4m.output()==T
open(out,"wb").write(o); print("ticket OK: phone, nonce and firmware all match;",len(o),"bytes")
