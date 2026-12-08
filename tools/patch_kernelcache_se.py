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
Project SkeuSE — Standalone iOS 10.2.1 (14D27) iPhone SE Kernelcache Patcher
Applies all verified iOS 6.1.4 (10B350) ARM32 userspace compatibility patches
to raw decrypted iPhone SE kernelcaches:
  - N69uAP (S8000, Samsung A9): kernelcache.n69u.raw
  - N69AP  (S8003, TSMC A9):    kernelcache.n69.raw

Patches applied (all verified identically in both S8000 and S8003 builds):
  1. ARM32 Commpage 0xFFFF1000 compatibility (commpage_populate @ 0xfffffff0070cb694)
  2. shared_region_map_and_slide_np uid + CS blob skip (0xfffffff007410e6c / 0x7410f1c)
  3. SHARED_REGION_BASE_ARM = 0x30000000, SIZE = 0x10000000 (0xfffffff007387570 / 0x7387574)
  4. vm_fault_enter CS_KILLED / SIGKILL bypass (0xfffffff00711ba84 / 0x711bb30)
  5. Sub-16KB permission-restricting mprotect no-op (0xfffffff007395afc -> cave 0x74fb440)
  6. 32-bit posix_spawn_args_desc (0x18B) & _posix_spawnattr_t (0x3cB, zero jetsam/tail)
  7. 16KB user_stack alignment in exec_mach_imgact (0xfffffff007388854 -> cave 0x74fb470)
  8. <16KB Mach-O header resid bypass in load_machfile (0xfffffff0073fc1c8)
  9-16. IOSurface/IOMFB/MIG/csops/apple[0]/rootfs-rw shims (see inline comments)
 17. mmap fourk mapping for sub-16KB file segments (hooks 0x7394fc4/0x7395624, cave 0x74fb480)
 18. accept code-signature check of <16KB Mach-O header pages (0x73fc8ec/0x73fc8f4)
 19. pthread.kext _bsdthread_create PTHREAD_T_OFFSET 0 (n69u 0x6bac1dc/0x6bac340, n69 0x6ba71dc/0x6ba7340)
 20. mmap MAP_FIXED file segments misphased mod 16KB (hook 0x7395090, caveB 0x74fb4c0/0x74fb55c, cave 0x74fb780)
"""
import argparse
import os
import struct
import sys


def find_segment(kc: bytes, segname: str):
    magic, _, _, _, ncmds = struct.unpack_from("<5I", kc, 0)
    if magic != 0xFEEDFACF:
        raise ValueError(f"Not a 64-bit Mach-O kernelcache (magic={magic:#x})")
    off = 32
    target = segname.encode()
    for _ in range(ncmds):
        cmd, cmdsz = struct.unpack_from("<II", kc, off)
        if cmd == 0x19:  # LC_SEGMENT_64
            name, vm, vs, fo, fs = struct.unpack_from("<16sQQQQ", kc, off + 8)
            if name.rstrip(b"\x00") == target:
                return vm, fo, fs
        off += cmdsz
    raise ValueError(f"{segname} segment not found")


def find_text_exec(kc: bytes):
    return find_segment(kc, "__TEXT_EXEC")


def patch_u32(buf: bytearray, vm_base: int, fo_base: int, va: int, expected: int, new_val: int, label: str):
    off = fo_base + (va - vm_base)
    cur = struct.unpack_from("<I", buf, off)[0]
    if cur != expected:
        raise RuntimeError(f"[{label}] @ {va:#x}: expected {expected:#010x}, found {cur:#010x}")
    struct.pack_into("<I", buf, off, new_val)


def write_cave(buf: bytearray, vm_base: int, fo_base: int, va: int, words, label: str):
    off = fo_base + (va - vm_base)
    for i, w in enumerate(words):
        cur = struct.unpack_from("<I", buf, off + i * 4)[0]
        if cur != 0:
            raise RuntimeError(f"[{label}] cave @ {va + i*4:#x} not zero (found {cur:#010x})")
        struct.pack_into("<I", buf, off + i * 4, w)


def patch_kernelcache(in_path: str, out_path: str):
    with open(in_path, "rb") as f:
        buf = bytearray(f.read())

    vm, fo, _ = find_text_exec(buf)
    print(f"Patching {os.path.basename(in_path)} (__TEXT_EXEC vm={vm:#x}, fo={fo:#x})...")

    # 1. ARM32 commpage at 0xFFFF1000 (map 16KB at 0xFFFF0000 + offset commPagePtr by +0x1000)
    patch_u32(buf, vm, fo, 0xfffffff0070cb694, 0x1297ffe1, 0x129fffe1, "commpage_map1")
    patch_u32(buf, vm, fo, 0xfffffff0070cb6a8, 0x1297ffe1, 0x129fffe1, "commpage_map2")
    patch_u32(buf, vm, fo, 0xfffffff0070cb6bc, 0x8b090108, 0x1410bf5d, "commpage_hook")
    write_cave(buf, vm, fo, 0xfffffff0074fb430, [
        0x8b090108,  # add x8, x8, x9
        0x91400508,  # add x8, x8, #0x1000
        0x17ef40a2,  # b 0xfffffff0070cb6c0
    ], "commpage_cave")
    print("  [1/8] ARM32 commpage 0xFFFF1000")

    # 2. shared_region_map_and_slide_np uid & CS blob check bypass
    patch_u32(buf, vm, fo, 0xfffffff007410e6c, 0x34000228, 0x14000011, "sr_uid")
    patch_u32(buf, vm, fo, 0xfffffff007410f1c, 0xd2800014, 0x14000030, "sr_cs")
    print("  [2/8] shared_region_map_and_slide_np uid + CS check")

    # 3. SHARED_REGION_BASE_ARM = 0x30000000, SIZE_ARM = 0x10000000
    patch_u32(buf, vm, fo, 0xfffffff007387570, 0x52a3401b, 0x52a6001b, "sr_base")
    patch_u32(buf, vm, fo, 0xfffffff007387574, 0x52a4c01a, 0x52a2001a, "sr_size")
    print("  [3/8] SHARED_REGION_BASE_ARM = 0x30000000")

    # 4. vm_fault_enter CS_KILLED / SIGKILL bypass
    patch_u32(buf, vm, fo, 0xfffffff00711ba84, 0x37480108, 0xd503201f, "cs_kill_sig")
    patch_u32(buf, vm, fo, 0xfffffff00711bb30, 0x340007b6, 0x1400003d, "cs_kill_allow")
    print("  [4/8] vm_fault_enter CS_KILLED bypass")

    # 5. Sub-16KB permission-restricting mprotect no-op BEFORE alignment EINVAL check
    patch_u32(buf, vm, fo, 0xfffffff007395af0, 0xb4000068, 0x14059654, "mprotect_hook")
    write_cave(buf, vm, fo, 0xfffffff0074fb440, [
        0xf9400435,  # ldr x21, [x1, #0x8]
        0xb9401029,  # ldr w9, [x1, #0x10]
        0x721f053f,  # tst w9, #0x6
        0x540000c1,  # b.ne +0x18 (check align)
        0xaa15026a,  # orr x10, x19, x21
        0xf240355f,  # tst x10, #0x3fff
        0x54000060,  # b.eq +0x0c (check align)
        0x52800000,  # mov w0, #0
        0x17fa69c8,  # b 0xfffffff007395b80 (epilogue)
        0xb4000048,  # cbz x8, +0x8 (normal)
        0x17fa69a3,  # b 0xfffffff007395af4 (EINVAL)
        0x17fa69a5,  # b 0xfffffff007395b00 (normal)
    ], "mprotect_cave")
    print("  [5/8] Sub-16KB mprotect compatibility (pre-alignment)")

    # 6. 32-bit posix_spawn_args_desc (0x18B) & _posix_spawnattr_t (0x3cB, zero jetsam/tail)
    patch_u32(buf, vm, fo, 0xfffffff00738a4c8, 0x321c07e2, 0x321d07e2, "ps_adp_sz")
    patch_u32(buf, vm, fo, 0xfffffff00738a508, 0xf900a7e8, 0xf900a7ff, "ps_zero_mac_sz")
    patch_u32(buf, vm, fo, 0xfffffff00738a510, 0xf900abe8, 0xf900abff, "ps_zero_mac")
    patch_u32(buf, vm, fo, 0xfffffff00738a518, 0xf900afe8, 0xf900afff, "ps_zero_coal_sz")
    patch_u32(buf, vm, fo, 0xfffffff00738a520, 0xf900b3e8, 0xf900b3ff, "ps_zero_coal")
    patch_u32(buf, vm, fo, 0xfffffff00738a528, 0xf900b7e8, 0xf900b7ff, "ps_zero_pers_sz")
    patch_u32(buf, vm, fo, 0xfffffff00738a530, 0xf900bbe8, 0xf900bbff, "ps_zero_pers")
    patch_u32(buf, vm, fo, 0xfffffff00738a54c, 0x321b07e2, 0x52800782, "ps_attr_sz")
    patch_u32(buf, vm, fo, 0xfffffff00738a5d8, 0x91018260, 0x9100f260, "ps_bzero_off")
    patch_u32(buf, vm, fo, 0xfffffff00738a5dc, 0x321b03e1, 0x52800881, "ps_bzero_sz")
    print("  [6/8] 32-bit posix_spawn_args_desc + spawnattr/jetsam compatibility")

    # 7. 16KB user_stack alignment in exec_mach_imgact
    patch_u32(buf, vm, fo, 0xfffffff007388854, 0xf94083f6, 0x1405cb07, "ustk_hook")
    write_cave(buf, vm, fo, 0xfffffff0074fb470, [
        0xf94083f6,  # ldr x22, [sp, #0x100]
        0x9272c6d6,  # and x22, x22, #~0x3fff
        0xf90083f6,  # str x22, [sp, #0x100]
        0x17fa34f7,  # b 0xfffffff007388858
    ], "ustk_cave")
    print("  [7/8] 16KB user_stack alignment in exec_mach_imgact")

    # 8. <16KB Mach-O header resid bypass in load_machfile
    patch_u32(buf, vm, fo, 0xfffffff0073fc1c8, 0x34000108, 0x14000008, "load_machfile_resid")
    print("  [8/9] <16KB Mach-O support in load_machfile")

    # 9. IOSurfaceRootUserClient::sMethods output struct size (0x3c8 -> 0xffffffff on sel 0/2/4/6/7, 20 -> 0xffffffff on sel 13 get_limits)
    pdc_vm, pdc_fo, _ = find_segment(buf, "__PLK_DATA_CONST")
    for sel in (0, 2, 4, 6, 7):
        patch_u32(buf, pdc_vm, pdc_fo, 0xfffffff006e8ce78 + sel * 24 + 20, 0x3c8, 0xffffffff, f"iosurf_sel{sel}")
    patch_u32(buf, pdc_vm, pdc_fo, 0xfffffff006e8ce78 + 13 * 24 + 20, 20, 0xffffffff, "iosurf_sel13_limits")
    print("  [9/10] IOSurfaceRootUserClient sMethods 1352B/968B + sel=13 get_limits compatibility")

    # 10. MIG 2811 (io_registry_entry_get_properties XML) -> MIG 2878 with XML output
    patch_u32(buf, vm, fo, 0xfffffff00715ec88, 0xa9be4ff4, 0x14001b90, "mig2811_route")
    patch_u32(buf, vm, fo, 0xfffffff0074c7628, 0x320003e8, 0x1400000a, "mig2878_xml")
    print("  [10/11] MIG 2811 IORegistryEntryCreateCFProperties XML compatibility")

    # 11. IOMobileFramebufferUserClient::s_swap_end 216B -> 544B translator.
    # iOS 10 struct = iOS 6 struct with the iOS 6 duplicate src-rect block [0x40..0x70) removed:
    #   iOS6 [0x00..0x40) swapID/surfaces/src -> iOS10 [0x18..0x58)
    #   iOS6 [0x70..0xd4) enable/zero/dst/mask/mask2/bg/?/transform -> iOS10 [0x58..0xbc)
    ptx_vm, ptx_fo, _ = find_segment(buf, "__PLK_TEXT_EXEC")
    patch_u32(buf, ptx_vm, ptx_fo, 0xfffffff006534b74, 0x7108811f, 0x14247753, "iomfb_swap_hook")
    write_cave(buf, ptx_vm, ptx_fo, 0xfffffff006e528c0, [
        0x7108811f, 0x54000041, 0x17db88ad, 0x7103611f,
        0x54000040, 0x17db88af, 0xa9bf7bfd, 0x910003fd,
        0xd10883ff, 0x910003e9, 0x5280088a, 0xf800853f,
        0x7100054a, 0x54ffffc1, 0xf9401841, 0xa9402829,
        0xa901abe9, 0xa9412829, 0xa902abe9, 0xa9422829,
        0xa903abe9, 0xa9432829, 0xa904abe9, 0xa9472829,
        0xa905abe9, 0xa9482829, 0xa906abe9, 0xa9492829,
        0xa907abe9, 0xa94a2829, 0xa908abe9, 0xa94b2829,
        0xa909abe9, 0xa94c2829, 0xa90aabe9, 0xb940d029,
        0xb900bbe9, 0x910003e1, 0xf9406c00, 0xf9400008,
        0xf942c102, 0xd63f0040, 0x910883ff, 0xa8c17bfd,
        0xd65f03c0,
    ], "iomfb_swap_cave")
    print("  [11/12] IOMobileFramebuffer s_swap_end 216B->544B translator")

    # 12. IOMobileFramebufferUserClient::s_get_layer_default_surface (sel=3) default (0,0) args
    patch_u32(buf, pdc_vm, pdc_fo, 0xfffffff006ea8658, 2, 0xffffffff, "iomfb_sel3_ins")
    patch_u32(buf, ptx_vm, ptx_fo, 0xfffffff006534b00, 0xf9401268, 0x142477a0, "iomfb_sel3_hook")
    write_cave(buf, ptx_vm, ptx_fo, 0xfffffff006e52980, [
        0xb9402a69, 0x7100093f, 0x540000a3, 0xf9401268,
        0xb9400101, 0xb9400902, 0x17db885d, 0x52800001,
        0x52800002, 0x17db885a,
    ], "iomfb_sel3_cave")
    print("  [12/13] IOMobileFramebuffer s_get_layer_default_surface sel=3 compatibility")

    # 13. csops_internal CS_OPS_ENTITLEMENTS_BLOB compatibility (bypass iOS 10 Sandbox proc-info
    # denial & CS_VALID gate so iOS 6 SecTaskLoadEntitlements can query signed entitlements).
    patch_u32(buf, vm, fo, 0xfffffff00739a684, 0x35003876, 0xd503201f, "csops_mac_bypass")
    patch_u32(buf, vm, fo, 0xfffffff00739aa18, 0x34000848, 0xd503201f, "csops_csvalid_bypass")
    print("  [13/14] csops CS_OPS_ENTITLEMENTS_BLOB compatibility")

    # 14. apple[0] raw executable path (remove iOS 10 "executable_path=" prefix so iOS 6
    # CFBundle / [NSBundle mainBundle] resolves bundle paths cleanly).
    ep_off = buf.find(b"executable_path=\x00")
    if ep_off < 0:
        raise RuntimeError("executable_path= string not found in kernelcache")
    buf[ep_off] = 0
    print(f"  [14/15] apple[0] raw executable path (cleared executable_path= at file off {ep_off:#x})")

    # 15. IOMobileFramebufferUserClient::sMethods[9] (IOMobileFramebufferEnableVSyncNotifications):
    # iOS 10.2.1 stubbed sel=9 with kIOReturnUnsupported in favor of sel=72 (0xfffffff006535b80).
    # Redirect sMethods[9].function to a 5-insn cave at 0xfffffff006e529c0 passing (cb, refcon, 0, 0).
    sel9_fo = pdc_fo + (0xfffffff006ea86e0 - pdc_vm)
    cur_sel9 = struct.unpack_from("<Q", buf, sel9_fo)[0]
    if cur_sel9 != 0xfffffff006534acc:
        raise RuntimeError(f"iomfb_sel9_fn mismatch: got {cur_sel9:#x}")
    struct.pack_into("<Q", buf, sel9_fo, 0xfffffff006e529c0)
    write_cave(buf, ptx_vm, ptx_fo, 0xfffffff006e529c0, [
        0xf9401048,  # ldr x8, [x2, #0x20]
        0xa9400901,  # ldp x1, x2, [x8]
        0x528000a3,  # mov w3, #5 (iOS 10.2.1 VSync notification type 5)
        0x52800004,  # mov w4, #0
        0x17db8c6c,  # b 0xfffffff006535b80
    ], "iomfb_sel9_vsync_cave")
    print("  [15/15] IOMobileFramebuffer sel=9 VSync notifications compatibility")

    # 16. Allow update-mounting the root fs read-write (mount_common MNT_ROOTFS check).
    # iOS 6 launchctl runs `mount -vat nonfs` (which upgrades / to rw); on EPERM it runs
    # `nvram auto-boot=false` and reboot(0) -> display off + halt. Same patch the emulator
    # applies at runtime ("allow remounting rootfs"): ldrb w8,[x8,#0x71] -> mov x8, xzr.
    patch_u32(buf, vm, fo, 0xfffffff0071bd518, 0x3941c508, 0xaa1f03e8, "rootfs_rw_remount")
    print("  [16/16] allow rw remount of the root filesystem")

    # 17. mmap(): map 4K-aligned-but-not-16K-aligned MAP_FIXED file ranges through the fourk
    # pager (VM flag 4), exactly like the kernel's own map_segment() does for main executables.
    patch_u32(buf, vm, fo, 0xfffffff007394fc4, 0xf9004bfc, 0x1405992f, "mmap_len_hook")
    patch_u32(buf, vm, fo, 0xfffffff007395624, 0x97f65da8, 0x9405979f, "mmap_fourk_hook")
    write_cave(buf, vm, fo, 0xfffffff0074fb480, [
        0xf9004bfc, 0xf94006e8, 0xf90043e8, 0x17fa66cf, 0x00000000, 0x00000000,
        0x00000000, 0x00000000, 0x36700ae3, 0xf9403be9, 0xf94043ea, 0x913ffd4a,
        0x9274cd4a, 0xb4000a4a, 0x8b0a012b, 0xaa0b012c, 0xf240359f, 0x540009c0,
        0xf2402d3f, 0x54000981, 0xd10303ff, 0xa90853f3, 0xa9095bf5, 0xa90a63f7,
        0xa90b7bfd, 0x9102c3fd, 0xa90107e0, 0xa9020fe2, 0xa90317e4, 0xa9041fe6,
        0xf940002c, 0xf90033ec, 0x8b090193, 0x8b0a0274, 0xa90553f3, 0x8b0900ad,
        0xf90037ed, 0xd287fff7, 0xf240367f, 0x54000140, 0x8b170275, 0x9272c6b5,
        0xeb1402bf, 0x9a9492b5, 0xaa1303e0, 0xcb1302a1, 0xf94037e2, 0x94000031,
        0x350004c0, 0xa94553f3, 0x8b170275, 0x9272c6b5, 0x9272c696, 0xeb1502df,
        0x54000209, 0xf9003bf5, 0xb940c3ec, 0xb940c7ed, 0x290037ec, 0xf9400be0,
        0x9101c3e1, 0xcb1502c2, 0xf94017e3, 0xf9401be4, 0xf94037e5, 0x8b1500a5,
        0xcb1300a5, 0xa9441fe6, 0x97f0c5cd, 0x35000220, 0xa94553f3, 0xf240369f,
        0x540001a0, 0x9272c696, 0x8b170275, 0x9272c6b5, 0xeb1502df, 0x54000103,
        0xaa1603e0, 0xcb160281, 0xf94037e2, 0x8b160042, 0xcb130042, 0x9400000d,
        0x35000040, 0x52800000, 0xf9400fe1, 0xf94033ec, 0xf900002c, 0xa94853f3,
        0xa9495bf5, 0xa94a63f7, 0xa94b7bfd, 0x910303ff, 0xd65f03c0, 0x17f0c5b2,
        0xd10103ff, 0xa90153f3, 0xa90263f5, 0xa9037bfd, 0xaa0003f3, 0xaa0103f4,
        0xaa0203f5, 0x52800018, 0xd102c3a9, 0xf9003933, 0xb940c12c, 0xb940c52d,
        0x290037ec, 0xf9400920, 0x9101c121, 0xaa1403e2, 0xf9401523, 0x9271f863,
        0xb27e0063, 0xf9401924, 0xaa1503e5, 0xa9441d26, 0x97f0c59b, 0x34000180,
        0x71000c1f, 0x54000141, 0x35000138, 0x52800038, 0xd102c3a9, 0xf9400920,
        0x9272c661, 0x91401022, 0x52800003, 0x97f0ae9e, 0x17ffffe6, 0xa94153f3,
        0xa94263f5, 0xa9437bfd, 0x910103ff, 0xd65f03c0,
    ], "mmap_fourk_cave")
    print("  [17/20] mmap fourk mapping for sub-16KB file segments")

    # 20. mmap(): MAP_FIXED file mappings whose address and file offset differ mod 16KB. dyld does
    # this for any segment after a __DATA with vmsize > filesize (e.g. __LINKEDIT of
    write_cave(buf, vm, fo, 0xfffffff0074fb780, [
        0xf940002d, 0xaa0d018c, 0xf240359f, 0x54fff380, 0x17ffff4e, 0xf94037ed, 0xcb0d026d,
        0xf24035bf, 0x54000061, 0xf9003bf5, 0x17ffff6e, 0xaa1503e0, 0xd2880001, 0xf94037e2,
        0x8b150042, 0xcb130042, 0x97ffff90, 0x35fff0a0, 0x914012b5, 0xeb1602bf, 0x54fffee3,
        0x17ffff71, 0x8a1c014b, 0xb400008b, 0x37600099, 0xf2402f9f, 0x54000041, 0x17fa662d,
        0x17fa662a
    ], "mmap_misphase_cave")
    patch_u32(buf, vm, fo, 0xfffffff0074fb4c0, 0xf240359f, 0x140000b0, "mmap_fourk_gate_ext")
    patch_u32(buf, vm, fo, 0xfffffff0074fb55c, 0xf9003bf5, 0x1400008e, "mmap_fourk_mid_ext")
    patch_u32(buf, vm, fo, 0xfffffff007395090, 0x8a1c014b, 0x140599d2, "mmap_phase_check")
    patch_u32(buf, vm, fo, 0xfffffff007395394, 0x8a1c016c, 0x9274cf8c, "mmap_fixed_addr_4k")  # and x12,x28,#~0xfff
    print("  [20/20] mmap MAP_FIXED file segments misphased mod 16KB")

    # 18. parse_machfile validates the in-kernel copy of the Mach-O header region (rounded up to
    # PAGE_SIZE = 16KB) against the code signature. For iOS 6 executables whose whole file is
    patch_u32(buf, vm, fo, 0xfffffff0073fc8ec, 0x340000a0, 0xd503201f, "hdr_cs_valid_nop")
    patch_u32(buf, vm, fo, 0xfffffff0073fc8f4, 0x37000068, 0xd503201f, "hdr_cs_tainted_nop")
    print("  [18/20] accept code-signature check of <16KB Mach-O header pages")

    # 19. pthread.kext _bsdthread_create: PTHREAD_T_OFFSET 0x3000 -> 0 for kernel-allocated stacks.
    # iOS 10 places pthread_t at (stack top + 0x3000); iOS 6 libc assumes pthread_t == stack top and,
    for c1, c2 in ((0xfffffff006bac1dc, 0xfffffff006bac340),   # n69u (S8000)
                   (0xfffffff006ba71dc, 0xfffffff006ba7340)):  # n69  (S8003)
        if struct.unpack_from("<I", buf, ptx_fo + (c1 - ptx_vm))[0] == 0x11400c08:
            patch_u32(buf, ptx_vm, ptx_fo, c1, 0x11400c08, 0x11000008, "pthread_t_offset_alloc")
            patch_u32(buf, ptx_vm, ptx_fo, c2, 0x91400f1a, 0x9100031a, "pthread_t_offset_place")
            break
    else:
        raise RuntimeError("pthread kext _bsdthread_create PTHREAD_T_OFFSET sites not found")
    print("  [19/20] pthread_t at stack top (PTHREAD_T_OFFSET 0) for iOS 6 libc thread teardown")

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(buf)
    print(f"Wrote patched kernelcache: {out_path} ({len(buf):,} bytes)")


def main():
    ap = argparse.ArgumentParser(description="Patch iOS 10.2.1 iPhone SE kernelcache for iOS 6.1.4 userspace.")
    ap.add_argument("input", help="Path to decrypted raw kernelcache (n69u or n69)")
    ap.add_argument("output", help="Path to write patched kernelcache")
    args = ap.parse_args()
    patch_kernelcache(args.input, args.output)


if __name__ == "__main__":
    main()
