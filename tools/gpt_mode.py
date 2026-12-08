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

"""Convert a 512-byte sector GPT raw disk image to 4096-byte sector GPT (and back)
for Apple S8000 NVMe (which requires logical_block_size=4096).
All partitions must already be 4096-byte aligned (true for macOS hdiutil/diskutil).
"""
import os, struct, sys, zlib

def convert_512_to_4k(img_path, backup_path=None):
    size = os.path.getsize(img_path)
    assert size % 4096 == 0, f"Image size {size} not 4096-aligned"
    total_4k = size // 4096

    with open(img_path, "r+b") as f:
        # Save original first 20480 bytes + last 20480 bytes if requested
        f.seek(0)
        orig_head = f.read(20480)
        f.seek(size - 20480)
        orig_tail = f.read(20480)
        if backup_path and not os.path.exists(backup_path):
            with open(backup_path, "wb") as bf:
                bf.write(orig_head + orig_tail)

        # Read 512B GPT header at offset 512
        sig, rev, hsz, crc, res, cur, bak, first, last, guid, pe_lba, n_pe, pe_sz, pe_crc = \
            struct.unpack("<8sIIIIQQQQ16sQIII", orig_head[512:512+92])
        assert sig == b"EFI PART", f"Not a 512B GPT (sig={sig!r})"

        # Extract active partition entries and scale LBAs from 512B -> 4096B
        n_entries_4k = 96  # 96 * 128 = 12288 bytes = 3 x 4096B sectors (LBAs 2..4, before part1 at LBA 5)
        entries_4k = bytearray(n_entries_4k * 128)
        for i in range(min(n_pe, n_entries_4k)):
            off = pe_lba * 512 + i * pe_sz
            e = orig_head[off:off+128]
            tguid, uguid, s_lba, e_lba, attrs, name = struct.unpack("<16s16sQQQ72s", e)
            if s_lba == 0 and e_lba == 0:
                continue
            assert (s_lba * 512) % 4096 == 0, f"Part {i+1} start not 4K aligned"
            assert ((e_lba + 1) * 512) % 4096 == 0, f"Part {i+1} end not 4K aligned"
            s4 = (s_lba * 512) // 4096
            e4 = ((e_lba + 1) * 512) // 4096 - 1
            struct.pack_into("<16s16sQQQ72s", entries_4k, i * 128, tguid, uguid, s4, e4, attrs, name)
            print(f"  4K Part {i+1}: LBA {s4}..{e4} ({(e4-s4+1)*4096 // (1024*1024)} MiB)")

        pe_crc_4k = zlib.crc32(entries_4k) & 0xffffffff
        first_usable = 5
        last_usable = total_4k - 1 - 3 - 1  # leave 3 sectors for backup entries + 1 for backup header

        # Build primary 4K GPT header (at LBA 1 = byte 4096)
        hdr_pri = bytearray(struct.pack(
            "<8sIIIIQQQQ16sQIII",
            b"EFI PART", 0x00010000, 92, 0, 0,
            1, total_4k - 1, first_usable, last_usable,
            guid, 2, n_entries_4k, 128, pe_crc_4k
        ))
        struct.pack_into("<I", hdr_pri, 16, zlib.crc32(hdr_pri) & 0xffffffff)

        # Build backup 4K GPT header (at LBA total_4k - 1)
        bak_pe_lba = total_4k - 1 - 3
        hdr_bak = bytearray(struct.pack(
            "<8sIIIIQQQQ16sQIII",
            b"EFI PART", 0x00010000, 92, 0, 0,
            total_4k - 1, 1, first_usable, last_usable,
            guid, bak_pe_lba, n_entries_4k, 128, pe_crc_4k
        ))
        struct.pack_into("<I", hdr_bak, 16, zlib.crc32(hdr_bak) & 0xffffffff)

        # Protective MBR at offset 0 (512 bytes)
        mbr = bytearray(512)
        mbr[446:462] = struct.pack("<BBBBBBBBII", 0x00, 0x00, 0x02, 0x00, 0xEE, 0xFF, 0xFF, 0xFF, 1, min(total_4k - 1, 0xFFFFFFFF))
        mbr[510:512] = b"\x55\xAA"

        # Write LBA 0 (MBR padded to 4096), LBA 1 (primary header padded to 4096), LBAs 2..4 (entries)
        f.seek(0)
        f.write(mbr + bytes(4096 - 512))
        f.write(hdr_pri + bytes(4096 - 92))
        f.write(entries_4k)

        # Write backup entries and backup header
        f.seek(bak_pe_lba * 4096)
        f.write(entries_4k)
        f.write(hdr_bak + bytes(4096 - 92))
        print(f"Wrote 4096-byte GPT to {img_path} (total_4k={total_4k})")

def restore_512(img_path, backup_path):
    size = os.path.getsize(img_path)
    with open(backup_path, "rb") as bf:
        data = bf.read()
    assert len(data) == 40960
    with open(img_path, "r+b") as f:
        f.seek(0)
        f.write(data[:20480])
        f.seek(size - 20480)
        f.write(data[20480:])
    print(f"Restored 512-byte GPT to {img_path}")

if __name__ == "__main__":
    mode = sys.argv[1]
    img = sys.argv[2]
    bak = img + ".gpt512.bak"
    if mode == "4k":
        convert_512_to_4k(img, bak)
    elif mode == "512":
        restore_512(img, bak)
    else:
        print("Usage: gpt_mode.py [4k|512] <disk.img>")
        sys.exit(1)
