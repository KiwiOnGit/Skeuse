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

"""Decrypt Apple VFDECRYPT (encrcdsa v2) DMG images using a 72-hex-char RootFSKey."""
import hmac
import hashlib
import struct
import sys
from Crypto.Cipher import AES

def decrypt_dmg(in_path: str, out_path: str, key_hex: str) -> None:
    key_bytes = bytes.fromhex(key_hex.strip())
    if len(key_bytes) != 36:
        raise ValueError(f"Expected 36-byte (72 hex) key, got {len(key_bytes)} bytes")
    aes_key = key_bytes[:16]
    hmac_key = key_bytes[16:36]

    with open(in_path, "rb") as fin:
        magic = fin.read(8)
        if magic != b"encrcdsa":
            raise ValueError(f"Not an encrcdsa v2 DMG (magic={magic!r})")
        header = magic + fin.read(504)
        # cencrypted_v2_header:
        # 0x00: sig[8] = "encrcdsa"
        version, = struct.unpack(">I", header[8:12])
        blocksize, datasize, dataoffset = struct.unpack(">IQQ", header[0x34:0x48])
        print(f"encrcdsa v{version}: blocksize={blocksize}, datasize={datasize}, dataoffset={dataoffset}")
        fin.seek(dataoffset)

        with open(out_path, "wb") as fout:
            chunk_no = 0
            remaining = datasize
            while remaining > 0:
                to_read = min(blocksize, remaining)
                # Pad read to blocksize if needed, usually exact multiple or last chunk
                ct = fin.read(blocksize)
                if not ct:
                    break
                iv = hmac.new(hmac_key, struct.pack(">I", chunk_no), hashlib.sha1).digest()[:16]
                pt = AES.new(aes_key, AES.MODE_CBC, iv).decrypt(ct)
                fout.write(pt[:to_read])
                remaining -= to_read
                chunk_no += 1
                if chunk_no % 50000 == 0:
                    pct = (datasize - remaining) * 100.0 / datasize
                    print(f"  {pct:.1f}% ({chunk_no} chunks)...", flush=True)
    print(f"Decrypted {in_path} -> {out_path} ({datasize} bytes)")

if __name__ == "__main__":
    if len(sys.argv) != 4:
        print(f"Usage: {sys.argv[0]} <in.dmg> <out.dmg> <72-hex-key>")
        sys.exit(1)
    decrypt_dmg(sys.argv[1], sys.argv[2], sys.argv[3])
