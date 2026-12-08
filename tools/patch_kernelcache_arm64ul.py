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
Opt-in kernel group `arm64ul`: lets 64-bit (arm64) iOS 10 userland run next to the 32-bit iOS 6 one.
Needed for GPU Milestone 2: MTLCompiler / AGXCompilerCore (the Metal shader compiler) exist only as
arm64, so they run in a small arm64 helper (tools/ondevice/skeuse_mtlcd.c) with iOS 10's arm64 dyld
and dyld_shared_cache_arm64.

Applied on top of a finished p28/p29 raw (any --skip/--enable mix); every site is verified first.

  1  commpage mirror. The p25 ARM32 commpage patch moves all commpage data to page+0x1000 so iOS 6
     finds it at 0xFFFF1000. 64-bit processes map the same page at 0xFFFFFC000 and read it from
     page+0, where everything is zero (USER_PAGE_SHIFT_64 = 0 -> vm_page_size 1, NCPUS 0, ...).
     Hook right after commpage_populate (before mac_policy_initmach): copy page+0x1000..+0x1400 to
     page+0..+0x400, then clear USER_TIMEBASE (+0x90) and APPROX_TIME_SUPPORTED (+0xC8) in the copy,
     because later timebase/approx-time updates only reach page+0x1000. arm64 mach_absolute_time()
     then uses the kernel trap; gettimeofday's commpage data stays 0 there -> syscall fallback.
     32-bit iOS 6 never reads 0xFFFF0000..0xFFFF0FFF.
  2  shared_region_map_and_slide_np: drop the "file must be on the root volume" check, so the
     830 MB dyld_shared_cache_arm64 can live on the 12 GB Data partition (root is iOS 6's small
     system partition). The uid and code-signature checks were already relaxed in p25.
  3  load_dylinker: iOS 10 only accepts LC_LOAD_DYLINKER == "/usr/lib/dyld" (inline strcmp; a mismatch
     fails the exec after the point of no return -> SIGKILL). The arm64 tools use /usr/lib/dyld64
     (iOS 10's arm64 dyld) so iOS 6's /usr/lib/dyld stays untouched: a mismatch now takes the match
     path. The dylinker must still be a valid MH_DYLINKER inside the load command's bounds.
  4  AMFI file_check_mmap (hook 0xfffffff006488204, mac_policy_ops slot +288): a PROT_EXEC file mapping
     whose library-validation check fails returned EPERM. iOS 10 dyld64 hit it on the first page of
     dyld_shared_cache_arm64 ("dyld: mmap() errno=1 validating first page of shared cache"), and
     AGXCompilerCore would hit it next. The failure path now returns 0 (allow). SECURITY: this turns
     library validation off for every process (32-bit too). Code-signing page checks were already
     relaxed by p25 #4, so it adds little, but it is one more reason this group stays opt-in.

Usage: patch_kernelcache_arm64ul.py <in.raw> <out.raw>
"""
import sys
from patch_kernelcache_p28 import K, b

COMMPAGE_HOOK = 0xfffffff0070cb9e0   # adr x0, "mac_policy_initmach" (both populate paths join here)
COMMPAGE_CAVE = 0xfffffff0074fbc00   # __TEXT_EXEC zeros (free run 0x...fb8b4..0x...fc000)
ADR_TARGET = 0xfffffff0070211f1      # what the replaced adr loaded
SR_ROOTVOL = 0xfffffff007410df4      # b.eq (vp->v_mount == rootvnode->v_mount)
DYLD_NAME_CMP = 0xfffffff0073fd33c   # b.ne -> "bad dylinker"; match path continues at +0x100
AMFI_MMAP_LV_FAIL = 0xfffffff006488258  # orr w0, wzr, #1 (EPERM) after a failed library-validation check


def adrp_add(pc, reg, target):
    page = (target & ~0xfff) - (pc & ~0xfff)
    imm = page >> 12
    adrp = 0x90000000 | ((imm & 3) << 29) | (((imm >> 2) & 0x7ffff) << 5) | reg
    add = 0x91000000 | ((target & 0xfff) << 10) | (reg << 5) | reg
    return [adrp, add]


def apply_arm64ul(k):
    c = COMMPAGE_CAVE
    words = [
        0xf9455ae9,  # ldr  x9, [x23, #2736]       commPagePtr = page+0x1000 (x23 still the adrp base)
        0xd140052a,  # sub  x10, x9, #1, lsl #12   page+0
        0xd280800b,  # mov  x11, #0x400
        0xf840852c,  # 1: ldr x12, [x9], #8
        0xf800854c,  #    str x12, [x10], #8
        0xf100216b,  #    subs x11, x11, #8
        0x54ffffa1,  #    b.ne 1b
        0xd110014a,  # sub  x10, x10, #0x400
        0x3902415f,  # strb wzr, [x10, #0x90]      USER_TIMEBASE = 0 (offset not mirrored later)
        0x3903215f,  # strb wzr, [x10, #0xc8]      APPROX_TIME_SUPPORTED = 0
    ]
    words += adrp_add(c + 4 * len(words), 0, ADR_TARGET)   # the adr x0 we replaced
    words.append(b(c + 4 * len(words), COMMPAGE_HOOK + 4))
    k.cave(c, words, "arm64ul commpage mirror cave")
    k.patch(COMMPAGE_HOOK, 0x30aac080, b(COMMPAGE_HOOK, c), "arm64ul commpage mirror hook")
    k.patch(SR_ROOTVOL, 0x54000140, b(SR_ROOTVOL, SR_ROOTVOL + 40), "arm64ul shared region any volume")
    k.patch(DYLD_NAME_CMP, 0x540007e1, b(DYLD_NAME_CMP, DYLD_NAME_CMP + 0x100), "arm64ul any dylinker path")
    k.patch(AMFI_MMAP_LV_FAIL, 0x320003e0, 0x52800000, "arm64ul AMFI mmap LV failure -> allow")  # mov w0, #0


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    k = K(open(sys.argv[1], "rb").read())
    apply_arm64ul(k)
    open(sys.argv[2], "wb").write(k.b)
    print(f"wrote {sys.argv[2]}")


if __name__ == "__main__":
    main()
