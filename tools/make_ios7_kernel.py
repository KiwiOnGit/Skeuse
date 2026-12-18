#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later, see LICENSE.
"""make_ios7_kernel.py <skeuse.n69 im4p> <out im4p>: iOS 7.1.2 wants the stock 32-bit commpage (0xFFFF4000) and the stock
shared region (0x2c000000+0x14000000); undo the iOS 6 relocations of both. It also sends IOMobileFramebuffer swaps as a
312-byte struct (selector 5); translate it to the 544-byte iOS 10 one."""
import os, struct, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from patch_kernelcache_se import find_text_exec, find_segment, write_cave

REV = [  # va, iOS 6 word, stock word
    (0xfffffff0070cb694, 0x129fffe1, 0x1297ffe1), (0xfffffff0070cb6a8, 0x129fffe1, 0x1297ffe1),
    (0xfffffff0070cb6bc, 0x1410bf5d, 0x8b090108),
    (0xfffffff007387570, 0x52a6001b, 0x52a5801b), (0xfffffff007387574, 0x52a2001a, 0x52a2801a)]

def _b(src, dst):
    return 0x14000000 | (((dst - src) >> 2) & 0x3ffffff)

# iOS 7's IOHIDEvent wire format is iOS 10's own (28-byte queue header, 16-byte event base): undo the iOS 6 serializer hooks.
_RB = 0xfffffff0064a9a6c
_HID6 = [0xf9401808, 0xf9000028, 0xf9402408, 0xf9000428, 0xd1004042, 0x91004021, _b(_RB + 0x18, 0xfffffff006e52c00)] + [0xd503201f] * 5
_HID10 = [0xf9401808, 0xf9000028, 0xf9402408, 0xb9001028, 0xd360fd08, 0xb9001828,
          0xf9401c08, 0xf9000428, 0xb900143f, 0xd1007042, 0x91007021, _b(_RB + 0x2c, 0xfffffff0064a98ac)]
HID_REV = [(0xfffffff0064a9830, 0x91008114, 0x91007114), (0xfffffff0064a9874, 0xd1004114, 0xd1007114)] + \
          [(_RB + 4 * i, o, n) for i, (o, n) in enumerate(zip(_HID6, _HID10))]

# iOS 7 swap (4 layers): swapID/surfaces @0x18, src rects @0x2c, per-layer 8B block @0xac, dst rects @0xcc, masks/flags @0x10c.
# Same field mapping the iOS 6 cave uses for its 216-byte struct; hooked where that cave rejects unknown sizes.
SWAP7_HOOK, SWAP7_CAVE = 0xfffffff006e528d4, 0xfffffff006e52a00
SWAP7_WORDS = [
    0xa9bf7bfd,
    0x910003fd,
    0xd10883ff,
    0x910003e9,
    0x5280088a,
    0xf800853f,
    0x7100054a,
    0x54ffffc1,
    0xf9401841,
    0x29432829,
    0x29032be9,
    0x29442829,
    0x29042be9,
    0x2945a829,
    0x29052be9,
    0x2946a829,
    0x29062be9,
    0x2947a829,
    0x29072be9,
    0x2948a829,
    0x29082be9,
    0x2949a829,
    0x29092be9,
    0x294aa829,
    0x290a2be9,
    0x2955a829,
    0x290b2be9,
    0x2956a829,
    0x290c2be9,
    0x2957a829,
    0x290d2be9,
    0x2959a829,
    0x290e2be9,
    0x295aa829,
    0x290f2be9,
    0x295ba829,
    0x29102be9,
    0x295ca829,
    0x29112be9,
    0x295da829,
    0x29122be9,
    0x295ea829,
    0x29132be9,
    0x91040022,
    0x2941a849,
    0x29142be9,
    0x2942a849,
    0x29152be9,
    0x2943a849,
    0x29162be9,
    0xb9412429,
    0xb900bbe9,
    0x910003e1,
    0xf9406c00,
    0xf9400008,
    0xf942c102,
    0xd63f0040,
    0x910883ff,
    0xa8c17bfd,
    0xd65f03c0,
]

def main():
    src, out = sys.argv[1:3]
    py, W = sys.executable, os.path.dirname(os.path.abspath(out)) or "."
    body, extra = os.path.join(W, "kc7.body"), os.path.join(W, "kc7.extra")
    subprocess.check_call([py, "-m", "pyimg4", "im4p", "extract", "-i", src, "-o", body, "--extra", extra])
    data, ex = bytearray(open(body, "rb").read()), open(extra, "rb").read()
    if data[-len(ex):] == ex:
        del data[-len(ex):]
    vm, fo, _ = find_text_exec(data)
    for va, old, new in REV:
        o = fo + va - vm
        cur = struct.unpack_from("<I", data, o)[0]
        if cur == new:
            continue
        assert cur == old, f"{va:#x}: {cur:#x}"
        struct.pack_into("<I", data, o, new)
    pvm, pfo, _ = find_segment(data, "__PLK_TEXT_EXEC")
    for va, old, new in HID_REV:
        cur = struct.unpack_from("<I", data, pfo + va - pvm)[0]
        if cur != new:
            assert cur == old, f"HID {va:#x}: {cur:#x}"
            struct.pack_into("<I", data, pfo + va - pvm, new)
    svm, sfo, _ = find_segment(data, "__PRELINK_TEXT")  # System Policy op 13 file-map-executable -> allow (OpenCL program dylibs)
    o = sfo + 0xfffffff006301fe4 - svm
    if struct.unpack_from("<H", data, o)[0] != 0xf9:
        assert struct.unpack_from("<H", data, o)[0] == 0xee, "system policy op13"
        struct.pack_into("<H", data, o, 0xf9)
    o = pfo + SWAP7_HOOK - pvm
    hook = 0x14000000 | ((SWAP7_CAVE - SWAP7_HOOK) >> 2)
    if struct.unpack_from("<I", data, o)[0] != hook:
        assert struct.unpack_from("<I", data, o)[0] == 0x17db88af, "swap hook site"
        write_cave(data, pvm, pfo, SWAP7_CAVE, SWAP7_WORDS, "iomfb_swap7_cave")
        struct.pack_into("<I", data, o, hook)
    open(body, "wb").write(data)
    subprocess.check_call([py, "-m", "pyimg4", "im4p", "create", "-i", body, "-o", out, "-f", "krnl",
                           "-d", "KernelCacheBuilder-1162.30.1", "--lzss", "--extra", extra])
    os.remove(body); os.remove(extra)

main()
