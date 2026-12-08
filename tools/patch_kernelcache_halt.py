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
Kernel patch `halt`: make shutdown power off again.

The base kernel (kc.p25 / p27, from work/se_boot/kc.bpatch) carries two Dec 5 bring-up patches that replace the
tail call to PE_halt_restart with `b .` in
  IOPlatformExpert::haltRestart     0xfffffff0074b2e58 (site 0x74b2e90, was br x2)
  IODTPlatformExpert::haltRestart   0xfffffff0074b4418 (site 0x74b447c, was br x1)
They froze the panel on the last boot message while launchctl's reboot causes were being found. Left in, every
halt, restart and panic turns the display off and spins the CPU forever: "slide to power off" and the
low-battery shutdown never cut power, a short Power press does nothing, and the battery drains to 0. That is
how the phone was found dead in a pocket on Dec 7.

This rewrites the type dispatch of both functions:
  type 5 kPEPanicSync      -> return 0                  (stock)
  type 2 kPEHangCPU        -> b .                       (stock)
  type 0 halt, 3 UPS halt  -> PE_halt_restart(0)        (stock: PMU power-off)
  type 1 restart           -> PE_halt_restart(0)        (changed: power off; a tethered restart can only reach
                                                         the recovery screen, which burns battery until the
                                                         user DFU-boots)
  type 4 panic restart     -> PE_halt_restart(4)        (stock: warm reset keeps the panic log; the phone then
                                                         shows recovery, so a panic is visible, not "dead")
  any other type           -> PE_halt_restart(type)     (stock)
Both functions keep their size and every other instruction; the adrp stays in the same 4 KB page, so its
encoding is unchanged. IODTPlatformExpert's pre-restart callout (NVRAM sync, before the dispatch) is untouched.
shortcut: type 1 is folded into halt for the tethered setup; an untethered build should pass it through again.

usage: patch_kernelcache_halt.py <in.raw> <out.raw>
"""
import sys
from patch_kernelcache_p28 import K, asm

HANG = 0x14000000  # b .

# IOPlatformExpert::haltRestart(this=x0, type=w1)
IOPE = 0xfffffff0074b2e58
IOPE_OLD = [0x7100143f, 0x540000c0, 0x71000c3f, 0x540000c0, 0x7100083f, 0x540000a1, 0x14000000,
            0x52800000, 0xd65f03c0, 0x52800001, 0x90000808, 0xf9465502, 0xb4000062, 0xaa0103e0,
            HANG, 0x12800000, 0xd65f03c0]
IOPE_SRC = """
    cmp  w1, #5
    b.eq 1f
    and  w0, w1, #0xfffffffd     // 1 and 3 -> 1
    cmp  w0, #1
    csel w0, wzr, w1, eq         // halt, UPS halt, restart -> 0; others keep their type
    cmp  w0, #2
    b.eq 3f
    .inst 0x90000808             // adrp x8, PE_halt_restart page (same 4 KB page as before)
    ldr  x2, [x8, #3240]
    cbz  x2, 2f
    br   x2
3:  b    3b                      // kPEHangCPU (stock)
1:  mov  w0, #0
    ret
2:  mov  w0, #-1
    ret
    ret                          // pad to the original size
"""

# IODTPlatformExpert::haltRestart(this=x0, type=w1); type in w19 after the NVRAM callout
IODT_DISPATCH = 0xfffffff0074b443c
IODT_OLD = [0x7100167f, 0x540000c0, 0x71000e7f, 0x540000c0, 0x71000a7f, 0x540000a1, 0x14000000,
            0x52800000, 0x1400000a, 0x52800013, 0xd00007e8, 0xf9465501, 0xb40000a1, 0xaa1303e0,
            0xa9417bfd, 0xa8c24ff4, HANG, 0x12800000, 0xa9417bfd, 0xa8c24ff4, 0xd65f03c0]


def iodt_src(adrp_word):
    return f"""
    cmp  w19, #5
    b.eq 1f
    and  w8, w19, #0xfffffffd
    cmp  w8, #1
    csel w19, wzr, w19, eq
    cmp  w19, #2
    b.eq 3f
    .inst {adrp_word:#x}         // adrp x8, PE_halt_restart page (same 4 KB page as before)
    ldr  x1, [x8, #3240]
    cbz  x1, 2f
    mov  x0, x19
    ldp  x29, x30, [sp, #16]
    ldp  x20, x19, [sp], #32
    br   x1
3:  b    3b                      // kPEHangCPU (stock)
1:  mov  w0, #0
    b    4f
2:  mov  w0, #-1
4:  ldp  x29, x30, [sp, #16]
    ldp  x20, x19, [sp], #32
    ret
"""


def write(k, va, old, words, label):
    assert len(words) == len(old), f"[{label}] {len(words)} words, expected {len(old)}"
    cur = [k.u32(va + 4 * i) for i in range(len(old))]
    if cur == words:
        return False                                   # already applied
    if cur != old:
        raise RuntimeError(f"[{label}] {va:#x}: unexpected code " + " ".join(f"{w:08x}" for w in cur))
    for i, w in enumerate(words):
        k.patch(va + 4 * i, old[i], w, label)
    return True


def apply_halt(k):
    # adrp is PC-relative to the page: both new positions must share the old page
    assert (IOPE + 4 * 7) >> 12 == (IOPE + 4 * 10) >> 12
    assert (IODT_DISPATCH + 4 * 7) >> 12 == (IODT_DISPATCH + 4 * 10) >> 12
    a = write(k, IOPE, IOPE_OLD, asm(IOPE, IOPE_SRC), "halt: IOPlatformExpert::haltRestart")
    b_ = write(k, IODT_DISPATCH, IODT_OLD, asm(IODT_DISPATCH, iodt_src(IODT_OLD[10])),
               "halt: IODTPlatformExpert::haltRestart")
    return a or b_


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    k = K(open(sys.argv[1], "rb").read())
    changed = apply_halt(k)
    open(sys.argv[2], "wb").write(k.b)
    print(f"wrote {sys.argv[2]} (halt/restart power off, panic restart stock){'' if changed else ' [already applied]'}")


if __name__ == "__main__":
    main()
