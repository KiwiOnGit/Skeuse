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

"""Layer p34 on p31_livesep: set _debug_enabled = 1 for AMFI boot-args and bypass LwVM rootfs write-protect."""
import os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from patch_kernelcache_p28 import K

PATCHES = [
    (0xfffffff0074e6e38, 0x14000009, 0x14000004, "b +0x24 -> b +0x10 (set _debug_enabled even if DT key absent)"),
    (0xfffffff0074e6e48, 0x321e03e9, 0x52800022, "orr w9, wzr, #4 -> mov w2, #1"),
    (0xfffffff0074e6e4c, 0x1a888122, 0xd503201f, "csel w2, w9, w8, hi -> nop"),
    (0xfffffff0074e6e58, 0x97ee6c4a, 0xb9000022, "bl _ovbcopy -> str w2, [x1] (_debug_enabled = 1)"),
    (0xfffffff006740934, 0x71000b7f, 0x14000010, "LwVM::_mapForIO cmp w27,#2 -> b +0x40 (allow rw on disk0s1s1)"),
    # Always enable amfi_get_out_of_my_way and cs_enforcement_disable in AMFI init even if xargs/boot-args are dropped
    (0xfffffff006488b7c, 0x34000c20, 0xd503201f, "AMFI init: cbz w0 (PE_i_can_has_debugger) -> nop"),
    (0xfffffff006488c4c, 0x36380128, 0xd503201f, "AMFI init: tbz w8,#7 (amfi_get_out_of_my_way) -> nop"),
    (0xfffffff006488c84, 0x34000160, 0xd503201f, "AMFI init: cbz w0 (cs_enforcement_disable present) -> nop"),
    (0xfffffff006488c8c, 0x34000128, 0xd503201f, "AMFI init: cbz w8 (cs_enforcement_disable value) -> nop"),
]


def apply(k: K) -> None:
    for va, orig, new, desc in PATCHES:
        cur = k.u32(va)
        if cur == new:
            print(f"  [SKIP] {va:#x} already patched ({desc})")
            continue
        k.patch(va, orig, new, desc)
        print(f"  [OK]   {va:#x}: {orig:#010x} -> {new:#010x} ({desc})")


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit("Usage: patch_kernelcache_p34.py <in.raw> <out.raw>")
    src, dst = sys.argv[1], sys.argv[2]
    k = K(open(src, "rb").read())
    apply(k)
    open(dst, "wb").write(k.b)
    print(f"Wrote {dst} ({len(k.b)} B)")


if __name__ == "__main__":
    main()
