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
p26 / p27 / p28 kernel patches for iOS 6.1.4 on the iPhone SE (n69, S8003) iOS 10.2.1 kernel.

Applied on top of a kernel that already carries the p25 patch set (tools/patch_kernelcache_se.py
+ work/se_boot/kc.norenames.bpatch). Every site is verified before it is written, so running it
on the wrong input fails loudly instead of corrupting the image.

  p26  A1  AppleH7DisplayPipe: force iomfb_pa physical scanout (display band fix)
       A2  IOSurfaceClient lock_surface size check b.ne -> b.lo
  p27      AppleKeyStore externalMethod shim (sel 0/1 -> 0, 7 -> 4, 17 -> 3 = no passcode, 23 -> UUID)
  p28  1   SYS_gettimeofday: iOS 6 passes 2 args; ignore the iOS 10 3rd arg (mach_absolute_time
           out-pointer) so the kernel stops copyout()ing 8 bytes to a garbage r2
       2   SYS_bsdthread_register: iOS 6 passes 6 args; tsd_offset (7th) = 0, not stack garbage
       3   IOHIDEventServiceUserClient::initWithTask: skip the com.apple.hid.system.user-access-service
           entitlement check (iOS 6 backboardd has none -> buttons never opened); plus ::start always
           allocates a 16K event queue (QueueSize=0 sensors made iOS 6 IOHIDLib deadlock backboardd)
       4   IOHIDEvent getLength/readBytes: serialize events in the iOS 6 wire format
           (16-byte queue header, 32-byte IOHIDEventData base) instead of iOS 10's 28 / 16
       5   IOAESAcceleratorUserClient sel 1: accept iOS 6's 32-bit 0x4c-byte request (widen pointers
           into a 0x58-byte stack copy) -> securityd hwaes key / Keychain works; also the 0x6c form with a
           32-byte wrapped key (extraLen 0x20, fairplayd.N41) -> 0x78-byte copy, wrapped key at +0x54
           (opt-in aes_bb8: key handle 0xbb8 allowed only for uid 501 running /usr/sbin/fairplayd.N41)
       6   AppleHDQGasGaugeControlUserClient::initWithTask: skip the entitlement check (battery level)
       7   Sandbox mpo_cred_label_update_execve: the seatbelt-profiles entitlement fetch returns 0 profiles.
           iOS 10 has no built-in MobileMaps/MobileMail/MobileCal/Stocks/... profiles, so exec fell back
           to sandboxd, whose iOS 6 bytecode iOS 10 rejects (EINVAL) -> SIGKILL at launch; profiles that
           do exist (MobileSlideShow, mediaserverd) block iOS 6 IPC such as GSCapabilities shm.
       8   Apple80211 ioctls: accept iOS 6's 32-byte SIOCSA80211/SIOCGA80211 (size 0x20) by relabelling
           them as iOS 10's 32-bit 0x24 form (wifid could not power the radio on: -3903)
       9   Sandbox System Policy: file-map-executable is allowed for every path, as in the iOS 7 kernel
           (make_ios7_kernel.py). iOS 6 has no such check; with it no process can map code from /private/var
           (tweak engines such as Web Port's /var/wkd). An app's own container profile still applies.

Usage: patch_kernelcache_p28.py <in.raw> <out.raw> [--from p25|p26|p27]
"""
import argparse
import re
import struct
import subprocess
import sys
import tempfile
import os

LLVM_MC = "/opt/homebrew/opt/llvm/bin/llvm-mc"


def segments(k):
    ncmds = struct.unpack_from("<I", k, 16)[0]
    off, out = 32, []
    for _ in range(ncmds):
        cmd, sz = struct.unpack_from("<II", k, off)
        if cmd == 0x19:
            name = k[off + 8:off + 24].rstrip(b"\0").decode()
            vm, vs, fo, fs = struct.unpack_from("<QQQQ", k, off + 24)
            out.append((name, vm, vs, fo))
        off += sz
    return out


class K:
    def __init__(self, data):
        self.b = bytearray(data)
        self.segs = segments(self.b)

    def fo(self, va):
        for name, vm, vs, fo in self.segs:
            if name != "__TEXT" and vm <= va < vm + vs:
                return fo + va - vm
        raise ValueError(f"VA {va:#x} not mapped")

    def u32(self, va):
        return struct.unpack_from("<I", self.b, self.fo(va))[0]

    def patch(self, va, old, new, label):
        cur = self.u32(va)
        if cur == new:
            return  # already applied
        if cur != old:
            raise RuntimeError(f"[{label}] {va:#x}: expected {old:#010x}, found {cur:#010x}")
        struct.pack_into("<I", self.b, self.fo(va), new)

    def cave(self, va, words, label):
        o = self.fo(va)
        cur = self.b[o:o + 4 * len(words)]
        want = b"".join(struct.pack("<I", w) for w in words)
        if cur == want:
            return
        if any(cur):
            raise RuntimeError(f"[{label}] cave {va:#x} not empty")
        self.b[o:o + len(want)] = want


def b(src, dst):
    d = (dst - src) >> 2
    assert -(1 << 25) <= d < (1 << 25)
    return 0x14000000 | (d & 0x3ffffff)


def bl(src, dst):
    return 0x94000000 | (b(src, dst) & 0x3ffffff)


COND = {"eq": 0, "ne": 1, "hs": 2, "lo": 3, "hi": 8, "ls": 9}


def bcond(src, dst, c):
    d = (dst - src) >> 2
    assert -(1 << 18) <= d < (1 << 18)
    return 0x54000000 | ((d & 0x7ffff) << 5) | COND[c]


def asm(base, src, ext=None):
    """Assemble AArch64 source at VA `base`. `ext` maps placeholder names to callables
    (pc -> word) for branches to absolute kernel addresses: write them as `.inst NAME`."""
    ext = ext or {}
    lines, fix = [], {}
    for line in src.strip().splitlines():
        s = line.split("//")[0].strip()
        if not s:
            continue
        if s.startswith(".inst ") and s.split()[1] in ext:
            fix[len([l for l in lines if not l.endswith(":")])] = ext[s.split()[1]]
            lines.append(".inst 0xd503201f")
        else:
            lines.append(s)
    with tempfile.TemporaryDirectory() as td:
        sp, op = os.path.join(td, "c.s"), os.path.join(td, "c.o")
        open(sp, "w").write(".text\n" + "\n".join(lines) + "\n")
        bp = os.path.join(td, "c.bin")
        subprocess.run([LLVM_MC, "-triple=aarch64-none-elf", "-filetype=obj", sp, "-o", op], check=True)
        subprocess.run(["/opt/homebrew/opt/llvm/bin/llvm-objcopy", "-O", "binary",
                        "--only-section=.text", op, bp], check=True)
        raw = open(bp, "rb").read()
    words = list(struct.unpack(f"<{len(raw)//4}I", raw))
    for i, f in fix.items():
        words[i] = f(base + 4 * i)
    return words


# ---------------------------------------------------------------- p26 / p27 (already on device)
def apply_p26(k):
    # file-offset based: fo 0xa6311c, 0x9f2f7c in __PLK_TEXT_EXEC
    for fo_, old, new, label in ((0xa6311c, 0x54000080, 0xd503201f, "A1 iomfb_pa"),
                                 (0x9f2f7c, 0x54000801, 0x54000803, "A2 lock_surface b.lo")):
        cur = struct.unpack_from("<I", k.b, fo_)[0]
        if cur not in (old, new):
            raise RuntimeError(f"[{label}] fo {fo_:#x}: found {cur:#010x}")
        struct.pack_into("<I", k.b, fo_, new)


P27_CAVE_OLD = [
    0x340003e1, 0x7100043f, 0x540003a0, 0x71001c3f, 0x54000100, 0x7100443f, 0x54000100, 0x71005c3f,
    0x540001a0, 0x52805840, 0x72bc0000, 0xd65f03c0, 0xd2800089, 0x14000002, 0xd2800069, 0xb9405048,
    0x340001e8, 0xf9402448, 0xb40001a8, 0xf9000109, 0x1400000b, 0xb9406048, 0x7100411f, 0x54fffe43,
    0xf9402c48, 0xb4fffe08, 0xd28a68a9, 0xf2ac20c9, 0xa9002509, 0x52800209, 0xb9006049, 0x52800000,
    0xd65f03c0,
]

# Round 9: add AppleKeyStore sel 22 (unregister_backup_bag) -> return 0 (KERN_SUCCESS).
# 35 words (140 bytes): 0xfffffff006e52b00..0xfffffff006e52b8c (clear of HID_SER6 @ 0x6e52c00).
P27_CAVE = [
    0x34000421, 0x7100043f, 0x540003e0, 0x7100583f, 0x540003a0, 0x71001c3f, 0x54000100, 0x7100443f,
    0x54000100, 0x71005c3f, 0x540001a0, 0x52805840, 0x72bc0000, 0xd65f03c0, 0xd2800089, 0x14000002,
    0xd2800069, 0xb9405048, 0x340001e8, 0xf9402448, 0xb40001a8, 0xf9000109, 0x1400000b, 0xb9406048,
    0x7100411f, 0x54fffe43, 0xf9402c48, 0xb4fffe08, 0xd28a68a9, 0xf2ac20c9, 0xa9002509, 0x52800209,
    0xb9006049, 0x52800000, 0xd65f03c0,
]


def apply_p27(k):
    k.cave(0xfffffff006e52b00, P27_CAVE_OLD, "AKS shim cave")
    k.patch(0xfffffff006b03fac, 0x52805840, b(0xfffffff006b03fac, 0xfffffff006e52b00), "AKS shim hook")


def upgrade_p27_aks_sel22(k):
    va = 0xfffffff006e52b00
    o = k.fo(va)
    want = b"".join(struct.pack("<I", w) for w in P27_CAVE)
    old_padded = b"".join(struct.pack("<I", w) for w in P27_CAVE_OLD) + b"\x00" * 8
    cur = bytes(k.b[o:o + len(want)])
    if cur == want:
        return
    if cur == old_padded or not any(cur):
        k.b[o:o + len(want)] = want
        if not any(cur):
            k.patch(0xfffffff006b03fac, 0x52805840, b(0xfffffff006b03fac, va), "AKS shim hook")
        return
    raise RuntimeError(f"[AKS sel 22 upgrade] cave {va:#x} unexpected contents")


# ---------------------------------------------------------------- p28
HID_SER6 = 0xfffffff006e52c00
AES_CAVE = 0xfffffff006e52e00

AES_SEL1 = 0xfffffff00672fa70     # ldr w8,[x19,#0x38] (structureInputSize)
AES_FAIL = 0xfffffff00672fb54     # return w20
AES_CONT = 0xfffffff00672fa7c     # ldr x24,[x19,#0x30] (native 0x58 path)
AES_KEYCHK = 0xfffffff00672fabc   # ldr w8,[x24,#0x4c] (key type check -> performAES)


def apply_p28(k, skip=(), enable=()):
    if 'gtod' not in skip:
        # 1. gettimeofday 3rd arg
        k.patch(0xfffffff0073b4514, 0xf9400a61, 0xd2800001, "gettimeofday mach_time copyout")
        k.patch(0xfffffff0073b42fc, 0xf9400a68, 0xd2800008, "gettimeofday mach_time early-out")
    if 'bsdthread' not in skip:
        # 2. bsdthread_register tsd_offset
        k.patch(0xfffffff00740692c, 0xb9403127, 0x52800007, "bsdthread_register tsd_offset=0")
    if 'hid_ent' not in skip:
        # 3. IOHIDEventServiceUserClient entitlement
        k.patch(0xfffffff0064ab918, 0xf0ffe0c1, b(0xfffffff0064ab918, 0xfffffff0064ab9d4), "HID user-access entitlement")
        # 3b. IOHIDEventServiceUserClient::start: QueueSize=0 sensors (temp sensors, gas gauge) got no
        #     IOHIDEventQueue, so IOConnectMapMemory failed and iOS 6 IOHIDLib leaked its queue lock ->
        #     backboardd deadlock. Drop the min(QueueSize, 0x4000) clamp: always a 16K queue.
        k.patch(0xfffffff0064abb08, 0x1a808294, 0xd503201f, "HID QueueSize always 0x4000")
    if 'hid_fmt' not in skip:
        # 4a. getLength: total = 0x10 + sum(size + 0x10)
        k.patch(0xfffffff0064a9830, 0x91007114, 0x91008114, "HID getLength top +0x20")
        k.patch(0xfffffff0064a9874, 0xd1007114, 0xd1004114, "HID getLength child -0x10")
        # 4b. iOS 6 per-event serializer (recursive)
        k.cave(HID_SER6, asm(HID_SER6, """
        start:
            stp x29, x30, [sp, #-0x40]!
            mov x29, sp
            stp x19, x20, [sp, #0x10]
            stp x21, x22, [sp, #0x20]
            stp x23, x24, [sp, #0x30]
            mov x19, x0
            mov x20, x1
            mov x21, x2
            ldr x22, [x19, #0x10]        // IOHIDEventData (iOS 10, 16-byte base)
            ldr w23, [x22]               // size
            add x24, x23, #0x10          // iOS 6 size
            cmp x24, x21
            b.hi fail
            str w24, [x20]               // size
            ldr w8, [x22, #4]
            str w8, [x20, #4]            // type
            ldr x8, [x19, #0x30]
            str x8, [x20, #8]            // timestamp
            ldr x8, [x22, #8]
            str x8, [x20, #0x10]         // options + depth + reserved
            ldr x8, [x19, #0x38]
            str x8, [x20, #0x18]         // senderID
            mov x9, #0x10
        copy:
            cmp x9, x23
            b.hs copied
            ldrb w10, [x22, x9]
            add x11, x9, #0x10
            strb w10, [x20, x11]
            add x9, x9, #1
            b copy
        copied:
            ldr x0, [x19, #0x18]         // children OSArray
            cbz x0, done
            ldr x8, [x0]
            ldr x8, [x8, #0x88]          // getCount
            blr x8
            mov w22, w0
            mov w23, #0
        child:
            cmp w23, w22
            b.hs done
            ldr x0, [x19, #0x18]
            ldr x8, [x0]
            ldr x8, [x8, #0x110]         // getObject
            mov w1, w23
            blr x8
            cbz x0, next
            add x1, x20, x24
            sub x2, x21, x24
            bl start
            add x24, x24, x0
        next:
            add w23, w23, #1
            b child
        done:
            mov x0, x24
            b out
        fail:
            mov x0, #0
        out:
            ldp x23, x24, [sp, #0x30]
            ldp x21, x22, [sp, #0x20]
            ldp x19, x20, [sp, #0x10]
            ldp x29, x30, [sp], #0x40
            ret
        """),
            "HID iOS 6 serializer")
        # 4c. readBytes: 16-byte header {timestamp, options, eventCount} then the iOS 6 serializer
        rb = 0xfffffff0064a9a6c
        old = [0xf9401808, 0xf9000028, 0xf9402408, 0xb9001028, 0xd360fd08, 0xb9001828,
               0xf9401c08, 0xf9000428, 0xb900143f, 0xd1007042, 0x91007021, b(rb + 0x2c, 0xfffffff0064a98ac)]
        new = [0xf9401808,   # ldr x8,[x0,#0x30]   timestamp
               0xf9000028,   # str x8,[x1]
               0xf9402408,   # ldr x8,[x0,#0x48]   options | eventCount<<32
               0xf9000428,   # str x8,[x1,#8]
               0xd1004042,   # sub x2,x2,#0x10
               0x91004021,   # add x1,x1,#0x10
               b(rb + 0x18, HID_SER6)] + [0xd503201f] * 5
        for i, (o, n) in enumerate(zip(old, new)):
            k.patch(rb + 4 * i, o, n, f"HID readBytes[{i}]")
    if 'aes' not in skip:
        # 5. IOAESAccelerator 32-bit request
        k.cave(AES_CAVE, asm(AES_CAVE, """
            // 32-bit request: 0x4c header (keyInfo at +0x20, extraLen at +0x48), optional extra data at +0x4c.
            // 64-bit: 0x58 header (keyInfo +0x28, extraLen +0x50), extra data at +0x54 (AppleS8000AES reads
            // keyInfo+0x2c / +0x3c, fffffff006c32c68). Native 0x672fa7c: insize 0x58 -> extraLen = 0, else
            // insize - 0x58 must equal extraLen; mirrored here for 0x4c (extraLen 0) and 0x6c (extraLen 0x20).
            ldr w8, [x19, #0x38]
            cmp w8, #0x4c
            b.eq conv
            cmp w8, #0x6c
            b.ne chk64
            ldr x10, [x19, #0x30]
            ldr w11, [x10, #0x48]        // 32-bit extraLen must be 0x6c - 0x4c
            cmp w11, #0x20
            b.eq conv
        chk64:
            cmp w8, #0x58
            b.lo tofail
            .inst CONT
        tofail:
            .inst FAIL
        conv:
            ldr w9, [x19, #0x60]         // structureOutputSize >= structureInputSize
            cmp w9, w8
            b.lo tofail
            ldr x10, [x19, #0x30]        // 32-bit request
            sub sp, sp, #0x90            // [sp, +0x10) outgoing args, [+0x10, +0x88) 0x78-byte copy
            add x24, sp, #0x10           // 64-bit copy on our stack (epilogue restores sp from fp)
            ldr w11, [x10]
            str x11, [x24]               // in
            ldr w11, [x10, #4]
            str x11, [x24, #8]           // out
            ldr w11, [x10, #8]
            str w11, [x24, #0x10]        // size
            ldur q0, [x10, #0xc]
            stur q0, [x24, #0x14]        // iv
            ldur q0, [x10, #0x1c]
            stur q0, [x24, #0x24]        // mode, bits, key[0..8]
            ldur q0, [x10, #0x2c]
            stur q0, [x24, #0x34]        // key[8..24]
            ldur q0, [x10, #0x3c]
            stur q0, [x24, #0x44]        // key[24..32], keytype (+0x4c), extraLen (+0x50)
            cmp w8, #0x6c
            b.ne 2f
            ldur q0, [x10, #0x4c]
            stur q0, [x24, #0x54]        // wrapped key [0..16)
            ldur q0, [x10, #0x5c]
            stur q0, [x24, #0x64]        // wrapped key [16..32)
            str wzr, [x24, #0x74]
            b 3f
        2:
            str wzr, [x24, #0x50]        // 0x4c: extraLen = 0, as native for a bare header
            str wzr, [x24, #0x54]
        3:
""" + ("""            // OPT-IN (aes_0x835): remap legacy UID key 0x835 -> fixed custom 128-bit key (keytype=0).
            // SECURITY NOTE: anyone with disk access can decrypt keychain items encrypted under this fixed key.
            ldr w11, [x24, #0x4c]
            cmp w11, #0x835
            b.ne 1f
            str wzr, [x24, #0x4c]
            movz x11, #0x6b53
            movk x11, #0x7565, lsl #16
            movk x11, #0x4553, lsl #32
            movk x11, #0x3338, lsl #48
            stur x11, [x24, #0x2c]
            mvn x11, x11
            stur x11, [x24, #0x34]
        1:
""" if 'aes_0x835' in enable else "") + """            ldr x23, [x19, #0x58]
            sub x23, x23, #8             // IV is copied to x23+0x14 -> out+0xc (32-bit layout)
            .inst KEYCHK
        """, {
            "FAIL": lambda pc: b(pc, AES_FAIL),
            "CONT": lambda pc: b(pc, AES_CONT),
            "KEYCHK": lambda pc: b(pc, AES_KEYCHK),
        }), "AES 32-bit cave")
        k.patch(AES_SEL1, 0xb9403a68, b(AES_SEL1, AES_CAVE), "AES sel1 hook")
        k.patch(0xfffffff00672fb4c, 0x52800b08, 0xb9403a68, "AES outsize = insize")
    if 'aes_bb8' in enable:
        # 5b. OPT-IN (aes_bb8): IOAESAccelerator::performAES denies key handles 0xbb8..0xf9f to everyone on
        # iOS 10. iOS 6 fairplayd.N41 (App Store purchases) and absinthed (Setup.app activation record
        # unwrap) both need 0xbb8 (S8000 hardware key slot 2, key unwrap). Cave grew 0xb0->0xd4 bytes;
        # still clear of iomfb_gamma's cave at 0x6e53700.
        bb8_hook, bb8_cave = 0xfffffff00672e9d4, 0xfffffff006e53600   # clear of vsync 0x6e53460..540
        k.cave(bb8_cave, asm(bb8_cave, """
            cmp w8, #0xbb8
            b.eq 1f
            sub w8, w8, #0xbb8           // original instruction
            .inst BACK                   // cmp w8, #1000; b.lo deny
        1:
            .inst GETUID
            cmp w0, #501
            b.ne 9f
            .inst CURPROC
            cbz x0, 9f
            ldr x9, [x0, #0x248]         // p_textvp
            cbz x9, 9f
            sub sp, sp, #0x60            // x19/x20 save, len, path[64]
            stp x19, x20, [sp]
            mov x19, x9
            mov x0, x19
            .inst GETREF
            cbnz w0, 8f                  // no iocount taken -> no vnode_put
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
            cbnz w20, 8f                 // ENOSPC / ENOENT -> deny
            add x0, sp, #0x18
            adr x1, 7f
            .inst STRCMP
            cbz w0, 2f                   // fairplayd.N41 match -> allow
            add x0, sp, #0x18
            adr x1, 6f
            .inst STRCMP                 // retry against absinthed
        2:
            ldp x19, x20, [sp]
            add sp, sp, #0x60
            cbnz w0, 9f
            .inst ALLOW
        8:
            ldp x19, x20, [sp]
            add sp, sp, #0x60
        9:
            .inst DENY                   // returns w19 = kIOReturnNotPrivileged
        7:
            .asciz "/usr/sbin/fairplayd.N41"
            .p2align 2
        6:
            .asciz "/usr/sbin/absinthed"
            .p2align 2
        """, {
            "BACK": lambda pc: b(pc, 0xfffffff00672e9d8),
            "GETUID": lambda pc: bl(pc, 0xfffffff007371010),
            "CURPROC": lambda pc: bl(pc, 0xfffffff00742ffd4),
            "GETREF": lambda pc: bl(pc, 0xfffffff0071b6640),
            "GETPATH": lambda pc: bl(pc, 0xfffffff0071b7478),
            "VPUT": lambda pc: bl(pc, 0xfffffff0071b49e4),
            "STRCMP": lambda pc: bl(pc, 0xfffffff007166ba8),
            "ALLOW": lambda pc: b(pc, 0xfffffff00672e9e0),
            "DENY": lambda pc: b(pc, 0xfffffff00672eb24),
        }), "AES 0xbb8 fairplayd gate")
        k.patch(bb8_hook, 0x512ee108, b(bb8_hook, bb8_cave), "AES 0xbb8 gate hook")
    if 'gasgauge' not in skip:
        # 6. AppleHDQGasGauge entitlement
        k.patch(0xfffffff006c6ca58, 0x910067f4, b(0xfffffff006c6ca58, 0xfffffff006c6ca98), "GasGauge entitlement")
    if 'seatbelt' not in skip:
        # 7. Sandbox execve: count = amfi_copy_seatbelt_profiles(proc, &array, &is_platform_app) -> mov x0,#0
        #    ([sp,#184]/#196 were zeroed just before, so cleanup frees nothing; w19 = 0 = "no profile").
        #    is_platform_app stays 0, so the no-container path needs PE_i_can_has_debugger (0x...ec90) --
        #    unchanged from before: iOS 6 binaries never carry platform-application.
        k.patch(0xfffffff006c5e6c0, bl(0xfffffff006c5e6c0, 0xfffffff006c5e6c0 + 23656), 0xd2800000,
                "Sandbox execve seatbelt-profiles -> none")
    if 'mapexec' not in skip:
        # 9. platform_sandbox op_table[13] -> node 0xf9 (allow); the upper half is op 14, unchanged
        k.patch(0xfffffff006301fe4, 0x00ed00ee, 0x00ed00f9, "System Policy file-map-executable -> allow")

    if 'memstat' not in skip:
        # 8. SYS_memorystatus_control (syscall 440, 0xfffffff0073b0174):
        # - cmd=2 (SET_PRIORITY_PROPERTIES): iOS 6 passes 12B {i32 prio, u64 user_data@+4} with
        memstat_cave = 0xfffffff0074fb800   # __TEXT_EXEC free zeros (clear of mmap_misphase 0x...b780..b7f4)
        k.cave(memstat_cave, asm(memstat_cave, """
            cmp  x20, #16
            b.ne 1f
            .inst NATIVE16
        1:
            cmp  x20, #12
            b.eq 2f
            .inst EXIT
        2:
            add  x1, sp, #32
            mov  w2, #12
            .inst COPYIN
            mov  x21, x0
            cbz  w21, 3f
            .inst EXIT
        3:
            ldr  w8, [sp, #32]
            ldr  w9, [sp, #36]
            ldr  w10, [sp, #40]
            str  wzr, [sp, #36]
            str  w9, [sp, #40]
            str  w10, [sp, #44]
            mov  w9, #0
            cmp  w8, #100
            mov  w10, #2
            csel w9, w10, w9, le
            cmp  w8, #50
            mov  w10, #3
            csel w9, w10, w9, le
            cmp  w8, #10
            mov  w10, #4
            csel w9, w10, w9, le
            cmp  w8, #1
            mov  w10, #9
            csel w9, w10, w9, le
            cmp  w8, #0
            mov  w10, #10
            csel w9, w10, w9, le
            cmn  w8, #25
            mov  w10, #12
            csel w9, w10, w9, le
            cmn  w8, #100
            mov  w10, #16
            csel w9, w10, w9, le
            cmn  w8, #200
            mov  w10, #19
            csel w9, w10, w9, le
            str  w9, [sp, #32]
            .inst CONT
        """, {
            "NATIVE16": lambda pc: b(pc, 0xfffffff0073b03b8),
            "EXIT":     lambda pc: b(pc, 0xfffffff0073b0ddc),
            "COPYIN":   lambda pc: bl(pc, 0xfffffff007182af0),
            "CONT":     lambda pc: b(pc, 0xfffffff0073b03cc),
        }), "memorystatus_control cmd=2 12B+Rev1->16B+Rev2 cave")
        k.patch(0xfffffff0073b03b0, 0xf100429f, b(0xfffffff0073b03b0, memstat_cave), "memstat cmd=2 hook")
        k.patch(0xfffffff0073b0380, 0x321d07e9, 0x52800289, "memstat cmd=1 stride 0x18->0x14")
        k.patch(0xfffffff0073b098c, 0xb900154e, 0xb900114e, "memstat cmd=1 state off +0x14->+0x10")
        k.patch(0xfffffff0073b0990, 0x9100614a, 0x9100514a, "memstat cmd=1 ptr step +0x18->+0x14")
        k.patch(0xfffffff0073b0994, 0x91006318, 0x91005318, "memstat cmd=1 byte step +0x18->+0x14")
    if 'stacksnap' not in skip:
        # iOS 6 ReportCrash calls syscall 365 (stack_snapshot, gone in iOS 10): nosys sends SIGSYS and kills
        # it (stackshot -308 in assistantd/backboardd); _enosys just returns ENOSYS, which ReportCrash handles.
        k.patch(0xfffffff007068830, 0x073bbb88, 0x073bbb68, "sysent[365] nosys -> enosys")
    if 'aks_sel22' in enable:
        # OPT-IN (aks_sel22): upgrade P27_CAVE (0xfffffff006e52b00) to return 0 for AppleKeyStore sel 22
        # (keybagd unregister_backup_bag / MKBKeyBagRegisterOTABackup). Off by default pending user review.
        upgrade_p27_aks_sel22(k)
    if 'aks_wrap' in enable:
        # OPT-IN (aks_wrap): AppleKeyStore sel 10 (KeyWrap) and sel 11 (KeyUnwrap) for securityd ks_crypt.
        # Chains before P27_CAVE (0xfffffff006e52b00); wraps inLen bytes -> inLen+8 (XOR 0x5a + 8B tag),
        # unwraps inLen bytes -> inLen-8. Off by default (development keychain without SEP keybag).
        aks_wrap_cave = 0xfffffff006e53380
        k.cave(aks_wrap_cave, asm(aks_wrap_cave, """
            cmp  w1, #10
            b.eq do_wrap
            cmp  w1, #11
            b.eq do_unwrap
            .inst P27
        do_wrap:
            ldr  w8, [x2, #0x38]
            ldr  x9, [x2, #0x30]
            ldr  w10, [x2, #0x60]
            ldr  x11, [x2, #0x58]
            cbz  x9, bad
            cbz  x11, bad
            add  w12, w8, #8
            cmp  w10, w12
            b.lo bad
            mov  w13, #0
        1:
            cmp  w13, w8
            b.hs 2f
            ldrb w14, [x9, x13]
            mvn  w14, w14
            strb w14, [x11, x13]
            add  w13, w13, #1
            b    1b
        2:
            movz x14, #0x6b53
            movk x14, #0x7565, lsl #16
            movk x14, #0x5257, lsl #32
            movk x14, #0x5041, lsl #48
            str  x14, [x11, x13]
            str  w12, [x2, #0x60]
            mov  w0, #0
            ret
        do_unwrap:
            ldr  w8, [x2, #0x38]
            ldr  x9, [x2, #0x30]
            ldr  w10, [x2, #0x60]
            ldr  x11, [x2, #0x58]
            cbz  x9, bad
            cbz  x11, bad
            cmp  w8, #8
            b.lo bad
            sub  w12, w8, #8
            cmp  w10, w12
            b.lo bad
            mov  w13, #0
        3:
            cmp  w13, w12
            b.hs 4f
            ldrb w14, [x9, x13]
            mvn  w14, w14
            strb w14, [x11, x13]
            add  w13, w13, #1
            b    3b
        4:
            str  w12, [x2, #0x60]
            mov  w0, #0
            ret
        bad:
            mov  w0, #0x2c2
            movk w0, #0xe000, lsl #16
            ret
        """, {"P27": lambda pc: b(pc, 0xfffffff006e52b00)}), "AppleKeyStore sel 10/11 KeyWrap/KeyUnwrap cave")
        # Hook 0xfffffff006b03fac (already b 0xfffffff006e52b00 on p27.raw, or 0x52805840 on raw)
        o_aks = k.fo(0xfffffff006b03fac)
        cur_aks = struct.unpack_from("<I", k.b, o_aks)[0]
        if cur_aks not in (0x52805840, b(0xfffffff006b03fac, 0xfffffff006e52b00), b(0xfffffff006b03fac, aks_wrap_cave)):
            raise RuntimeError(f"[AKS wrap hook] unexpected word {cur_aks:#010x}")
        struct.pack_into("<I", k.b, o_aks, b(0xfffffff006b03fac, aks_wrap_cave))
    if 'iosurf_sendright' not in skip:
        # Round 9 (Cydia black screen + SpringBoard CoreAnimation serialization error):
        # IOSurfaceSendRight::sMethods[0].count1 (legacy IOExternalMethod @ 0xfffffff006e8d940+0x28)
        # still enforced exact outputStructSize 0x3c8 while iOS 6 _IOSurfaceClientLookupFromMachPort
        # passes 0x548. Patch low 32 bits 0x3c8 -> 0xffffffff (kIOUCVariableStructureSize).
        k.patch(0xfffffff006e8d968, 0x000003c8, 0xffffffff, "IOSurfaceSendRight::sMethods[0].count1 -> var")
    if 'iosurf_planes' not in skip:
        # Round 9: Multi-plane YUV IOSurfaceClient::get_info (0xfffffff0064d264c):
        # iOS 6 planes[32] has stride 0x28 (uint64 plane_shared_ro @+0, 28B plane info @+8, u32 pad @+0x24)
        # vs iOS 10 stride 0x1c. Emit iOS 6 0x28-byte entries directly from kernel IOSurface::planes (0x50).
        iosurf_cave = 0xfffffff006e53300
        k.cave(iosurf_cave, asm(iosurf_cave, """
            ldr  x9, [x9, #200]
            ldr  x12, [x1, #8]
            add  x10, x1, #0x48
        1:
            str  x12, [x10, #0x00]
            ldp  x11, x13, [x9, #0]
            stp  x11, x13, [x10, #8]
            ldp  w11, w13, [x9, #16]
            stp  w11, w13, [x10, #24]
            ldr  w11, [x9, #24]
            str  w11, [x10, #32]
            str  wzr, [x10, #36]
            add  x9, x9, #0x50
            add  x10, x10, #0x28
            subs w8, w8, #1
            b.ne 1b
            ret
        """), "IOSurfaceClient::get_info iOS 6 0x28-stride planes cave")
        k.patch(0xfffffff0064d264c, 0xf9406529, b(0xfffffff0064d264c, iosurf_cave), "IOSurfaceClient::get_info planes hook")
    if 'wlan_scanreq' not in skip:
        # Round 9: Apple80211 SET IOC 10 (SCAN_REQ) multi-SSID repack (stride 0x34 -> 0x38):
        # iOS 6 wifid packs ssids[16] at +0x654 with stride 0x34 (total 0x994 B); iOS 10 reads stride 0x38 (0x9d4 B).
        scanreq_cave = 0xfffffff006e53080
        k.cave(scanreq_cave, asm(scanreq_cave, """
            cbnz w21, fail
            mov  w8, #0x994
            cmp  w23, w8
            b.ne back
            ldr  w8, [x19, #0x650]
            cbz  w8, back
            cmp  w8, #16
            mov  w9, #16
            csel w8, w9, w8, hi
            sub  w8, w8, #1
        1:
            cbz  w8, 3f
            mov  w9, #0x34
            madd x10, x8, x9, x19
            add  x10, x10, #0x654
            mov  w9, #0x38
            madd x11, x8, x9, x19
            add  x11, x11, #0x654
            str  wzr, [x11, #0x34]
            mov  w12, #0x30
        2:
            ldr  w13, [x10, x12]
            str  w13, [x11, x12]
            subs w12, w12, #4
            b.pl 2b
            sub  w8, w8, #1
            b    1b
        3:
            str  wzr, [x19, #0x688]
        back:
            .inst BACK
        fail:
            .inst FAIL
        """, {
            "BACK": lambda pc: b(pc, 0xfffffff0067eaa30),
            "FAIL": lambda pc: b(pc, 0xfffffff0067eaa84),
        }), "Apple80211 SET IOC 10 multi-SSID 0x34->0x38 cave")
        k.patch(0xfffffff0067eaa2c, 0x350002d5, b(0xfffffff0067eaa2c, scanreq_cave), "SET IOC 10 multi-SSID hook")
    if 'fat32' not in skip:
        # Round 9: exec_fat_imgact (0xfffffff0073897ec..f0) loads hardware cpu_type (CPU_TYPE_ARM64 = 0x0100000c)
        # with req_mask=0xff000000, so fat [armv6/v7, arm64] Cydia binaries/maintainer scripts (e.g. mobilesubstrate
        # extrainst_) get graded as arm64 and SIGKILLed. Force affinity=CPU_TYPE_ARM (0xc) and req_mask=0
        # so every fat Mach-O runs its 32-bit arm slice cleanly (single-arch arm64 binaries bypass exec_fat_imgact).
        k.patch(0xfffffff0073897ec, 0xb9409102, 0x52800182, "exec_fat_imgact affinity=CPU_TYPE_ARM")
        k.patch(0xfffffff0073897f0, 0x32081fe3, 0x52800003, "exec_fat_imgact req_mask=0 (exact match)")
    if 'aop' not in skip:
        # Round 10 (AOP / M9 motion coprocessor bring-up: accel, gyro, compass):
        # 1. AppleSPUFirmwareService::start (0xfffffff006a9bd9c): set _loadMode ([x19, #0xc0]) = 1
        k.patch(0xfffffff006a9bd9c, 0x321f03e8, 0x52800028, "AppleSPUFirmwareService::start _loadMode=1 (userland)")
        # 2. RTBuddyFirmwareLoader::serviceMatched (0xfffffff006a8e338): skip blocking FUD wait
        k.patch(0xfffffff006a8e338, 0xb5000248, 0x14000012, "RTBuddyFirmwareLoader::serviceMatched skip FUD wait")
        # 2. RTBuddyImage4::decode (0xfffffff006a87004..0x6a87028): retain & return OSData *x0 directly so
        #    RTBuddyLoaderUserClient Selector 1 (loadImage4Bundle) accepts the unencrypted OSSerialize bundle
        #    extracted from Firmware/aopfw.im4p (offset 0x19). (0x6a87004/0x6a87008 already save x19/x20/x29/x30.)
        k.patch(0xfffffff006a8700c, 0x910043fd, 0xaa0003f3, "RTBuddyImage4::decode mov x19, x0")
        k.patch(0xfffffff006a87010, 0xd10083ff, 0xf9400008, "RTBuddyImage4::decode ldr x8, [x0]")
        k.patch(0xfffffff006a87014, 0xa900ffe0, 0xf9401108, "RTBuddyImage4::decode ldr x8, [x8, #0x20] (retain)")
        k.patch(0xfffffff006a87018, 0xb9001be1, 0xd63f0100, "RTBuddyImage4::decode blr x8")
        k.patch(0xfffffff006a8701c, 0x90000000, 0xaa1303e0, "RTBuddyImage4::decode mov x0, x19")
        k.patch(0xfffffff006a87020, 0x9101a000, 0xa9417bfd, "RTBuddyImage4::decode ldp x29, x30, [sp, #0x10]")
        k.patch(0xfffffff006a87024, 0x910023e1, 0xa8c24ff4, "RTBuddyImage4::decode ldp x20, x19, [sp], #0x20")
        k.patch(0xfffffff006a87028, 0x94004e19, 0xd65f03c0, "RTBuddyImage4::decode ret")
    if 'hw_jpeg' in enable:
        # OPT-IN (hw_jpeg): iOS 6 JPEGH1.videodecoder (_H1JPEGVideoDecoder_DecodeFrame) passes the exact same
        # 0x58-byte AppleJPEGDriverIOStruct on sel 1 (startDecoder) as iOS 10, but leaves decodeWidth (+0x4c)
        jpeg_cave = 0xfffffff006e53900   # free zeros; gamma owns 0x6e53700..868, accel 0x6e53a00
        k.cave(jpeg_cave, asm(jpeg_cave, """
            ldp  w10, w11, [x19, #0x4c]
            orr  w11, w10, w11
            cbnz w11, 1f
            ldp  w10, w11, [x19, #0x14]
            stp  w10, w11, [x19, #0x4c]
        1:
            .inst BACK
        """, {"BACK": lambda pc: b(pc, 0xfffffff006673ef4)}), "AppleJPEGDriver::startDecoder iOS 6 decodeWidth/Height default cave")
        k.patch(0xfffffff006673ef0, 0xb9404e6a, b(0xfffffff006673ef0, jpeg_cave), "AppleJPEGDriver::startDecoder decodeWidth hook")
    if 'iosurf_accel' in enable:
        # OPT-IN (iosurf_accel): IOSurfaceAcceleratorClient::user_transform_surface (sel 4, 0xfffffff0064e59a4).
        # iOS 6 IOSurfaceAcceleratorTransformSurface (0x34fe6e19) passes a 0x68-byte struct while iOS 10.2.1
        accel_cave = 0xfffffff006e53a00
        k.patch(0xfffffff006e90ce8, 0x000000c8, 0xffffffff, "IOSurfaceAccelerator sMethods[4].count0 -> var")
        k.cave(accel_cave, asm(accel_cave, """
            cmp  x19, #0xc8
            b.ne 1f
            .inst NATIVE
        1:
            cmp  x19, #0x68
            b.eq 2f
            .inst BAD
        2:
            sub  sp, sp, #0xd0
            mov  x8, sp
            mov  w9, #26
        3:
            str  xzr, [x8], #8
            subs w9, w9, #1
            b.ne 3b
            ldr  x8, [x20, #0x18]
            str  x8, [sp, #0x00]
            ldp  x8, x9, [x20, #0x00]
            stp  x8, x9, [sp, #0x08]
            ldr  x8, [x20, #0x10]
            str  x8, [sp, #0x18]
            ldr  w8, [x20, #0x2c]
            ubfx x8, x8, #1, #8
            ldr  w9, [x20, #0x50]
            cbz  w9, 4f
            orr  x8, x8, #0x800
        4:
            str  x8, [sp, #0x20]
            ldp  w8, w9, [x20, #0x30]
            lsl  x8, x8, #16
            lsl  x9, x9, #16
            stp  x8, x9, [sp, #0x28]
            ldp  w8, w9, [x20, #0x38]
            lsl  x8, x8, #16
            lsl  x9, x9, #16
            stp  x8, x9, [sp, #0x38]
            ldp  x8, x9, [x20, #0x40]
            stp  x8, x9, [sp, #0x58]
            mov  x0, x21
            mov  x1, sp
            .inst CALL
            .inst RET
        """, {
            "NATIVE": lambda pc: b(pc, 0xfffffff0064e59ec),
            "BAD":    lambda pc: b(pc, 0xfffffff0064e5a08),
            "CALL":   lambda pc: bl(pc, 0xfffffff0064e6188),
            "RET":    lambda pc: b(pc, 0xfffffff0064e5a30),
        }), "IOSurfaceAcceleratorClient::user_transform_surface 0x68->0xc8 cave")
        k.patch(0xfffffff0064e59e4, 0xf103227f, b(0xfffffff0064e59e4, accel_cave), "IOSurfaceAccelerator user_transform_surface hook")
    if 'iomfb_gamma' in enable:
        # OPT-IN (iomfb_gamma): IOMobileFramebufferUserClient sel=17 (SetGammaTable) & sel=27 (GetGammaTable)
        # 256<->257 (0xc00<->0xc0c) RGB uint32 gamma-table repack for iOS 6 clients (e.g. f.lux).
        # Relocated from 0x6e53000..0x6e53168 (which collided with wlan_structs/wlan_scanreq/CURRENT_NETWORK)
        # into free __PLK_TEXT_EXEC zeros at 0xfffffff006e53700..0xfffffff006e53868 (clear of aes_bb8 @ 0x6e53600..0x6e536d4).
        gamma_set_cave, gamma_get_cave = 0xfffffff006e53700, 0xfffffff006e537c0
        k.cave(gamma_set_cave, asm(gamma_set_cave, """
            ldr  w8, [x2, #0x38]
            cmp  w8, #0xc0c
            b.ne 1f
            .inst NATIVE
        1:
            cmp  w8, #0xc00
            b.eq 2f
            .inst BADARG
        2:
            stp  x29, x30, [sp, #-16]!
            mov  x29, sp
            sub  sp, sp, #0xc10
            ldr  x9, [x2, #0x30]
            mov  x1, sp
            mov  x10, #0
        3:
            ldr  w11, [x9, x10]
            str  w11, [x1, x10]
            add  x12, x9, #0x400
            ldr  w11, [x12, x10]
            add  x13, x1, #0x404
            str  w11, [x13, x10]
            add  x12, x9, #0x800
            ldr  w11, [x12, x10]
            add  x13, x1, #0x808
            str  w11, [x13, x10]
            add  x10, x10, #4
            cmp  x10, #0x400
            b.ne 3b
            ldr  w11, [x9, #0x3fc]
            str  w11, [x1, #0x400]
            ldr  w11, [x9, #0x7fc]
            str  w11, [x1, #0x804]
            ldr  w11, [x9, #0xbfc]
            str  w11, [x1, #0xc08]
            ldr  x0, [x0, #0xd8]
            ldr  x8, [x0]
            ldr  x8, [x8, #0x620]
            blr  x8
            mov  sp, x29
            ldp  x29, x30, [sp], #16
            ret
        """, {
            "NATIVE": lambda pc: b(pc, 0xfffffff006534da8),
            "BADARG": lambda pc: b(pc, 0xfffffff006534dbc),
        }), "IOMFB sel=17 SetGammaTable 256->257 cave")
        k.cave(gamma_get_cave, asm(gamma_get_cave, """
            ldr  w8, [x2, #0x60]
            cmp  w8, #0xc0c
            b.ne 1f
            ldr  x1, [x2, #0x58]
            .inst NATIVE
        1:
            cmp  w8, #0xc00
            b.eq 2f
            mov  w0, #0xe0000000
            movk w0, #0x2c2
            ret
        2:
            stp  x19, x20, [sp, #-32]!
            stp  x29, x30, [sp, #16]
            add  x29, sp, #16
            sub  sp, sp, #0xc10
            mov  x19, x2
            ldr  x0, [x0, #0xd8]
            ldr  x8, [x0]
            ldr  x8, [x8, #0x618]
            mov  x1, sp
            blr  x8
            cbnz w0, 4f
            mov  x9, sp
            ldr  x1, [x19, #0x58]
            mov  x10, #0
        3:
            ldr  w11, [x9, x10]
            str  w11, [x1, x10]
            add  x12, x9, #0x404
            ldr  w11, [x12, x10]
            add  x13, x1, #0x400
            str  w11, [x13, x10]
            add  x12, x9, #0x808
            ldr  w11, [x12, x10]
            add  x13, x1, #0x800
            str  w11, [x13, x10]
            add  x10, x10, #4
            cmp  x10, #0x400
            b.ne 3b
            mov  w0, #0
        4:
            sub  sp, x29, #16
            ldp  x29, x30, [sp, #16]
            ldp  x19, x20, [sp], #32
            ret
        """, {
            "NATIVE": lambda pc: b(pc, 0xfffffff006534ee0),
        }), "IOMFB sel=27 GetGammaTable 257->256 cave")
        k.patch(0xfffffff006ea87ac, 0x00000c0c, 0xffffffff, "IOMFB sel=17 structIn -> var")
        k.patch(0xfffffff006534d9c, 0xb9403848, b(0xfffffff006534d9c, gamma_set_cave), "IOMFB sel=17 SetGammaTable hook")
        k.patch(0xfffffff006ea88a4, 0x00000c0c, 0xffffffff, "IOMFB sel=27 structOut -> var")
        k.patch(0xfffffff006534edc, 0xf9402c41, b(0xfffffff006534edc, gamma_get_cave), "IOMFB sel=27 GetGammaTable hook")


WLAN_IOCTL = 0xfffffff0067f8008   # Apple80211 ioctl dispatcher (x2 = cmd, x4 = kernel copy of the request)
WLAN_CAVE = 0xfffffff006e52f00


def apply_wlan32(k):
    # 8. Apple80211 ioctls from iOS 6 (32-bit wifid). iOS 6's struct apple80211req is 32 bytes
    # {ifname[16], type, val, len, u32 data@28} -> SIOCSA80211 0x802069c8 / SIOCGA80211 0xc02069c9.
    k.cave(WLAN_CAVE, asm(WLAN_CAVE, """
        mov  w9, #0x69c8
        movk w9, #0x8020, lsl #16
        cmp  x2, x9
        b.eq 1f
        mov  w9, #0x69c9
        movk w9, #0xc020, lsl #16
        cmp  x2, x9
        b.ne 2f
    1:
        str  wzr, [x4, #32]
        add  x2, x2, #0x40, lsl #12
    2:
        stp  x24, x23, [sp, #-64]!
        .inst BACK
    """, {"BACK": lambda pc: b(pc, WLAN_IOCTL + 4)}), "Apple80211 32-bit ioctl cave")
    k.patch(WLAN_IOCTL, 0xa9bc5ff8, b(WLAN_IOCTL, WLAN_CAVE), "Apple80211 ioctl dispatcher hook")
    # 9. Apple80211 ioctl privilege helper (callers 0x...fbbc0, 0x...808010): allowed iff the caller
    #    has the com.apple.wlan.authentication entitlement or is pid 0, else EACCES -> wifid "Unable to
    #    set power state(13)". iOS 6 wifid has no entitlements -> always allow.
    k.patch(0xfffffff0067ff528, 0xa9be4ff4, 0x52800020, "Apple80211 entitlement check: mov w0,#1")
    k.patch(0xfffffff0067ff52c, 0xa9017bfd, 0xd65f03c0, "Apple80211 entitlement check: ret")
    apply_wlan_structs(k)


def apply_wlan_structs(k):
    # 10. Apple80211 per-request structs that grew between iOS 6 and iOS 10.
    #     Scratch regs are callee-saved ones the handler saves but never uses (x27 / x24).
    cave = 0xfffffff006e52f40     # free zeros after the wlan32 cave, still __PLK_TEXT_EXEC
    def put(code, ext, label):
        nonlocal cave
        code = re.sub(r"(?m)^(\s*\d+:)[ \t]+", r"\1\n", code)   # asm() wants labels on their own line
        words = asm(cave, code, {kk: (lambda t: lambda pc: b(pc, t))(v) for kk, v in ext.items()})
        at = cave
        k.cave(at, words, label)
        cave += 4 * len(words)
        cave = (cave + 15) & ~15
        return at

    # SCAN_RESULT (GET 11), 32-bit path. iOS 6 struct is 0x8c: no 4-byte insertion at +0x10..+0x13,
    # so everything from iOS 10's +0x14 sits 4 bytes lower (rssi +0x14->+0x10, ie_len +0x86, ie_data +0x88).
    # User struct buffer: sp+0xa0.
    H = 0xfffffff0067e16a8
    c = put("""
        mov  w27, #0
        cmp  w8, #0x8c
        b.ne 1f
        mov  w27, #1
        .inst OK
    1:  cmp  w8, #0x90
        b.eq 2f
        .inst FAIL
    2:  .inst OK
    """, {"OK": H + 0x6c, "FAIL": H + 0x384}, "SCAN_RESULT len 0x8c|0x90")
    k.patch(H + 0x64, 0x7102411f, b(H + 0x64, c), "SCAN_RESULT len hook")            # cmp w8,#0x90
    c = put("""
        mov  w2, #0x90
        cbz  w27, 1f
        mov  w2, #0x8c
    1:  .inst BACK
    """, {"BACK": H + 0x234}, "SCAN_RESULT copyin len")
    k.patch(H + 0x230, 0x52801202, b(H + 0x230, c), "SCAN_RESULT copyin len hook")   # mov w2,#0x90
    c = put("""
        cbz  w27, 1f
        ldrh w9, [sp, #0x126]
        ldr  w10, [sp, #0x128]
        strh w9, [sp, #0x12a]
        str  w10, [sp, #0x12c]
    1:  ldr  w8, [sp, #8]
        .inst BACK
    """, {"BACK": H + 0x258}, "SCAN_RESULT user ie_len/ie_data -> iOS 10 offsets")
    k.patch(H + 0x254, 0xb9400be8, b(H + 0x254, c), "SCAN_RESULT post-copyin hook")  # ldr w8,[sp,#8]
    c = put("""
        mov  w2, #0x90
        cbz  w27, 2f
        add  x9, sp, #0xb0
        mov  x10, #31
    1:  ldr  w11, [x9, #4]
        str  w11, [x9], #4
        subs x10, x10, #1
        b.ne 1b
        mov  w2, #0x8c
    2:  .inst BACK
    """, {"BACK": H + 0x364}, "SCAN_RESULT repack to iOS 6 before copyout")
    k.patch(H + 0x360, 0x52801202, b(H + 0x360, c), "SCAN_RESULT copyout hook")      # mov w2,#0x90

    # ASSOCIATE (SET 20): iOS 6 struct is 0x1a0 with a 0x64-byte ad_key; iOS 10's key is 0x94, so
    # ad_rsn_ie_len/ad_rsn_ie/flags (+0x9c..+0x19f) move up 0x30. Kernel buffer: sp+0x18.
    H = 0xfffffff0067eacb4
    c = put("""
        cmp  w8, #0x1a0
        cset w27, eq
        cmp  w8, #0x1d0
        .inst BACK
    """, {"BACK": H + 0x98}, "ASSOCIATE remember iOS 6 size")
    k.patch(H + 0x94, 0x7107411f, b(H + 0x94, c), "ASSOCIATE len hook")               # cmp w8,#0x1d0
    c = put("""
        cbz  w22, 1f
        .inst FAIL
    1:  cbz  w27, 3f
        add  x9, sp, #0x1b4
        mov  x10, #65
    2:  ldr  w11, [x9]
        str  w11, [x9, #0x30]
        sub  x9, x9, #4
        subs x10, x10, #1
        b.ne 2b
        add  x9, sp, #0xb4
        stp  wzr, wzr, [x9]
        stp  wzr, wzr, [x9, #8]
        stp  wzr, wzr, [x9, #16]
        stp  wzr, wzr, [x9, #24]
        stp  wzr, wzr, [x9, #32]
        stp  wzr, wzr, [x9, #40]
    3:  .inst BACK
    """, {"FAIL": H + 0x2ec, "BACK": H + 0xd8}, "ASSOCIATE repack iOS 6 -> iOS 10")
    k.patch(H + 0xd4, 0x350010d6, b(H + 0xd4, c), "ASSOCIATE post-copyin hook")       # cbnz w22,fail

    # CIPHER_KEY (SET 3): iOS 6 key is 0x64 (same fields, no 0x30-byte tail); iOS 10 wants == 0x94.
    # Copy in what the caller gave into the zeroed 0x94 buffer.
    H = 0xfffffff0067ea2cc
    c = put("""
        mov  w24, w8
        cmp  w8, #0x94
        b.eq 1f
        cmp  w8, #0x64
        b.eq 1f
        .inst FAIL
    1:  .inst OK
    """, {"OK": H + 0x5c, "FAIL": H + 0xcc}, "CIPHER_KEY len 0x64|0x94")
    k.patch(H + 0x54, 0x7102511f, b(H + 0x54, c), "CIPHER_KEY len hook")              # cmp w8,#0x94
    k.patch(H + 0x78, 0x52801282, 0x2a1803e2, "CIPHER_KEY copyin len = mov w2,w24")   # mov w2,#0x94

    # SCAN_RESULT, end of the result list: iOS 10's scan manager returns 0xe0820446 ("Family Last Scan Result"),
    # which reached wifid raw as errno. iOS 6 wifid (0x5295a) stops cleanly only on errno 5 (EIO),
    # the same errno the kernel's own IO80211 error table pairs with that code.
    H = 0xfffffff0067e16a8
    c = put("""
        cbz  w21, 1f
        mov  w8, #0x446
        movk w8, #0xe082, lsl #16
        cmp  w21, w8
        b.ne 2f
        mov  w21, #5
    2:  .inst FAIL
    1:  .inst BACK
    """, {"BACK": H + 0x8c, "FAIL": H + 0x3a4}, "SCAN_RESULT last-result -> EIO")
    k.patch(H + 0x88, 0x350018f5, b(H + 0x88, c), "SCAN_RESULT fetch error hook")     # cbnz w21,fail

    # CURRENT_NETWORK / BSS_INFO (GET 103, 0xfffffff0067e52a4): iOS 10 only accepts 64-bit req_len=0x98,
    # returning EINVAL to 32-bit wifid's 0x8c (WiFiDeviceClientCopyCurrentNetwork -> NULL -> Preferences
    # "WiFi: Joined (null)" / "Failed to join", auto-join retry loop, and missing status-bar Wi-Fi icon).
    # Place caves at 0xfffffff006e53100 (clear of WLAN_SCANREQ @ 0x6e53080..0x6e530f0 and IOSURF_PLANES @ 0x6e53300).
    cave = 0xfffffff006e53100
    H = 0xfffffff0067e52a4
    c = put("""
        mov  w27, #0
        cmp  w8, #0x8c
        b.ne 1f
        mov  w27, #1
        .inst OK
    1:  cmp  w8, #0x98
        b.eq 2f
        .inst FAIL
    2:  .inst OK
    """, {"OK": H + 0x64, "FAIL": H + 0x1bc}, "CURRENT_NETWORK len 0x8c|0x98")
    k.patch(H + 0x5c, 0x7102611f, b(H + 0x5c, c), "CURRENT_NETWORK len hook")         # cmp w8,#0x98
    c = put("""
        mov  w2, #0x98
        cbz  w27, 1f
        mov  w2, #0x8c
    1:  .inst BACK
    """, {"BACK": H + 0xd0}, "CURRENT_NETWORK copyin len")
    k.patch(H + 0xcc, 0x52801302, b(H + 0xcc, c), "CURRENT_NETWORK copyin len hook")  # mov w2,#0x98
    c = put("""
        cbz  w27, 1f
        ldrh w9, [sp, #0x126]
        ldr  w10, [sp, #0x128]
        strh w9, [sp, #0x12a]
        str  x10, [sp, #0x130]
    1:  ldrh w8, [sp, #0x12a]
        .inst BACK
    """, {"BACK": H + 0xf4}, "CURRENT_NETWORK user ie_len/ie_data -> iOS 10 offsets")
    k.patch(H + 0xf0, 0x794257e8, b(H + 0xf0, c), "CURRENT_NETWORK post-copyin hook") # ldrh w8,[sp,#0x12a]
    c = put("""
        cbz  w27, 2f
        add  x9, sp, #0xb0
        mov  x10, #30
    1:  ldr  w11, [x9, #4]
        str  w11, [x9], #4
        subs x10, x10, #1
        b.ne 1b
        ldr  w11, [sp, #0x130]
        str  w11, [sp, #0x128]
    2:  mov  x2, x20
        .inst BACK
    """, {"BACK": H + 0x178}, "CURRENT_NETWORK repack iOS 10 -> iOS 6 before copyout")
    k.patch(H + 0x174, 0xaa1403e2, b(H + 0x174, c), "CURRENT_NETWORK copyout hook")   # mov x2,x20


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("input")
    ap.add_argument("output")
    ap.add_argument("--from", dest="frm", default="p27", choices=["p25", "p26", "p27"])
    ap.add_argument("--skip", default="", help="comma list of default groups to leave out: gtod,bsdthread,hid_ent,hid_fmt,aes,gasgauge,seatbelt,mapexec,memstat,stacksnap,iosurf_sendright,iosurf_planes,wlan_scanreq,fat32,aop,wlan32")
    ap.add_argument("--enable", default="", help="comma list of opt-in groups (off by default): aes_0x835,aes_bb8,aks_sel22,aks_wrap,iomfb_gamma,hw_jpeg,iosurf_accel")
    a = ap.parse_args()
    k = K(open(a.input, "rb").read())
    if a.frm == "p25":
        apply_p26(k)
    if a.frm in ("p25", "p26"):
        apply_p27(k)
    skip = set(filter(None, a.skip.split(',')))
    enable = set(filter(None, a.enable.split(',')))
    apply_p28(k, skip, enable)
    if 'wlan32' not in skip:
        apply_wlan32(k)
    open(a.output, "wb").write(k.b)
    print(f"wrote {a.output}")


if __name__ == "__main__":
    main()
