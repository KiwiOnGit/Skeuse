# Skeuse - read HFS+/HFSX volumes (incl. decmpfs-compressed files) in plain Python, no mounting, no root.
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.
"""HfsReader(f, offset): walk a volume and read file data. Unpacks Apple's firmware disk images on Linux."""
import struct
import zlib

PRIVATE = "\0\0\0\0HFS+ Private Data"
u16, u32, u64 = (lambda b, o: struct.unpack_from(">H", b, o)[0]), (lambda b, o: struct.unpack_from(">I", b, o)[0]), (lambda b, o: struct.unpack_from(">Q", b, o)[0])


class Fork:
    """One fork: logical size plus extents (8 in the record, the rest in the extents-overflow tree)."""

    def __init__(self, h, data, fileid=0, ftype=0):
        self.h = h
        self.size = u64(data, 0)
        total = u32(data, 12)
        self.extents = [e for e in (struct.unpack_from(">II", data, 16 + 8 * i) for i in range(8)) if e[1]]
        have = sum(c for _, c in self.extents)
        if have < total and fileid:
            self.extents += h.overflow(fileid, ftype, have)

    def read(self, off=0, n=None):
        n = self.size - off if n is None else min(n, self.size - off)
        out = bytearray()
        bs, pos = self.h.bs, 0
        for s, c in self.extents:
            ln = c * bs
            if n > 0 and off < pos + ln:
                a = max(off - pos, 0)
                take = min(ln - a, n)
                out += self.h.read_abs(s * bs + a, take)
                off += take
                n -= take
            pos += ln
            if n <= 0:
                break
        return bytes(out)


class BTree:
    def __init__(self, fork):
        self.fork = fork
        hdr = fork.read(0, 512)
        self.root, self.first, self.nsz = u32(hdr, 16), u32(hdr, 24), u16(hdr, 32)
        self.cache = {}

    def _node(self, i):
        n = self.cache.get(i)
        if n is None:
            if len(self.cache) > 2048:
                self.cache.clear()
            n = self.cache[i] = self.fork.read(i * self.nsz, self.nsz)
        return n

    def records(self):
        """(key, record) for every leaf record in order; key excludes the 2-byte length."""
        node = self.first
        while node:
            d = self._node(node)
            nrec = u16(d, 10)
            offs = [u16(d, self.nsz - 2 * (i + 1)) for i in range(nrec + 1)]
            for i in range(nrec):
                ro = offs[i]
                klen = u16(d, ro)
                ds = ro + 2 + klen
                ds += ds & 1
                yield d[ro + 2:ro + 2 + klen], d[ds:offs[i + 1]]
            node = u32(d, 0)


def _name(b, o):
    n = u16(b, o)
    return b[o + 2:o + 2 + n * 2].decode("utf-16-be")


class Entry:
    __slots__ = ("path", "kind", "uid", "gid", "mode", "size", "mtime", "ctime", "atime", "rec", "fid", "link", "dev")


class HfsReader:
    def __init__(self, f, offset=0):
        self.f, self.off = f, offset
        vh = self.read_abs(1024, 512)
        if vh[:2] not in (b"H+", b"HX"):
            raise ValueError("not an HFS+ volume")
        self.vh, self.bs = vh, u32(vh, 40)
        self.create_date, self.modify_date = u32(vh, 16), u32(vh, 20)
        self._ovf = None
        self._attrs = None
        self.catalog = BTree(Fork(self, vh[272:352]))
        self.attr_tree = BTree(Fork(self, vh[352:432], 8)) if u64(vh, 352) else None

    def read_abs(self, o, n):
        self.f.seek(self.off + o)
        return self.f.read(n)

    def overflow(self, fileid, ftype, have):
        if self._ovf is None:
            self._ovf = {}
            vh = self.vh
            tree = BTree(Fork(self, vh[192:272]))
            for k, r in tree.records():
                ft, fid, start = k[0], u32(k, 2), u32(k, 6)
                self._ovf.setdefault((fid, ft), []).append((start, [e for e in (struct.unpack_from(">II", r, 8 * i) for i in range(8)) if e[1]]))
        out = []
        for start, ex in sorted(self._ovf.get((fileid, ftype), [])):
            if start >= have:
                out += ex
        return out

    # ------------------------------------------------------------------ catalog
    def walk(self):
        """Yield an Entry for every file, folder and symlink below the root (hard links resolved to their data)."""
        folders = {2: (1, "")}
        recs, inodes, priv = [], {}, None
        for k, r in self.catalog.records():
            parent, name = u32(k, 0), _name(k, 4)
            t = struct.unpack_from(">h", r, 0)[0]
            if t == 1:
                folders[u32(r, 8)] = (parent, name)
                if parent == 2 and name == PRIVATE:
                    priv = u32(r, 8)
            if t in (1, 2):
                recs.append((parent, name, t, r))
        for parent, name, t, r in recs:
            if priv is not None and parent == priv and t == 2:
                inodes[name] = r
        paths = {2: ""}

        def path_of(pid):
            if pid in paths:
                return paths[pid]
            par, nm = folders[pid]
            p = (path_of(par) + "/" + nm).lstrip("/")
            paths[pid] = p
            return p

        for parent, name, t, r in recs:
            if parent == 1 or parent == priv or (parent == 2 and name == PRIVATE) or parent not in folders:
                continue
            e = Entry()
            e.path = (path_of(parent) + "/" + name).lstrip("/")
            e.link = None
            src = r
            if t == 2 and r[48:56] == b"hlnkhfs+":
                e.link = u32(r, 44)
                src = inodes.get("iNode%d" % e.link, r)
            e.rec = src
            self._fill(e, src, t)
            yield e

    def root(self):
        for k, r in self.catalog.records():
            if u32(k, 0) == 1:
                continue
            if struct.unpack_from(">h", r, 0)[0] == 1 and u32(r, 8) == 2:
                e = Entry()
                e.path, e.link, e.rec = "", None, r
                self._fill(e, r, 1)
                return e

    def _fill(self, e, r, t):
        e.fid = u32(r, 8)
        e.ctime, e.mtime, _a, e.atime = struct.unpack_from(">IIII", r, 12)
        e.uid, e.gid, e.mode, e.dev = u32(r, 32), u32(r, 36), u16(r, 42), u32(r, 44)
        e.size = 0
        if t == 1:
            e.kind = "d"
            return
        e.kind = {0o120000: "l", 0o100000: "f"}.get(e.mode & 0o170000, "x")
        e.size = u64(r, 88)

    # ------------------------------------------------------------------ file data
    def attrs(self, fid):
        if self._attrs is None:
            idx = {}
            if self.attr_tree:
                for k, r in self.attr_tree.records():
                    idx.setdefault(u32(k, 2), {})[_name(k, 10)] = r
            self._attrs = idx
        return self._attrs.get(fid, {})

    def read(self, e):
        """Whole content of a file or symlink (decmpfs transparently decompressed)."""
        r = e.rec
        if r[41] & 0x20:   # UF_COMPRESSED
            return self._decmpfs(e)
        return Fork(self, r[88:168], e.fid, 0).read()

    def copy_to(self, e, out):
        """Write a file's content to a binary file object without holding it all in memory (when it is not compressed)."""
        r = e.rec
        if r[41] & 0x20:
            out.write(self._decmpfs(e))
            return
        fk = Fork(self, r[88:168], e.fid, 0)
        for off in range(0, fk.size, 1 << 24):
            out.write(fk.read(off, 1 << 24))

    def _decmpfs(self, e):
        r = e.rec
        a = self.attrs(e.fid).get("com.apple.decmpfs")
        if a is None:
            raise ValueError("compressed file without decmpfs header: " + e.path)
        data = a[16:16 + u32(a, 12)]
        magic, typ, usize = struct.unpack_from("<IIQ", data, 0)
        if magic != 0x636D7066:
            raise ValueError("bad decmpfs header: " + e.path)
        body = data[16:]
        if typ in (3, 7, 11, 9):   # inline
            if typ == 9:
                return body
            return _unpack(typ, body, usize)
        rs = Fork(self, r[168:248], e.fid, 0xFF).read()
        return _unpack_rsrc(typ, rs, usize)


def lzvn_decode(src, dst_size):
    """LZVN (decmpfs types 7 and 8)."""
    out = bytearray()
    i, n, D = 0, len(src), 0
    while i < n:
        op = src[i]
        if op == 0x06:   # end of stream
            break
        if op in (0x0E, 0x16):   # nop
            i += 1
            continue
        if op >= 0xE0:
            if op >= 0xF0:   # match with the previous distance
                if op == 0xF0:
                    M = src[i + 1] + 16
                    i += 2
                else:
                    M = op & 15
                    i += 1
                _copy(out, D, M)
            else:   # literals only
                if op == 0xE0:
                    L = src[i + 1] + 16
                    i += 2
                else:
                    L = op & 15
                    i += 1
                out += src[i:i + L]
                i += L
            continue
        if 0xA0 <= op <= 0xBF:   # medium distance: 101LLMMM MMDDDDDD DDDDDDDD
            L = (op >> 3) & 3
            M = (((op & 7) << 2) | (src[i + 1] & 3)) + 3
            D = (src[i + 1] >> 2) | (src[i + 2] << 6)
            i += 3
        elif (op & 7) == 7:   # previous distance: LLMMM111
            L, M = op >> 6, ((op >> 3) & 7) + 3
            i += 1
        elif (op & 7) == 6:   # large distance: LLMMM110 DDDDDDDD DDDDDDDD
            L, M = op >> 6, ((op >> 3) & 7) + 3
            D = src[i + 1] | (src[i + 2] << 8)
            i += 3
        else:   # small distance: LLMMMDDD DDDDDDDD
            L, M = op >> 6, ((op >> 3) & 7) + 3
            D = ((op & 7) << 8) | src[i + 1]
            i += 2
        out += src[i:i + L]
        i += L
        _copy(out, D, M)
    return bytes(out[:dst_size])


def _copy(out, d, m):
    if d <= 0 or d > len(out):
        raise ValueError("lzvn: bad distance")
    s = len(out) - d
    if d >= m:
        out += out[s:s + m]
    else:
        for k in range(m):
            out.append(out[s + k])


def _unpack(typ, body, usize):
    if typ == 3:   # zlib inline; leading 0xFF means stored
        if body[:1] == b"\xff":
            return body[1:1 + usize]
        return zlib.decompress(body)
    if typ == 7:
        if body[:1] == b"\xff":
            return body[1:1 + usize]
        return lzvn_decode(body, usize)
    raise ValueError("unsupported decmpfs type %d" % typ)


def _unpack_rsrc(typ, rs, usize):
    if typ == 4:   # zlib in resource fork: 0x100 header, then LE table of (offset, size)
        base = u32(rs, 0)
        n = struct.unpack_from("<I", rs, base + 4)[0]
        out = bytearray()
        for i in range(n):
            off, ln = struct.unpack_from("<II", rs, base + 8 + 8 * i)
            blk = rs[base + 4 + off:base + 4 + off + ln]
            out += blk[1:] if blk[:1] == b"\xff" else zlib.decompress(blk)
        return bytes(out[:usize])
    if typ == 8:   # LZVN in resource fork: table of u32 offsets
        n = (struct.unpack_from("<I", rs, 0)[0] // 4) - 1
        offs = struct.unpack_from("<%dI" % (n + 1), rs, 0)
        out = bytearray()
        for i in range(n):
            blk = rs[offs[i]:offs[i + 1]]
            out += blk[1:] if blk[:1] == b"\x06" else lzvn_decode(blk, 65536)
        return bytes(out[:usize])
    raise ValueError("unsupported decmpfs type %d" % typ)


HIDDEN = {".journal", ".journal_info_block", ".HFS+ Private Directory Data\r"}


def extract(dmg_path, dest, sidecar=None, log=print):
    """Unpack an Apple firmware dmg into dest as the current user (no root, no mounting). Files get mode|0o200 and
    directories 0o755 so the tree stays deletable; the real uid/gid/mode of every entry goes to the sidecar JSON as
    {path: [uid, gid, mode, S_IFMT]} (what a macOS `-owners on` mount would report)."""
    import json
    import os
    import stat
    import dmgio
    D = dmgio.Dmg(dmg_path)
    h = HfsReader(dmgio.DmgFile(D), D.hfs_offset())
    table = {}
    done = 0
    for e in h.walk():
        top = e.path.split("/", 1)[0]
        if top in HIDDEN:   # what a macOS mount hides: journal files and the directory hard-link store
            continue
        p = os.path.join(dest, e.path) if e.path else dest
        perm = e.mode & 0o7777
        if e.kind == "d":
            os.makedirs(p, exist_ok=True)
            os.chmod(p, 0o755)
            fmt = stat.S_IFDIR
        elif e.kind == "l":
            os.makedirs(os.path.dirname(p), exist_ok=True)
            if os.path.lexists(p):
                os.remove(p)
            os.symlink(h.read(e).decode("utf-8", "surrogateescape"), p)
            fmt = stat.S_IFLNK
        else:
            os.makedirs(os.path.dirname(p), exist_ok=True)
            if os.path.lexists(p):
                os.remove(p)
            with open(p, "wb") as f:
                h.copy_to(e, f)
            os.chmod(p, perm | 0o200)
            fmt = stat.S_IFREG
        table[e.path] = [e.uid, e.gid, perm, fmt]
        done += 1
        if done % 20000 == 0:
            log("  %d files" % done)
    if sidecar:
        json.dump(table, open(sidecar, "w"))
    return len(table)


if __name__ == "__main__":
    import sys
    if len(sys.argv) < 4 or sys.argv[1] != "extract":
        raise SystemExit("usage: hfsx.py extract DMG DEST [owners.json]")
    print(extract(sys.argv[2], sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else None), "entries")
