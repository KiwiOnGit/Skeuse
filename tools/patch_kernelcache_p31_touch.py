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
p31_touch kernel patch for Project SkeuSE (iOS 6.1.4 on iPhone SE n69 / S8003, iOS 10.2.1 kernel).

Layers on top of a kernel built with `tools/patch_kernelcache_p30.py`
(e.g. `work/se_boot/raw/p32_cydia.raw`, which includes p28 + p29 camera + p30 Cydia).

1. Publishes `DisablePowerForUILock = true` on `AppleMultitouchN1SPI` before `registerService(0)`
   so iOS 6 `MultitouchSupport.framework` (`_MTDeviceSetUILocked`) uses `MTDevicePowerSetEnabled(0/1)`
   on display sleep/wake (matching stock iOS 10.2.1) instead of legacy `0x70` software sleep.
2. Logs `AppleMultitouchN1SPI: bootloaded` to dmesg on each successful bootload for observability.

Usage:
  patch_kernelcache_p31_touch.py <in.raw> <out.raw>
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from patch_kernelcache_p28 import K, asm, b, bl
from patch_kernelcache_p30 import AMFI_INHERIT_IPC_DENY, AMFI_INHERIT_IPC_DENY_NEW

# AppleMultitouchSPI::start right before registerService(0)
MT_START_HOOK      = 0xfffffff0065b378c
MT_START_ORIG      = 0xf9400268          # ldr x8, [x19]

# AppleMultitouchSPI::bootloadTimerFiredHandler success path
MT_BOOTLOAD_HOOK   = 0xfffffff0065b4994
MT_BOOTLOAD_ORIG   = 0xd0ffdea4          # adrp x4, 0xfffffff00618a000
MT_IOLOG_STUB      = 0xfffffff0065c61fc

# Caves in __PLK_TEXT_EXEC.__text (clear of p29 ACCEL_SEL0_CAVE @ 0x6e53ad0..0x6e53b34)
TOUCH_START_CAVE   = 0xfffffff006e53b40
TOUCH_BOOTLOG_CAVE = 0xfffffff006e53b70
TOUCH_KEY_STR      = 0xfffffff006e53b88
TOUCH_LOG_STR      = 0xfffffff006e53ba0


def adr(pc, dst, rd):
    delta = dst - pc
    assert -(1 << 20) <= delta < (1 << 20), f"adr out of range: {delta:#x}"
    immlo = delta & 3
    immhi = (delta >> 2) & 0x7ffff
    return 0x10000000 | (immlo << 29) | (immhi << 5) | (rd & 0x1f)


def adrp(pc, page, rd):
    delta = (page >> 12) - (pc >> 12)
    assert -(1 << 20) <= delta < (1 << 20), f"adrp out of range: {delta:#x}"
    immlo = delta & 3
    immhi = (delta >> 2) & 0x7ffff
    return 0x90000000 | (immlo << 29) | (immhi << 5) | (rd & 0x1f)


def str_words(s: bytes):
    s = s + b"\x00"
    while len(s) % 4:
        s += b"\x00"
    return list(struct.unpack(f"<{len(s)//4}I", s))


def apply_p31_touch(k):
    cur_amfi = k.u32(AMFI_INHERIT_IPC_DENY)
    if cur_amfi != AMFI_INHERIT_IPC_DENY_NEW:
        raise RuntimeError(
            f"[p31_touch] prerequisite missing: p30 AMFI patch @ {AMFI_INHERIT_IPC_DENY:#x} "
            f"is {cur_amfi:#010x}, expected {AMFI_INHERIT_IPC_DENY_NEW:#010x}"
        )

    k.cave(TOUCH_KEY_STR, str_words(b"DisablePowerForUILock"), "DisablePowerForUILock key string")
    k.cave(TOUCH_LOG_STR, str_words(b"AppleMultitouchN1SPI: bootloaded\n"), "bootloaded IOLog string")

    k.cave(
        TOUCH_START_CAVE,
        asm(
            TOUCH_START_CAVE,
            """
                ldr  x8, [x19]
                ldr  x8, [x8, #0xc0]
                .inst ADRP_BOOL
                ldr  x9, [x9, #0xf68]
                ldr  x9, [x9]
                ldr  x2, [x9]
                .inst ADR_KEY
                mov  x0, x19
                blr  x8
                ldr  x8, [x19]
                .inst BACK
            """,
            {
                "ADRP_BOOL": lambda pc: adrp(pc, 0xfffffff006eb9000, 9),
                "ADR_KEY":   lambda pc: adr(pc, TOUCH_KEY_STR, 1),
                "BACK":      lambda pc: b(pc, MT_START_HOOK + 4),
            },
        ),
        "AppleMultitouchSPI::start setProperty(DisablePowerForUILock, true)",
    )
    k.patch(
        MT_START_HOOK,
        MT_START_ORIG,
        b(MT_START_HOOK, TOUCH_START_CAVE),
        "AppleMultitouchSPI::start DisablePowerForUILock hook",
    )

    k.cave(
        TOUCH_BOOTLOG_CAVE,
        asm(
            TOUCH_BOOTLOG_CAVE,
            """
                .inst ADR_LOG
                .inst BL_IOLOG
                .inst ADRP_STR
                .inst BACK
            """,
            {
                "ADR_LOG":  lambda pc: adr(pc, TOUCH_LOG_STR, 0),
                "BL_IOLOG": lambda pc: bl(pc, MT_IOLOG_STUB),
                "ADRP_STR": lambda pc: adrp(pc, 0xfffffff00618a000, 4),
                "BACK":     lambda pc: b(pc, MT_BOOTLOAD_HOOK + 4),
            },
        ),
        "AppleMultitouchSPI::bootloadTimerFiredHandler IOLog cave",
    )
    k.patch(
        MT_BOOTLOAD_HOOK,
        MT_BOOTLOAD_ORIG,
        b(MT_BOOTLOAD_HOOK, TOUCH_BOOTLOG_CAVE),
        "AppleMultitouchSPI::bootloadTimerFiredHandler IOLog hook",
    )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("input")
    ap.add_argument("output")
    a = ap.parse_args()
    k = K(open(a.input, "rb").read())
    apply_p31_touch(k)
    open(a.output, "wb").write(k.b)
    print(f"wrote {a.output} ({len(k.b)} bytes, p31_touch: DisablePowerForUILock + bootload IOLog)")


if __name__ == "__main__":
    main()
