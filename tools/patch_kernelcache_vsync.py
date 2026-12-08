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
WITHDRAWN: 0xfffffff006539698 is NOT the vblank handler. It is reached only
through stub 0x656fe08 from 4 display-off / power-state sites. The real vblank path
(AppleH7DisplayPipe::interruptHandler_gated 0x65465b8 -> 0x65466b0 -> notify_vsync) already notifies on every
vblank, and notify_vsync sends with kIOUserNotifyOptionCanDrop, so ticks are lost to a full client port
(userland fix: tools/skeuse_ca_flush.c notify qlimit). Kept for the record; main() refuses to run.

Opt-in kernel patch `vsync`: send iOS 6 QuartzCore a vsync notification on every vblank (GPU M4, 45 fps cap).

The iOS 10 AppleMobileADBE0 vblank work handler (0xfffffff006539698) sends the type-5 vsync notification
(0x6539b08 -> 0x653d000, to the list at display+2600, with counter/timestamp/duration at display+144..160)
only on its swap-completion path. It returns without notifying in two cases:
  A) no swap in flight ([+2480]) and none queued ([+2488])          cbz x8 at 0x65396b8 -> 0x65397c0
  B) a swap is in flight but its vtable+1400 check says not done    b 0x65397c0 at 0x65396ec
iOS 6 QuartzCore composites only from a vsync callback, so every skipped notification is a skipped frame.
Measured with tools/skeuse_swaptrace.c (trace_20261207_075349): ~30% of frames take 2 vsyncs (45 fps
cadence), even when idle. A userland fill (tools/skeuse_ca_flush.c) could not fix this; its timer never
runs on CA's callback thread.

Patch:
  A) retarget the cbz to 0x65397a0 (the existing notify block). It notifies, re-reads [+2488] and returns
     when it is still 0. If a swap got queued in the meantime it takes the normal promote path, the same
     one the handler runs after a completion.
  B) branch to a cave that does only the notify block (no queue loop: looping with a swap in flight could
     spin) and then returns through the original epilogue 0x65397c0.
Each handler run (one per vblank) now notifies once. Risk: if the handler also runs on a swap-complete
event that is not a vblank, CA may get two callbacks with the same counter; CA then renders at most one
extra frame. Needs a kernel boot (the user does DFU). Revert: boot a kernel built without --vsync.

usage: patch_kernelcache_vsync.py <in.raw> <out.raw>
"""
import sys
from patch_kernelcache_p28 import K, asm, b

H = 0xfffffff006539698
SITE_A = 0xfffffff0065396b8      # cbz x8, 0x65397c0
SITE_B = 0xfffffff0065396ec      # b 0x65397c0
NOTIFY = 0xfffffff0065397a0      # ldr x8, [x19, #2600] ... bl 0x6539b08
SEND = 0xfffffff006539b08
EPI = 0xfffffff0065397c0
CAVE = 0xfffffff006e534c0        # __PLK_TEXT_EXEC padding (ends 0x6e54000), clear of the p28 caves
FREE_FROM, FREE_TO = 0xfffffff006e53460, 0xfffffff006e53540


def cbz_x8(src, dst):
    d = (dst - src) >> 2
    assert -(1 << 18) <= d < (1 << 18)
    return 0xb4000008 | ((d & 0x7ffff) << 5)


def apply_vsync(k):
    # the function as we analysed it (live kernel p29_r10_aop_a64_aes_f2q)
    expect = {H: 0xa9be4ff4, SITE_A: cbz_x8(SITE_A, EPI), SITE_B: b(SITE_B, EPI),
              NOTIFY: 0xf9451668, NOTIFY + 0x14: 0x940000d5, EPI: 0xd10043bf}
    for va, w in expect.items():
        cur = k.u32(va)
        if va in (SITE_A, SITE_B) and cur in (cbz_x8(SITE_A, NOTIFY), b(SITE_B, CAVE)):
            continue                                       # already applied
        if cur != w:
            raise RuntimeError(f"[vsync] {va:#x}: expected {w:#010x}, found {cur:#010x}")
    o = k.fo(FREE_FROM)
    region = k.b[o:o + (FREE_TO - FREE_FROM)]
    words = asm(CAVE, """
        ldr  x8, [x19, #2600]       // anyone listening?
        cbz  x8, 1f
        ldp  x1, x2, [x19, #144]    // counter, timestamp
        ldr  x3, [x19, #160]        // duration
        mov  x0, x19
        .inst SEND
    1:
        .inst EPI
    """, {"SEND": lambda pc: 0x94000000 | (b(pc, SEND) & 0x3ffffff), "EPI": lambda pc: b(pc, EPI)})
    want = b"".join(w.to_bytes(4, "little") for w in words)
    c = k.fo(CAVE)
    if k.b[c:c + len(want)] != want and any(region):
        raise RuntimeError("[vsync] cave region not free")
    k.cave(CAVE, words, "vsync notify cave")
    k.patch(SITE_A, cbz_x8(SITE_A, EPI), cbz_x8(SITE_A, NOTIFY), "vsync: idle vblank -> notify")
    k.patch(SITE_B, b(SITE_B, EPI), b(SITE_B, CAVE), "vsync: busy vblank -> notify cave")


def main():
    sys.exit("patch_kernelcache_vsync.py is withdrawn: wrong function (see docstring)")
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    k = K(open(sys.argv[1], "rb").read())
    apply_vsync(k)
    open(sys.argv[2], "wb").write(k.b)
    print(f"wrote {sys.argv[2]} (vsync notify on every vblank)")


if __name__ == "__main__":
    main()
