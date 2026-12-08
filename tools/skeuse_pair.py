#!/usr/bin/env python3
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

"""Pair with the iOS 6 phone over macOS usbmuxd and stream its syslog (no libimobiledevice needed).
usage: tools/venv/bin/python3 tools/skeuse_pair.py pair            # once; record -> work/pair/<udid>.plist
       tools/venv/bin/python3 tools/skeuse_pair.py syslog [secs]   # print syslog_relay output
       tools/venv/bin/python3 tools/skeuse_pair.py crashes [name] [dir]  # pull the 5 newest crash reports
The pair record stays in the repo (not in /var/db/lockdown)."""
import os, sys, ssl, socket, struct, plistlib, uuid, datetime, time
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAIRDIR = os.path.join(REPO, "work", "pair")

def mux(msg):
    s = socket.socket(socket.AF_UNIX); s.connect("/var/run/usbmuxd")
    p = plistlib.dumps(dict(msg, ClientVersionString="skeuse", ProgName="skeuse"))
    s.sendall(struct.pack("<IIII", 16 + len(p), 1, 8, 1) + p)
    n = struct.unpack("<I", recvn(s, 16)[:4])[0]
    return s, plistlib.loads(recvn(s, n - 16))

def recvn(s, n):
    b = b""
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c: raise EOFError("connection closed")
        b += c
    return b

def device():
    _, r = mux({"MessageType": "ListDevices"})
    usb = [d for d in r["DeviceList"] if d["Properties"].get("ConnectionType") == "USB"]
    if not usb: sys.exit("no USB device in usbmuxd")
    return usb[0]["DeviceID"], usb[0]["Properties"]["SerialNumber"]

def connect(did, port):
    s, r = mux({"MessageType": "Connect", "DeviceID": did, "PortNumber": socket.htons(port)})
    if r.get("Number") != 0: sys.exit(f"usbmux connect to port {port} failed: {r}")
    return s

class Lockdown:
    def __init__(self, did): self.s = connect(did, 62078)
    def req(self, d):
        p = plistlib.dumps(dict(d, Label="skeuse"))
        self.s.sendall(struct.pack(">I", len(p)) + p)
        return plistlib.loads(recvn(self.s, struct.unpack(">I", recvn(self.s, 4))[0]))

def tls(sock, rec):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False; ctx.verify_mode = ssl.CERT_NONE
    ctx.minimum_version = ssl.TLSVersion.TLSv1   # iOS 6 lockdownd speaks TLS 1.0 with RSA ciphers
    ctx.set_ciphers("ALL:@SECLEVEL=0")
    ctx.options |= ssl.OP_LEGACY_SERVER_CONNECT   # iOS 6 has no RFC 5746 renegotiation extension
    d = os.path.join(PAIRDIR, ".tls"); os.makedirs(d, mode=0o700, exist_ok=True)
    cf, kf = os.path.join(d, "host.crt"), os.path.join(d, "host.key")
    open(cf, "wb").write(rec["HostCertificate"]); open(kf, "wb").write(rec["HostPrivateKey"]); os.chmod(kf, 0o600)
    ctx.load_cert_chain(cf, kf)
    return ctx.wrap_socket(sock)

def cert(subject_key, signer_key, ca):
    now = datetime.datetime.now(datetime.timezone.utc)
    name = x509.Name([])   # empty subject/issuer on all three, like libimobiledevice, so issuer always matches root
    b = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(subject_key)
         .serial_number(1).not_valid_before(now - datetime.timedelta(days=1))
         .not_valid_after(now + datetime.timedelta(days=3650))
         .add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True))
    if not ca:
        b = b.add_extension(x509.KeyUsage(True, False, True, False, False, False, False, False, False), critical=True)
    return b.sign(signer_key, hashes.SHA256()).public_bytes(serialization.Encoding.PEM)

def pem_key(k):
    return k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.TraditionalOpenSSL,
                           serialization.NoEncryption())

def pair():
    did, udid = device()
    ld = Lockdown(did)
    dev_pub = serialization.load_pem_public_key(ld.req({"Request": "GetValue", "Key": "DevicePublicKey"})["Value"])
    _, buid = mux({"MessageType": "ReadBUID"})
    root_k = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    host_k = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    rec = {
        "RootCertificate": cert(root_k.public_key(), root_k, True),
        "HostCertificate": cert(host_k.public_key(), root_k, False),
        "DeviceCertificate": cert(dev_pub, root_k, False),
        "HostID": str(uuid.uuid4()).upper(), "SystemBUID": buid["BUID"],
    }
    r = ld.req({"Request": "Pair", "PairRecord": rec, "ProtocolVersion": "2"})
    if "Error" in r: sys.exit(f"Pair failed: {r}")
    rec.update(HostPrivateKey=pem_key(host_k), RootPrivateKey=pem_key(root_k))
    if "EscrowBag" in r: rec["EscrowBag"] = r["EscrowBag"]
    os.makedirs(PAIRDIR, mode=0o700, exist_ok=True)
    p = os.path.join(PAIRDIR, f"{udid}.plist")
    with open(os.open(p, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "wb") as f: plistlib.dump(rec, f)
    print(f"paired; record saved to {p}")

def session():
    did, udid = device()
    rec = plistlib.load(open(os.path.join(PAIRDIR, f"{udid}.plist"), "rb"))
    ld = Lockdown(did)
    r = ld.req({"Request": "StartSession", "HostID": rec["HostID"], "SystemBUID": rec["SystemBUID"]})
    if "Error" in r: sys.exit(f"StartSession failed: {r}")
    if r.get("EnableSessionSSL"): ld.s = tls(ld.s, rec)
    return did, rec, ld

def syslog(secs):
    did, rec, ld = session()
    r = ld.req({"Request": "StartService", "Service": "com.apple.syslog_relay"})
    if "Port" not in r: sys.exit(f"StartService failed: {r}")
    s = connect(did, r["Port"])
    if r.get("EnableServiceSSL"): s = tls(s, rec)
    s.settimeout(1.0); end = time.time() + secs; out = sys.stdout.buffer
    while time.time() < end:
        try: c = s.recv(65536)
        except (socket.timeout, ssl.SSLError): continue
        if not c: break
        out.write(c.replace(b"\x00", b"")); out.flush()

def service(name):
    did, rec, ld = session()
    r = ld.req({"Request": "StartService", "Service": name})
    if "Port" not in r: sys.exit(f"StartService {name} failed: {r}")
    s = connect(did, r["Port"])
    return tls(s, rec) if r.get("EnableServiceSSL") else s

class AFC:   # minimal Apple File Conduit client: list, read
    def __init__(self, s): self.s, self.n = s, 0
    def op(self, code, data=b"", payload=b""):
        self.n += 1
        hdr = struct.pack("<8sQQQQ", b"CFA6LPAA", 40 + len(data) + len(payload), 40 + len(data), self.n, code)
        self.s.sendall(hdr + data + payload)
        m, total, this, _, rop = struct.unpack("<8sQQQQ", recvn(self.s, 40))
        body = recvn(self.s, total - 40)
        if rop == 1:   # status
            st = struct.unpack("<Q", body[:8])[0]
            if st: raise OSError(f"AFC status {st}")
            return b""
        return body
    def ls(self, path):
        return [x for x in self.op(3, path.encode() + b"\0").split(b"\0") if x and x not in (b".", b"..")]
    def read(self, path):
        h = struct.unpack("<Q", self.op(0xd, struct.pack("<Q", 1) + path.encode() + b"\0")[:8])[0]
        out = b""
        while True:
            c = self.op(0xf, struct.pack("<QQ", h, 1 << 20))
            if not c: break
            out += c
        self.op(0x14, struct.pack("<Q", h))
        return out

def crashes(pattern, outdir):
    m = service("com.apple.crashreportmover"); m.settimeout(15)
    try: m.recv(16)   # "ping" once the root-owned reports are moved into mobile's CrashReporter
    except Exception: pass
    a = AFC(service("com.apple.crashreportcopymobile"))
    os.makedirs(outdir, exist_ok=True)
    names = sorted(n.decode() for n in a.ls("/") if pattern in n.decode())
    for n in names[-5:]:
        open(os.path.join(outdir, n), "wb").write(a.read("/" + n)); print(os.path.join(outdir, n))

if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    if cmd == "pair": pair()
    elif cmd == "syslog": syslog(float(sys.argv[2]) if len(sys.argv) > 2 else 30)
    elif cmd == "crashes": crashes(sys.argv[2] if len(sys.argv) > 2 else "", sys.argv[3] if len(sys.argv) > 3 else os.path.join(REPO, "work", "crashes"))
    else: sys.exit(__doc__)
