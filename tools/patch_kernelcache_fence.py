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
Opt-in kernel patch `fence`: shorten IOFence::blockingWait's timeout (GPU M4, ~1 fps compositing).

IOFence::blockingWait (0xfffffff0064d5cd8) sleeps until clock_interval_to_deadline(1, 1000000000) = 1.000 s
when a fence it waits on never completes, then logs "IOFence: blocking wait timed out for surface: N" and
lets the caller go ahead without the fence. With iOS 6 QuartzCore on the iOS 10 display stack,
AppleMobileADBE0's read fences on swap-chain surfaces stay uncompleted, so every AGX write to such a
surface costs the full second (live dmesg Dec 7: surfaces 5, 6 and 7 all time out).

This replaces the scale factor (movz/movk w1 at 0xfffffff0064d5cfc/d00) with <ms> milliseconds.
Effect: a fence that is never completed costs <ms> per wait instead of 1 s. Cost: a GPU write that really
races the display can tear, and anything genuinely waiting longer than <ms> for a fence stops waiting early.

With "quiet": also drop the two log calls on the timeout path, the one-line IOLog in blockingWait
(0xfffffff0064d5d50) and the IOSurface::dumpFences table dump in IOSurface::addFence (0xfffffff0064d1650);
with debug=0x14e both are written synchronously and add milliseconds per timed-out frame.
Loses the dmesg "IOFence: blocking wait timed out" diagnostic.

usage: patch_kernelcache_fence.py <in.raw> <out.raw> <ms 1..1000> [quiet]
"""
import sys
from patch_kernelcache_p28 import K

SCALE_HI = 0xfffffff0064d5cfc   # movz w1, #0x3b9a, lsl #16
SCALE_LO = 0xfffffff0064d5d00   # movk w1, #0xca00
STOCK_HI, STOCK_LO = 0x52a77341, 0x72994001
LOG_CALLS = ((0xfffffff0064d5d50, 0x94000ec9),   # bl IOLog("IOFence: blocking wait timed out ...")
             (0xfffffff0064d1650, 0x94000023))   # bl IOSurface::dumpFences
NOP = 0xd503201f


def apply_fence(k, ms, quiet=False):
    ns = ms * 1000000
    hi = 0x52a00001 | ((ns >> 16) << 5)       # movz w1, #(ns >> 16), lsl #16
    lo = 0x72800001 | ((ns & 0xffff) << 5)    # movk w1, #(ns & 0xffff)
    for va, stock in ((SCALE_HI, STOCK_HI), (SCALE_LO, STOCK_LO)):
        if k.u32(va) != stock:
            raise RuntimeError(f"[fence] {va:#x}: expected stock {stock:#010x}, found {k.u32(va):#010x}")
    k.patch(SCALE_HI, STOCK_HI, hi, "fence timeout hi")
    k.patch(SCALE_LO, STOCK_LO, lo, "fence timeout lo")
    if quiet:
        for va, bl in LOG_CALLS:
            k.patch(va, bl, NOP, "fence timeout log -> nop")


def main():
    if len(sys.argv) not in (4, 5) or not sys.argv[3].isdigit() or not 1 <= int(sys.argv[3]) <= 1000 \
            or (len(sys.argv) == 5 and sys.argv[4] != "quiet"):
        sys.exit(__doc__)
    quiet = len(sys.argv) == 5
    k = K(open(sys.argv[1], "rb").read())
    apply_fence(k, int(sys.argv[3]), quiet)
    open(sys.argv[2], "wb").write(k.b)
    print(f"wrote {sys.argv[2]} (IOFence::blockingWait timeout {sys.argv[3]} ms{', quiet' if quiet else ''})")


if __name__ == "__main__":
    main()
