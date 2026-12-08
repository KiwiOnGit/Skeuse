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
p30 kernel patch for Project SkeuSE (iOS 6.1.4 on iPhone SE n69 / S8003, iOS 10.2.1 kernel).

Layers on top of a kernel built with `tools/patch_kernelcache_p29.py`
(e.g. `work/se_boot/raw/p32_cam.raw`, which includes p28 + p29 camera sel=4 & sel=0 fixes).

Makes Cydia apps, script launchers, setuid helpers, and MobileSubstrate tweaks work out of the box
while keeping `container-required` system apps (Weather, WebViewService) sandboxed under iOS 10's
built-in `container` profile:

  1. AMFI `_proc_check_inherit_ipc_ports` (`0xfffffff00648999c`, registered at `mac_policy_ops+0x3b8`):
     - On iOS 10, XNU `exec_activate_image` (`0xfffffff00738818c` / `0xfffffff007388320`) calls
       `mac_proc_check_inherit_ipc_ports` on every `execve`. When a non-platform script interpreter
       such as `/bin/bash` (no Team ID, no `task_for_pid-allow`) execs an entitled Cydia app binary
       such as `/Applications/iFile.app/iFile5` (carries `application-identifier`, `keychain-access-groups`,
       no `get-task-allow`), AMFI returns `EPERM` (`1`) at `0xfffffff006489c9c`, causing XNU to run
       `ipc_task_reset` (`0xfffffff0070ae300`) + `ipc_thread_reset` (`0xfffffff0070aead4`) and strip
       the process's Mach ports. (iOS 6 had no `proc_check_inherit_ipc_ports` hook.)
     - Patch `0xfffffff006489c9c`: `orr w21, wzr, #0x1` (`0x320003f5`) -> `mov w21, #0` (`0x52800015`).

  2. Sandbox.kext `platform_sandbox` (`System Policy` @ `0xfffffff006301fc0`, 6217 B, `__PRELINK_TEXT`):
     - `op_table[13]` (`file-map-executable`, VA `0xfffffff006301fe4`): `0x00ee` -> `0x00f9` (ALLOW).
       Allows unsandboxed processes to mmap executable dylibs/tweaks under `/private/var/` (e.g.,
       Cydia-stashed `/Library` under `/private/var/db/stash/`).
     - `op_table[94]` (`process-exec*`, VA `0xfffffff006302086`): `0x00b6` -> `0x00f9` (ALLOW).
       Allows unsandboxed processes to exec binaries under `/private/var/db/stash/**`,
       `/private/var/stash/**`, `/Applications/**`, `/Library/**`, `/bin`, `/usr/bin`, etc. without
       `System Policy: allow(0)` dmesg spam or debug-mode gating.
     - `op_table[95]` (`process-exec-interpreter`, VA `0xfffffff006302088`): `0x00b4` -> `0x00f9` (ALLOW).
       Allows unsandboxed processes to execute `#!` scripts with any interpreter (not just Apple's
       6-interpreter allowlist `/bin/sh`, `/bin/bash`, `/usr/bin/perl`, `scripter`, `luatrace`, `dtrace`;
       needed for `#!/usr/bin/env`, `#!/usr/bin/python`, `#!/bin/zsh`, etc.).
     - Because `Sandbox.kext` `eval()` (`0xfffffff006c5b0a0`) evaluates `platform_sandbox` FIRST and
       the per-process sandbox profile SECOND (`0xfffffff006c5b1b8`), `container-required` apps
       (`Weather`, `WebViewService`) remain fully sandboxed by their per-process `container` profile.

Usage:
  patch_kernelcache_p30.py <in.raw> <out.raw>
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from patch_kernelcache_p28 import K, b
from patch_kernelcache_p29 import (
    ACCEL_SEL0_CAVE,
    ACCEL_SEL4_CAVE,
    USER_SET_FILTER,
    USER_TRANSFER_STUB,
)

# 1. AMFI _proc_check_inherit_ipc_ports deny return (0xfffffff00648999c)
AMFI_INHERIT_IPC_DENY      = 0xfffffff006489c9c
AMFI_INHERIT_IPC_DENY_ORIG = 0x320003f5  # orr w21, wzr, #0x1 (EPERM)
AMFI_INHERIT_IPC_DENY_NEW  = 0x52800015  # mov w21, #0 (allow)

# 2. Sandbox.kext platform_sandbox (0xfffffff006301fc0) op_table entries -> 0x00f9 (TERMINAL ALLOW)
#    op_table starts at +10 (u16 per op); node 0xf9 @ +0x7c8 is 01 00 00 00 00 00 00 00 (ALLOW, no report).
PLAT_SB_OP13_VA   = 0xfffffff006301fe4   # u16[0]=op 13 (file-map-executable), u16[1]=op 14 (file-mknod)
PLAT_SB_OP13_ORIG = 0x00ed00ee
PLAT_SB_OP13_NEW  = 0x00ed00f9

PLAT_SB_OP94_VA   = 0xfffffff006302084   # u16[0]=op 93 (0x00f9), u16[1]=op 94 (process-exec*)
PLAT_SB_OP94_ORIG = 0x00b600f9
PLAT_SB_OP94_NEW  = 0x00f900f9

PLAT_SB_OP95_VA   = 0xfffffff006302088   # u16[0]=op 95 (process-exec-interpreter), u16[1]=op 96 (0x00f9)
PLAT_SB_OP95_ORIG = 0x00f900b4
PLAT_SB_OP95_NEW  = 0x00f900f9


def apply_p30(k):
    # Verify p29 camera prerequisites (sel=4 and sel=0 hooks) are present
    want_sel4 = b(USER_SET_FILTER, ACCEL_SEL4_CAVE)
    cur_sel4 = k.u32(USER_SET_FILTER)
    if cur_sel4 != want_sel4:
        raise RuntimeError(
            f"[p30 cydia] prerequisite missing: p29 sel=4 hook @ {USER_SET_FILTER:#x} "
            f"is {cur_sel4:#010x}, expected {want_sel4:#010x} (apply patch_kernelcache_p29.py first)"
        )
    want_sel0 = b(USER_TRANSFER_STUB, ACCEL_SEL0_CAVE)
    cur_sel0 = k.u32(USER_TRANSFER_STUB)
    if cur_sel0 != want_sel0:
        raise RuntimeError(
            f"[p30 cydia] prerequisite missing: p29 sel=0 hook @ {USER_TRANSFER_STUB:#x} "
            f"is {cur_sel0:#010x}, expected {want_sel0:#010x} (apply patch_kernelcache_p29.py first)"
        )

    # 1. AMFI _proc_check_inherit_ipc_ports -> allow IPC port inheritance across script launchers
    k.patch(
        AMFI_INHERIT_IPC_DENY,
        AMFI_INHERIT_IPC_DENY_ORIG,
        AMFI_INHERIT_IPC_DENY_NEW,
        "AMFI _proc_check_inherit_ipc_ports allow (script -> entitled app)",
    )

    # 2. Sandbox.kext platform_sandbox (System Policy): allow file-map-executable, process-exec*, process-exec-interpreter
    k.patch(
        PLAT_SB_OP13_VA,
        PLAT_SB_OP13_ORIG,
        PLAT_SB_OP13_NEW,
        "Sandbox platform_sandbox op[13] file-map-executable -> allow",
    )
    k.patch(
        PLAT_SB_OP94_VA,
        PLAT_SB_OP94_ORIG,
        PLAT_SB_OP94_NEW,
        "Sandbox platform_sandbox op[94] process-exec* -> allow",
    )
    k.patch(
        PLAT_SB_OP95_VA,
        PLAT_SB_OP95_ORIG,
        PLAT_SB_OP95_NEW,
        "Sandbox platform_sandbox op[95] process-exec-interpreter -> allow",
    )


def main():
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("input", help="Input raw kernelcache (with p29 camera fixes)")
    ap.add_argument("output", help="Output raw kernelcache")
    a = ap.parse_args()
    k = K(open(a.input, "rb").read())
    apply_p30(k)
    open(a.output, "wb").write(k.b)
    print(
        f"wrote {a.output} (p30: AMFI _proc_check_inherit_ipc_ports allow + "
        f"platform_sandbox file-map-executable/process-exec*/process-exec-interpreter allow)"
    )


if __name__ == "__main__":
    main()
