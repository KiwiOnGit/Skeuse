#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later, see LICENSE.
"""dsc_syms.py <dyld_shared_cache> <name-regex>: cache VA and file offset of every exported or local symbol matching."""
import re, struct, sys

d = open(sys.argv[1], "rb").read()
rx = re.compile(sys.argv[2])
mo, mc, io, ic = struct.unpack_from("<IIII", d, 0x10)
maps = [struct.unpack_from("<QQQII", d, mo + 32 * i) for i in range(mc)]
lso, lss = struct.unpack_from("<QQ", d, 0x48)


def f2o(va):
    for a, s, fo, _, _ in maps:
        if a <= va < a + s:
            return va - a + fo


def uleb(o):
    r = sh = 0
    while True:
        b = d[o]; o += 1; r |= (b & 0x7F) << sh; sh += 7
        if not b & 0x80:
            return r, o


def exports(img):
    hdr = f2o(img)
    off, segs, info = hdr + 28, {}, None
    for _ in range(struct.unpack_from("<I", d, hdr + 16)[0]):
        cmd, cs = struct.unpack_from("<II", d, off)
        if cmd == 1:
            segs[d[off + 8:off + 24].rstrip(b"\0").decode()] = struct.unpack_from("<IIII", d, off + 24)
        if cmd in (0x22, 0x80000022):
            info = struct.unpack_from("<10I", d, off + 8)
        off += cs
    if not info or not info[9]:
        return
    le_va, _, le_fo, _ = segs["__LINKEDIT"]
    trie = f2o(le_va + info[8] - le_fo)

    def walk(o, pre):
        n, p = uleb(o)
        if n:
            flags, t = uleb(p)
            a, _ = uleb(t)
            yield pre, a
        q = p + n
        cnt = d[q]; q += 1
        for _ in range(cnt):
            e = d.index(b"\0", q)
            c, q2 = uleb(e + 1)
            yield from walk(trie + c, pre + d[q:e].decode())
            q = q2

    yield from walk(trie, "")


images = []
for i in range(ic):
    a, _, _, po, _ = struct.unpack_from("<QQQII", d, io + 32 * i)
    images.append((a, d[po:d.index(b"\0", po)].decode()))
for a, name in images:
    for sym, off in exports(a):
        if rx.search(sym):
            print(f"0x{a + off:08x} off=0x{f2o(a + off):x} {sym}  [{name}]")
nl_off, nl_cnt, str_off, _, ent_off, ent_cnt = struct.unpack_from("<6I", d, lso)
for k in range(ent_cnt):
    _, st, cnt = struct.unpack_from("<III", d, lso + ent_off + 12 * k)
    for j in range(st, st + cnt):
        strx, typ, sect, desc, val = struct.unpack_from("<IBBHI", d, lso + nl_off + 12 * j)
        s = d[lso + str_off + strx:d.index(b"\0", lso + str_off + strx)].decode()
        if rx.search(s):
            print(f"0x{val:08x} off=0x{f2o(val & ~1):x} {s}  [{images[k][1]}] (local)")
