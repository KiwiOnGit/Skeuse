#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later, see LICENSE.
"""patch_linkedit16k.py <macho32> [out]: move __LINKEDIT's vmaddr up to the next 16K boundary. iOS 7 images whose __DATA ends mid 16K page
before __LINKEDIT (VirtualAudio) get __DATA's relocation writes faulted on the 16K-page kernel. Only the vm address moves; dyld derives
the linkedit base from vmaddr - fileoff, so nothing else changes."""
import struct, sys
p = sys.argv[1]; d = bytearray(open(p, "rb").read())
off = 28 if struct.unpack_from("<I", d, 0)[0] == 0xfeedface else None
assert off, "not a 32-bit thin Mach-O"
n = struct.unpack_from("<I", d, 16)[0]; o = off
for _ in range(n):
    cmd, sz = struct.unpack_from("<II", d, o)
    if cmd == 1 and d[o + 8:o + 18].rstrip(b"\0") == b"__LINKEDIT":
        va = struct.unpack_from("<I", d, o + 24)[0]; na = (va + 0x3fff) & ~0x3fff
        if na != va:
            struct.pack_into("<I", d, o + 24, na); print(f"__LINKEDIT vmaddr {va:#x} -> {na:#x}")
        break
    o += sz
open(sys.argv[2] if len(sys.argv) > 2 else p, "wb").write(d)
