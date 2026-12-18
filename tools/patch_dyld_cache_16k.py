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

"""Align iOS 6.1.4 dyld_shared_cache_armv7s mapping boundaries to 16KB
so iOS 10.2.1 ARM64 XNU's shared_region_map_and_slide_np accepts it natively
without moving any bytes inside the 244 MB cache.
"""
import os
import struct, sys

p = sys.argv[1]
with open(p, "r+b") as f:
    hdr = bytearray(f.read(0x58 + 3 * 32))
    magic, map_off, map_cnt = struct.unpack_from("<16sII", hdr, 0)
    assert magic.startswith(b"dyld_v1  armv7s"), f"Unexpected magic: {magic!r}"
    assert map_off == 0x58 and map_cnt == 3

    # Align codeSignatureOffset (0x28) to 16KB (0xe824000) and clear slideInfo (0x38, 0x40)
    # so dyld's 4th mapping is 16KB-aligned and fits inside [0x1a000000, 0x40000000)
    struct.pack_into("<QQQQ", hdr, 0x28, 0x0e824000, 0, 0, 0)

    # Align the 3 mappings to 16KB while preserving addr - foff == 0x30000000:
    # [0] __TEXT:     0x30000000 .. 0x393b0000 (r-x)
    data_prot = 7 if os.environ.get("SKEUSE_DSC_WX") == "0" else 3
    mappings = [
        (0x30000000, 0x093b0000, 0x00000000, 5, 5),
        (0x393b0000, 0x01a84000, 0x093b0000, data_prot, data_prot),
        (0x3ae34000, 0x01b18000, 0x0ae34000, 1, 1),
    ]
    for i, (addr, sz, foff, maxp, initp) in enumerate(mappings):
        struct.pack_into("<QQQII", hdr, map_off + i * 32, addr, sz, foff, maxp, initp)

    f.seek(0)
    f.write(hdr)

    # Patch _pthread_wqthread (libsystem_c.dylib @ 0x392ae6a0) to translate iOS 10.2.1
    # pthread.kext QoS classes (0x21/0x19/0x15/0x11/0x09) back to iOS 6 legacy 0..3
    # priority queue indices (HIGH=0, DEFAULT=1, LOW=2, BG=3) via 54B Thumb-2 cave at 0x392a8620.
    wq_cave = bytes.fromhex(
        "1ffa80fbbbf1040f13d3bbf1190f08d2bbf1150f08d0bbf1110f08d0"
        "4ff0030b07e04ff0000b04e04ff0010b01e04ff0020b06f027b8"
    )
    wq_hook = bytes.fromhex("f9f7bebf")  # b.w 0x392a8620
    f.seek(0x92ae6a0)
    cur = f.read(4)
    if cur == bytes.fromhex("1ffa80fb"):
        f.seek(0x92a8620)
        assert all(b == 0 for b in f.read(len(wq_cave))), "0x92a8620 cave not empty"
        f.seek(0x92a8620)
        f.write(wq_cave)
        f.seek(0x92ae6a0)
        f.write(wq_hook)
        print("Applied _pthread_wqthread QoS->priority trampoline (0x392ae6a0 -> 0x392a8620).")
    elif cur == wq_hook:
        print("_pthread_wqthread QoS->priority trampoline already applied.")
    else:
        raise RuntimeError(f"Unexpected bytes at 0x92ae6a0: {cur.hex()}")

    # Translate requests in the other direction at _pthread_workqueue_addthreads_np.
    # The iOS 10 kernel expects a QoS class bit at [13:8], relative priority zero
    # encoded as 0xff, and overcommit at bit 31. The legacy bit 16 is not honored,
    # so synchronous XPC replies can wait behind a full constrained worker pool.
    # Map HIGH/DEFAULT/LOW/BG to initiated/default/utility/background and treat
    # NON_INTERACTIVE (128) as utility. Keep the original syscall and errno path.
    request_cave = bytes.fromhex(
        "80b2032802d81023c34002e080280bd104231b0243f0ff03"
        "11f0010f18bf43f00043002105f07ebe162405f085be"
    )
    request_hook = bytes.fromhex("faf775b900bf")  # b.w 0x392a86a0; nop
    request_original = bytes.fromhex("80b211f0010f")
    f.seek(0x92ae3b2)
    request_site = f.read(len(request_hook))
    f.seek(0x92a86a0)
    request_body = f.read(len(request_cave))
    if request_site == request_original and request_body == bytes(len(request_cave)):
        f.seek(0x92a86a0)
        f.write(request_cave)
        f.seek(0x92ae3b2)
        f.write(request_hook)
        print("Applied pthread workqueue request QoS and overcommit translation.")
    elif request_site == request_hook and request_body == request_cave:
        print("pthread workqueue request QoS and overcommit translation already applied.")
    else:
        raise RuntimeError("Unexpected pthread workqueue request hook or cave bytes")

    # With request priorities translated, each worker can serve its own root.
    # Sweeping other roots clears unrelated pending requests and lets workers
    # repeatedly request replacements when another root's head is locked.
    drain_previous = bytes.fromhex(
        "70b44bf67625c0f2b6157d440026002455f8260038b141690c60bff35b8f826a0ab1"
        "e1f75dff0136082ef1d370bce2f7a3b8"
    )
    drain_ordered = bytes.fromhex(
        "78b400202860bff35b8f2046e1f768ff4bf66825c0f2b6157d440026002455f82600"
        "38b141690c60bff35b8f826a0ab1e1f756ff0136082ef1d378bce2f79cb8"
    )
    # movs r0, #0; str r0, [r5]; b.w 0x3928a7ce
    # Clear only this root's pending flag, then use the stock barrier and drain.
    drain_cave = bytes.fromhex("00202860e2f7b3b8").ljust(len(drain_ordered), b"\0")
    drain_hook = bytes.fromhex("1df04ebf")  # b.w 0x392a8660
    f.seek(0x928a7d4)
    if f.read(4) == bytes.fromhex("1df044bf"):
        f.seek(0x928a7d4)
        f.write(bytes.fromhex("fff7b4fe"))  # restore original bl 0x3928a540
    f.seek(0x928a7c0)
    cur2 = f.read(4)
    if cur2 in (bytes.fromhex("55e8000f"), drain_hook):
        f.seek(0x92a8660)
        drain_body = f.read(len(drain_cave))
        if drain_body not in (bytes(len(drain_cave)),
                              drain_previous.ljust(len(drain_cave), b"\0"),
                              drain_ordered, drain_cave):
            raise RuntimeError("Unexpected _dispatch_worker_thread2 cave bytes")
        f.seek(0x92a8660)
        f.write(drain_cave)
        f.seek(0x928a7c0)
        f.write(drain_hook)
        print("Applied _dispatch_worker_thread2 requested-root-only drain (0x3928a7c0 -> 0x392a8660).")
    else:
        raise RuntimeError(f"Unexpected bytes at 0x928a7c0: {cur2.hex()}")

    # Patch IOKit.framework to always use OOL MIG variants (2857 / 2859) instead of
    # inline <512B XML variants (2804 / 2849) which iOS 10.2.1 XNU stubbed with kIOReturnUnsupported (0xe00002c7).
    iokit_ool_patches = [
        (0x1d58ff2, b"\x05\xd2", b"\x05\xe0", "IOServiceGetMatchingService -> MIG 2874"),
        (0x1d590a6, b"\x05\xd2", b"\x05\xe0", "IOServiceGetMatchingServices -> MIG 2857"),
        (0x1d59138, b"\x05\xd2", b"\x05\xe0", "IOServiceMatchPropertyTable -> OOL"),
        (0x1d591cc, b"\x0c\xd2", b"\x0c\xe0", "IOServiceAddNotification -> MIG 2859"),
        (0x1d592ac, b"\x0b\xd2", b"\x0b\xe0", "IOServiceAddMatchingNotification -> MIG 2859"),
    ]
    for off, orig, patched, desc in iokit_ool_patches:
        f.seek(off)
        cur3 = f.read(2)
        if cur3 == orig:
            f.seek(off)
            f.write(patched)
            print(f"Applied IOKit OOL patch: {desc} (0x{off:x}).")
        elif cur3 == patched:
            print(f"IOKit OOL patch already applied: {desc}.")
        else:
            raise RuntimeError(f"Unexpected bytes at 0x{off:x}: {cur3.hex()}")

    # Patch Security.framework SecTaskLoadEntitlements (0x32e8fa6c) to call iOS 10.2.1's
    # SYS_csops (169) / SYS_csops_audittoken (170) with CS_OPS_ENTITLEMENTS_BLOB (7)
    # instead of iOS 6's removed AppleMobileFileIntegrityUserClient sel=1 (0xe00002c7).
    # CommCenter's signed entitlement blob can exceed 4 KiB (5134 bytes
    # observed). Reserve 6 KiB in the caller as well as updating the read
    # size and terminator bound in the bridge. The epilogue restores SP
    # from the frame pointer. Keep the original audit-token lookup.
    sec_sizes = (
        (0x2e8f990, "adf5815d", "adf5c15d"),  # sub.w sp, sp, #0x1820
        (0x2e8fa10, "4ff48050", "4ff4c050"),  # mov.w r0, #0x1800
    )
    for off, old, new in sec_sizes:
        f.seek(off)
        if f.read(4) not in (bytes.fromhex(old), bytes.fromhex(new)):
            raise RuntimeError(f"Unexpected SecTask instruction at {off:#x}")
    sec_cave = bytes.fromhex(
        "70b5e66814f108024ff4c0530721a868b0f1ff3f05d1286a15f10c045ff0aa0c"
        "01e05ff0a90c80df009c2ad2e16809bab1f5c05f01d341f2fc7114f108030022"
        "5a5414f1100001460a78bab13c2a02d14b78642b01d00131f6e711f8012b3c2a"
        "05d10b782f2b02d14b78702b04d000f8012b002af1d101e000220270e6600020"
        "70bd0020a060e66070bd"
    )
    sec_hook = bytes.fromhex("2ef010fb")  # bl 0x32ebe090
    f.seek(0x2e8fa6c)
    cur4 = f.read(4)
    if cur4 in (bytes.fromhex("28f0bcea"), sec_hook):
        for off, _, new in sec_sizes:
            f.seek(off)
            f.write(bytes.fromhex(new))
        f.seek(0x2ebe090)
        f.write(sec_cave)
        f.seek(0x2e8fa6c)
        f.write(sec_hook)
        print("Applied SecTaskLoadEntitlements -> csops_audittoken bridge (0x32e8fa6c -> 0x32ebe090).")
    else:
        raise RuntimeError(f"Unexpected bytes at 0x2e8fa6c: {cur4.hex()}")

    # Patch libsystem_sandbox.dylib sandbox_init* to return 0 (success) instead of calling
    # __mac_syscall("Sandbox", ...) with iOS 6 profile blobs rejected with ENOMEM by iOS 10.2.1
    # Sandbox.kext (which caused installd, lsd, mDNSResponder, etc. to exit immediately).
    sb_ret0 = bytes.fromhex("00207047")  # movs r0, #0; bx lr
    sb_patches = [
        (0x939b1dc, bytes.fromhex("80b56f46"), "sandbox_init"),
        (0x939af04, bytes.fromhex("f0b503af"), "sandbox_init_with_parameters"),
        (0x939b8c8, bytes.fromhex("f0b503af"), "sandbox_init_with_extensions"),
    ]
    for off, orig, desc in sb_patches:
        f.seek(off)
        cur5 = f.read(4)
        if cur5 in (orig, sb_ret0):
            f.seek(off)
            f.write(sb_ret0)
            print(f"Applied libsystem_sandbox compatibility patch: {desc} (0x{off:x}).")
        else:
            raise RuntimeError(f"Unexpected bytes at 0x{off:x}: {cur5.hex()}")

    # Patch shifted IOSurface.framework -> IOSurfaceRootUserClient selectors (iOS 6 -> iOS 10.2.1):
    # iOS 10 removed 2-3 deprecated selectors (bind_accel), shifting Lookup (6->4), SetValue (11->9),
    # CopyValue/CopyAll (12->10), RemoveValue (13->11), GetLimits (16->13), IncUse (17->14),
    # DecUse (18->15), SetPurgeable (23->20).
    iosurf_patches = [
        (0x4fe4e44, 6,  4,  "IOSurfaceClientLookup"),
        (0x4fe5522, 11, 9,  "IOSurfaceClientSetValue"),
        (0x4fe57fa, 12, 10, "IOSurfaceClientCopyValue#1"),
        (0x4fe5930, 12, 10, "IOSurfaceClientCopyValue#2"),
        (0x4fe5aea, 12, 10, "IOSurfaceClientCopyAllValues"),
        (0x4fe5c70, 13, 11, "IOSurfaceClientRemoveValue"),
        (0x4fe5ef8, 23, 20, "IOSurfaceClientSetPurgeable"),
        (0x4fe6682, 17, 14, "IOSurfaceClientIncrementUseCount"),
        (0x4fe670e, 18, 15, "IOSurfaceClientDecrementUseCount"),
        (0x4fe68b8, 16, 13, "IOSurfaceClientGetLimits"),
        # Round 12. bind_accel was NOT removed: it is iOS 10 sel 12
        # (3 scalars in); iOS 6 sel 14 hit IncrementUseCount (1 scalar) -> kIOReturnBadArgument on every
        # IOSurfaceBindAccel from IOAccelerat10.
        (0x4fe52d8, 14, 12, "IOSurfaceClientBindAccel"),
        (0x4fe610e, 25, 22, "IOSurfaceClientIsTiled"),
        (0x4fe6084, 24, 21, "IOSurfaceClientSetTiled"),
        (0x4fe5f78, 7,  5,  "IOSurfaceClientSetYCbCrMatrix"),
        (0x4fe6008, 10, 8,  "IOSurfaceClientGetYCbCrMatrix"),
        (0x4fe4fec, 4,  2,  "IOSurfaceClientLockPlane"),
        (0x4fe508c, 5,  3,  "IOSurfaceClientUnlockPlane"),
    ]
    for off, old_sel, new_sel, desc in iosurf_patches:
        orig = bytes([old_sel, 0x21])
        repl = bytes([new_sel, 0x21])
        f.seek(off)
        cur6 = f.read(2)
        if cur6 in (orig, repl):
            f.seek(off)
            f.write(repl)
            print(f"Applied IOSurface selector patch: {desc} sel={old_sel}->{new_sel} (0x{0x30000000+off:x}).")
        else:
            raise RuntimeError(f"Unexpected bytes at 0x{off:x}: {cur6.hex()}")

    # Patch IOMobileFramebufferGetVSyncRunLoopSource (0x34fe0452):
    # iOS 6 calls IOConnectSetNotificationPort(conn, type=0, port, 0); iOS 10.2.1 uses type=5 for VSync.
    f.seek(0x4fe0452)
    cur7 = f.read(2)
    if cur7 in (bytes.fromhex("0021"), bytes.fromhex("0521")):
        f.seek(0x4fe0452)
        f.write(bytes.fromhex("0521"))
        print("Applied IOMobileFramebuffer VSync notification type patch: 0 -> 5 (0x34fe0452).")
    else:
        raise RuntimeError(f"Unexpected bytes at 0x4fe0452: {cur7.hex()}")

    # Patch CoreData's accessor-trampoline page allocator (helper @ 0x30f202b0, called from 0x30f20224).
    # The template page 0x30fe0000 is code: each 8-byte stub is `mov r1,pc; mov r12,lr; bl common`,
    cd_size_orig, cd_size_new = bytes.fromhex("4ff40052"), bytes.fromhex("4ff44042")
    cd_orig = bytes.fromhex(
        "09984ff4805200f5805130460a9145f15ce938b1099930464ff4805245f154e9002030e0"
        "24f00101002007aa08ab01248de8410002910aa903940493002305924ff480520690304645f146e90028e1d1")
    cd_v1 = bytes.fromhex(
        "099800f580500a9021466ff30b014ff4805251f8043b40f8043b043af9d100f017b8") + bytes.fromhex("00bf") * 23
    cd_v2 = bytes.fromhex(
        "099843f6ff7108446ff30d0000f580410a9130464ff4804245f156e9a0b924f00101002007aa08ab01248de841"
        "0002910aa903940493002305924ff480420690304645f14ae908b100200a9000f000b8")
    # v3 (Round 10): preserve 4KB subpage offset (r4 & 0x3000) so BOTH Template 0 (0x30fe0001)
    # and Template 1 (0x30fe1001, ALL @dynamic NSManagedObject getters/setters!) map to their
    # real code page, while reading data slots from (code_page - 0x4000) in the RW 16KB page.
    cd_new = bytes.fromhex(
        "0998810b023189030a9130464ff4804245f15ae9d0b921466ff30d01002007aa08ab8de84100029101210391"
        "0493059206900aa94ff480420023304645f14ce920b904f440510a98084400e000200a90")
    assert len(cd_orig) == len(cd_v1) == len(cd_v2) == len(cd_new) == 0x50
    f.seek(0xf202ea)
    cur_sz = f.read(4)
    f.seek(0xf20304)
    cur8 = f.read(0x50)
    if cur8 == cd_new and cur_sz == cd_size_new:
        print("CoreData 16KB trampoline allocator v3 patch already applied.")
    elif cur8 in (cd_orig, cd_v1, cd_v2) and cur_sz in (cd_size_orig, cd_size_new):
        f.seek(0xf202ea)
        f.write(cd_size_new)
        f.seek(0xf20304)
        f.write(cd_new)
        print("Applied CoreData 16KB trampoline allocator v3 patch (0x30f202ea, 0x30f20304).")
    else:
        raise RuntimeError(f"Unexpected CoreData allocator bytes: {cur_sz.hex()} / {cur8.hex()}")
    for off, old, new, desc in (
        (0x0f20376, "a1f58052", "a1f58042", "CoreData slot offset -0x1000 -> -0x4000"),
        (0x0fe0006, "401e",     "001f",     "CoreData Template 0 subs r0,#1 -> #4"),
        (0x0fe100a, "401e",     "001f",     "CoreData Template 1 subs r0,#1 -> #4"),
    ):
        f.seek(off)
        cur = f.read(len(old) // 2).hex()
        if cur == new:
            continue
        if cur != old:
            raise RuntimeError(f"Unexpected {desc} bytes at {off:#x}: {cur}")
        f.seek(off)
        f.write(bytes.fromhex(new))
    print("Applied CoreData Template 0+1 16KB RW-slot stride patches (0x30f20376, 0x30fe0006, 0x30fe100a).")

    # QuartzCore CA::Render::Shmem::new_shmem (0x32db5124), the render server (backboardd) side of
    # shared-memory images. It page-aligns the client's offset with hard-coded 4KB masks
    qc = ((0x2db5176, "40f6ff7a", "43f6ff7a"),   # movw r10,#0xfff  -> #0x3fff
          (0x2db518c, "6ff30b02", "6ff30d02"),   # bfc r2,#0,#12    -> #14
          (0x2db5194, "6ff30b06", "6ff30d06"))   # bfc r6,#0,#12    -> #14
    for off, old, new in qc:
        f.seek(off)
        cur = f.read(4).hex()
        if cur == new:
            continue
        if cur != old:
            raise RuntimeError(f"Unexpected QuartzCore Shmem bytes at {off:#x}: {cur}")
        f.seek(off)
        f.write(bytes.fromhex(new))
    print("Applied QuartzCore Shmem 16KB page-mask patch (0x32db5176, 0x32db518c, 0x32db5194).")

    # libsystem_sandbox _sandbox_check (0x3939b1f0) -> return 0 (allowed). iOS 6 passes a 48-byte
    # struct to __mac_syscall("Sandbox", 2); the iOS 10 Sandbox.kext rejects it (-1). PhotoLibrary's
    f.seek(0x939b1f0)
    cur = f.read(4).hex()
    if cur == "81b090b5":
        f.seek(0x939b1f0)
        f.write(bytes.fromhex("00207047"))   # movs r0,#0; bx lr
        print("Applied _sandbox_check -> 0 stub (0x3939b1f0).")
    elif cur == "00207047":
        print("_sandbox_check stub already applied.")
    else:
        raise RuntimeError(f"Unexpected _sandbox_check bytes: {cur}")

    # libsystem_kernel ___gettimeofday (0x3935f6d4): the iOS 6 stub expects the old ABI, with
    # secs/usecs returned in r0/r1, and does `stm r3,{r0,r1}` into the caller's timeval. The iOS 10
    f.seek(0x935f6f8)
    cur = f.read(4).hex()
    if cur == "030083e8":
        f.seek(0x935f6f8)
        f.write(bytes.fromhex("0000a0e1"))   # mov r0,r0 (nop)
        print("Applied ___gettimeofday stub fix (0x3935f6f8: stm r3,{r0,r1} -> nop).")
    elif cur == "0000a0e1":
        print("___gettimeofday stub fix already applied.")
    else:
        raise RuntimeError(f"Unexpected ___gettimeofday bytes: {cur}")

    def site(off, old, new, desc):
        """Idempotent byte patch: stock -> patched, or already patched; anything else aborts."""
        old, new = bytes.fromhex(old), bytes.fromhex(new)
        f.seek(off)
        cur = f.read(len(old))
        if cur == old:
            f.seek(off)
            f.write(new)
            print(f"Applied {desc} (file 0x{off:x}).")
        elif cur == new:
            print(f"{desc} already applied.")
        else:
            raise RuntimeError(f"Unexpected bytes for {desc} at 0x{off:x}: {cur.hex()}")

    # Round 6.
    # libmacho _NXGetLocalArchInfo (0x392a18b8): host_info(HOST_BASIC_INFO) on the iOS 10 kernel
    site(0x92a18b8, "b0b502af8db00c20009003f0", "48f6b820c0f2b71078447047",
         "libmacho _NXGetLocalArchInfo -> armv7s")
    # Security SecTaskLoadEntitlements: IOServiceOpen(AMFI) at 0x32e8fa06 fails for non-root callers
    # on iOS 10 (0xe00002e2), branching past the csops bridge. Pretend success (r0=0) so the bridge
    # runs (NEW_FINDINGS #7; mobileassetd "Unable to look up client's entitlement").
    site(0x2e8fa06, "28f010eb", "002000bf", "SecTaskLoadEntitlements skip IOServiceOpen(AMFI)")

    # ---- TLS security fixes ----
    # CVE-2014-1266 "goto fail" (fixed by Apple in iOS 6.1.6): in _SSLProcessServerKeyExchange's inlined
    gotofail_cave = bytes.fromhex(
        "a0470646a6b926a828a9d1f7bbfd064676b903988de801080a9839aa242308b9"
        "103214235046daf84810d3f7f3ff0646d9f78fbc"
    )
    f.seek(0x2ebe120)
    cur_cave = f.read(len(gotofail_cave))
    if cur_cave != gotofail_cave:
        if any(cur_cave):
            raise RuntimeError("goto fail cave 0x2ebe120 is not empty")
        f.seek(0x2e97a6e)
        if f.read(4) != bytes.fromhex("a0470646"):
            raise RuntimeError("goto fail hook site 0x2e97a6e has unexpected bytes")
        f.seek(0x2ebe120)
        f.write(gotofail_cave)
    site(0x2e97a6e, "a0470646", "26f057bb", "Security CVE-2014-1266 goto fail: verify ServerKeyExchange (b.w 0x32ebe120)")
    # CVE-2015-1067 FREAK: the tbh table on the key-exchange type (0x32e976d4) sends SSL_RSA (1) and
    # SSL_RSA_EXPORT (2) to the ephemeral-RSA parser, so a plain-RSA suite accepts a (512-bit) server
    # RSA key. Point both at the function's error exit 0x32e97ab4 (entry 0x1f0, as kex 3-6 already are).
    site(0x2e976d4, "11001100", "f001f001", "Security CVE-2015-1067 FREAK: reject RSA ServerKeyExchange")
    # CVE-2014-3566 POODLE: _SSLCreateContextWithRecordFuncs stores minProtocolVersion = 0x300 (SSL 3.0)
    # at [ctx+36]. Raise the default to 0x301 (TLS 1.0); callers can still lower it explicitly.
    site(0x2e93efc, "4ff44071", "40f20131", "Security CVE-2014-3566 POODLE: default min TLS 1.0")
    # Round 19 security backports.
    def cave(off, hexs, hook_off, hook_old, desc):
        """Write a code cave into zero padding (idempotent), checking the hook site is still stock or ours."""
        code = bytes.fromhex(hexs)
        f.seek(off)
        cur = f.read(len(code))
        if cur != code:
            if any(cur):
                raise RuntimeError(f"{desc}: cave 0x{off:x} is not empty")
            f.seek(hook_off)
            if f.read(len(hook_old) // 2) != bytes.fromhex(hook_old):
                raise RuntimeError(f"{desc}: hook site 0x{hook_off:x} has unexpected bytes")
            f.seek(off)
            f.write(code)
    # CVE-2021-30860 (FORCEDENTRY, zero-click via PDF in Messages/Mail/Safari): libJBIG2
    # JBIG2Stream::readSegments (0x31518edc) -> bx lr. Its callers in reset() (0x31518e12 / e6c) already
    site(0x1518edc, "f0b5", "7047", "libJBIG2 CVE-2021-30860 FORCEDENTRY: JBIG2 decoding off")
    # CVE-2015-4000 (Logjam): _SSLDecodeDHKeyParams never checks the DH prime length (r0 = primeLen from
    # _SSLDecodeInt at 0x32e97f0c). Reject primes < 128 bytes (1024 bits) with errSSLProtocol (r6 = -9800,
    # returned at 0x32e97f92), then the displaced bounds check. Cave right after the goto fail cave.
    cave(0x2ebe160, "8028d9f416afab4219f613afd9f7dcbe", 0x2e97f24, "ab4234d8", "Logjam")
    site(0x2e97f24, "ab4234d8", "26f01cb9", "Security CVE-2015-4000 Logjam: DHE >= 1024 bits (b.w 0x32ebe160)")
    # CVE-2014-1295 (TLS triple handshake): _SSLProcessHandshakeMessage tbb entry 0 (HelloRequest) ->
    # the invalid-type handler 0x32e9561e (unexpected_message alert, errSSLProtocol), like types 4-9.
    # shortcut: refuses all server-initiated renegotiation; upgrade to "same server cert" if a site needs it.
    site(0x2e9547a, "0b", "d2", "Security CVE-2014-1295 triple handshake: reject HelloRequest")
    # CVE-2015-2808 (RC4) / CVE-2016-2183 (SWEET32): _sslBuildCipherSuiteArray only dropped RC4 for DTLS.
    # r0 = _sslCipherSuiteGetSymmetricCipherAlgorithm (0x32e98ef0; 0 NULL, 1 RC2, 2 RC4, 3 DES, 4 3DES,
    # 5 AES-128, 6 AES-256). Skip (0x32e98f04) every suite below AES, for TLS and DTLS.
    site(0x2e98f3c, "029911f0ff0f01d00228ddd0", "0528e1d300bf00bf00bf00bf",
         "Security CVE-2015-2808/CVE-2016-2183: no NULL/RC2/RC4/DES/3DES suites")
    # CVE-2016-1834 (libxml2 _xmlStrncat heap overflow): size + len + 1 unchecked before xmlRealloc.
    # Cave in libxml2's Mach-O header padding (load commands end at 0x3915e55c): adds with an N-flag check
    # (both operands are non-negative) -> xmlErrMemory path 0x391db578 on overflow.
    cave(0x915e560, "14eb0a0b3df108a01bf101013df104a07cf0f7bf", 0x91db55e, "04eb0a0b", "libxml2 strncat")
    site(0x91db55e, "04eb0a0b", "82f7ffbf", "libxml2 CVE-2016-1834 _xmlStrncat overflow check (b.w 0x3915e560)")
    # Same overflow in the twin _xmlStrncatNew (0x391db5ac): size(r4)+len(r6) at 0x391db618 and +1 before
    # malloc. verified, verified: on overflow branch to the existing malloc-failure path
    # 0x391db630 (xmlErrMemory, returns xmlStrndup(str1, size)); else rejoin at 0x391db61c. Clobbers only r1
    # (reloaded at 0x391db624) and flags (unread before the next compare).
    cave(0x915e578, "14eb060b3df158a01bf101013df154a07df048b8", 0x91db618, "04eb060b", "libxml2 strncatNew")
    site(0x91db618, "04eb060b", "82f7aebf", "libxml2 CVE-2016-1834 _xmlStrncatNew overflow check (b.w 0x3915e578)")
    # IOHIDLib.plugin IOHIDEventServiceClass::start: when
    # IOConnectMapMemory fails, `bne 0x3028488e` returns with _queueLock still held, and the next
    # IOHIDEventServiceClass::open locks it again on the same thread -> backboardd HID thread
    # deadlocks (the p28 "hang after ALS: open"). Branch to the unlock/signal path instead.
    site(0x284850, "1dd1", "0ad1", "IOHIDLib start: unlock _queueLock on map failure")

    # Round 7.
    # JavaScriptCore's own _getpagesize ARM stub (0x351b4224) -> return 0x4000. iOS 10 gives 32-bit
    # tasks 4K, so WTF::pageSize/pageMask/TCMalloc made 4K MAP_FIXED PROT_NONE guard pages that
    # poison whole 16K pages. Only JSC's stub changes; libsystem_c _getpagesize stays stock.
    site(0x51b4224, "04c09fe50cc08fe0", "0109a0e31eff2fe1", "JavaScriptCore _getpagesize -> 0x4000")
    # CLPlatformInfo::getSystemHardware (CoreLocation, CoreMotion; locationd has its own copy, see
    # work/team/patches/patch_locationd_n69.py): "N43" prefix -> "N69", and return kHardwareN41
    # (0x14) instead of N43's 0x16, which some callers (CLCompass) reject. Was: "unknown hardware N69AP".
    site(0x165cc5e, "4e343300", "4e363900", "CoreLocation board N43 -> N69")
    site(0x162c140, "1620", "1420", "CoreLocation N69 -> kHardwareN41")
    site(0x17770e1, "4e343300", "4e363900", "CoreMotion board N43 -> N69")
    site(0x1715778, "1620", "1420", "CoreMotion N69 -> kHardwareN41")
    # AudioToolbox (0x30c649a4): when a Mach RPC to mediaserverd times out before its pid is known,
    # it calls CoreMedia's in-process _FigRPCTimeout_KillAndForceCrashReport with pid 0, which kills
    # the CALLER (SpringBoard: "posting message to kill mediaserverd (0)" -> respring loop). nop it;
    # the result is unused.
    site(0xc649a4, "19f1e8eb", "00bf00bf", "AudioToolbox no self-kill on mediaserverd timeout")
    # libobjc imp_implementationWithBlock trampolines:
    # stock maps a 4K RX template page right after a 4K RW data page; on 16K pages both share one
    # page -> SIGBUS. Allocate 48K, keep data and code in separate 16K pages (code - data = 0x4000),
    # remap the whole 16K template page 0x38e74000. Cave at 0x38e74104 (NOP sled).
    LIBOBJC_16K = [
        (0x8e73cbc, "00f58054", "00f58044",
         "libobjc _imp_implementationWithBlock: codePage = dataPage + 0x4000"),
        (0x8e73e22, "00f58054", "00f58044",
         "libobjc _objc_trampoline_find: codePageStart = group + 0x4000"),
        (0x8e73fc8, "4ff40052", "4ff44042",
         "libobjc _objc_allocateTrampolineGroup: vm_allocate 0x2000 -> 0xc000 (48KB)"),
        (0x8e73fde, "6ff30b01", "6ff30d01",
         "libobjc _objc_allocateTrampolineGroup: normal template bfc #12 -> #14"),
        (0x8e73fec, "6ff30b01", "6ff30d01",
         "libobjc _objc_allocateTrampolineGroup: stret template bfc #12 -> #14"),
        (0x8e7400e, "4ff48052", "4ff48042",
         "libobjc _objc_allocateTrampolineGroup: vm_remap size 0x1000 -> 0x4000 (16KB)"),
        (0x8e74018, "0a994ff48052daf80000", "00f08ab800bf00bf00bf",
         "libobjc _objc_allocateTrampolineGroup: retry path -> b.w 0x38e74130"),
        (0x8e7403a, "0a984ff4805200f58051daf800000991", "00f063b800bf00bf00bf00bf00bf00bf",
         "libobjc _objc_allocateTrampolineGroup: dealloc path -> b.w 0x38e74104"),
        (0x8e74104, "c046" * 31,
         "0a9843f6ff7108446ff30d0000f58041099100f58052002c18bf00f500520a92"
         "daf800004ff48042fff78dbf0a996ff30d014ff48042daf80000fff770bf",
         "libobjc 16KB trampoline cave @ 0x38e74104 (62B: dealloc + retry)"),
        (0x8e75008, "acf5805c", "acf5804c",
         "libobjc template 0 (a1a2, normal): sub.w r12, r12, #0x4000"),
        (0x8e76008, "acf5805c", "acf5804c",
         "libobjc template 1 (a2a3, stret): sub.w r12, r12, #0x4000"),
    ]
    for off, old, new, desc in LIBOBJC_16K:
        site(off, old, new, desc)

    # Round 9 (Dec 6, Camera/IOSurface scout): iOS 10 IOSurface shared_ro writes seed at +4
    # (and uses +8 as an internal lock/modify counter), whereas iOS 6 reads seed at +8.
    site(0x4fe5112, "8068", "4068", "IOSurface _IOSurfaceClientGetSeed: [shared_ro, #8] -> #4")
    site(0x4fe522c, "8268", "4268", "IOSurface _IOSurfaceClientGetSeedOfPlane: [shared_ro, #8] -> #4")
    # SystemConfiguration cellular_fallback_update_flags (0x32f531fa): skip 2.0s dispatch_group_wait
    # on hung com.apple.networkd ("Wi-Fi Plus Cellular" fallback). Keeps all normal Reachable/WWAN
    # flags intact and eliminates the 2s main-thread stall + timeout spam in Cydia/SpringBoard/Safari.
    site(0x2f531fa, "98bb", "33e0", "SystemConfiguration skip 2s cellular_fallback_update_flags wait")

    # Round 10 (Camera Milestone 2): redirect Celestial.framework's AppleH4CamIn probe slot to
    # AppleH6CamIn and load our 32-bit armv7s /System/Library/MediaCapture/H6ISP.mediacapture.
    site(0x03e9aa40, "34", "36", "Celestial AppleH4CamIn -> AppleH6CamIn")
    site(0x03e9aaad, "34", "36", "Celestial H4ISP.mediacapture -> H6ISP.mediacapture")
    site(0x03e9aac0, "34", "36", "Celestial H4ISPCaptureDeviceCreate -> H6ISPCaptureDeviceCreate")
    # Round 10 (P3 log-spam): suppress libxpc _proc_importance_assertion_complete EOVERFLOW (0x54)
    # __os_assumes_log spam (iOS 10 replaced legacy MACH_MSGH_BITS_RAISEIMP with Mach vouchers).
    site(0x093abbea, "08bf", "00bf", "libxpc suppress _proc_importance_assertion_complete EOVERFLOW (0x54) log spam")
    # Round 10 (Camera JPEG): guarantee SW ImageIO fallback in FigAspenCreateJPEGFromCVPixelBuffer
    # (AppleJPEGDriverUserClient sel 2 expects 64-bit struct size on iOS 10 kernel).
    site(0x03e0092e, "59d0", "52d0", "Celestial FigAspenCreateJPEGFromCVPixelBuffer SW JPEG fallback")
    # Round 10 (GPU Milestone 4): un-shadow /System/Library/Frameworks/OpenGLES.framework/OpenGLES
    # (image #77, LC_ID_DYLIB @ 0x25d86f8) -> OpenGL6S so dyld loads our VA-compacted iOS 10
    # OpenGLES-on-Metal stack from disk and rebinds QuartzCore/Maps/UIKit/apps to Apple A9 GPU!
    site(0x025d8719, "45", "36", "DSC un-shadow OpenGLES.framework -> OpenGL6S.framework")
    site(0x025d872c, "45", "36", "DSC un-shadow OpenGLES -> OpenGL6S")
    # Round 11 (GPU M4 ~1 fps): iOS 6 CA::WindowServer::IOMFBDisplay reuses the last submitted surface
    # (the one on screen) for single-shape updates; on iOS 10 AppleMobileADBE0's read IOFence makes the AGX
    # write wait the full 1 s IOFence::blockingWait timeout. Always take the multi-buffer path and always
    # union the damage.
    site(0x2df87d6, "33d1", "33e0", "QuartzCore IOMFBDisplay: no front-buffer reuse (bne -> b)")
    site(0x2df8852, "0529", "0121", "QuartzCore IOMFBDisplay: always union damage (cmp r1,#5 -> movs r1,#1)")
    # Round 14:
    # CFNetwork _CFURLConnectionSendSynchronousRequest's wait loop ignores CFRunLoopRunInMode's result, so once
    site(0x0dc6840, "00" * 48,
         "042807d19df86c0010f0010f12f0d7a652f0e6be9df86c0010f0010f52f0e0a6199818b1b1f0e0e80020199052f0d8be",
         "CFNetwork sync-request timeout cave @ 0x30dc6840")
    site(0x0e19616, "9df86c00", "adf713b9", "CFNetwork sync-request wait loop -> timeout cave (b.w 0x30dc6840)")
    # Round 14: CFNetwork's socket-stream SSL setup (0x30de4b80) caps the max protocol at
    # TLS 1.0 unless _CFExecutableLinkedOnOrAfter(1010) - true for binaries linked with the iOS 6 SDK
    site(0x0de4eae, "0421", "0821", "CFNetwork legacy-linked SSL level: max TLS 1.0 -> TLS 1.2 (movs r1,#4 -> #8)")
    site(0x0de4c8e, "e8b1", "00bf", "CFNetwork legacy-linked TLSv1 level: max TLS 1.0 -> TLS 1.2 (cbz -> nop)")
    # Round 15: libxpc __xpc_serializer_unpack (0x393a0230) drops any message whose wire version != 3;
    # iOS 10 CommCenter replies with version 5 (same object encoding). cmpne r3,#3 -> cmpne r3,r3.
    site(0x93a0230, "032b", "9b42", "libxpc unpack: accept iOS 10 wire version 5")

    # FSEventStreamStart calls f2d_register_rpc (MIG 0x101d0) without a deadline.
    # If fseventsd stops replying, UserEventAgent's FSEvents provider can hold
    # the event refresh group forever, including delivery of VoIP socket events.
    # Set SEND_TIMEOUT | RCV_TIMEOUT (0x113), also used as the 275 ms timeout,
    # and keep the other arguments and the existing MIG failure path.
    site(0x24d5954, "3023089100218de8030003a802910321",
         "0023089140f213118de80b0003a83023",
         "MobileCoreServices f2d_register_rpc: time out waiting for fseventsd")
    # The current-event-ID query (MIG 0x101d3) can block the same provider
    # before stream registration. Its caller initializes the result to zero.
    # Keep the 0x34-byte reply size and bound both send and receive.
    site(0x24d5bec, "3423089100218de8030003a802910321",
         "0023089140f213118de80b0003a83423",
         "MobileCoreServices current event ID: time out waiting for fseventsd")

print(f"Patched {p} for iOS 10.2.1 ARM64 (16KB mappings + GCD, IOKit OOL, SecTask, sandbox_init, IOSurface, IOMFB VSync & CoreData trampoline patches).")
