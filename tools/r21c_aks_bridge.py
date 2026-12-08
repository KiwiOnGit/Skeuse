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

"""Build the iOS 6 scalar lock-state compatibility hook for the live 14D27 SEP."""

import hashlib
import struct
import subprocess
import sys
from pathlib import Path

if __name__ == "__main__":
    sys.dont_write_bytecode = True

import patch_kernelcache_p28 as p28

ENTRY = 0xfffffff006b03fac
STOCK = (0xa9ba6ffc, 0xa90167fa, 0xa9025ff8)
P27_CAVE = 0xfffffff006e52b00
CAVE = 0xfffffff006e53e00
CAVE_LIMIT = 0xfffffff006e53f60
JUMP_TABLE = 0xfffffff006b0695c
STUB = (0x52805840, 0x72bc0000, 0xd65f03c0)
HOOK = p28.b(ENTRY, CAVE)
# Fingerprints from the local unpatched n69 14D27 kernelcache.
STOCK_REGIONS = (
    (ENTRY + 12, 172, "3fed5b82350e5c2e6fe9e25ed3b006172bcb0af3865e62e3c8fa607fafb7179e"),
    (0xfffffff006b04838, 36, "cf28acad1bfc350d3d8dc7d19f1c52853313caec3c7755deb9397da2e485fb14"),
    (0xfffffff006b04ec4, 40, "b93cce8904103d82bd249a053dd5c51495063e22d9d96138c1e43de27ea5d3ed"),
    (JUMP_TABLE, 256, "1da685e9f12a192b6b6ec534c73f8ccba4dfa9a1bd87ad3342d895654b2ff966"),
)
# Match the scalar-only IOConnectCallMethod shape from keybagd and MobileKeyBag.
# x9 is caller-saved. The stock entry overwrites flags before using them.
CAVE_SOURCE = """
    cmp w1, #17
    b.ne stock
    cbz x2, stock
    ldr w9, [x2, #0x28]
    cbnz w9, stock
    ldr w9, [x2, #0x38]
    cbnz w9, stock
    ldr x9, [x2, #0x40]
    cbnz x9, stock
    ldr x9, [x2, #0x48]
    cbz x9, stock
    ldr w9, [x2, #0x50]
    cmp w9, #1
    b.ne stock
    ldr w9, [x2, #0x60]
    cbnz w9, stock
    ldr x9, [x2, #0x68]
    cbnz x9, stock
    mov w1, #14
stock:
    .inst SAVE
    .inst RESUME
"""


def words_bytes(words):
    return struct.pack(f"<{len(words)}I", *words)


def region(k, va, size):
    offset = k.fo(va)
    if k.fo(va + size - 1) != offset + size - 1 or offset + size > len(k.b):
        raise RuntimeError(f"Non-contiguous kernel region at {va:#x}")
    return bytes(k.b[offset:offset + size])


def branch_target(pc, word):
    if word & 0xfc000000 == 0x14000000:
        immediate, bits = word & 0x3ffffff, 26
    elif word & 0xff000010 == 0x54000000 or word & 0x7e000000 == 0x34000000:
        immediate, bits = (word >> 5) & 0x7ffff, 19
    else:
        raise RuntimeError(f"Unexpected branch opcode at {pc:#x}: {word:#010x}")
    sign = 1 << (bits - 1)
    return pc + 4 * ((immediate ^ sign) - sign)


def check_branches(hook, cave):
    edges = [(ENTRY, hook, CAVE)]
    for index in (1, 2, 4, 6, 8, 10, 13, 15, 17):
        edges.append((CAVE + index * 4, cave[index], CAVE + 19 * 4))
    edges.append((CAVE + 20 * 4, cave[20], ENTRY + 4))
    for pc, word, expected in edges:
        if branch_target(pc, word) != expected:
            raise RuntimeError(f"Incorrect branch destination at {pc:#x}")
    return [(pc, expected) for pc, _, expected in edges]


def assemble_cave():
    cave = p28.asm(CAVE, CAVE_SOURCE, {
        "SAVE": lambda pc: STOCK[0],
        "RESUME": lambda pc: p28.b(pc, ENTRY + 4),
    })
    if len(cave) != 21 or cave[-2] != STOCK[0]:
        raise RuntimeError("Unexpected AppleKeyStore cave layout")
    check_branches(HOOK, cave)
    return cave


def apply_aks_bridge(k):
    """Accept a known p27, stock-live-SEP, or identical already-bridged AKS state."""
    for va, size, expected in STOCK_REGIONS:
        if hashlib.sha256(region(k, va, size)).hexdigest() != expected:
            raise RuntimeError(f"Unexpected stock AppleKeyStore code or table at {va:#x}")
    if not any(name == "__PLK_TEXT_EXEC" and start <= CAVE
               and CAVE_LIMIT <= start + size for name, start, size, _ in k.segs):
        raise RuntimeError("AppleKeyStore cave is outside __PLK_TEXT_EXEC")

    cave = assemble_cave()
    cave_bytes = words_bytes(cave)
    reservation = region(k, CAVE, CAVE_LIMIT - CAVE)
    desired_reservation = cave_bytes.ljust(len(reservation), b"\0")
    old_size = len(p28.P27_CAVE) * 4
    old_cave = region(k, P27_CAVE, old_size)
    empty_old = bytes(old_size)
    entry = struct.unpack("<3I", region(k, ENTRY, 12))
    if entry == (HOOK, *STOCK[1:]):
        if old_cave != empty_old or reservation != desired_reservation:
            raise RuntimeError("Incomplete or conflicting AppleKeyStore bridge")
        return
    if any(reservation):
        raise RuntimeError(f"AppleKeyStore cave reservation {CAVE:#x} is occupied")

    stock_state = entry == STOCK and old_cave == empty_old
    stock_stub = entry == STUB and old_cave == empty_old
    p27_entry = (p28.b(ENTRY, P27_CAVE), *STUB[1:])
    p27_caves = (words_bytes(p28.P27_CAVE_OLD).ljust(old_size, b"\0"),
                 words_bytes(p28.P27_CAVE))
    if not (stock_state or stock_stub or (entry == p27_entry and old_cave in p27_caves)):
        raise RuntimeError("Unrecognized AppleKeyStore prologue or legacy cave")

    # All expected words and the whole reservation have been checked before mutation.
    for i in range(1, 3):
        k.patch(ENTRY + 4 * i, entry[i], STOCK[i], "restore live SEP prologue")
    if old_cave != empty_old:
        for i, word in enumerate(struct.unpack(f"<{old_size // 4}I", old_cave)):
            k.patch(P27_CAVE + 4 * i, word, 0, "clear SEP-less AKS cave")
    k.cave(CAVE, cave, "AppleKeyStore scalar lock-state bridge")
    k.patch(ENTRY, entry[0], HOOK, "AppleKeyStore bridge entry")


def disassemble(k, va, size):
    data = region(k, va, size)
    lines = [" ".join(f"0x{v:02x}" for v in data[i:i + 4])
             for i in range(0, size, 4)]
    result = subprocess.run(
        [p28.LLVM_MC, "-disassemble", "-triple=aarch64-none-elf"],
        input="\n".join(lines) + "\n", capture_output=True, text=True, check=True,
    )
    instructions = [line.strip() for line in result.stdout.splitlines() if line.strip()]
    if result.stderr or len(instructions) != len(lines):
        raise RuntimeError(f"Cannot disassemble AppleKeyStore region at {va:#x}: {result.stderr}")
    return "\n".join(f"{va + 4 * i:#018x}  {line}" for i, line in enumerate(instructions))


def main():
    import argparse

    root = Path(__file__).resolve().parent.parent
    work = root / "work/team/r21c_aks"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, default=root / "work/se_boot/raw/p27.raw")
    parser.add_argument("--output", type=Path, default=work / "p27.r21c_aks.raw")
    options = parser.parse_args()
    output = options.output.resolve()
    if not output.is_relative_to(work) or output == options.input.resolve() or output.exists():
        parser.error("output must be a new path within work/team/r21c_aks")
    output.parent.mkdir(parents=True, exist_ok=True)
    original = options.input.read_bytes()
    k = p28.K(original)
    apply_aks_bridge(k)
    image = bytes(k.b)
    apply_aks_bridge(k)
    if image != k.b:
        raise RuntimeError("AppleKeyStore bridge is not idempotent")

    cave = tuple(k.u32(va) for va in range(CAVE, CAVE + 84, 4))
    edges = check_branches(k.u32(ENTRY), cave)
    print(disassemble(k, ENTRY, 24))
    print(disassemble(k, CAVE, 84))
    for source, target in edges:
        print(f"branch {source:#018x} -> {target:#018x}")

    with output.open("xb") as handle:
        handle.write(image)
    if output.read_bytes() != image:
        raise RuntimeError("Written kernel copy differs from verified output")
    print(f"Input SHA-256  {hashlib.sha256(original).hexdigest()}")
    print(f"Output SHA-256 {hashlib.sha256(image).hexdigest()}")
    print(f"{output} (built, not verified on device)")


if __name__ == "__main__":
    main()
