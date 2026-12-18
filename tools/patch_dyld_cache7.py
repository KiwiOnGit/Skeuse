#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later, see LICENSE.
"""iOS 7.1.2 dyld_shared_cache_armv7s compat patches for the iOS 10.2.1 arm64 kernel (the iOS 7 counterpart of
patch_dyld_cache_16k.py). Run patch_dyld_cache7_16k.py first (mapping layout). All sites are VAs and every one asserts the
expected stock bytes, so a re-run is idempotent and a wrong cache is refused.  usage: patch_dyld_cache7.py <cache>"""
import struct, sys

path = sys.argv[1]
f = open(path, "r+b")
h = f.read(0x1000)
mo, mc, io, ic = struct.unpack_from("<IIII", h, 0x10)
maps = [struct.unpack_from("<QQQII", h, mo + 32 * i) for i in range(mc)]


def off(va):
    for a, s, fo, _, _ in maps:
        if a <= va < a + s:
            return va - a + fo
    raise KeyError(hex(va))


def rd(va, n):
    f.seek(off(va)); return f.read(n)


def wr(va, b):
    f.seek(off(va)); f.write(b)


def site(va, old, new, desc):
    old, new = bytes.fromhex(old), bytes.fromhex(new)
    cur = rd(va, len(old))
    if cur == old:
        wr(va, new); print(f"applied  {desc} @0x{va:08x}")
    elif cur == new:
        print(f"already  {desc} @0x{va:08x}")
    else:
        raise SystemExit(f"{desc} @0x{va:08x}: unexpected bytes {cur.hex()}")


# ---- tiny Thumb-2 helpers -------------------------------------------------------------------------------------------
def b_w(src, dst, link=False):
    o = dst - (src + 4)
    assert -(1 << 24) <= o < (1 << 24) and o % 2 == 0
    s = (o >> 24) & 1; i1 = (o >> 23) & 1; i2 = (o >> 22) & 1
    j1 = (~(i1 ^ s)) & 1; j2 = (~(i2 ^ s)) & 1
    hw1 = 0xF000 | (s << 10) | ((o >> 12) & 0x3FF)
    hw2 = (0xD000 if link else 0x9000) | (j1 << 13) | (j2 << 11) | ((o >> 1) & 0x7FF)
    return struct.pack("<HH", hw1, hw2)


def movw_movt(rd_, val):
    def enc(op, v):
        imm4, i, imm3, imm8 = (v >> 12) & 0xF, (v >> 11) & 1, (v >> 8) & 7, v & 0xFF
        return struct.pack("<HH", op | (i << 10) | imm4, (imm3 << 12) | (rd_ << 8) | imm8)
    return enc(0xF240, val & 0xFFFF) + enc(0xF2C0, val >> 16)


class Asm:
    """Straight-line Thumb-2 with forward/backward short branches to labels; wide ops given as raw bytes."""
    def __init__(self, base): self.base, self.items, self.labels = base, [], {}
    def raw(self, hexs): self.items.append(("raw", bytes.fromhex(hexs)))
    def label(self, n): self.items.append(("label", n))
    def br(self, kind, n): self.items.append(("br", kind, n))      # kind: b, beq, blo, bhs, cbz<reg>
    def wide(self, kind, dst): self.items.append(("wide", kind, dst))   # b.w / bl to absolute VA
    def build(self):
        pos, lab = self.base, {}
        for it in self.items:
            if it[0] == "label": lab[it[1]] = pos
            else: pos += {"raw": lambda: len(it[1]), "br": lambda: 2, "wide": lambda: 4}[it[0]]()
        out, pos = b"", self.base
        for it in self.items:
            if it[0] == "raw": out += it[1]; pos += len(it[1])
            elif it[0] == "wide": out += b_w(pos, it[2], it[1] == "bl"); pos += 4
            elif it[0] == "br":
                k, t = it[1], lab[it[2]]
                if k.startswith("cbz"):
                    d = (t - (pos + 4)) // 2; assert 0 <= d < 64
                    out += struct.pack("<H", 0xB100 | ((d >> 5) << 9) | ((d & 31) << 3) | int(k[3:]))
                else:
                    d = (t - (pos + 4)) // 2
                    if k == "b": assert -1024 <= d < 1024; out += struct.pack("<H", 0xE000 | (d & 0x7FF))
                    else:
                        cc = {"beq": 0, "bhs": 2, "blo": 3}[k]; assert -128 <= d < 128
                        out += struct.pack("<H", 0xD000 | (cc << 8) | (d & 0xFF))
                pos += 2
        return out


# ---- images / header-padding caves -------------------------------------------------------------------------------
f.seek(io)
tbl = f.read(32 * ic)
images = [struct.unpack_from("<Q", tbl, 32 * i)[0] for i in range(ic)]


def image_of(va):
    return max(a for a in images if a <= va)


_cave_next = {}


def cave_alloc(near_va, size):
    """Allocate zero header padding of the image containing near_va (after its load commands, before __text)."""
    base = image_of(near_va)
    if base not in _cave_next:
        hdr = rd(base, 28)
        ncmds, szcmds = struct.unpack_from("<II", hdr, 16)
        cmds = rd(base + 28, szcmds)
        first, p = None, 0
        for _ in range(ncmds):
            cmd, cs = struct.unpack_from("<II", cmds, p)
            if cmd == 1:
                nsects = struct.unpack_from("<I", cmds, p + 48)[0]
                for k in range(nsects):
                    sa = struct.unpack_from("<I", cmds, p + 56 + 68 * k + 32)[0]
                    first = sa if first is None else min(first, sa)
            p += cs
        lo = (base + 28 + szcmds + 3) & ~3
        assert first and first - lo >= 16 and not any(rd(lo, first - lo)), "no header padding cave"
        _cave_next[base] = [lo, first]
    c = _cave_next[base]
    va = c[0]
    if va + size > c[1]:
        raise SystemExit("header padding cave full")
    c[0] = (va + size + 3) & ~3
    return va


def install(hook_va, hook_old_hex, near, builder, desc):
    """Write cave code (builder(cave_va)->bytes) and a b.w hook; idempotent via the hook bytes."""
    cur = rd(hook_va, len(bytes.fromhex(hook_old_hex)))
    if cur != bytes.fromhex(hook_old_hex):
        if cur[:4] and cur[1] & 0xF8 == 0xF0 and (cur[3] & 0xD0) == 0x90:
            print(f"already  {desc} @0x{hook_va:08x}"); return
        raise SystemExit(f"{desc} @0x{hook_va:08x}: unexpected bytes {cur.hex()}")
    code = builder(hook_va)
    cva = cave_alloc(near, len(code))
    code = builder(cva)
    wr(cva, code)
    n = len(bytes.fromhex(hook_old_hex))
    wr(hook_va, b_w(hook_va, cva) + b"\x00\xbf" * ((n - 4) // 2))
    print(f"applied  {desc} @0x{hook_va:08x} -> cave 0x{cva:08x} ({len(code)} B)")


# ======================================================================================================================
# libsystem_sandbox: sandbox_init* / sandbox_check -> return 0 (the iOS 7 profile blobs are rejected by the iOS 10 kext)
RET0 = "00207047"
site(0x3826e088, "80b56f46", RET0, "sandbox_init")
site(0x3826dd94, "f0b503af", RET0, "sandbox_init_with_parameters")
site(0x3826e878, "f0b503af", RET0, "sandbox_init_with_extensions")
site(0x3826e09c, "81b090b5", RET0, "sandbox_check")

# libsystem_kernel ___gettimeofday: iOS 10 returns via the buffer, drop the stale stm r3,{r0,r1}
site(0x38201598, "030083e8", "0000a0e1", "___gettimeofday stm -> nop")

# libmacho _NXGetLocalArchInfo: report armv7s (host_info on the iOS 10 kernel says arm64). NXArchInfo armv7s @0x3a1473a4
S = 0x38154924
site(S, "b0b502af8db00c20009003f0", (movw_movt(0, (0x3a1473a4 - (S + 12)) & 0xFFFFFFFF) + bytes.fromhex("78447047")).hex(),
     "_NXGetLocalArchInfo -> armv7s")

# IOKit: always use the OOL MIG variants (the inline <512 B XML ones return kIOReturnUnsupported on iOS 10)
for va, old, new, d in [(0x2e19dfc8, "05d1", "05e0", "IOServiceGetMatchingService"),
                        (0x2e19e080, "05d1", "05e0", "IOServiceGetMatchingServices"),
                        (0x2e19e114, "05d1", "05e0", "IOServiceMatchPropertyTable"),
                        (0x2e19e1aa, "0cd1", "0ce0", "IOServiceAddNotification"),
                        (0x2e19e28a, "0bd1", "0be0", "IOServiceAddMatchingNotification")]:
    site(va, old, new, "IOKit OOL " + d)

# IOSurface -> IOSurfaceRootUserClient selectors that iOS 10 renumbered (same table as iOS 6.1.4; offsets are the iOS 7 sites)
for va, old, new, d in [(0x32781924, 4, 2, "LockPlane"), (0x32781776, 6, 4, "Lookup"), (0x32781e52, 0xb, 9, "SetValue"),
                        (0x32782112, 0xc, 0xa, "CopyValue#1"), (0x3278231c, 0xc, 0xa, "CopyValue#2"),
                        (0x32782402, 0xc, 0xa, "CopyAllValues"), (0x327826d2, 0xd, 0xb, "RemoveValue"),
                        (0x32782964, 0x17, 0x14, "SetPurgeable"), (0x32782af6, 0x19, 0x16, "IsTiled")]:
    site(va, "%02x21" % old, "%02x21" % new, "IOSurface sel %d->%d %s" % (old, new, d))
# iOS 10 shared_ro keeps the seed at +4 (iOS 6/7 read +8)
site(0x32781a46, "8068", "4068", "IOSurfaceClientGetSeed shared_ro+8 -> +4")
site(0x32781b60, "8268", "4268", "IOSurfaceClientGetSeedOfPlane shared_ro+8 -> +4")


# libMobileGestalt: the board table is keyed by SHA-1 /product/product-id; the SE's two ids (N69AP, N69uAP) are unknown to 7.1.2,
# so MG would answer "unknown device". Give them the entries of an iPhone pair (capabilities come from the device tree).
site(0x37393a80, "c5db7c0802ca6f9def4cf4d699f78dde1cf41c66", "62374b79ab4ea32a2153b8702c4d05e76efe643e", "MobileGestalt board table: N69AP product-id")
site(0x37393aa4, "dcd1fcb1ee141995ffe4c593b7fdce9a30b5ab01", "bd44635a8f05ab73f759d0531caff9e88fbcbff4", "MobileGestalt board table: N69uAP product-id")


# IOMobileFramebufferGetVSyncRunLoopSource: IOConnectSetNotificationPort type 0 -> 5 (iOS 10 VSync)
site(0x3277aa1a, "0021", "0521", "IOMFB VSync notification type 0 -> 5")

# JavaScriptCore's own _getpagesize stub -> 0x4000 (iOS 10 gives 32-bit tasks 4K; guard pages must cover 16K)
site(0x2e6237b0, "04c09fe50cc08fe0", "0109a0e31eff2fe1", "JavaScriptCore _getpagesize -> 0x4000")

# CoreLocation & CoreMotion CLPlatformInfo::getSystemHardware: linear search of 20-byte board hashes, enum = index;
# the SE hash is absent -> "unknown hardware". Return kHardwareN41 (0x14), as the iOS 6 port does.
site(0x2d98846c, "f0b503af", "14207047", "CoreLocation getSystemHardware -> kHardwareN41")
site(0x2da825c0, "f0b503af", "14207047", "CoreMotion getSystemHardware -> kHardwareN41")

# libsystem_pthread _pthread_wqthread: iOS 10 pthread.kext passes QoS classes in flags&0xffff; libdispatch wants the legacy
# priority index (0 HIGH .. 3 BG). Translate (same mapping as the iOS 6 cave): <4 as is, >=0x19 ->0, 0x15 ->1, 0x11 ->2, else 3.
def wq_cave(base):
    a = Asm(base)
    a.raw("a9b2"); a.raw("0429"); a.br("blo", "done")            # uxth r1,r5 ; cmp r1,#4
    a.raw("1929"); a.br("bhs", "zero")
    a.raw("1529"); a.br("beq", "one")
    a.raw("1129"); a.br("beq", "two")
    a.raw("0321"); a.br("b", "done")
    a.label("zero"); a.raw("0021"); a.br("b", "done")
    a.label("one"); a.raw("0121"); a.br("b", "done")
    a.label("two"); a.raw("0221")
    a.label("done"); a.raw("c0f2ef10")                         # movt r0,#0x1ef (displaced)
    a.wide("b", 0x38267c04)
    return a.build()


install(0x38267bfe, "a9b2c0f2ef10", 0x38267bfe, wq_cave, "_pthread_wqthread QoS->priority")


# libdispatch _dispatch_worker_thread2: with pthread.kext the per-root-queue pending count can underflow/stick; zero it for all
# 8 root queues and drain every non-empty one (same idea as iOS 6). Table of root queues @0x3a1405b8, drain fn 0x3813c5a4.
def dq_cave(base):
    a = Asm(base)
    a.raw("70b4")                                              # push {r4-r6}
    a.raw(movw_movt(5, (0x3a1405b8 - (base + 2 + 8 + 4)) & 0xFFFFFFFF).hex()); a.raw("7d44")
    a.raw("00260024")                                          # movs r6,#0 ; movs r4,#0
    a.label("loop"); a.raw("55f82600"); a.br("cbz0", "next")   # ldr.w r0,[r5,r6,lsl#2] ; cbz r0
    a.raw("4169"); a.raw("0c60"); a.raw("bff35b8f")            # ldr r1,[r0,#0x14] ; str r4,[r1] ; dmb ish
    a.raw("426a"); a.br("cbz2", "next")                        # ldr r2,[r0,#0x24] (items head, as the drain fn) ; cbz r2
    a.wide("bl", 0x3813c5a4)
    a.label("next"); a.raw("0136082e"); a.br("blo", "loop")    # adds r6,#1 ; cmp r6,#8 ; blo
    a.raw("70bc"); a.wide("b", 0x3813c8dc)                     # pop {r4-r6} ; b pop {r7,pc}
    return a.build()


install(0x3813c8c8, "416951e8002f013a41e80023002bf8d1",
        0x3813c8c8, dq_cave, "_dispatch_worker_thread2 drain all root queues")

# AudioToolbox: mediaserverd-timeout path calls FigRPCTimeout_KillAndForceCrashReport with pid 0 -> kills the CALLER (SpringBoard).
site(0x2ce7393c, "9bf1faed", "00bf00bf", "AudioToolbox no self-kill on mediaserverd timeout")

# SystemConfiguration cellular_fallback_update_flags: skip the 2s dispatch_group_wait (cbnz -> b to the same target).
site(0x2fca3b22, "a0bb", "34e0", "SystemConfiguration skip 2s cellular_fallback_update_flags wait")

# Celestial: AppleH4CamIn / H4ISP.mediacapture / H4ISPCaptureDeviceCreate -> H6 (A9 camera stack names).
site(0x3122b74e, "34", "36", "Celestial AppleH4CamIn -> AppleH6CamIn")
site(0x3122b818, "34", "36", "Celestial H4ISP.mediacapture -> H6ISP.mediacapture")
site(0x3122b82b, "34", "36", "Celestial H4ISPCaptureDeviceCreate -> H6ISPCaptureDeviceCreate")

# libobjc imp_implementationWithBlock trampolines (stock: 4K RW data page + 4K RX remap of the template page, adjacent).
# 16K pages: allocate 48K, align to 16K, data at +off in the first 16K, code = remap of the whole aligned template block at
# +0x4000 (same page offset as the template: 0x37c5a000 -> +0x2000, 0x37c5b000 -> +0x3000). Template `sub ip,ip,#0x1000` -> 0x4000.
OBJC = 0x37c59960
CAVE1 = OBJC
CAVE2 = OBJC + 0x2c
cave1 = bytes.fromhex("0a9843f6ff7108446ff30d0000f580410991" "00f50052" "002c18bf" "00f54052" "0a92daf800004ff48042")
cave1 += b_w(CAVE1 + len(cave1), 0x37c5983e)
cave2 = bytes.fromhex("0a996ff30d014ff48042daf80000")
cave2 += b_w(CAVE2 + len(cave2), 0x37c59890)
assert len(cave1) <= 0x2c, len(cave1)
for va, old, new, desc in [
    (0x37c5960c, "00f58050", "00f58040", "libobjc imp_implementationWithBlock: code = data + 0x4000"),
    (0x37c596e8, "00f58054", "00f58044", "libobjc _pagePairAndIndexContainingIMP: code = data + 0x4000"),
    (0x37c5981c, "4ff40052", "4ff44042", "libobjc trampoline group: vm_allocate 0x2000 -> 0xc000"),
    (0x37c5984c, "6ff30b01", "6ff30d01", "libobjc trampoline group: normal template bfc #12 -> #14"),
    (0x37c5985a, "6ff30b01", "6ff30d01", "libobjc trampoline group: stret template bfc #12 -> #14"),
    (0x37c5987c, "4ff48052", "4ff48042", "libobjc trampoline group: vm_remap size 0x1000 -> 0x4000"),
    (0x37c59886, "0a994ff48052daf80000", b_w(0x37c59886, CAVE2).hex() + "00bf00bf00bf", "libobjc trampoline group: retry path -> cave"),
    (0x37c5982e, "0a984ff4805200f58051daf800000991", b_w(0x37c5982e, CAVE1).hex() + "00bf" * 6, "libobjc trampoline group: dealloc path -> cave"),
    (CAVE1, "c046" * 22, cave1.hex() + "c046" * ((0x2c - len(cave1)) // 2), "libobjc 16K trampoline cave 1"),
    (CAVE2, "c046" * 10, cave2.hex() + "c046" * ((0x14 - len(cave2)) // 2), "libobjc 16K trampoline cave 2"),
    (0x37c5a008, "acf5805c", "acf5804c", "libobjc template 0: sub ip,ip,#0x4000"),
    (0x37c5b008, "acf5805c", "acf5804c", "libobjc template 1: sub ip,ip,#0x4000"),
]:
    site(va, old, new, desc)

f.close()
print("done")
