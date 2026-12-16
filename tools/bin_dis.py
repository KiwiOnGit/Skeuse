#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later, see LICENSE.
"""bin_dis.py <thin-armv7s-macho-or-raw> <file-offset-hex> [nbytes]: Thumb-2 disassembly by file offset."""
import sys, capstone
b = open(sys.argv[1], "rb").read(); o = int(sys.argv[2], 16); n = int(sys.argv[3], 0) if len(sys.argv) > 3 else 64
for i in capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB).disasm(b[o:o+n], o):
    print(f"{i.address:06x}: {i.bytes.hex():<10} {i.mnemonic} {i.op_str}")
