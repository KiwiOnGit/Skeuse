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

"""GPT builder for the iOS 6-only SkeuSE layouts on an iPhone SE (NVMe, 4096-byte blocks).

Input is the phone's own GPT as read from the SSH ramdisk:
    head.bin = LBAs 0..5 of /dev/rdisk0 (protective MBR, primary header, entries)
The disk size, disk GUID and entry-array geometry are taken from that header, so the
same tool works for 16/32/64/128 GB phones.

Layouts (fstab is identical for both: disk0s2 = /, disk0s1 = /private/var):
  replace   The existing dual-boot GPT (iOS 15 APFS container + SkeuSE_Root + Data).
            Entry 0 (the APFS container, disk0s1) keeps its LBAs but becomes an HFS+
            partition named "Data"; entries 1 and 2 are untouched (the old 1 GB Data on
            disk0s3 stays as a fallback). Nothing on disk moves.
  clean     Any GPT (normally a stock restore: one APFS container). New entry array:
            entry 1 = SkeuSE_Root (disk0s2) at the start of the usable area,
            entry 0 = Data (disk0s1) filling the rest. Root size: --root-mib.

Outputs: <out>/primary.bin (LBAs 1..5, write at byte 4096) and
         <out>/backup.bin  (written at the backup entry LBA, ends with the backup header).
Commands:
  skeuse_gpt.py show  head.bin
  skeuse_gpt.py build head.bin {replace|clean} <outdir> [--root-mib N]
  skeuse_gpt.py check head.bin tail.bin      (tail.bin = the last 5 LBAs; validates both copies)
"""
import os
import struct
import sys
import uuid
import zlib

BLOCK = 4096
HDR = "<8sIIIIQQQQ16sQIII"
HFS = uuid.UUID("48465300-0000-11AA-AA11-00306543ECAC")
APFS = uuid.UUID("7C3457EF-0000-11AA-AA11-00306543ECAC")
NAMES = {HFS: "HFS+", APFS: "APFS"}


def parse_header(buf, off):
    f = struct.unpack(HDR, buf[off:off + 92])
    keys = ("sig rev hsz crc res my alt first last guid ents nents esz ecrc").split()
    h = dict(zip(keys, f))
    if h["sig"] != b"EFI PART":
        raise SystemExit(f"no GPT header at offset {off:#x}")
    raw = bytearray(buf[off:off + h["hsz"]])
    struct.pack_into("<I", raw, 16, 0)
    if zlib.crc32(raw) & 0xFFFFFFFF != h["crc"]:
        raise SystemExit(f"GPT header CRC mismatch at offset {off:#x}")
    return h


def parse_entries(arr, n, esz):
    out = []
    for i in range(n):
        e = arr[i * esz:(i + 1) * esz]
        t, u, first, last, attrs = struct.unpack("<16s16sQQQ", e[:56])
        if first == 0 and last == 0:
            continue
        name = e[56:128].decode("utf-16le").rstrip("\x00")
        out.append(dict(idx=i, type=uuid.UUID(bytes_le=t), uuid=uuid.UUID(bytes_le=u),
                        first=first, last=last, attrs=attrs, name=name))
    return out


def load(head):
    buf = open(head, "rb").read()
    if len(buf) < 6 * BLOCK:
        raise SystemExit("head.bin must hold LBAs 0..5 (24576 bytes)")
    if buf[510:512] != b"\x55\xaa" or buf[450] != 0xEE:
        raise SystemExit("LBA 0 is not a protective MBR")
    h = parse_header(buf, BLOCK)
    if h["my"] != 1 or h["ents"] != 2 or h["esz"] != 128:
        raise SystemExit(f"unexpected GPT geometry: {h}")
    arr_len = h["nents"] * h["esz"]
    if 2 * BLOCK + arr_len > 6 * BLOCK or h["first"] < 2 + arr_len // BLOCK:
        raise SystemExit("entry array does not fit in LBAs 2..5")
    arr = buf[2 * BLOCK:2 * BLOCK + arr_len]
    if zlib.crc32(arr) & 0xFFFFFFFF != h["ecrc"]:
        raise SystemExit("entry array CRC mismatch")
    return buf, h, arr, parse_entries(arr, h["nents"], h["esz"])


def show(h, ents, label="GPT"):
    print(f"{label}: disk {h['alt'] + 1} blocks ({(h['alt'] + 1) * BLOCK / 1e9:.2f} GB), "
          f"usable {h['first']}..{h['last']}, {h['nents']} entries, guid {uuid.UUID(bytes_le=h['guid'])}")
    for e in ents:
        n = e["last"] - e["first"] + 1
        print(f"  disk0s{e['idx'] + 1}: LBA {e['first']}..{e['last']} ({n * BLOCK / 1e9:.3f} GB) "
              f"{NAMES.get(e['type'], e['type'])} {e['name']!r}")


def entry(type_uuid, first, last, name, part_uuid=None):
    e = bytearray(128)
    struct.pack_into("<16s16sQQQ", e, 0, type_uuid.bytes_le,
                     (part_uuid or uuid.uuid4()).bytes_le, first, last, 0)
    enc = name.encode("utf-16le")
    e[56:56 + len(enc)] = enc
    return e


def validate(h, ents):
    spans = sorted((e["first"], e["last"], e["idx"]) for e in ents)
    for a, b, i in spans:
        if not (h["first"] <= a <= b <= h["last"]):
            raise SystemExit(f"entry {i} outside the usable area")
    for (a1, b1, i1), (a2, b2, i2) in zip(spans, spans[1:]):
        if a2 <= b1:
            raise SystemExit(f"entries {i1} and {i2} overlap")


def headers(h, arr):
    ecrc = zlib.crc32(arr) & 0xFFFFFFFF
    nblk = len(arr) // BLOCK
    out = []
    for my, alt, ents in ((1, h["alt"], 2), (h["alt"], 1, h["alt"] - nblk)):
        b = bytearray(struct.pack(HDR, b"EFI PART", h["rev"], 92, 0, 0, my, alt,
                                  h["first"], h["last"], h["guid"], ents, h["nents"], h["esz"], ecrc))
        struct.pack_into("<I", b, 16, zlib.crc32(b) & 0xFFFFFFFF)
        out.append(bytes(b))
    return out


def build(head, layout, outdir, root_mib):
    buf, h, arr, ents = load(head)
    show(h, ents, "current")
    arr = bytearray(arr)
    if len(arr) % BLOCK:
        raise SystemExit("entry array is not a whole number of blocks")
    if layout == "replace":
        by = {e["idx"]: e for e in ents}
        ok = (len(ents) == 3 and by.get(0, {}).get("type") == APFS
              and by.get(1, {}).get("name") == "SkeuSE_Root" and by.get(2, {}).get("name") == "Data"
              and by[1]["type"] == HFS and by[2]["type"] == HFS)
        if not ok:
            raise SystemExit("replace needs the dual-boot GPT (APFS container + SkeuSE_Root + Data)")
        e0 = by[0]
        arr[0:128] = entry(HFS, e0["first"], e0["last"], "Data")
        arr[256:384] = entry(HFS, by[2]["first"], by[2]["last"], "Data_old", by[2]["uuid"])
    elif layout == "clean":
        nroot = root_mib * 1024 * 1024 // BLOCK
        r0 = h["first"]
        r1 = r0 + nroot - 1
        if r1 + 1 + 262144 > h["last"]:   # leave at least 1 GiB for Data
            raise SystemExit("disk too small for that root size")
        arr[:] = bytes(len(arr))
        arr[128:256] = entry(HFS, r0, r1, "SkeuSE_Root")
        arr[0:128] = entry(HFS, r1 + 1, h["last"], "Data")
    else:
        raise SystemExit(f"unknown layout {layout}")
    new = parse_entries(arr, h["nents"], h["esz"])
    validate(h, new)
    phdr, bhdr = headers(h, bytes(arr))
    os.makedirs(outdir, exist_ok=True)
    prim = bytearray(5 * BLOCK)
    prim[0:92] = phdr
    prim[BLOCK:BLOCK + len(arr)] = arr
    nblk = len(arr) // BLOCK
    back = bytearray((nblk + 1) * BLOCK)
    back[0:len(arr)] = arr
    back[nblk * BLOCK:nblk * BLOCK + 92] = bhdr
    open(f"{outdir}/primary.bin", "wb").write(prim)
    open(f"{outdir}/backup.bin", "wb").write(back)
    with open(f"{outdir}/layout.txt", "w") as f:
        f.write(f"backup_lba={h['alt'] - nblk}\nbackup_blocks={nblk + 1}\ndisk_blocks={h['alt'] + 1}\n")
        for e in new:
            f.write(f"s{e['idx'] + 1}={e['first']}:{e['last']}:{e['name']}\n")
    # Round-trip: re-parse what we wrote exactly as the phone will see it.
    check_bytes(buf[:BLOCK] + bytes(prim), bytes(back), quiet=True)
    show({**h}, new, "new")
    print(f"wrote {outdir}/primary.bin (dd seek=1 bs=4096) and backup.bin "
          f"(dd seek={h['alt'] - nblk} bs=4096)")


def check_bytes(head, tail, quiet=False):
    h = parse_header(head, BLOCK)
    arr = head[2 * BLOCK:2 * BLOCK + h["nents"] * h["esz"]]
    if zlib.crc32(arr) & 0xFFFFFFFF != h["ecrc"]:
        raise SystemExit("primary entry CRC mismatch")
    nblk = len(arr) // BLOCK
    if len(tail) < (nblk + 1) * BLOCK:
        raise SystemExit("tail too short")
    tail = tail[-(nblk + 1) * BLOCK:]
    b = parse_header(tail, nblk * BLOCK)
    if b["my"] != h["alt"] or b["alt"] != 1 or b["ents"] != h["alt"] - nblk:
        raise SystemExit("backup header does not mirror the primary")
    if tail[:len(arr)] != arr or b["ecrc"] != h["ecrc"]:
        raise SystemExit("backup entry array differs from the primary")
    ents = parse_entries(arr, h["nents"], h["esz"])
    validate(h, ents)
    if not quiet:
        show(h, ents, "GPT (primary and backup agree)")
    return h, ents


def state(head, tail):
    """stock | dualboot | replaced | clean | unknown, from a validated head+tail."""
    h, ents = check_bytes(open(head, "rb").read(), open(tail, "rb").read(), quiet=True)
    by = {e["idx"]: e for e in ents}
    names = [(e["idx"], e["type"], e["name"]) for e in ents]
    if len(ents) == 1 and by.get(0, {}).get("type") == APFS:
        return "stock"
    if names == [(0, APFS, by.get(0, {}).get("name")), (1, HFS, "SkeuSE_Root"), (2, HFS, "Data")]:
        return "dualboot"
    if names == [(0, HFS, "Data"), (1, HFS, "SkeuSE_Root"), (2, HFS, "Data_old")]:
        return "replaced"
    if names == [(0, HFS, "Data"), (1, HFS, "SkeuSE_Root")] and by[1]["first"] == h["first"] \
            and by[0]["first"] == by[1]["last"] + 1 and by[0]["last"] == h["last"]:
        return "clean"
    return "unknown"


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == "state":
        print(state(a[1], a[2]))
    elif len(a) >= 2 and a[0] == "show":
        _, h, _, ents = load(a[1])
        show(h, ents)
    elif len(a) >= 4 and a[0] == "build":
        mib = int(a[a.index("--root-mib") + 1]) if "--root-mib" in a else 3072
        build(a[1], a[2], a[3], mib)
    elif len(a) == 3 and a[0] == "check":
        check_bytes(open(a[1], "rb").read(), open(a[2], "rb").read())
    else:
        print(__doc__)
        sys.exit(1)
