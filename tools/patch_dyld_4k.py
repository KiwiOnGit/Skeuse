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

"""Patch iOS 6.1.4 /usr/lib/dyld for 16KB-page ARM64 XNU (iOS 10.2.1):
1. ImageLoaderMachO::mapSegments (0xdbc6): keep PROT_WRITE on mmap() so 4KB-aligned
   __TEXT/__DATA/__LINKEDIT segments sharing a 16KB page do not strip write permission
   from __DATA (fixing SIGBUS KERN_PROTECTION_FAILURE in configd, UserEventAgent,
   mstreamd, HIDPlugins, SpringBoardPlugins).
2. setSegmentPermissions _vm_protect calls (0xcb76, 0xcc8a): return 0 so dyld does not
   re-strip PROT_WRITE on shared 16KB pages after rebasing.
"""
import sys

def main():
    if len(sys.argv) != 2:
        print(f"Usage: {sys.argv[0]} <path/to/usr/lib/dyld>", file=sys.stderr)
        sys.exit(1)
    p = sys.argv[1]
    data = bytearray(open(p, "rb").read())

    patches = [
        # At 0xdbc4: cmp r0, #0 -> cmp r5, #5 (only drop PROT_WRITE on __TEXT r-x, keep rw- on __DATA & __LINKEDIT)
        ("mapSegments_keep_rw_nonexec", 0xdbc4, bytes.fromhex("0028"),     bytes.fromhex("052d")),
        ("vm_protect_1",                0xcb76, bytes.fromhex("0ff023f9"), bytes.fromhex("002000bf")),
        ("vm_protect_2",                0xcc8a, bytes.fromhex("0ff099f8"), bytes.fromhex("002000bf")),
    ]
    for name, off, orig, repl in patches:
        cur = bytes(data[off:off+len(orig)])
        if cur == orig:
            data[off:off+len(orig)] = repl
            print(f"Applied {name} @ 0x{off:x}")
        elif cur == repl:
            print(f"Already applied {name} @ 0x{off:x}")
        else:
            raise RuntimeError(f"{name} @ 0x{off:x}: unexpected bytes {cur.hex()}")

    with open(p, "wb") as f:
        f.write(data)
    print(f"Patched {p} cleanly.")

if __name__ == "__main__":
    main()
