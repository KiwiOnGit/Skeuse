#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later, see LICENSE.
"""iOS 7.1.2 /usr/lib/dyld (armv7s) for 16 KB-page XNU: ImageLoader::mapSegments computes the mmap protection from the
segment's initprot (`and r2,r0,#5; tst r0,#2; orrne r2,r2,#2`). 4 KB segments share 16 KB pages, so keep PROT_WRITE on every
segment except plain r-x (same effect as the iOS 6 patch): `tst.w r0,#2` -> `cmp r2,#5` + nop, so the following `it ne; orrne`
adds write unless the protection is R|X.   usage: patch_dyld7_4k.py <usr/lib/dyld>
TODO (unresolved, needs boot logs): the setSegmentPermissions vm_protect calls that strip write again after rebasing."""
import sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
OFF, OLD, NEW = 0x5890, bytes.fromhex("10f0020f"), bytes.fromhex("052a00bf")
cur = bytes(b[OFF:OFF + 4])
if cur == NEW:
    print("already patched"); sys.exit(0)
if cur != OLD or bytes(b[0x588a:0x588e]) != bytes.fromhex("00f00502"):
    sys.exit(f"unexpected bytes at 0x{OFF:x}: {cur.hex()} (not the 7.1.2 11D257 dyld?)")
b[OFF:OFF + 4] = NEW
open(p, "wb").write(b)
print("patched mapSegments protection @file 0x5890")
