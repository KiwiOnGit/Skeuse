#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later, see LICENSE.
"""dsc_dis.py <cache> <va-hex> [bytes=64] [arm]: Thumb-2 (default) / ARM disassembly of cache bytes at a VA."""
import struct, sys
import capstone
d = open(sys.argv[1], "rb")
va = int(sys.argv[2], 16); n = int(sys.argv[3], 0) if len(sys.argv) > 3 else 64
arm = len(sys.argv) > 4
h = d.read(0x100); mo, mc = struct.unpack_from("<II", h, 0x10)
for i in range(mc):
    a, s, fo, _, _ = struct.unpack_from("<QQQII", h, mo + 32 * i)
    if a <= va < a + s:
        d.seek(fo + va - a); b = d.read(n); break
cs = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM if arm else capstone.CS_MODE_THUMB)
for i in cs.disasm(b, va & ~1):
    print(f"{i.address:08x}: {i.bytes.hex():<10} {i.mnemonic} {i.op_str}")
