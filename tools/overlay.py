#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.
"""Skeuse overlay: the Skeuse system image as a difference against Apple's own firmware.

The image is stock iOS 6.1.4 (10B350) plus files taken from iOS 10.2.1 (14D27) plus Skeuse's own files. The overlay
only holds the last part: a file that equals one in iOS 10.2.1 is a reference, a patched Apple file is a binary delta
against the copy you already have.

  overlay.py make  --root-tar R --data-tar D --ios6 DIR --ios10 DIR --out overlay.tar [--deploy REPO]
  overlay.py apply --overlay overlay.tar --ios6 DIR --ios10 DIR --stage DIR --owners owners.json
  overlay.py kernel-make  --stock STOCK.raw --patched PATCHED.raw --out kernel.delta
  overlay.py kernel-apply --stock STOCK.raw --delta kernel.delta --out PATCHED.raw

--ios6 / --ios10: the root filesystems, mounted or extracted. `apply` fills --stage with iOS 6.1.4 plus the overlay
and writes the owners tools/build_flash_image.py needs (--owners)."""
import hashlib
import io
import json
import os
import shutil
import stat
import struct
import sys
import tarfile

MIN_DERIVE = 16384
EXCLUDE_PKGS = ("com.aaronash.barrel", "eu.heinelt.ifile", "com.victorlobe.veteris", "com.victorlobe.veterishelper",
                "gsc.nike-ipod")
EXTRA_EXCLUDE = ("Applications/BarrelSettings.app", "Library/PreferenceBundles/threedeeprefs.bundle",
                 "Library/MobileSubstrate/DynamicLibraries/threedeeboard", "usr/lib/libSkeuSECompat.dylib.r25bak")


def sha1(b):
    return hashlib.sha1(b).hexdigest()


def norm(n):
    while n.startswith("./"):
        n = n[2:]
    return n.strip("/")


def read(path):
    with open(path, "rb") as f:
        return f.read()


# ------------------------------------------------------------------ deltas
def runs_delta(src, dst):
    """Same-size files: [(offset, bytes)] where they differ."""
    out = []
    n = len(dst)
    step = 1 << 16
    i = 0
    while i < n:
        j = min(i + step, n)
        if src[i:j] != dst[i:j]:
            a = i
            while a < j and src[a] == dst[a]:
                a += 1
            b = j
            while b > a and src[b - 1] == dst[b - 1]:
                b -= 1
            if out and a - (out[-1][0] + len(out[-1][1])) < 16:
                o, d = out.pop()
                out.append((o, d + dst[o + len(d):b]))
            else:
                out.append((a, dst[a:b]))
        i = j
    return out


def pack_runs(runs):
    return b"SKR1" + b"".join(struct.pack("<QI", o, len(d)) + d for o, d in runs)


def apply_runs(src, blob):
    out = bytearray(src)
    p = 4
    while p < len(blob):
        o, n = struct.unpack_from("<QI", blob, p)
        p += 12
        out[o:o + n] = blob[p:p + n]
        p += n
    return bytes(out)


def zstd_delta(src, dst):
    import zstandard
    d = zstandard.ZstdCompressionDict(src, dict_type=zstandard.DICT_TYPE_RAWCONTENT)
    params = zstandard.ZstdCompressionParameters.from_level(19, source_size=len(dst), dict_size=len(src), window_log=27, enable_ldm=True)
    return b"SKZ1" + zstandard.ZstdCompressor(compression_params=params, dict_data=d).compress(dst)


def apply_zstd(src, blob):
    import zstandard
    d = zstandard.ZstdCompressionDict(src, dict_type=zstandard.DICT_TYPE_RAWCONTENT)
    return zstandard.ZstdDecompressor(dict_data=d, max_window_size=1 << 31).decompress(blob[4:], max_output_size=1 << 31)


def make_delta(src, dst):
    if len(src) == len(dst):
        r = runs_delta(src, dst)
        if sum(len(d) for _, d in r) < len(dst) // 4:
            return pack_runs(r)
    return zstd_delta(src, dst)


def apply_delta(src, blob):
    return apply_runs(src, blob) if blob[:4] == b"SKR1" else apply_zstd(src, blob)


# ------------------------------------------------------------------ source discovery
class Index:
    """Hash index of one Apple tree, and a search for the file a patched copy came from."""

    def __init__(self, root, label):
        self.root, self.label = root, label
        self.hashes = {}
        self.files = []
        for dp, dn, fn in os.walk(root):
            for n in fn:
                p = os.path.join(dp, n)
                try:
                    if os.path.islink(p) or not os.path.isfile(p):
                        continue
                    b = read(p)
                except OSError:
                    continue
                rel = os.path.relpath(p, root)
                self.hashes.setdefault(sha1(b), rel)
                self.files.append((rel, len(b)))

    def find_source(self, data, name):
        """Best candidate for a derived file: same stem first, then any Mach-O of similar size containing a sample."""
        samples = []
        n = len(data)
        for k in range(1, 25):
            off = n * k // 26
            w = data[off:off + 48]
            if len(set(w)) > 8:
                samples.append(w)
            if len(samples) >= 6:
                break
        if not samples:
            return None
        stem = os.path.basename(name).lower().replace("skeuse_", "")
        stem = stem.rstrip("0123456789")
        cands = sorted(self.files, key=lambda f: (stem not in os.path.basename(f[0]).lower(), abs(f[1] - n)))
        for rel, size in cands:
            if size < n // 5 or size > n * 6:
                continue
            try:
                b = read(os.path.join(self.root, rel))
            except OSError:
                continue
            if sum(1 for s in samples if s in b) * 2 >= len(samples):
                return rel
        return None


# ------------------------------------------------------------------ make
def pkg_files(dt):
    """Paths owned by the excluded packages, from the dpkg database in data.tar."""
    gone = set()
    with tarfile.open(dt) as t:
        for m in t:
            n = norm(m.name)
            for pk in EXCLUDE_PKGS:
                if n.startswith("lib/dpkg/info/" + pk + "."):
                    gone.add("private/var/" + n)
                    if n.endswith(".list"):
                        for line in t.extractfile(m).read().decode().splitlines():
                            line = norm(line.strip())
                            if line and line != ".":
                                gone.add(line)
    return gone


def status_clean(b):
    out = []
    for stanza in b.decode().split("\n\n"):
        if any(("Package: " + pk + "\n") in stanza + "\n" for pk in EXCLUDE_PKGS):
            continue
        out.append(stanza)
    return "\n\n".join(out).encode()


def make(a):
    rt, dt, ios6, ios10, out = a["root-tar"], a["data-tar"], a["ios6"], a["ios10"], a["out"]
    deploy = a.get("deploy")
    print("indexing iOS 10.2.1 ...", flush=True)
    i10 = Index(ios10, "ios10")
    gone = pkg_files(dt)
    entries, blobs, kept = [], [], set()
    stats = {}
    members = []
    for tarpath, prefix in ((rt, ""), (dt, "private/var/")):
        with tarfile.open(tarpath) as t:
            for m in t:
                n = (prefix + norm(m.name)) if norm(m.name) else ""
                if not n:
                    continue
                members.append((n, m, tarpath))
    seen = set()
    tf = {rt: tarfile.open(rt), dt: tarfile.open(dt)}

    def excluded(n):
        return n in gone or any(n == p or n.startswith(p + "/") or n.startswith(p) and p.endswith("threedeeboard") for p in EXTRA_EXCLUDE)

    pre = {rt: "", dt: "private/var/"}

    def put(n, m, data, tp=None):
        e = {"p": n, "u": m.uid, "g": m.gid, "m": m.mode, "mt": int(m.mtime)}
        if m.isdir():
            e["t"] = "d"
        elif m.issym():
            e["t"] = "l"
            e["l"] = m.linkname
        elif m.islnk():
            e["t"] = "h"
            e["l"] = pre[tp] + norm(m.linkname)
        else:
            e["t"] = "f"
            how = classify(n, data, e)
            stats[how] = stats.get(how, 0) + 1
        entries.append(e)

    def classify(n, data, e):
        h = sha1(data)
        e["h"] = h
        e["s"] = len(data)
        if h in i10.hashes:
            e["how"], e["src"] = "copy", "ios10:" + i10.hashes[h]
            return "copy10"
        sp = os.path.join(ios6, n)
        if os.path.isfile(sp) and not os.path.islink(sp) and os.stat(sp).st_mode & 0o004:   # apply can't read the rest
            try:
                b = read(sp)
            except OSError:
                b = None
            if b is not None:
                if sha1(b) == h:
                    e["how"] = "same"
                    return "same"
                if len(b) >= MIN_DERIVE and len(data) >= MIN_DERIVE:
                    blobs.append(make_delta(b, data))
                    e["how"], e["src"], e["blob"] = "delta", "ios6:" + n, len(blobs) - 1
                    return "delta6"
        if len(data) >= MIN_DERIVE:
            r = i10.find_source(data, n)
            if r:
                blobs.append(make_delta(read(os.path.join(ios10, r)), data))
                e["how"], e["src"], e["blob"] = "delta", "ios10:" + r, len(blobs) - 1
                print("  derived", n, "<-", r, len(blobs[-1]), flush=True)
                return "delta10"
        blobs.append(data)
        e["how"], e["blob"] = "whole", len(blobs) - 1
        return "whole"

    # modifications on top of the tested tars (see the release notes)
    mods = {}
    if deploy:
        for rel in ("usr/lib/libSkeuSECompat.dylib", "usr/lib/libSkeuSELockdownShim.dylib", "usr/lib/libSkeuSEBTFix.dylib"):
            mods[rel] = read(os.path.join(deploy, "deploy/se_hardware", rel))
    for n, m, tp in members:
        if n in seen:
            continue
        seen.add(n)
        if excluded(n):
            continue
        if n.endswith("LaunchDaemons/com.skeuse.commcenter10.plist"):
            continue   # the iOS 10 CommCenter crashes on every boot and Setup hangs behind it
        if n == "skeuse_backup/disabled_daemons/com.apple.ubd.plist" or n == ".skeuse_backup/disabled_daemons/com.apple.ubd.plist":
            continue   # rebuilt by build_flash_image.py
        data = None
        if m.isreg():
            data = tf[tp].extractfile(m).read()
            if n in mods:
                data = mods.pop(n)
            if n == "private/var/lib/dpkg/status":
                data = status_clean(data)
            if n == "System/Library/LaunchDaemons/com.apple.mobile.lockdown.plist" and deploy:
                import plistlib
                d = plistlib.loads(data)
                d.setdefault("EnvironmentVariables", {})["DYLD_INSERT_LIBRARIES"] = "/usr/lib/libSkeuSELockdownShim.dylib"
                data = plistlib.dumps(d, fmt=plistlib.FMT_BINARY)
            if n == "System/Library/LaunchDaemons/com.apple.BTServer.plist" and deploy:
                import plistlib
                d = plistlib.loads(data)
                d.setdefault("EnvironmentVariables", {})["DYLD_INSERT_LIBRARIES"] = "/usr/lib/libSkeuSEBTFix.dylib"
                data = plistlib.dumps(d, fmt=plistlib.FMT_BINARY)
        put(n, m, data, tp)
        kept.add(n)
    for n, data in mods.items():   # new files
        ti = tarfile.TarInfo(n)
        ti.uid = ti.gid = 0
        ti.mode = 0o755
        ti.mtime = 0
        put(n, ti, data)
        kept.add(n)
    # CommCenterLite goes back where launchd reads it
    for e in entries:
        if e["p"] == ".skeuse_backup/disabled_daemons/com.apple.CommCenterLite.plist" or e["p"] == "skeuse_backup/disabled_daemons/com.apple.CommCenterLite.plist":
            c = dict(e)
            c["p"] = "System/Library/LaunchDaemons/com.apple.CommCenterLite.plist"
            c["u"], c["g"], c["m"] = 0, 0, 0o644
            entries.append(c)
            break
    # stock paths missing from the image
    deletes = []
    for dp, dn, fn in os.walk(ios6):
        rel = os.path.relpath(dp, ios6)
        rel = "" if rel == "." else rel
        for nme in list(dn) + fn:
            r = os.path.join(rel, nme) if rel else nme
            if r.startswith("private/var/") or r in kept:
                continue
            if r == "System/Library/LaunchDaemons/com.apple.ubd.plist":
                continue
            full = os.path.join(ios6, r)
            if os.path.isdir(full) and not os.path.islink(full):
                continue
            if nme in (".DS_Store", ".fseventsd", ".Trashes", ".Spotlight-V100", ".TemporaryItems"):
                continue
            deletes.append(r)
    for r in entries:
        pass
    manifest = {"version": 1, "base": {"ios6": "10B350", "ios10": "14D27"}, "entries": entries, "deletes": sorted(deletes)}
    mb = json.dumps(manifest).encode()
    with tarfile.open(out, "w:gz", compresslevel=6) as o:
        ti = tarfile.TarInfo("manifest.json")
        ti.size = len(mb)
        o.addfile(ti, io.BytesIO(mb))
        for i, b in enumerate(blobs):
            ti = tarfile.TarInfo("blobs/%d" % i)
            ti.size = len(b)
            o.addfile(ti, io.BytesIO(b))
    print(json.dumps(stats), "entries", len(entries), "deletes", len(deletes), "overlay", os.path.getsize(out))


# ------------------------------------------------------------------ apply
def _copytree(src, dst):
    for dp, dn, fn in os.walk(src):
        rel = os.path.relpath(dp, src)
        d = dst if rel == "." else os.path.join(dst, rel)
        os.makedirs(d, exist_ok=True)
        for n in list(dn):
            p = os.path.join(dp, n)
            if os.path.islink(p):
                dn.remove(n)
                fn.append(n)
        for n in fn:
            s, t = os.path.join(dp, n), os.path.join(d, n)
            try:
                if os.path.islink(s):
                    os.symlink(os.readlink(s), t)
                elif stat.S_ISREG(os.lstat(s).st_mode):
                    shutil.copyfile(s, t)
                    os.chmod(t, stat.S_IMODE(os.lstat(s).st_mode) | 0o200)
            except OSError:
                pass   # unreadable root-only file; the overlay carries its own copy
        try:
            os.chmod(d, 0o755)
        except OSError:
            pass


def apply(a):
    ios6, ios10, stage, owners_out = a["ios6"], a["ios10"], a["stage"], a["owners"]
    if os.path.exists(stage):
        shutil.rmtree(stage)
    print("copying iOS 6.1.4 ...", flush=True)
    _copytree(ios6, stage)
    t = tarfile.open(a["overlay"])
    man = json.load(t.extractfile("manifest.json"))
    blobs = {}
    for m in t:
        if m.name.startswith("blobs/"):
            blobs[int(m.name[6:])] = t.extractfile(m).read()
    for r in man["deletes"]:
        p = os.path.join(stage, r)
        if os.path.lexists(p):
            os.remove(p)
    owners = {}
    for e in man["entries"]:
        p = os.path.join(stage, e["p"])
        k = e["t"]
        if k == "d":
            os.makedirs(p, exist_ok=True)
            os.chmod(p, 0o755)
            fmt = stat.S_IFDIR
        elif k == "l":
            os.makedirs(os.path.dirname(p), exist_ok=True)
            if os.path.lexists(p):
                os.remove(p) if not os.path.isdir(p) or os.path.islink(p) else shutil.rmtree(p)
            os.symlink(e["l"], p)
            fmt = stat.S_IFLNK
        elif k == "h":
            os.makedirs(os.path.dirname(p), exist_ok=True)
            if os.path.lexists(p):
                os.remove(p)
            os.link(os.path.join(stage, e["l"]), p)
            fmt = stat.S_IFREG
        else:
            os.makedirs(os.path.dirname(p), exist_ok=True)
            how = e["how"]
            if how == "same":
                if not os.path.isfile(p):
                    raise SystemExit("stock file missing from the iOS 6 image: " + e["p"] + " (unreadable? needs a rebuilt overlay)")
            else:
                if how == "whole":
                    data = blobs[e["blob"]]
                else:
                    root, rel = e["src"].split(":", 1)
                    sp = os.path.join(ios10 if root == "ios10" else ios6, rel)
                    src = read(sp)
                    data = src if how == "copy" else apply_delta(src, blobs[e["blob"]])
                if sha1(data) != e["h"]:
                    raise SystemExit("checksum mismatch rebuilding " + e["p"] + " (is this the right iOS firmware?)")
                if os.path.lexists(p):
                    os.remove(p)
                with open(p, "wb") as f:
                    f.write(data)
            os.chmod(p, (e["m"] & 0o7777) | 0o200)
            fmt = stat.S_IFREG
        owners[e["p"]] = [e["u"], e["g"], e["m"] & 0o7777, fmt]
    json.dump(owners, open(owners_out, "w"))
    print("overlay applied:", len(man["entries"]), "entries,", len(man["deletes"]), "removed")


def kernel_make(a):
    s, p = read(a["stock"]), read(a["patched"])
    assert len(s) == len(p), "kernel sizes differ"
    open(a["out"], "wb").write(pack_runs(runs_delta(s, p)) + b"")
    print("kernel delta", os.path.getsize(a["out"]))


def kernel_apply(a):
    out = apply_runs(read(a["stock"]), read(a["delta"]))
    open(a["out"], "wb").write(out)


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    cmd = sys.argv[1]
    a = {}
    k = sys.argv[2:]
    for i in range(0, len(k), 2):
        a[k[i].lstrip("-")] = k[i + 1]
    {"make": make, "apply": apply, "kernel-make": kernel_make, "kernel-apply": kernel_apply}[cmd](a)


if __name__ == "__main__":
    main()
