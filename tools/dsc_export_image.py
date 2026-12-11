#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.
"""List exports of one image in a dyld_v1 shared cache and dump its raw text bytes.

usage: dsc_export_image.py <dyld_shared_cache> <install-name> [--dump-text OUT.bin]
Read-only. Used to get exports such as libInFieldCollection.dylib from iOS 10 caches.
"""
import struct
import sys


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    path, want = sys.argv[1], sys.argv[2]
    d = open(path, "rb").read()
    mo, mc, io, ic = struct.unpack_from("<IIII", d, 0x10)
    maps = [struct.unpack_from("<QQQII", d, mo + 32 * i) for i in range(mc)]

    def f2o(va):
        for a, s, fo, _, _ in maps:
            if a <= va < a + s:
                return va - a + fo
        raise KeyError(hex(va))

    def uleb(o):
        r = sh = 0
        while True:
            b = d[o]
            o += 1
            r |= (b & 0x7F) << sh
            sh += 7
            if not b & 0x80:
                return r, o

    img = None
    for i in range(ic):
        a, _, _, po, _ = struct.unpack_from("<QQQII", d, io + 32 * i)
        if d[po : d.index(b"\0", po)].decode() == want:
            img = a
            break
    if img is None:
        sys.exit(f"{want} not in cache")

    hdr = f2o(img)
    is32 = struct.unpack_from("<I", d, hdr)[0] == 0xFEEDFACE   # armv7(s) caches
    ncmds = struct.unpack_from("<I", d, hdr + 16)[0]
    segs, dyldinfo, off = {}, None, hdr + (28 if is32 else 32)
    for _ in range(ncmds):
        cmd, cs = struct.unpack_from("<II", d, off)
        if cmd == (0x1 if is32 else 0x19):
            segs[d[off + 8 : off + 24].rstrip(b"\0").decode()] = struct.unpack_from("<IIII" if is32 else "<QQQQ", d, off + 24)
        if cmd in (0x80000022, 0x22):
            dyldinfo = struct.unpack_from("<10I", d, off + 8)
        off += cs

    le_va, _, le_fo, _ = segs["__LINKEDIT"]
    trie_o = f2o(le_va + (dyldinfo[8] - le_fo))
    res = []

    def walk(o, prefix):
        tsz, p = uleb(o)
        if tsz:
            _, t = uleb(p)
            addr, _ = uleb(t)
            res.append((prefix, addr))
        q = p + tsz
        nk = d[q]
        q += 1
        for _ in range(nk):
            e = d.index(b"\0", q)
            lbl = prefix + d[q:e].decode()
            child, q = uleb(e + 1)
            walk(trie_o + child, lbl)

    walk(trie_o, "")
    for name, addr in res:
        print(f"{addr:#x} {name}  abs={img + addr:#x}")

    if "--dump-text" in sys.argv:
        out = sys.argv[sys.argv.index("--dump-text") + 1]
        t_va, t_vs, _, _ = segs["__TEXT"]
        o = f2o(t_va)
        open(out, "wb").write(d[o : o + t_vs])
        print(f"text: {t_vs:#x} bytes from {t_va:#x} -> {out}")


if __name__ == "__main__":
    main()
