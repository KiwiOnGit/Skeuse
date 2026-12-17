#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
"""Adapt only the tested iOS 10.2.1 CommCenter before the existing signing step."""
import hashlib
import struct
import sys
from pathlib import Path

# Exclude the mutable Mach-O header, load commands and signature.
CODE = slice(0x4000, 0xAC0000)
EXPECTED = "74bb77397b6723f0d98067a01d95cfe0e390d6ae5076c15ff62c46b32804f771"


def prepare(path):
    data = bytearray(path.read_bytes())
    if hashlib.sha256(data[CODE]).hexdigest() != EXPECTED:
        raise ValueError("Unsupported CommCenter build")
    # The legacy Bluetooth service cannot satisfy these three optional
    # lookups. Return nil locally to avoid continuous reconnect attempts.
    edits = [
        (0x5C1EBC, 0xF944F100, 0xAA1F03E0),
        (0x5C3C60, 0xF944F320, 0xAA1F03E0),
        (0x5C3C88, 0xF944F320, 0xAA1F03E0),
        # Use the legacy radio access technology selector for both requests.
        (0x7DE478, 0x91364042, 0x91344042),
        (0x7E261C, 0x91364042, 0x91344042),
    ]
    for offset, old, new in edits:
        if struct.unpack_from("<I", data, offset)[0] != old:
            raise ValueError(f"Unexpected instruction at {offset:#x}")
        struct.pack_into("<I", data, offset, new)
    path.write_bytes(data)


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
