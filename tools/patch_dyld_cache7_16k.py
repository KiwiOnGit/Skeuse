#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later, see LICENSE.
"""Make an iOS 7.1.2 dyld_shared_cache_armv7s mappable by the iOS 10.2.1 arm64 kernel (16 KB pages).

The 7.1.2 cache has 4 KB-aligned file offsets (0xc28e000, 0xe164000). The kernel needs 16 KB-aligned
foff/size, so zero pad is inserted before mappings 1 and 2 (VM addresses never move, so every pointer and
every LINKEDIT-relative offset in the images stays valid) and the slide info is dropped (no slide, as on iOS 6).
usage: patch_dyld_cache7_16k.py <dyld_shared_cache_armv7s>   (in place, idempotent)
"""
import os, struct, sys

P = 0x4000
al = lambda x: (x + P - 1) & ~(P - 1)

p = sys.argv[1]
with open(p, "rb") as f:
    hdr = bytearray(f.read(0x1000))
magic, mo, mc = struct.unpack_from("<16sII", hdr, 0)
assert magic.startswith(b"dyld_v1  armv7s") and mc == 3
maps = [list(struct.unpack_from("<QQQII", hdr, mo + 32 * i)) for i in range(mc)]
if all(m[2] % P == 0 and m[1] % P == 0 for m in maps) and struct.unpack_from("<QQ", hdr, 0x38) == (0, 0):
    print("cache already 16K-aligned")
    sys.exit(0)

tmp = p + ".new"
shift, newmaps = 0, []
with open(p, "rb") as src, open(tmp, "wb") as dst:
    for i, (addr, size, foff, mx, ini) in enumerate(maps):
        assert dst.tell() == foff + shift
        nf = al(foff + shift)
        dst.write(b"\0" * (nf - dst.tell()))      # pad up to the aligned foff
        shift = nf - foff
        src.seek(foff)
        left = size
        while left:
            b = src.read(min(left, 1 << 24)); dst.write(b); left -= len(b)
        pad = al(size) - size
        dst.write(b"\0" * pad)
        shift += pad
        newmaps.append((addr, al(size), nf, mx, ini))
    # everything after the last mapping (local symbols etc.) moves by the final shift; the code signature at the
    # file end (dyld maps it as a 4th region, fileSize - codeSignatureOffset) gets 16K-aligned offset and size
    tail = maps[-1][2] + maps[-1][1]
    cs_src = struct.unpack_from("<Q", hdr, 0x28)[0]
    src.seek(tail)
    left = cs_src - tail
    while left:
        b = src.read(min(left, 1 << 24)); dst.write(b); left -= len(b)
    cs_new = al(dst.tell())
    dst.write(b"\0" * (cs_new - dst.tell()))
    while True:
        b = src.read(1 << 24)
        if not b:
            break
        dst.write(b)
    dst.write(b"\0" * (al(dst.tell()) - dst.tell()))
    tail_shift = shift

for i, m in enumerate(newmaps):
    struct.pack_into("<QQQII", hdr, mo + 32 * i, *m)
# slide info off; codeSignature (0x28/0x30) and localSymbols (0x48) are file offsets
struct.pack_into("<QQ", hdr, 0x38, 0, 0)
struct.pack_into("<Q", hdr, 0x28, cs_new)
ls_o, ls_s = struct.unpack_from("<QQ", hdr, 0x48)
if ls_s:
    struct.pack_into("<Q", hdr, 0x48, ls_o + tail_shift)
with open(tmp, "r+b") as f:
    f.write(hdr[:0x1000])
os.replace(tmp, p)
for m in newmaps:
    print("map 0x%x +0x%x foff 0x%x prot %d/%d" % m)
