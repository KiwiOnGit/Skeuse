#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.
"""Port the Skeuse kernel patch from the n69 kernelcache to n69u (the other iPhone SE board).

  port_kernel_n69u.py --stock-n69 N69.raw --stock-n69u N69U.raw --delta kernel.delta --out kernel-n69u.delta

Both kernelcaches have the same layout, but one kext region (about 0xafc000-0x115a000 in the file) sits 0x5000
higher in n69u, and some __PRELINK_TEXT kexts (sandbox.kext, -0x80) sit elsewhere too. Every patched word is
written at the matching place, and the branches that cross that region
(kext <-> code cave) are re-encoded so they still land on the same code. Raw = pyimg4 im4p extract output."""
import argparse
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import overlay

CODE = (0x900000, 0x1370000)   # __PLK_TEXT_EXEC, where the shifted region lives
CH = 0x100
UUID = b"7C3457EF-0000-11AA-AA11-00306543ECAC"   # the patch flips one byte of it (also in __PRELINK_INFO)


def sx(v, bits):
    return v - (1 << bits) if v >> (bits - 1) else v


def mask(w):
    """Word with PC-relative immediates cleared, to compare code that moved."""
    if w & 0x7c000000 == 0x14000000:
        return w & 0xfc000000
    if w & 0x9f000000 in (0x90000000, 0x10000000):
        return w & 0x9f00001f
    if w & 0xff000010 == 0x54000000 or w & 0x7e000000 == 0x34000000 or w & 0x3b000000 == 0x18000000:
        return w & 0xff00001f
    if w & 0x7e000000 == 0x36000000:
        return w & 0xfff8001f
    return w


def mwords(d, o, n):
    return [mask(w) for w in struct.unpack_from("<%dI" % n, d, o)]


def pcrel(w, o):
    if w & 0x7c000000 == 0x14000000:
        return "b", o + sx(w & 0x3ffffff, 26) * 4
    if w & 0x9f000000 in (0x90000000, 0x10000000):
        imm = sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21)
        return ("adrp", ((o >> 12) + imm) << 12) if w & 0x80000000 else ("adr", o + imm)
    if w & 0xff000010 == 0x54000000 or w & 0x7e000000 == 0x34000000 or w & 0x3b000000 == 0x18000000:
        return "i19", o + sx((w >> 5) & 0x7ffff, 19) * 4
    if w & 0x7e000000 == 0x36000000:
        return "t14", o + sx((w >> 5) & 0x3fff, 14) * 4


def encode(w, kind, o2, t2):
    if kind == "b":
        d = (t2 - o2) // 4
        assert -(1 << 25) <= d < (1 << 25)
        return (w & 0xfc000000) | (d & 0x3ffffff)
    if kind in ("adrp", "adr"):
        d = ((t2 >> 12) - (o2 >> 12)) if kind == "adrp" else t2 - o2
        return (w & 0x9f00001f) | ((d & 3) << 29) | (((d >> 2) & 0x7ffff) << 5)
    d = (t2 - o2) // 4
    if kind == "i19":
        assert -(1 << 18) <= d < (1 << 18)
        return (w & 0xff00001f) | ((d & 0x7ffff) << 5)
    assert -(1 << 13) <= d < (1 << 13)
    return (w & 0xfff8001f) | ((d & 0x3fff) << 5)


def shift_map(s, u):
    """{chunk offset: 0 | 0x5000 | 'z'(empty) | None} for the code region, found by comparing the two kernels."""
    m = {}
    for o in range(CODE[0], CODE[1], CH):
        a = mwords(s, o, CH // 4)
        nz = sum(1 for x in a if x)
        if not nz:
            m[o] = "z"
            continue
        best = (0, None)
        for d in (0, 0x5000):
            sc = sum(1 for x, y in zip(a, mwords(u, o + d, CH // 4)) if x == y and x)
            if sc > best[0]:
                best = (sc, d)
        m[o] = best[1] if best[0] >= nz * 0.6 else None
    return m


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stock-n69", required=True)
    ap.add_argument("--stock-n69u", required=True)
    ap.add_argument("--delta", required=True, help="the n69 kernel delta")
    ap.add_argument("--out", required=True, help="n69u kernel delta")
    a = ap.parse_args()
    s, u = overlay.read(a.stock_n69), overlay.read(a.stock_n69u)
    p = overlay.apply_runs(s, overlay.read(a.delta))
    assert len(s) == len(u) == len(p), "kernel sizes differ"
    m = shift_map(s, u)

    def shift(o):
        if not CODE[0] <= o < CODE[1]:
            return 0
        v = m[o & ~(CH - 1)]
        if v == "z":   # empty padding: take the nearest real chunk's shift
            for k in range(1, 64):
                for q in (o - (k * CH), o + (k * CH)):
                    if m.get(q & ~(CH - 1)) not in ("z", None):
                        return m[q & ~(CH - 1)]
        if v is None:
            raise SystemExit("no match for %#x in the n69u kernel" % o)
        return v

    def place(o):
        """n69u offset of the n69 patch word at o. CODE words follow shift(); elsewhere the stock word is at the
        same offset, except in __PRELINK_TEXT where some kexts (sandbox.kext, -0x80) are laid out elsewhere: there
        the stock bytes s[o:o+8] are looked up in n69u and must be unique."""
        o2 = o + shift(o)
        if CODE[0] <= o < CODE[1] or u[o2:o2 + 4] == s[o:o + 4]:
            return o2
        hits, i = [], u.find(s[o:o + 8])
        while i >= 0:
            hits.append(i)
            i = u.find(s[o:o + 8], i + 1)
        if len(hits) != 1:
            raise SystemExit("n69u: patch site %#x not found (%d matches)" % (o, len(hits)))
        return hits[0]

    out = bytearray(u)
    words = set()
    for b, e in overlay.runs_delta(s, p):
        for o in range(b & ~3, b + len(e), 4):
            if s[o:o + 4] != p[o:o + 4]:
                words.add(o)
    uuid_at = [x.start() for x in re.finditer(re.escape(UUID), s)]
    skip = {o for i in uuid_at for o in range((i + 7) & ~3, (i + 8 + 3) & ~3, 4)}
    for i in (x.start() for x in re.finditer(re.escape(UUID), u)):
        out[i + 7] = ord("E")
    moved = 0
    for o in sorted(words - skip):
        ow, nw = struct.unpack_from("<I", s, o)[0], struct.unpack_from("<I", p, o)[0]
        o2 = place(o)
        uw = struct.unpack_from("<I", u, o2)[0]
        if uw != ow and mask(uw) != mask(ow):
            raise SystemExit("n69u differs from n69 at the patch site %#x" % o)
        r = pcrel(nw, o)
        if r:
            kind, t = r
            w2 = encode(nw, kind, o2, t + (shift(t) if CODE[0] <= t < CODE[1] else 0))
            moved += w2 != nw
            struct.pack_into("<I", out, o2, w2)
        else:
            for k in range(4):
                if s[o + k] != p[o + k]:
                    out[o2 + k] = p[o + k]
    open(a.out, "wb").write(overlay.pack_runs(overlay.runs_delta(u, bytes(out))))
    print("n69u delta: %d patched words, %d branches re-encoded" % (len(words), moved))


if __name__ == "__main__":
    main()
