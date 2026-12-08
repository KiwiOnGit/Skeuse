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

"""Decrypt and decompress Apple IMG3 files (e.g. iOS 6 kernelcache / DeviceTree)."""
import struct
import sys
from Crypto.Cipher import AES
import lzss

def extract_img3(in_path: str, out_path: str, iv_hex: str = None, key_hex: str = None) -> None:
    data = open(in_path, "rb").read()
    magic, full_size, size_no_pack, sig_check_area, ident = struct.unpack("<4sIII4s", data[:20])
    if magic != b"3gmI":
        raise ValueError(f"Not an IMG3 file (magic={magic!r})")
    print(f"IMG3 ident={ident[::-1].decode(errors='replace')} full_size={full_size}")

    pos = 20
    payload = None
    while pos + 12 <= len(data):
        tag, total_len, data_len = struct.unpack("<4sII", data[pos:pos+12])
        if total_len < 12:
            break
        tag_data = data[pos+12:pos+12+data_len]
        if tag == b"ATAD":  # DATA
            payload = tag_data
            break
        pos += total_len

    if payload is None:
        raise ValueError("No DATA tag found in IMG3")

    if iv_hex and key_hex:
        iv = bytes.fromhex(iv_hex.strip())
        key = bytes.fromhex(key_hex.strip())
        # Decrypt multiple of 16 bytes
        n = (len(payload) // 16) * 16
        payload = AES.new(key, AES.MODE_CBC, iv).decrypt(payload[:n]) + payload[n:]

    if payload[:8] == b"complzss":
        comp_sig, comp_type, adler32, uncomp_size, comp_size = struct.unpack(">4s4sIII", payload[:20])
        print(f"Decompressing complzss: {comp_size} -> {uncomp_size} bytes")
        # complzss header is 0x180 bytes
        raw = lzss.decompress(payload[0x180:0x180+comp_size])
        payload = raw[:uncomp_size]

    open(out_path, "wb").write(payload)
    print(f"Wrote {out_path} ({len(payload)} bytes)")

if __name__ == "__main__":
    if len(sys.argv) not in (3, 5):
        print(f"Usage: {sys.argv[0]} <in.img3> <out.bin> [iv_hex key_hex]")
        sys.exit(1)
    iv = sys.argv[3] if len(sys.argv) == 5 else None
    key = sys.argv[4] if len(sys.argv) == 5 else None
    extract_img3(sys.argv[1], sys.argv[2], iv, key)
