#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# SPDX-License-Identifier: GPL-2.0-or-later
"""patch_dsc64_xpc6.py <dyld_shared_cache_arm64> [--check | --apply | --dd]

iOS 10.2.1 (14D27) libxpc patches for running iOS 10 daemons beside iOS 6, then refresh the affected
page hashes in the cache's CodeDirectories:
- _xpc_domain_routine aborts ("bootstrap port must lead to PID 1") unless every launchd-v2 reply carries
  pid 1 / euid 0; under SkeuSE skeuse_xpc6launch sends them. NOP both checks.
- the message unpacker drops wire version != 5; iOS 6 libxpc sends version 3 (same object encoding).
  --check  report state (default)   --apply  patch in place   --dd  print "offset hex" for each change
"""
import hashlib, struct, sys

NOP = bytes.fromhex("1f2003d5")
PATCHES = [  # (vmaddr, original, replacement)
    (0x18074C9E4, bytes.fromhex("01040054"), NOP),  # b.ne  -> pid != 1
    (0x18074C9EC, bytes.fromhex("c8030035"), NOP),  # cbnz  -> euid != 0
    (0x1807469B4, bytes.fromhex("8009457a"), bytes.fromhex("80014c7a")),  # ccmp w12,#5 -> ccmp w12,w12
]


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def main():
    path = sys.argv[1]
    mode = sys.argv[2] if len(sys.argv) > 2 else "--check"
    f = open(path, "r+b" if mode == "--apply" else "rb")
    hdr = f.read(0x100)
    assert hdr.startswith(b"dyld_v1   arm64"), "not an arm64 dyld cache"
    moff, mcnt = struct.unpack_from("<II", hdr, 0x10)
    maps = [struct.unpack_from("<QQQII", hdr, moff + i * 32) for i in range(mcnt)]
    cs_off, cs_size = struct.unpack_from("<QQ", hdr, 0x28)

    def fo(a):
        for ad, sz, o, _, _ in maps:
            if ad <= a < ad + sz:
                return o + a - ad
        raise SystemExit(f"0x{a:x} not mapped")

    changes = {}  # file offset -> bytes
    state = set()
    for va, old, new in PATCHES:
        f.seek(fo(va))
        cur = f.read(4)
        if cur == old:
            changes[fo(va)] = new
            state.add("orig")
        elif cur == new:
            state.add("patched")
        else:
            raise SystemExit(f"0x{va:x}: unexpected bytes {cur.hex()} (not 14D27?)")
    if mode == "--check" or not changes:
        print("patched" if state == {"patched"} else "unpatched" if state == {"orig"} else f"mixed {state}")
        return

    f.seek(cs_off)
    sb = f.read(cs_size)
    assert be32(sb, 0) == 0xFADE0CC0, "no code signature superblob"
    pages = {}
    for i in range(be32(sb, 8)):
        btype, boff = struct.unpack_from(">II", sb, 12 + i * 8)
        if be32(sb, boff) != 0xFADE0C02:
            continue
        cd = boff
        hash_off, = struct.unpack_from(">I", sb, cd + 16)
        ncode, = struct.unpack_from(">I", sb, cd + 28)
        hsize, htype, _, pshift = sb[cd + 36], sb[cd + 37], sb[cd + 38], sb[cd + 39]
        algo = {1: hashlib.sha1, 2: hashlib.sha256}[htype]
        psz = 1 << pshift
        for off in list(changes):
            if off >= cs_off:
                continue
            page = off // psz
            assert page < ncode
            if page not in pages:
                f.seek(page * psz)
                pages[page] = bytearray(f.read(psz))
            data = pages[page]
            for o2, nb in changes.items():
                if page * psz <= o2 < (page + 1) * psz:
                    data[o2 - page * psz:o2 - page * psz + len(nb)] = nb
            slot = cs_off + cd + hash_off + page * hsize
            changes[slot] = algo(bytes(data)).digest()[:hsize]
        pages.clear()

    if mode == "--dd":
        for off in sorted(changes):
            print(f"{off} {changes[off].hex()}")
    elif mode == "--apply":
        for off, nb in changes.items():
            f.seek(off)
            f.write(nb)
        f.close()
        print(f"applied {len(changes)} changes")


if __name__ == "__main__":
    main()
