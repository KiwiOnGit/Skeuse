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

"""Let macOS attach an emulator disk image that carries a phone-style 4096-byte-block GPT.

  gpt4k_to_512.py to512 disk.img   saves the 4K GPT blocks to disk.img.gpt4k.bak and writes an
                                   equivalent 512-byte-sector GPT (same partition byte ranges, same
                                   entry order) so `hdiutil attach -nomount` shows the partitions
  gpt4k_to_512.py to4k  disk.img   puts the saved 4K GPT back (byte-identical) for qemu/the phone
"""
import os
import struct
import sys
import zlib

B = 4096
HDR = "<8sIIIIQQQQ16sQIII"


def main(mode, img):
    bak = img + ".gpt4k.bak"
    size = os.path.getsize(img)
    with open(img, "r+b") as f:
        if mode == "to4k":
            data = open(bak, "rb").read()
            f.seek(0); f.write(data[:6 * B])
            f.seek(size - 5 * B); f.write(data[6 * B:])
            # the 512 backup header lived in the last 512 bytes, now overwritten by the 4K backup block
            print(f"restored 4K GPT on {img}")
            return
        f.seek(0); head = f.read(6 * B)
        f.seek(size - 5 * B); tail = f.read(5 * B)
        h = struct.unpack(HDR, head[B:B + 92])
        assert h[0] == b"EFI PART" and h[5] == 1, "no 4K GPT at LBA 1"
        if not os.path.exists(bak):
            open(bak, "wb").write(head + tail)
        guid, n, esz = h[9], h[11], h[12]
        arr = bytearray(head[2 * B:2 * B + n * esz])
        for i in range(n):
            o = i * esz
            first, last = struct.unpack_from("<QQ", arr, o + 32)
            if first or last:
                struct.pack_into("<QQ", arr, o + 32, first * 8, (last + 1) * 8 - 1)
        total = size // 512
        ecrc = zlib.crc32(arr) & 0xFFFFFFFF
        eblk = len(arr) // 512
        first_u, last_u = 2 + eblk, total - 2 - eblk

        def hdr(my, alt, ents):
            b = bytearray(struct.pack(HDR, b"EFI PART", 0x10000, 92, 0, 0, my, alt, first_u, last_u,
                                      guid, ents, n, esz, ecrc))
            struct.pack_into("<I", b, 16, zlib.crc32(b) & 0xFFFFFFFF)
            return bytes(b) + bytes(512 - 92)
        mbr = bytearray(512)
        mbr[446:462] = struct.pack("<BBBBBBBBII", 0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF, 1,
                                   min(total - 1, 0xFFFFFFFF))
        mbr[510:512] = b"\x55\xaa"
        f.seek(0); f.write(bytes(mbr) + hdr(1, total - 1, 2) + bytes(arr))
        f.seek((total - 1 - eblk) * 512); f.write(bytes(arr) + hdr(total - 1, 1, total - 1 - eblk))
        print(f"wrote 512-sector GPT on {img} (4K GPT saved in {bak})")


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("to512", "to4k"):
        print(__doc__); sys.exit(1)
    main(sys.argv[1], sys.argv[2])
