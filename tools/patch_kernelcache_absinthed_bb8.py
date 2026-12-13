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

"""
Upgrade-in-place patch: widen an already-built aes_bb8 gate (fairplayd.N41-only, 0xb0-byte cave)
to the current fairplayd.N41-or-absinthed gate (0xd4-byte cave), on a kernel that already has the
narrow gate baked in by an earlier --enable aes_bb8 build (e.g. work/se_boot/raw/p34_amfi.raw,
p34_amfi_cam.raw -- anything downstream of a p28 built before this fix).

Why a separate script instead of re-running patch_kernelcache_p28.py: K.cave() refuses to write
over a cave that is not either already-correct or all-zero, by design (so a stale --enable set
can never silently clobber a different patch). The *old* narrow gate is neither: its first ~0xb0
bytes are the old code, not zero. This script's job is exactly that one upgrade, so it checks the
old cave byte-for-byte against the known old assembly (not just "is it nonzero") before writing
the new one, which is strictly tighter than the all-zero check it stands in for.

Safe to run twice: if the kernel already has the wide gate, the old-bytes check fails to match but
the new-bytes check (tried first) succeeds, so it no-ops. If the kernel has neither (never built
with aes_bb8), it refuses rather than guessing.

usage: patch_kernelcache_absinthed_bb8.py <in.raw> <out.raw>
"""
import sys
from pathlib import Path
from patch_kernelcache_p28 import K, asm, b, bl

HOOK = 0xfffffff00672e9d4
CAVE = 0xfffffff006e53600
HELPERS = {
    "BACK": lambda pc: b(pc, 0xfffffff00672e9d8),
    "GETUID": lambda pc: bl(pc, 0xfffffff007371010),
    "CURPROC": lambda pc: bl(pc, 0xfffffff00742ffd4),
    "GETREF": lambda pc: bl(pc, 0xfffffff0071b6640),
    "GETPATH": lambda pc: bl(pc, 0xfffffff0071b7478),
    "VPUT": lambda pc: bl(pc, 0xfffffff0071b49e4),
    "STRCMP": lambda pc: bl(pc, 0xfffffff007166ba8),
    "ALLOW": lambda pc: b(pc, 0xfffffff00672e9e0),
    "DENY": lambda pc: b(pc, 0xfffffff00672eb24),
}

OLD_SRC = """
    cmp w8, #0xbb8
    b.eq 1f
    sub w8, w8, #0xbb8
    .inst BACK
1:
    .inst GETUID
    cmp w0, #501
    b.ne 9f
    .inst CURPROC
    cbz x0, 9f
    ldr x9, [x0, #0x248]
    cbz x9, 9f
    sub sp, sp, #0x60
    stp x19, x20, [sp]
    mov x19, x9
    mov x0, x19
    .inst GETREF
    cbnz w0, 8f
    mov w8, #0x40
    str w8, [sp, #0x10]
    strb wzr, [sp, #0x57]
    mov x0, x19
    add x1, sp, #0x18
    add x2, sp, #0x10
    .inst GETPATH
    mov w20, w0
    mov x0, x19
    .inst VPUT
    cbnz w20, 8f
    add x0, sp, #0x18
    adr x1, 7f
    .inst STRCMP
    ldp x19, x20, [sp]
    add sp, sp, #0x60
    cbnz w0, 9f
    .inst ALLOW
8:
    ldp x19, x20, [sp]
    add sp, sp, #0x60
9:
    .inst DENY
7:
    .asciz "/usr/sbin/fairplayd.N41"
    .p2align 2
"""

NEW_SRC = """
    cmp w8, #0xbb8
    b.eq 1f
    sub w8, w8, #0xbb8
    .inst BACK
1:
    .inst GETUID
    cmp w0, #501
    b.ne 9f
    .inst CURPROC
    cbz x0, 9f
    ldr x9, [x0, #0x248]
    cbz x9, 9f
    sub sp, sp, #0x60
    stp x19, x20, [sp]
    mov x19, x9
    mov x0, x19
    .inst GETREF
    cbnz w0, 8f
    mov w8, #0x40
    str w8, [sp, #0x10]
    strb wzr, [sp, #0x57]
    mov x0, x19
    add x1, sp, #0x18
    add x2, sp, #0x10
    .inst GETPATH
    mov w20, w0
    mov x0, x19
    .inst VPUT
    cbnz w20, 8f
    add x0, sp, #0x18
    adr x1, 7f
    .inst STRCMP
    cbz w0, 2f
    add x0, sp, #0x18
    adr x1, 6f
    .inst STRCMP
2:
    ldp x19, x20, [sp]
    add sp, sp, #0x60
    cbnz w0, 9f
    .inst ALLOW
8:
    ldp x19, x20, [sp]
    add sp, sp, #0x60
9:
    .inst DENY
7:
    .asciz "/usr/sbin/fairplayd.N41"
    .p2align 2
6:
    .asciz "/usr/sbin/absinthed"
    .p2align 2
"""


def main():
    inp, outp = Path(sys.argv[1]), Path(sys.argv[2])
    if outp.exists():
        sys.exit(f"{outp} exists")
    k = K(inp.read_bytes())

    new_words = asm(CAVE, NEW_SRC, HELPERS)
    new_bytes = b"".join(w.to_bytes(4, "little") for w in new_words)
    o = k.fo(CAVE)
    cur = bytes(k.b[o:o + len(new_bytes)])
    if cur == new_bytes:
        print("already wide; no-op")
        outp.write_bytes(bytes(k.b))
        return

    old_words = asm(CAVE, OLD_SRC, HELPERS)
    old_bytes = b"".join(w.to_bytes(4, "little") for w in old_words)
    if cur[:len(old_bytes)] != old_bytes:
        sys.exit(f"[absinthed_bb8] {CAVE:#x}: cave does not match the known narrow aes_bb8 gate; "
                  f"refusing to guess (this kernel may not have --enable aes_bb8 applied at all)")
    tail = cur[len(old_bytes):len(new_bytes)]
    if any(tail):
        sys.exit(f"[absinthed_bb8] {CAVE:#x}: extension region (+{len(old_bytes):#x}..+{len(new_bytes):#x}) "
                  f"is not empty; refusing to overwrite")

    k.b[o:o + len(new_bytes)] = new_bytes
    # hook target VA is unchanged (cave address didn't move), so its branch encoding is identical;
    # this is a no-op through K.patch's own old==new check, kept for symmetry/clarity.
    k.patch(HOOK, b(HOOK, CAVE), b(HOOK, CAVE), "AES 0xbb8 gate hook (unchanged)")
    outp.write_bytes(bytes(k.b))
    print(f"wrote {outp}: widened aes_bb8 gate {len(old_bytes):#x} -> {len(new_bytes):#x} bytes "
          f"(fairplayd.N41 -> fairplayd.N41 or absinthed)")


main()
