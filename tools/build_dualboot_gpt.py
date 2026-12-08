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

"""Build updated Primary and Backup GPT images for SkeuSE dual-boot on iPhone SE (16GB, 4K sectors)."""
import os
import struct
import uuid
import zlib

ORIG_DIR = "work/se_boot/gpt_backup_orig"
OUT_DIR = "work/se_boot/gpt_dualboot"
os.makedirs(OUT_DIR, exist_ok=True)

primary = bytearray(open(f"{ORIG_DIR}/primary_32k.bin", "rb").read())
backup = bytearray(open(f"{ORIG_DIR}/backup_32k.bin", "rb").read())

BLOCK = 4096
HFS_GUID = uuid.UUID("48465300-0000-11AA-AA11-00306543ECAC").bytes_le

# Parse original primary header at LBA 1 (offset 4096)
hdr_fmt = "<8sIIIIQQQQ16sQIII"
(sig, rev, hsz, crc, res, my_lba, alt_lba, first_lba, last_lba,
 disk_guid, part_lba, num_parts, part_sz, part_crc) = struct.unpack(hdr_fmt, primary[BLOCK:BLOCK+92])

assert sig == b"EFI PART", f"Bad primary sig: {sig}"
assert my_lba == 1 and alt_lba == 3906249
assert first_lba == 6 and last_lba == 3906244
assert part_lba == 2 and num_parts == 128 and part_sz == 128

# Verify original backup header at offset (alt_lba - 3906242) * 4096 = 7 * 4096
b_off = (alt_lba - 3906242) * BLOCK
b_hdr = struct.unpack(hdr_fmt, backup[b_off:b_off+92])
assert b_hdr[0] == b"EFI PART" and b_hdr[5] == alt_lba and b_hdr[6] == 1
b_part_lba = b_hdr[10]
assert b_part_lba == 3906245, f"Unexpected backup part_lba: {b_part_lba}"

# Build new 128-entry partition array (16384 bytes = 4 blocks)
entries = bytearray(primary[part_lba*BLOCK : part_lba*BLOCK + num_parts*part_sz])

# Entry 0 (disk0s1): shrink last_lba to 3051525 (3051520 blocks = 12,499,025,920 bytes)
e0 = bytearray(entries[0:128])
t0, u0, f0, l0, a0 = struct.unpack("<16s16sQQQ", e0[:56])
assert f0 == 6 and l0 == 3906244
struct.pack_into("<Q", e0, 40, 3051525)
entries[0:128] = e0

def make_entry(type_guid_le, first, last, name):
    e = bytearray(128)
    struct.pack_into("<16s16sQQQ", e, 0, type_guid_le, uuid.uuid4().bytes_le, first, last, 0)
    enc = name.encode("utf-16le")
    e[56:56+len(enc)] = enc
    return e

# Entry 1 (disk0s2): SkeuSE_Root (HFS+ Case-Sensitive), 600,000 blocks = 2.4576 GB
entries[128:256] = make_entry(HFS_GUID, 3051526, 3651525, "SkeuSE_Root")
# Entry 2 (disk0s3): Data (HFS+ Case-Sensitive), 254,719 blocks = 1.0433 GB
entries[256:384] = make_entry(HFS_GUID, 3651526, 3906244, "Data")

new_part_crc = zlib.crc32(entries) & 0xFFFFFFFF

def build_header(my_l, alt_l, p_lba):
    h = bytearray(struct.pack(
        hdr_fmt, sig, rev, hsz, 0, 0,
        my_l, alt_l, first_lba, last_lba,
        disk_guid, p_lba, num_parts, part_sz, new_part_crc
    ))
    hcrc = zlib.crc32(h) & 0xFFFFFFFF
    struct.pack_into("<I", h, 16, hcrc)
    return bytes(h)

new_p_hdr = build_header(1, alt_lba, 2)
new_b_hdr = build_header(alt_lba, 1, b_part_lba)

# Primary LBAs 1..5 (5 blocks = 20480 bytes): LBA 1 = header, LBAs 2..5 = entries
p_lba1_5 = bytearray(5 * BLOCK)
p_lba1_5[0:92] = new_p_hdr
p_lba1_5[BLOCK:BLOCK+len(entries)] = entries

# Backup LBAs 3906245..3906249 (5 blocks = 20480 bytes): LBAs 3906245..3906248 = entries, LBA 3906249 = header
b_lba_last5 = bytearray(5 * BLOCK)
b_lba_last5[0:len(entries)] = entries
b_lba_last5[4*BLOCK:4*BLOCK+92] = new_b_hdr

open(f"{OUT_DIR}/primary_lba1_5.bin", "wb").write(p_lba1_5)
open(f"{OUT_DIR}/backup_lba3906245_3906249.bin", "wb").write(b_lba_last5)

print("Built & verified dual-boot Primary + Backup GPT:")
for i in range(3):
    e = entries[i*128:(i+1)*128]
    tg, ug, fl, ll, at = struct.unpack("<16s16sQQQ", e[:56])
    nm = e[56:128].decode("utf-16le").rstrip("\x00")
    print(f"  disk0s{i+1}: LBA {fl}..{ll} ({ll-fl+1} blks = {(ll-fl+1)*4096/1e9:.3f} GB) type={uuid.UUID(bytes_le=tg)} name={nm!r}")
