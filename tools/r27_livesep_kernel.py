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

"""Turn a p28+aks_wrap kernel (p31_cam) into a live-SEP kernel: stock AppleKeyStore body, sel 10/11 shim and the sel 17 bridge kept."""
import hashlib
import struct
import sys
from pathlib import Path

sys.dont_write_bytecode = True
import patch_kernelcache_p28 as p28
import r21c_aks_bridge as br

WRAP = 0xfffffff006e53380
OLD = br.P27_CAVE


def main():
    src, dst = Path(sys.argv[1]), Path(sys.argv[2])
    if dst.exists():
        sys.exit(f"{dst} exists")
    k = p28.K(src.read_bytes())
    for va, size, expected in br.STOCK_REGIONS:
        if hashlib.sha256(br.region(k, va, size)).hexdigest() != expected:
            sys.exit(f"unexpected AppleKeyStore code at {va:#x}")
    if k.u32(br.ENTRY) != p28.b(br.ENTRY, WRAP):
        sys.exit("entry is not the aks_wrap hook")
    for i in (1, 2):
        k.patch(br.ENTRY + 4 * i, br.STUB[i], br.STOCK[i], "restore live SEP prologue")
    fall = p28.b(WRAP + 4 * 0, OLD)
    for off in range(0, 0x100, 4):
        pc = WRAP + off
        if k.u32(pc) == p28.b(pc, OLD):
            k.patch(pc, k.u32(pc), p28.b(pc, br.CAVE), "aks_wrap falls through to the bridge")
            break
    else:
        sys.exit("fall-through branch not found")
    old = struct.unpack(f"<{len(p28.P27_CAVE)}I", br.region(k, OLD, len(p28.P27_CAVE) * 4))
    for i, w in enumerate(old):
        k.patch(OLD + 4 * i, w, 0, "clear SEP-less AKS cave")
    cave = br.assemble_cave()
    k.cave(br.CAVE, cave, "AppleKeyStore scalar lock-state bridge")
    dst.write_bytes(bytes(k.b))
    print("wrote", dst, hashlib.sha256(bytes(k.b)).hexdigest())


main()
