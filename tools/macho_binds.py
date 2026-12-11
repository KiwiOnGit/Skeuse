#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# SPDX-License-Identifier: GPL-2.0-or-later
"""macho_binds.py <arm64 thin Mach-O> [symbol-substring ...]: print "vmaddr addend symbol" for every dyld bind
(pointer slot) of the main image. FairPlay-obfuscated binaries bind with addends, so DYLD_INTERPOSE never matches them."""
import struct, sys

M = 2**64 - 1


def uleb(b, i):
    r = s = 0
    while True:
        x = b[i]; i += 1; r |= (x & 0x7f) << s; s += 7
        if not x & 0x80: return r, i

def sleb(b, i):
    r = s = 0
    while True:
        x = b[i]; i += 1; r |= (x & 0x7f) << s; s += 7
        if not x & 0x80:
            if x & 0x40: r -= 1 << s
            return r, i

def binds(p):
    b = open(p, "rb").read()
    ncmds = struct.unpack_from("<I", b, 16)[0]; off = 32; segs = []; info = None
    for _ in range(ncmds):
        cmd, sz = struct.unpack_from("<II", b, off)
        if cmd == 0x19: segs.append(struct.unpack_from("<Q", b, off + 24)[0])
        if cmd in (0x22, 0x80000022): info = struct.unpack_from("<12I", b, off + 8)
        off += sz
    out = []
    for o, n in ((info[2], info[3]), (info[4], info[5])):  # bind, weak_bind skipped, lazy_bind
        i, end = o, o + n; sym = ""; seg = 0; so = 0; add = 0
        while i < end:
            op = b[i]; i += 1; imm = op & 15; opc = op & 0xf0
            if opc == 0x10: pass
            elif opc == 0x40:
                j = b.index(b"\0", i); sym = b[i:j].decode(); i = j + 1
            elif opc == 0x50: pass
            elif opc == 0x60: add, i = sleb(b, i)
            elif opc == 0x70: seg = imm; so, i = uleb(b, i)
            elif opc == 0x80: d, i = uleb(b, i); so = (so + d) & M
            elif opc == 0x90: out.append((segs[seg] + so, add, sym)); so = (so + 8) & M
            elif opc == 0xa0: out.append((segs[seg] + so, add, sym)); d, i = uleb(b, i); so = (so + d + 8) & M
            elif opc == 0xb0: out.append((segs[seg] + so, add, sym)); so = (so + imm * 8 + 8) & M
            elif opc == 0xc0:
                cnt, i = uleb(b, i); sk, i = uleb(b, i)
                for _ in range(cnt): out.append((segs[seg] + so, add, sym)); so = (so + sk + 8) & M
    return out

if __name__ == "__main__":
    pats = sys.argv[2:]
    for va, add, sym in sorted(binds(sys.argv[1])):
        if not pats or any(x in sym for x in pats): print(f"0x{va:x} 0x{add & (2**64-1):x} {sym}")
