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

"""
p29 kernel patch for Project SkeuSE (iOS 6.1.4 on iPhone SE n69 / S8003, iOS 10.2.1 kernel).

Layers on top of a kernel built with `tools/patch_kernelcache_p28.py --enable iosurf_accel`
(e.g. `work/se_boot/raw/p30_r20_all.raw`).

Fixes the IOSurfaceAccelerator selector 4 vs selector 1 mismatch between iOS 6 and iOS 10.2.1:
  - In iOS 6 IOSurface.framework (`dyld_shared_cache_armv7s`), `_IOSurfaceAcceleratorBlitSurface`
    (`0x34fe6e19`, call @ `0x34fe6e92`) and `_IOSurfaceAcceleratorBlitSurfaceWithSwap`
    (`0x34fe7091`, call @ `0x34fe7122`) invoke:
      IOConnectCallStructMethod(conn, sel=4, &in, 0x68, NULL, NULL)
  - In iOS 10.2.1 AppleM2ScalerCSCDriver (`IOSurfaceAcceleratorClient::sMethods` @
    `0xfffffff006e90c98`, stride `0x30`), selector numbers shifted:
      sMethods[1] (`0xfffffff006e90cc8`): user_transform_surface (`0xfffffff0064e59a4`),
                                          count0 = 0xc8 (patched by p28 to 0xffffffff)
      sMethods[4] (`0xfffffff006e90d58`): user_set_filter (`0xfffffff0064e5a5c`),
                                          count0 = 0x20 (`0xfffffff006e90d78`)
  - Consequently, iOS 6 Celestial's preview scaling calls on sel=4 with 0x68 bytes were rejected
    by IOUserClient::externalMethod (`0x68 != 0x20` -> kIOReturnBadArgument `0xe00002c2`) before
    `user_transform_surface` or p28's `accel_cave` (`0xfffffff006e53a00`) ever executed.

Patch:
  1. Verify p28's `iosurf_accel` patch is present (`sMethods[1].count0 == 0xffffffff` and
     `0xfffffff0064e59e4 == b 0xfffffff006e53a00`).
  2. Relax `sMethods[4].count0` (`0xfffffff006e90d78`) from `0x00000020` to `0xffffffff`
     (`kIOUCVariableStructureSize`).
  3. Install a 9-instruction (36 B) dispatcher cave at `0xfffffff006e53aa0` (all-zero space in
     `__PLK_TEXT_EXEC.__text`, clear of `accel_cave` @ `0xfffffff006e53a00..0xfffffff006e53a98`):
       - x2 == 0x68 -> tail-branch to `user_transform_surface` (`0xfffffff0064e59a4`) -> `accel_cave`
       - x2 == 0x20 -> execute displaced `stp x22, x21, [sp, #-0x30]!` and branch to
                       `0xfffffff0064e5a60` (native `user_set_filter` intact)
       - otherwise  -> return `kIOReturnBadArgument` (`0xe00002c2`)
  4. Hook `user_set_filter` entry (`0xfffffff0064e5a5c`, `0xa9bd57f6`) to `b 0xfffffff006e53aa0`.

Usage:
  patch_kernelcache_p29.py <in.raw> <out.raw>
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from patch_kernelcache_p28 import K, asm, b, bl

SMETHODS_1_COUNT0 = 0xfffffff006e90ce8   # sMethods[1].count0 (user_transform_surface)
SMETHODS_4_COUNT0 = 0xfffffff006e90d78   # sMethods[4].count0 (user_set_filter)

USER_TRANSFER_STUB     = 0xfffffff0064e5998   # sMethods[0].func (kIOReturnUnsupported stub)
USER_TRANSFER_ORIG     = 0x52bc0000           # mov w0, #-536870912 (0xe0000000)

USER_TRANSFORM_SURFACE = 0xfffffff0064e59a4
USER_TRANSFORM_HOOK    = 0xfffffff0064e59e4
ACCEL_CAVE             = 0xfffffff006e53a00

USER_SET_FILTER        = 0xfffffff0064e5a5c
USER_SET_FILTER_ORIG   = 0xa9bd57f6      # stp x22, x21, [sp, #-0x30]!
ACCEL_SEL4_CAVE        = 0xfffffff006e53aa0
ACCEL_SEL0_CAVE        = 0xfffffff006e53ad0


def apply_p29(k):
    # Verify p28 iosurf_accel prerequisite is present
    cur_cnt1 = k.u32(SMETHODS_1_COUNT0)
    if cur_cnt1 != 0xffffffff:
        raise RuntimeError(
            f"[p29 iosurf_accel_sel4] prerequisite missing: sMethods[1].count0 "
            f"@ {SMETHODS_1_COUNT0:#x} is {cur_cnt1:#010x}, expected 0xffffffff "
            f"(build input with patch_kernelcache_p28.py --enable iosurf_accel first)"
        )
    want_hook1 = b(USER_TRANSFORM_HOOK, ACCEL_CAVE)
    cur_hook1 = k.u32(USER_TRANSFORM_HOOK)
    if cur_hook1 != want_hook1:
        raise RuntimeError(
            f"[p29 iosurf_accel_sel4] prerequisite missing: {USER_TRANSFORM_HOOK:#x} "
            f"is {cur_hook1:#010x}, expected {want_hook1:#010x} (b {ACCEL_CAVE:#x})"
        )

    # Relax sMethods[4].count0 from 0x20 -> kIOUCVariableStructureSize (0xffffffff)
    k.patch(
        SMETHODS_4_COUNT0,
        0x00000020,
        0xffffffff,
        "IOSurfaceAccelerator sMethods[4].count0 -> var",
    )

    # Install sel=4 size-based dispatcher cave (0x68 -> user_transform_surface, 0x20 -> user_set_filter)
    k.cave(
        ACCEL_SEL4_CAVE,
        asm(
            ACCEL_SEL4_CAVE,
            """
                cmp  x2, #0x68
                b.ne 1f
                .inst XFORM
            1:
                cmp  x2, #0x20
                b.eq 2f
                mov  w0, #0xe0000000
                movk w0, #0x2c2
                ret
            2:
                stp  x22, x21, [sp, #-0x30]!
                .inst FILTER
            """,
            {
                "XFORM":  lambda pc: b(pc, USER_TRANSFORM_SURFACE),
                "FILTER": lambda pc: b(pc, USER_SET_FILTER + 4),
            },
        ),
        "IOSurfaceAcceleratorClient sel 4 (0x68 -> user_transform_surface, 0x20 -> user_set_filter)",
    )

    # Hook user_set_filter entry to dispatcher cave
    k.patch(
        USER_SET_FILTER,
        USER_SET_FILTER_ORIG,
        b(USER_SET_FILTER, ACCEL_SEL4_CAVE),
        "IOSurfaceAccelerator user_set_filter sel 4 dispatch hook",
    )

    # Install sel=0 (IOSurfaceAcceleratorTransferSurface, 0x38 B -> 0x68 B full-surface BlitSurface)
    # Needed by iOS 6 VideoToolbox VTPixelTransferSessionTransferImage (called by Celestial FigLiveSource
    # on AVCaptureSessionPresetPhoto / Medium / Low). sMethods[0] already has flags=3, count0=0xffffffff.
    k.cave(
        ACCEL_SEL0_CAVE,
        asm(
            ACCEL_SEL0_CAVE,
            """
                cmp  x2, #0x38
                b.eq 1f
                mov  w0, #0xe0000000
                movk w0, #0x2c7
                ret
            1:
                stp  x29, x30, [sp, #-0x80]!
                mov  x29, sp
                add  x8, sp, #0x10
                mov  w9, #14
            2:
                str  xzr, [x8], #8
                subs w9, w9, #1
                b.ne 2b
                ldp  x8, x9, [x1, #0x00]
                stp  x8, x9, [sp, #0x10]
                ldp  x8, x9, [x1, #0x10]
                stp  x8, x9, [sp, #0x20]
                ldp  x8, x9, [x1, #0x20]
                stp  x8, x9, [sp, #0x30]
                ldr  w8, [x1, #0x30]
                str  w8, [sp, #0x60]
                add  x1, sp, #0x10
                mov  w2, #0x68
                .inst XFORM_BL
                ldp  x29, x30, [sp], #0x80
                ret
            """,
            {
                "XFORM_BL": lambda pc: bl(pc, USER_TRANSFORM_SURFACE),
            },
        ),
        "IOSurfaceAcceleratorClient sel 0 (0x38 TransferSurface -> 0x68 zero-rect user_transform_surface)",
    )
    k.patch(
        USER_TRANSFER_STUB,
        USER_TRANSFER_ORIG,
        b(USER_TRANSFER_STUB, ACCEL_SEL0_CAVE),
        "IOSurfaceAccelerator sel 0 TransferSurface hook",
    )


def main():
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("input", help="Input raw kernelcache (with p28 --enable iosurf_accel)")
    ap.add_argument("output", help="Output raw kernelcache")
    a = ap.parse_args()
    k = K(open(a.input, "rb").read())
    apply_p29(k)
    open(a.output, "wb").write(k.b)
    print(f"wrote {a.output} (p29: IOSurfaceAccelerator sel=4 0x68->user_transform_surface, 0x20->user_set_filter)")


if __name__ == "__main__":
    main()
