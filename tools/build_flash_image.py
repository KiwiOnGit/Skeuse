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

"""Build the Skeuse flashable image: work/flash/root.tar + work/flash/data.tar (+ manifest.txt).

tools/flash_skeuse.sh writes them to a phone with the clean iOS 6-only layout
(disk0s2 = root, disk0s1 = /private/var); the tars are extracted as root on the phone with
--numeric-owner, so every entry carries its real iOS uid/gid here.

  root.tar  default: work/se_staging_rootfs with owners/modes from the stock iOS 6.1.4 rootfs
            (work/extracted/ios6_rootfs_decrypted.dmg, attached with -owners on); files that
            are new in Skeuse take the owner of their nearest stock ancestor directory.
            Adjustments: fstab for the clean layout, ubd parked, LaunchDaemons root:wheel 0644,
            private/var left empty (its contents go to data.tar).
            --root-tar work/flash/phone_root.tar: use the copy pulled from a working phone by
            tools/replace_ios15.sh instead (already has the right owners and fstab).
  data.tar  work/se_staging_rootfs/private/var (a stock /var plus Skeuse prefs), owners from stock.

  jailbreak work/jb/out/{root,data}.tar (tools/build_jb_bootstrap.py: Cydia, Substrate, OpenSSH, ...) is
            appended to root.tar / data.tar unless --no-jb. Same rule as deploy_round8.sh: a jailbreak
            file that already exists in staging aborts the build; existing directories keep their stock
            owner/mode (the jailbreak's entry for them is dropped).

usage: build_flash_image.py [--root-tar PATH] [--stock-mount DIR] [--stock-owners stock.json] [--no-jb] [--staging DIR] [--owners overlay.json]
  --staging/--owners: the release build (tools/overlay.py apply): staging is iOS 6.1.4 plus the overlay, owners comes with it.
"""
import hashlib
import json
import os
import stat
import subprocess
import sys
import tarfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STAGING = f"{REPO}/work/se_staging_rootfs"
OUT = f"{REPO}/work/flash"
STOCK_DMG = f"{REPO}/work/extracted/ios6_rootfs_decrypted.dmg"
FSTAB = b"/dev/disk0s2 / hfs rw 0 1\n/dev/disk0s1 /private/var hfs rw,nosuid,nodev 0 2\n"
SKIP_NAMES = {".DS_Store", ".fseventsd", ".Trashes", ".Spotlight-V100", ".TemporaryItems"}
PARK = ["System/Library/LaunchDaemons/com.apple.ubd.plist"]   # prepare_se_rootfs.sh step 3c


def attach_stock(mnt):
    if os.path.isdir(f"{mnt}/System"):
        return mnt
    os.makedirs(mnt, exist_ok=True)
    subprocess.run(["hdiutil", "attach", "-readonly", "-nobrowse", "-owners", "on",
                    "-mountpoint", mnt, STOCK_DMG], check=True, stdout=subprocess.DEVNULL)
    return mnt


class Owners:
    def __init__(self, stock, override=None, table=None):
        self.stock = stock
        self.table = table   # {rel: [uid, gid, mode, S_IFMT]} when the stock tree was unpacked without owners (Linux)
        self.cache = {}
        self.override = override or {}   # overlay files: rel -> [uid, gid, mode, S_IFMT]

    def lookup(self, rel):
        """(uid, gid, mode-or-None) for a path relative to the rootfs."""
        o = self.override.get(rel)
        if o:
            return o[0], o[1], (o[2], o[3])
        p = rel
        first = True
        while True:
            if p in self.cache:
                st = self.cache[p]
            elif self.table is not None:
                t = self.table.get(p)
                st = os.stat_result((t[3] | t[2], 0, 0, 1, t[0], t[1], 0, 0, 0, 0)) if t else None
                self.cache[p] = st
            else:
                try:
                    st = os.lstat(os.path.join(self.stock, p) if p else self.stock)
                except FileNotFoundError:
                    st = None
                self.cache[p] = st
            if st is not None:
                if st.st_uid == 99 or st.st_gid == 99:
                    raise SystemExit("stock rootfs is mounted without owners (uid 99); "
                                     "re-attach it with -owners on")
                return st.st_uid, st.st_gid, (stat.S_IMODE(st.st_mode), stat.S_IFMT(st.st_mode)) if first else None
            first = False
            if not p:
                return 0, 0, None
            p = os.path.dirname(p)


def add_tree(tf, src, arc_prefix, stock_prefix, owners, skip_prefixes=(), counts=None):
    inodes = {}
    for dirpath, dirnames, filenames in os.walk(src):
        dirnames[:] = sorted(d for d in dirnames if d not in SKIP_NAMES)
        rel_dir = os.path.relpath(dirpath, src)
        rel_dir = "" if rel_dir == "." else rel_dir
        # r21 fix: os.walk lists symlinks to directories (etc, var, tmp, Library/Preferences, ...) in dirnames, not
        # filenames, so they were silently left out of the image (464 links; first boot then had no /etc/fstab).
        dirlinks = [d for d in dirnames if os.path.islink(os.path.join(dirpath, d))]
        names = [None] + sorted([f for f in filenames if f not in SKIP_NAMES] + dirlinks)
        for name in names:
            rel = rel_dir if name is None else os.path.join(rel_dir, name)
            if any(rel == s or rel.startswith(s + "/") for s in skip_prefixes):
                if name is None:
                    dirnames[:] = []
                continue
            full = os.path.join(src, rel) if rel else src
            st = os.lstat(full)
            arc = "./" + os.path.join(arc_prefix, rel) if (arc_prefix or rel) else "."
            arc = arc.rstrip("/") if arc != "./" else "."
            ti = tarfile.TarInfo(arc)
            fmt = stat.S_IFMT(st.st_mode)
            key = (st.st_dev, st.st_ino)
            if fmt == stat.S_IFREG and st.st_nlink > 1 and key in inodes:
                ti.type = tarfile.LNKTYPE
                ti.linkname = inodes[key]
            elif fmt == stat.S_IFREG:
                ti.type = tarfile.REGTYPE
                ti.size = st.st_size
                if st.st_nlink > 1:
                    inodes[key] = arc
            elif fmt == stat.S_IFDIR:
                ti.type = tarfile.DIRTYPE
            elif fmt == stat.S_IFLNK:
                ti.type = tarfile.SYMTYPE
                ti.linkname = os.readlink(full)
            else:
                print(f"  skipping special file {arc}")
                continue
            srel = os.path.join(stock_prefix, rel) if stock_prefix or rel else ""
            uid, gid, sm = owners.lookup(srel.rstrip("/"))
            mode = stat.S_IMODE(st.st_mode)
            if sm is not None and sm[1] == fmt:
                mode = sm[0]
            if rel.startswith("System/Library/LaunchDaemons/") and fmt == stat.S_IFREG:
                uid, gid, mode = 0, 0, 0o644
            ti.uid, ti.gid, ti.uname, ti.gname = uid, gid, "", ""
            ti.mode = mode
            ti.mtime = int(st.st_mtime)
            if rel == "private/etc/fstab":
                ti.size = len(FSTAB)
                tf.addfile(ti, __import__("io").BytesIO(FSTAB))
            elif ti.type == tarfile.REGTYPE:
                with open(full, "rb") as f:
                    tf.addfile(ti, f)
            else:
                tf.addfile(ti)
            if counts is not None:
                counts[(uid, gid)] = counts.get((uid, gid), 0) + 1


JB = f"{REPO}/work/jb/out"


def append_jb(tf, jb_tar, base):
    """Append the jailbreak tar's entries under base (a staging dir) to tf; never replace a staging file."""
    n = 0
    seen = set()
    with tarfile.open(jb_tar) as jt:
        for m in jt:
            rel = m.name.lstrip("./").rstrip("/")
            if not rel or ".." in rel.split("/"):
                raise SystemExit(f"{jb_tar}: bad member {m.name!r}")
            here = os.path.join(base, rel)
            if rel in seen or (m.issym() and os.path.isdir(here) and not os.path.islink(here)):
                continue   # duplicate member, or a stash symlink over a real stock dir (tar would fail "File exists")
            seen.add(rel)
            parts = rel.split("/")[:-1]
            for i in range(1, len(parts) + 1):   # jb tars can omit parent dirs; tar would create them 0777
                d = "/".join(parts[:i])
                if d not in seen and not os.path.isdir(os.path.join(base, d)):
                    seen.add(d)
                    pi = tarfile.TarInfo("./" + d)
                    pi.type, pi.mode, pi.uid, pi.gid = tarfile.DIRTYPE, 0o755, 0, 0
                    pi.mtime = m.mtime
                    tf.addfile(pi)
                    n += 1
            if m.isdir():
                if os.path.isdir(here):
                    continue   # stock directory: keep its owner/mode
            elif os.path.lexists(here):
                raise SystemExit(f"jailbreak file already in staging: {here} (same no-overwrite rule as deploy_round8.sh)")
            m.name = "./" + rel
            if m.islnk():   # hard link targets are archive paths too
                m.linkname = "./" + m.linkname.lstrip("./")
            tf.addfile(m, jt.extractfile(m) if m.isreg() else None)
            n += 1
    return n


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def main():
    global STAGING
    a = sys.argv[1:]
    global OUT
    if "--out" in a:
        OUT = a[a.index("--out") + 1]
    if "--staging" in a:
        STAGING = a[a.index("--staging") + 1]
    override = None
    if "--owners" in a:
        override = json.load(open(a[a.index("--owners") + 1]))
    root_tar = a[a.index("--root-tar") + 1] if "--root-tar" in a else None
    jb = "--no-jb" not in a
    if jb and not (os.path.exists(f"{JB}/root.tar") and os.path.exists(f"{JB}/data.tar")):
        raise SystemExit(f"{JB}/root.tar or data.tar missing: run tools/build_jb_bootstrap.py, or pass --no-jb")
    table = json.load(open(a[a.index("--stock-owners") + 1])) if "--stock-owners" in a else None
    stock = attach_stock(a[a.index("--stock-mount") + 1] if "--stock-mount" in a else f"{REPO}/work/mnt_ios6o")
    owners = Owners(stock, override, table)
    os.makedirs(OUT, exist_ok=True)
    for p in PARK:
        if not os.path.exists(f"{STAGING}/{p}") and not os.path.exists(f"{STAGING}/.skeuse_backup/disabled_daemons/{os.path.basename(p)}"):
            print(f"note: {p} not in staging")

    if root_tar:
        # r20 review: reject an imported root tar whose fstab is not the clean layout or whose private/var is populated.
        with tarfile.open(root_tar) as tf:
            names = {m.name.lstrip("./"): m for m in tf.getmembers()}
            fm = names.get("private/etc/fstab")
            if fm is None or b"/dev/disk0s1 /private/var hfs" not in tf.extractfile(fm).read():
                raise SystemExit(f"{root_tar}: private/etc/fstab missing or not the clean layout")
            kids = [n for n in names if n.startswith("private/var/") and n != "private/var/"]
            if kids:
                raise SystemExit(f"{root_tar}: non-empty private/var ({len(kids)} entries, e.g. {kids[0]})")
        os.replace(root_tar, f"{OUT}/root.tar") if os.path.abspath(root_tar) == f"{OUT}/root.tar" else \
            subprocess.run(["cp", root_tar, f"{OUT}/root.tar"], check=True)
        print(f"root.tar <- {root_tar}")
    else:
        counts = {}
        with tarfile.open(f"{OUT}/root.tar.part", "w", format=tarfile.GNU_FORMAT) as tf:
            add_tree(tf, STAGING, "", "", owners, skip_prefixes=["private/var/" + x for x in os.listdir(f"{STAGING}/private/var")] + PARK, counts=counts)
            # parked daemons go where prepare_se_rootfs.sh puts them
            for p in PARK:
                src = f"{STAGING}/{p}"
                if os.path.exists(src):
                    ti = tf.gettarinfo(src, f"./.skeuse_backup/disabled_daemons/{os.path.basename(p)}")
                    ti.uid = ti.gid = 0; ti.uname = ti.gname = ""; ti.mode = 0o644
                    with open(src, "rb") as f:
                        tf.addfile(ti, f)
            if jb:
                print(f"root.tar + jailbreak: {append_jb(tf, f'{JB}/root.tar', STAGING)} entries")
        os.replace(f"{OUT}/root.tar.part", f"{OUT}/root.tar")
        print("root.tar owners:", ", ".join(f"{u}:{g}={n}" for (u, g), n in sorted(counts.items(), key=lambda x: -x[1])[:8]))

    counts = {}
    with tarfile.open(f"{OUT}/data.tar.part", "w", format=tarfile.GNU_FORMAT) as tf:
        add_tree(tf, f"{STAGING}/private/var", "", "private/var", owners, counts=counts)
        if jb:
            print(f"data.tar + jailbreak: {append_jb(tf, f'{JB}/data.tar', f'{STAGING}/private/var')} entries")
    os.replace(f"{OUT}/data.tar.part", f"{OUT}/data.tar")
    print("data.tar owners:", ", ".join(f"{u}:{g}={n}" for (u, g), n in sorted(counts.items(), key=lambda x: -x[1])[:8]))

    with open(f"{OUT}/manifest.txt", "w") as m:
        for t in ("root.tar", "data.tar"):
            with tarfile.open(f"{OUT}/{t}") as tf:
                n = sum(1 for _ in tf)
            m.write(f"{t} entries={n} bytes={os.path.getsize(f'{OUT}/{t}')} sha256={sha(f'{OUT}/{t}')}\n")
    print(open(f"{OUT}/manifest.txt").read(), end="")


if __name__ == "__main__":
    main()
