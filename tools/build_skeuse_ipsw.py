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

"""Build a Skeuse IPSW that turdus_merula restores in one command (iOS 10.2.1 sepOS + iOS 6 root + Skeuse kernel).

  tools/build_skeuse_ipsw.py [--stock-ipsw ~/Downloads/iPhoneSE_10.2.1_14D27_Restore.ipsw]
                             [--kernel-im4p work/ipsw_build/kernelcache.skeuse.n69] [--out work/ipsw/SkeuSE_iPhoneSE_iOS6_14D27.ipsw]

The IPSW is the stock 10.2.1 zip with two components swapped; everything else (SEP, restore ramdisk, restore kernel,
iBoot/LLB, baseband) stays stock:
  OS (058-67114-028.dmg)  -> iOS 6 root: GPT [EFI 409600 s | HFSX 6689520 s] like Apple's, from work/flash/{root,data}.tar,
                             private/var seeded from data.tar (the restore copies the root's /private/var onto the data slice),
                             fstab = LwVM names. UDZO + `asr imagescan`.
  KernelCache             -> kernelcache.skeuse.n69 (krnl IM4P). RestoreKernelCache stays stock.
                             Other phones: --kernel BOARD=IM4P per board (e.g. n71ap=... n71map=... on the
                             iPhone_4.7_10.2.1_14D27 IPSW of the iPhone 6s); the OS dmg keeps that IPSW's own name.
BuildManifest ProductVersion/Build stay 10.2.1/14D27 (turdus_merula matches on them); Digest of the OS and KernelCache
entries is updated in every n69ap build identity.

On macOS (hdiutil/asr/newfs_hfs, no root): extract as the user, then rewrite uid/gid/mode of every HFS+ catalog record
from the tar (patch_owners). Elsewhere (or with SKEUSE_PURE=1) the volume and the UDZO are written in plain Python
(tools/hfswriter.py, tools/dmgio.py).
"""
import argparse, hashlib, os, plistlib, shutil, struct, subprocess, sys, tarfile, unicodedata, zipfile, zlib

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OS_DMG = "058-67114-028.dmg"
EFI_SECTORS, HFS_SECTORS, TOTAL_SECTORS = 409600, 6689520, 7361344
EFI_START = 40
HFS_START = EFI_START + EFI_SECTORS
FLASH = f"{REPO}/work/flash"
FSTAB = b"/dev/disk0s1s1 / hfs rw 0 1\n/dev/disk0s1s2 /private/var hfs rw,nosuid,nodev 0 2\n"
GUID_EFI = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B"
GUID_HFS = "48465300-0000-11AA-AA11-00306543ECAC"


def run(*a, **k):
    return subprocess.run(a, check=True, **k)


def guid_bytes(s):
    p = s.split("-")
    return struct.pack("<IHH", int(p[0], 16), int(p[1], 16), int(p[2], 16)) + bytes.fromhex(p[3] + p[4])


def write_gpt(f):
    """Protective MBR + primary/backup GPT with the EFI and HFS partitions at Apple's offsets."""
    def entry(typ, start, n, name):
        e = guid_bytes(typ) + os.urandom(16) + struct.pack("<QQQ", start, start + n - 1, 0)
        return e + name.encode("utf-16-le").ljust(72, b"\0")
    ents = entry(GUID_EFI, EFI_START, EFI_SECTORS, "EFI System Partition") + entry(GUID_HFS, HFS_START, HFS_SECTORS, "disk image")
    ents = ents.ljust(128 * 128, b"\0")
    ecrc = zlib.crc32(ents) & 0xFFFFFFFF
    disk = os.urandom(16)

    def hdr(cur, bak, first, last, tbl):
        h = bytearray(92)
        h[0:8] = b"EFI PART"
        struct.pack_into("<IIIIQQQQ", h, 8, 0x10000, 92, 0, 0, cur, bak, first, last)
        h[56:72] = disk
        struct.pack_into("<QIII", h, 72, tbl, 128, 128, ecrc)
        struct.pack_into("<I", h, 16, zlib.crc32(bytes(h)) & 0xFFFFFFFF)
        return bytes(h).ljust(512, b"\0")
    mbr = bytearray(512)
    mbr[446:462] = bytes([0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF]) + struct.pack("<II", 1, min(TOTAL_SECTORS - 1, 0xFFFFFFFF))
    mbr[510:512] = b"\x55\xaa"
    f.seek(0); f.write(mbr)
    f.seek(512); f.write(hdr(1, TOTAL_SECTORS - 1, 34, TOTAL_SECTORS - 34, 2))
    f.seek(1024); f.write(ents)
    f.seek((TOTAL_SECTORS - 33) * 512); f.write(ents)
    f.seek((TOTAL_SECTORS - 1) * 512); f.write(hdr(TOTAL_SECTORS - 1, 1, 34, TOTAL_SECTORS - 34, TOTAL_SECTORS - 33))


def nfd(s):
    return unicodedata.normalize("NFD", s)


def tar_meta(tars):
    """path -> (uid, gid, perm bits); hard links resolve to their target's entry. Later tars override earlier ones."""
    meta, links = {}, {}
    for path, prefix in tars:
        with tarfile.open(path) as t:
            for m in t:
                n = m.name[2:] if m.name.startswith("./") else m.name
                n = n.rstrip("/")
                n = "" if n == "." else n
                if prefix and n:
                    n = prefix + "/" + n
                elif prefix:
                    n = prefix
                n = nfd(n)
                if m.islnk():
                    lk = m.linkname[2:] if m.linkname.startswith("./") else m.linkname
                    lk = nfd((prefix + "/" + lk) if prefix else lk)
                    links[n] = lk
                meta[n] = (m.uid, m.gid, m.mode & 0o7777)
    for n, lk in links.items():
        meta[n] = meta[lk]
    return meta, links


class Hfs:
    def __init__(self, f, off):
        self.f, self.off = f, off
        f.seek(off + 1024)
        vh = f.read(512)
        if vh[:2] != b"HX":
            raise SystemExit("not a case-sensitive HFS+ volume (HFSX)")
        self.bs = struct.unpack_from(">I", vh, 40)[0]
        size, clump, total = struct.unpack_from(">QII", vh, 272)
        ext = [struct.unpack_from(">II", vh, 272 + 16 + 8 * i) for i in range(8)]
        if sum(c for _, c in ext) != total:
            raise SystemExit("catalog file needs overflow extents (not handled)")
        self.cat = ext
        data = b"".join(self._read(s * self.bs, c * self.bs) for s, c in ext if c)
        self.cdata = bytearray(data[:size])
        self.nsz = struct.unpack_from(">H", self.cdata, 32)[0]
        self.first = struct.unpack_from(">I", self.cdata, 24)[0]

    def _read(self, o, n):
        self.f.seek(self.off + o); return self.f.read(n)

    def leaf_records(self):
        """yield (offset_in_catalog, keyparent, name, rectype, dataoff)"""
        node = self.first
        while node:
            base = node * self.nsz
            nrec = struct.unpack_from(">H", self.cdata, base + 10)[0]
            for i in range(nrec):
                ro = struct.unpack_from(">H", self.cdata, base + self.nsz - 2 * (i + 1))[0]
                p = base + ro
                klen = struct.unpack_from(">H", self.cdata, p)[0]
                parent = struct.unpack_from(">I", self.cdata, p + 2)[0]
                nl = struct.unpack_from(">H", self.cdata, p + 6)[0]
                name = self.cdata[p + 8:p + 8 + nl * 2].decode("utf-16-be")
                d = p + 2 + klen
                d += d & 1
                yield p, parent, name, struct.unpack_from(">h", self.cdata, d)[0], d
            node = struct.unpack_from(">I", self.cdata, base)[0]

    def flush(self):
        pos = 0
        for s, c in self.cat:
            n = c * self.bs
            self.f.seek(self.off + s * self.bs); self.f.write(self.cdata[pos:pos + n]); pos += n


def patch_owners(img, meta):
    with open(img, "r+b") as f:
        f.seek(512 + 72)
        tbl = struct.unpack("<Q", f.read(8))[0]
        f.seek(tbl * 512)
        off = None
        for i in range(128):
            e = f.read(128)
            if e[:16] == guid_bytes(GUID_HFS):
                off = struct.unpack_from("<Q", e, 32)[0] * 512
                break
        if off is None:
            raise SystemExit("no Apple_HFS partition")
        h = Hfs(f, off)
        folders, recs = {}, []
        for p, parent, name, typ, d in h.leaf_records():
            if typ == 1:
                folders[struct.unpack_from(">I", h.cdata, d + 8)[0]] = (parent, name)
            if typ in (1, 2):
                recs.append((parent, name, d))
        private = [fid for fid, (par, n) in folders.items() if par == 2 and n.startswith("\0\0\0\0HFS+ Private")]
        inode_rec, hits, miss, miss_list, by_inode = {}, 0, 0, [], {}
        for parent, name, d in recs:
            if private and parent == private[0]:
                inode_rec[name] = d
            elif struct.unpack_from(">I", h.cdata, d + 8)[0] == 2 and parent == 1:
                continue
            else:
                pp, pa = parent, [name]
                while pp not in (1, 2) and pp in folders:
                    pp, nn = folders[pp]; pa.append(nn)
                m = meta.get(nfd("/".join(reversed(pa)))) if pp in (1, 2) else None
                if m is None:
                    miss += 1; miss_list.append("/".join(reversed(pa))); continue
                if struct.unpack_from(">h", h.cdata, d)[0] == 2 and struct.unpack_from(">4s4s", h.cdata, d + 48) == (b"hlnk", b"hfs+"):
                    by_inode[struct.unpack_from(">I", h.cdata, d + 44)[0]] = m
                    continue
                set_perm(h.cdata, d, m); hits += 1
        for p, parent, name, typ, d in h.leaf_records():   # volume root folder (CNID 2)
            if typ == 1 and struct.unpack_from(">I", h.cdata, d + 8)[0] == 2 and "" in meta:
                set_perm(h.cdata, d, meta[""]); hits += 1
        for ino, m in by_inode.items():
            d = inode_rec.get("iNode%d" % ino)
            if d is None:
                raise SystemExit("hard link inode %d missing" % ino)
            set_perm(h.cdata, d, m); hits += 1
        h.flush()
    return hits, miss, miss_list


def set_perm(cdata, d, m):
    uid, gid, perm = m
    old = struct.unpack_from(">H", cdata, d + 32 + 10)[0]
    struct.pack_into(">II", cdata, d + 32, uid, gid)
    struct.pack_into(">H", cdata, d + 32 + 10, (old & 0o170000) | perm)


def verify_owners(img, meta):
    """Re-read the image and compare every catalog record with the tar."""
    bad = 0
    with open(img, "rb") as f:
        f.seek(512 + 72); tbl = struct.unpack("<Q", f.read(8))[0]; f.seek(tbl * 512)
        for i in range(128):
            e = f.read(128)
            if e[:16] == guid_bytes(GUID_HFS):
                off = struct.unpack_from("<Q", e, 32)[0] * 512; break
        h = Hfs(f, off)
        folders = {}
        recs = []
        for p, parent, name, typ, d in h.leaf_records():
            if typ == 1:
                folders[struct.unpack_from(">I", h.cdata, d + 8)[0]] = (parent, name)
            if typ in (1, 2):
                recs.append((parent, name, d, typ))
        n = 0
        for parent, name, d, typ in recs:
            pp, pa = parent, [name]
            while pp not in (1, 2) and pp in folders:
                pp, nn = folders[pp]; pa.append(nn)
            if pp not in (1, 2):
                continue
            path = nfd("/".join(reversed(pa)))
            m = meta.get(path)
            if m is None or struct.unpack_from(">4s4s", h.cdata, d + 48) == (b"hlnk", b"hfs+"):
                continue
            uid, gid, mode = struct.unpack_from(">IIxxH", h.cdata, d + 32)[0], struct.unpack_from(">I", h.cdata, d + 36)[0], struct.unpack_from(">H", h.cdata, d + 42)[0] & 0o7777
            n += 1
            if (uid, gid, mode) != m:
                bad += 1
                if bad < 10:
                    print("  MISMATCH", path, (uid, gid, oct(mode)), (m[0], m[1], oct(m[2])))
    return n, bad


PARTS = [("Protective Master Boot Record (MBR : 0)", 0, 1, "gpt"), ("GPT Header (Primary GPT Header : 1)", 1, 1, "gpt"),
         ("GPT Partition Data (Primary GPT Table : 2)", 2, 32, "gpt"), (" (Apple_Free : 3)", 34, 6, "free"),
         ("EFI System Partition (C12A7328-F81F-11D2-BA4B-00A0C93EC93B : 4)", EFI_START, EFI_SECTORS, "data"),
         ("disk image (Apple_HFSX : 5)", HFS_START, HFS_SECTORS, "hfs"),
         (" (Apple_Free : 6)", HFS_START + HFS_SECTORS, TOTAL_SECTORS - 33 - HFS_START - HFS_SECTORS, "free"),
         ("GPT Partition Data (Backup GPT Table : 7)", TOTAL_SECTORS - 33, 32, "gpt"), ("GPT Header (Backup GPT Header : 8)", TOTAL_SECTORS - 1, 1, "gpt")]


def build_os_dmg_py(workdir, out_dmg, flash=None):
    """Same image without hdiutil/newfs_hfs/asr/root: the HFSX volume is written directly, then compressed to UDZO."""
    import dmgio, hfswriter, linux_image
    flash = flash or FLASH
    raw = os.path.join(workdir, "os.raw.dmg")
    with open(raw, "wb") as f:
        f.truncate(TOTAL_SECTORS * 512)
        write_gpt(f)
    with open(raw, "r+b") as f:
        w = hfswriter.HfsWriter(f, HFS_START * 512, HFS_SECTORS * 512, "SkeuSE_Root")
        held = linux_image.fill(w, [(f"{flash}/root.tar", ""), (f"{flash}/data.tar", "private/var")], overrides={"private/etc/fstab": FSTAB})
        print("volume:", w.finish())
        for t in held:
            t.close()
    dmgio.write_udzo(raw, out_dmg, PARTS)
    os.remove(raw)


def build_os_dmg(workdir, out_dmg):
    if sys.platform != "darwin" or os.environ.get("SKEUSE_PURE"):
        return build_os_dmg_py(workdir, out_dmg)
    raw = os.path.join(workdir, "os.raw.dmg")
    meta, _ = tar_meta([(f"{FLASH}/root.tar", ""), (f"{FLASH}/data.tar", "private/var")])
    meta["private/etc/fstab"] = meta["private/etc/fstab"]
    with open(raw, "wb") as f:
        f.truncate(TOTAL_SECTORS * 512)
        write_gpt(f)
    out = subprocess.run(["hdiutil", "attach", "-nomount", "-imagekey", "diskimage-class=CRawDiskImage", raw],
                         check=True, capture_output=True, text=True).stdout
    dev = next(l.split()[0] for l in out.splitlines() if "Apple_HFS" in l)
    try:
        run("newfs_hfs", "-s", "-v", "SkeuSE_Root", "/dev/r" + dev[5:])
    finally:
        pass
    mp = os.path.join(workdir, "mnt")
    os.makedirs(mp, exist_ok=True)
    run("diskutil", "mount", "-mountPoint", mp, dev)
    try:
        env = dict(os.environ, COPYFILE_DISABLE="1")
        run("tar", "-xpf", f"{FLASH}/root.tar", "-C", mp, env=env)
        os.makedirs(f"{mp}/private/var", exist_ok=True)
        run("tar", "-xpf", f"{FLASH}/data.tar", "-C", f"{mp}/private/var", env=env)
        with open(f"{mp}/private/etc/fstab", "wb") as fh:
            fh.write(FSTAB)
        for junk in (".fseventsd", ".Spotlight-V100", ".Trashes", ".DS_Store"):
            shutil.rmtree(f"{mp}/{junk}", ignore_errors=True)
    finally:
        run("hdiutil", "detach", dev[:-2] if dev[-2] == "s" else dev, "-force")
    hits, miss, ml = patch_owners(raw, meta)
    print(f"owners patched: {hits} records, {miss} unmatched {ml[:5]}")
    n, bad = verify_owners(raw, meta)
    print(f"verify: {n} records compared, {bad} mismatches")
    if bad:
        raise SystemExit("owner verification failed")
    run("hdiutil", "convert", raw, "-format", "UDZO", "-o", out_dmg, "-ov")
    run("asr", "imagescan", "--source", out_dmg)
    os.remove(raw)


def sha1(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for c in iter(lambda: f.read(1 << 22), b""):
            h.update(c)
    return h.digest()


def main():
    global FLASH
    ap = argparse.ArgumentParser()
    ap.add_argument("--stock-ipsw", default=os.path.expanduser("~/Downloads/iPhoneSE_10.2.1_14D27_Restore.ipsw"))
    ap.add_argument("--kernel-im4p", default=f"{REPO}/work/ipsw_build/kernelcache.skeuse.n69")
    ap.add_argument("--kernel-n69u-im4p", help="same kernel for the other iPhone SE board (n69uap)")
    ap.add_argument("--kernel", action="append", default=[], metavar="BOARD=IM4P",
                    help="kernel for one DeviceClass of the stock IPSW (e.g. n71ap=kernelcache.skeuse.n71); "
                         "when given, only these boards are patched and --kernel-im4p is ignored")
    ap.add_argument("--out", default=f"{REPO}/work/ipsw/SkeuSE_iPhoneSE_iOS6_14D27.ipsw")
    ap.add_argument("--os-dmg", help="reuse an already built OS dmg")
    ap.add_argument("--flash", default=FLASH, help="dir with root.tar/data.tar (tools/build_flash_image.py --out), e.g. work/ios7/flash")
    ap.add_argument("--workdir", default=f"{REPO}/work/ipsw_build", help="scratch dir for the OS dmg")
    a = ap.parse_args()
    FLASH = os.path.abspath(a.flash)
    wd = os.path.abspath(a.workdir)
    os.makedirs(wd, exist_ok=True)
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    dmg = a.os_dmg or f"{wd}/{OS_DMG}"
    if not a.os_dmg:
        if os.path.exists(dmg):
            os.remove(dmg)
        build_os_dmg(wd, dmg)
    if a.kernel:
        kerns = {}
        for kv in a.kernel:
            board, _, path = kv.partition("=")
            if not path or not os.path.exists(path):
                raise SystemExit(f"--kernel {kv}: no such file")
            short = board[:-2] if board.endswith("ap") else board
            kerns[board.lower()] = ("kernelcache.skeuse." + short.lower(), path)
    else:
        kerns = {"n69ap": ("kernelcache.skeuse.n69", a.kernel_im4p)}
        if a.kernel_n69u_im4p:
            kerns["n69uap"] = ("kernelcache.skeuse.n69u", a.kernel_n69u_im4p)
    with zipfile.ZipFile(a.stock_ipsw) as z:
        man = plistlib.loads(z.read("BuildManifest.plist"))
        classes = {bi["Info"]["DeviceClass"] for bi in man["BuildIdentities"]}
        missing = sorted(set(kerns) - classes)
        if missing:
            raise SystemExit(f"{a.stock_ipsw} has no build identity for {', '.join(missing)} (it has {', '.join(sorted(classes))})")
        os_names = {bi["Manifest"]["OS"]["Info"]["Path"] for bi in man["BuildIdentities"] if bi["Info"]["DeviceClass"] in kerns}
        if len(os_names) != 1:
            raise SystemExit(f"expected one OS image for {', '.join(sorted(kerns))}, found {sorted(os_names)}")
        os_name = os_names.pop()   # 058-67114-028.dmg on the SE's IPSW
        for bi in man["BuildIdentities"]:
            if bi["Info"]["DeviceClass"] not in kerns:
                continue
            kern_name, kern_file = kerns[bi["Info"]["DeviceClass"]]
            mf = bi["Manifest"]
            mf["OS"]["Digest"] = sha1(dmg)
            mf["KernelCache"]["Digest"] = sha1(kern_file)
            mf["KernelCache"]["Info"]["Path"] = kern_name
        tmp = a.out + ".tmp"
        with zipfile.ZipFile(tmp, "w", zipfile.ZIP_STORED, allowZip64=True) as o:
            o.writestr("BuildManifest.plist", plistlib.dumps(man))
            for zi in z.infolist():
                if zi.filename in ("BuildManifest.plist", os_name, "._" + os_name) or zi.filename.endswith("/"):
                    continue
                with z.open(zi) as src, o.open(zi.filename, "w", force_zip64=True) as dst:
                    shutil.copyfileobj(src, dst, 1 << 22)
            o.write(dmg, os_name)
            for kern_name, kern_file in kerns.values():
                o.write(kern_file, kern_name)
    os.replace(tmp, a.out)
    print("wrote", a.out, os.path.getsize(a.out))


if __name__ == "__main__":
    main()
