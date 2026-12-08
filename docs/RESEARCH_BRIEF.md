# SkeuSE research brief: open problems as of 2026-12-06

A briefing for a research agent working through this repo. It lists every known open issue on the real-device boot, what's been established, what's been ruled out, and where to look. Treat [docs/] (top "Round 3" block) as the running log. This file is the structured summary.

## 0. The project in one paragraph

iOS 6.1.4, an armv7s userland taken from iPhone5,1, boots on an **iPhone SE (n69 / N69AP, iPhone8,4, A9 S8003)**. It runs on a **patched iOS 10.2.1 arm64 XNU kernel** (xnu-3789.42.2) with 16 KB hardware pages, dual-booted next to iOS 15. Boot is tethered: `tools/boot_skeuse_se.sh` sends iBSS → iBEC → DeviceTree → `work/se_boot/kernelcache.skeuse.n69.img4` → `bootx` over USB. The iOS 6 root is `disk0s2` (HFS), and Data/`/private/var` is `disk0s3` (HFS). The kernel is never stored on the phone. Only the rootfs and Data are on disk.

Current state: the kernel boots, launchd starts about 44 daemons, and backboardd and SpringBoard run. Touch reaches backboardd. CommCenter and accountsd are fixed. The screen shows only a garbled horizontal band (§1), and the kernel sometimes panics after a long uptime (§2).

## 1. Ground rules for the agent

- **Read-only on the phone** unless a human approves the write. The phone is reached through a ramdisk SSH control socket (`ssh -S <scratchpad>/rd.sock -p2222 root@localhost`) that the human opens. Never type passwords.
- Writes made from the ramdisk are **lost on a hard reset into DFU**. They stick only after `fsck_hfs -fy` → `mount_hfs` rw → write → `sync` → `umount` → `/sbin/reboot`. Verify by reading the raw HFS header (`/dev/rdisk0s2` at offset 1024: modifyDate +0x14, writeCount +0x44), not by remounting.
- The ramdisk is iOS 14.8 and only has full-path tools: `/usr/bin/tar`, `/bin/dd`, `/usr/bin/xxd`, `/sbin/mount_hfs`, `/sbin/fsck_hfs`, `/sbin/umount`, `/sbin/reboot`, `/usr/sbin/nvram`. There is no cmp, od, plutil, PlistBuddy, df, dmesg or mount.
- Back up anything before changing it. Kernel builds go in `work/se_boot/`, with the previous build kept in `backup_pre_pNN/`.
- Don't put the user's personal data anywhere outside the machine.

## 2. Key artifacts and address math

| What | Where |
|---|---|
| Kernel patcher (stock → SkeuSE) | `tools/patch_kernelcache_se.py` (patches 1–15+, caves) |
| Emulator kernel patches (QEMU "Inferno", s8000) | `emu/Inferno/hw/arm/apple-silicon/kernel_patches.c` |
| Deployed kernel | `work/se_boot/kernelcache.skeuse.n69.img4`, built from stock + `work/se_boot/kc.norenames.bpatch` (`offset old new` per line) |
| img4 build | body = raw minus the trailing 49152 bytes (`extra.n69.bin`). `pyimg4 im4p create -f rkrn -d KernelCacheBuilder-1162.30.1 --lzss --extra extra.n69.bin`, then `pyimg4 img4 create -m work/se_boot/IM4M`. Python: `tools/venv/bin/python` |
| dyld cache patcher (16K and other fixes) | `tools/patch_dyld_cache_16k.py` |
| Rootfs prep | `tools/prepare_se_rootfs.sh` |
| Emulator launch | `tools/debug/run_emu_gdb.sh` (`T=<seconds>`, gdb on :1234), `tools/run_emu.sh` |
| Device log pulls | `work/se_device_pull_*/` (latest: `se_device_pull_0728/system_tail.log`) |
| iOS 6 dyld cache copy | scratchpad `dsc6_cache` (cache VA − 0x30000000 = file offset) |
| iOS 10 dyld cache | `work/mnt_ios10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64` |

Kernel (unslid) VA → file offset:
- `__TEXT_EXEC`: `off = VA − 0xfffffff007080000 + 0x7c000`
- `__PLK_TEXT_EXEC`: `off = VA − 0xfffffff0063e4000 + 0x900000`
- Others: parse `LC_SEGMENT_64`.

The kernel has **no symbols**. Functions were identified by string xrefs, which is unreliable.

## 3. Issue A (highest priority): the screen shows only a fixed garbled band

**Symptom.** Verbose boot text is full-screen and correct. **When verbose output finishes**, i.e. when backboardd/QuartzCore take the display, the panel shows only a horizontal band around the middle (~45–68% of the height):
- Everything above and below the band is black.
- The lower part of the band is blue/purple noise, and it looks the same on every boot.
- The upper part shows real content, rotated sideways: e.g. Setup's Thai "สวัสดี" hugs the left edge instead of being centred.
- Text in the band is **not sheared**, so stride and pixel format are right.

**Key evidence: it's not the iOS 6 frames.** A kernel panic screen (text drawn by the kernel itself) appeared in **the same band, with the same noise strip**. Each panic line was rotated horizontally: "CORE 0: PC=0xfff" sat at the right edge, with its continuation at the left of the same row. On iOS 10 the panic console is shown through IOMFB's own full-screen path, so the fault is **persistent display-pipe / panel state** that iOS 6 userland sets. It is not the per-swap layer geometry.

**Done or ruled out:**
1. **Swap struct translation (kernel patch 11, the cave at `0xfffffff006e528c0`, hook `0xfffffff006534b74`).**
   - iOS 6 `IOMobileFramebufferSwapEnd` sends a 216 B (0xd8) struct; the iOS 10 kernel wants 544 B (0x220).
   - Disassembly shows the iOS 10 layout is the iOS 6 layout minus iOS 6's duplicate-src block `[0x40..0x70)`:
     - iOS 6 `[0x00..0x40)` (swapID, surface[3], src rect[3]) → iOS 10 `+0x18`
     - iOS 6 `[0x70..0xd4)` (enable[3], zero[3], dst rect[3], mask, mask2, bg colour, ?, transform[3]) → iOS 10 `+0x58`
   - The old cave left `enable[3]` = 0. The p22 cave copies both ranges.
   - The band was **unchanged** with p22. The fix is still believed correct, just not the cause.
2. **Selector numbering.** iOS 6 and iOS 10 IOMFB userland were mapped API by API (scripts `map6.py` / `map10.py` in the scratchpad). Selector numbers are identical, except:
   - VSync/HotPlug/CRC notifications: iOS 6 uses 9/21/32, iOS 10 uses 72. Only VSync (sel 9) is patched.
   - `SetGammaTable`: sel 17, kernel struct-in 0xc0c. Check iOS 6's size.
   - Selectors 36–40 are only the iOS 6 debug-trace exports.
3. **Argument packing** of `SetFlags` (14) and `SetDisplayDevice` (22) is identical between iOS 6 and iOS 10 userland.

**What iOS 6 QuartzCore calls** (imports, plus call sites in `QC.s`, a disassembly of QuartzCore in the session scratchpad):
- `SetDisplayDevice(fb, 1|2|3)`, called many times
- `SetFlags(fb, (x>>6)&1, 0xf, &out)`
- `SetRenderingAngle(fb, &float)`, kernel sel 43, 4-byte struct
- `SetMirrorContentRegion(fb, CGRect as 4 floats)`, sel 44
- `SetDigitalOutMode(fb, bit, 0xf)`
- `RequestPowerChange(fb, 1)`
- `SetContrast`, `SetDebugFlags`, `SetTVOutMode`, `SetTVOutSignalType`, `EnableMirroring`, `EnableDisableVideoPowerSavings`, `SetWhiteOnBlackMode`
- `SwapSetBackgroundColor`, plus the swap and VSync APIs

**Kernel side** (iOS 10 IOMobileFramebufferUserClient):
- The `sMethods` table is at `0xfffffff006ea8608` in `__PLK_DATA_CONST`, 24-byte entries: fn, scalarIn, structIn, scalarOut, structOut.
- Handlers dispatch through `[[x0+0xd8]] + vtable offset`: swap_submit +0x580, setFlags +0x598, setDebugFlags +0x590, setDisplayDevice +0x5a0, setRenderingAngle +0x7d0, setMirrorContentRegion +0x7d8.
- IOMFB family vtables are at `0xfffffff006ea9310…0xfffffff006eae340`.
- The base `setDisplayDevice` (`0xfffffff00653d4b0`) returns unsupported. One subclass overrides it at `0xfffffff006553ab0`, which forwards to a global display object's vtable +0x5b0.

**Bisect result (p23):** with sMethods 10/14/15/16/19/22/23/33/41/43/44 stubbed to `return 0`, **the band was unchanged** (and the same panic followed). So `SetDisplayDevice`, `SetFlags`, `SetDebugFlags`, `SetRenderingAngle`, `SetMirrorContentRegion`, `EnableMirroring`, TV/digital out, video power savings and `SetWhiteOnBlackMode` are **ruled out**. Remaining suspects:
- the swap path (`SwapBegin`/`SwapSetLayer`/`SwapEnd` → kernel swap_submit, including surface / IOSurface / DART mapping)
- `GetLayerDefaultSurface` (sel 3, patched)
- `RequestPowerChange` (sel 12)
- VSync (sel 9 → 72 shim)
- the brightness / ALS / backlight path (AppleARMBacklight, `SetDisplayFactor`)
- anything else backboardd opens: IOSurfaceRoot, AppleM2CLCD-like services, IOMobileGraphicsFamily

The p22 kernel is the default again; the test kernel is `kernelcache.skeuse.n69.p23test.img4`.

**Hypotheses to investigate:**
- H1. (Mostly ruled out by p23; only sel 12 power and the swap remain from this group.) One accepted mode call (`SetDisplayDevice` 1/2/3, `SetFlags` bits, `SetRenderingAngle`, `SetMirrorContentRegion`/`EnableMirroring`, TV/digital out, video power savings) puts the pipe or panel into a different mode on iOS 10: partial display, a different timing, rotation or canvas. Find what each value means in the iOS 10 kernel, starting from the subclass override and the global object's +0x5b0.
- H2. **Panel partial / idle mode.** A band of visible rows with black elsewhere matches MIPI-DCS partial mode. Look for DCS commands (0x12 partial-on, 0x30 set partial rows, 0x38/0x39 idle) in the iOS 10 display / panel kexts (the "pinot" panel driver; FINDINGS mentions earlier backlight/chestnut/pinot rename experiments). See what triggers them.
- H3. **Brightness/ALS path.** backboardd logs `ALS: SetDisplayFactor: factor=0` and `displayStatus notifyState=0` about 39 s in. iOS 6 backboardd talks to the backlight (AppleARMBacklight / IOMFB brightness) with iOS 6 semantics. Could a wrong-format brightness or "display factor" call put the panel into a low-power or partial mode?
- H4. **First swap of an iOS 6 surface.** The IOSurface base/offset or a 16K DART mapping issue could cause a byte offset in scanout: a sub-16K offset shows up as horizontal rotation. Check how iOS 6 IOSurfaces are allocated (client memory vs kernel), and whether the iOS 10 IOSurface / DART path drops `addr & 0x3fff`. That wouldn't explain the banded panic screen unless the panic path reuses the last layer config, so verify what iOS 10 IOMFB does on panic.
- H5. **iOS 6 calls that fail or get rejected** (wrong counts or sizes → kIOReturnBadArgument) and leave the pipe half-configured. Check every QuartzCore IOMFB call's scalar/struct counts against the kernel `sMethods` checks. `SetGammaTable` (0xc0c) and `SetContrast` haven't been checked yet.
- H6. The SE DeviceTree (`DeviceTree.n69ap.img4`, from 10.2.1) vs the panel actually fitted. iBoot's display config works, but IOMFB's own mode set might use DT timings that don't match this panel. iOS 10 on this device with IOMFB driving the panel has never been tested here.

**Useful tests:**
- Boot with backboardd disabled: does the console stay full-screen indefinitely?
- Boot with only `IOMobileFramebufferOpen` + one swap (a tiny test client, like `tools/skeuse_diag.c`).
- Bisect the stubbed selectors.
- Have a small launchd daemon log which IOMFB calls happen, e.g. by interposing IOMobileFramebuffer in backboardd.

## 4. Issue B: intermittent kernel panic after a long uptime

- Seen twice, with the **identical unslid backtrace**. The panicked thread is core 1, kernel_task (pid 0), tid 434, 171 threads. LRs (unslid, assuming slide 0x1ae26000 on the second panic):
  `0xfffffff0072cd9c4, 0xfffffff0072cd81c, 0xfffffff0073dde60, 0xfffffff007293594, 0xfffffff0072cd550, 0xfffffff0072cd550`.
  Core 0's PC was `0xfffffff0072f40c4`.
- The second panic happened about **1118 s (~18.6 min)** into the boot. Earlier boots were cut short by DFU at 100–230 s, and boots 4 and 5 didn't panic.
- **Third occurrence** (p23 boot): identical unslid frames, slide 0x178be000, tid 429. Core 0's PC was `0xfffffff0073dff84` with LR `0xfffffff007311540` (it differs every time). So it's deterministic.
- **Frame 0 is not a return address.** 0x…72cd9c4 is `ldrb w8,[x20,#0xe8]` right after `ldr w8,[x20,#0x104]; cbnz`, with no call before it. The first frame is therefore an **exception/interrupt frame whose ELR = 0x…72cd9c4**. The panic was raised from interrupt or asynchronous context while core 1 was running that code. Candidates:
  - an SError/asynchronous abort reported a few instructions after the faulting store (`strh w8,[x20,#6]` at 0x…72cd9b8)
  - a watchdog / spinlock timeout / cross-call
  - a device interrupt handler panicking (display/IOMFB interrupt?) while this thread happened to be running
  Landing on the same ELR three times argues for SError or code-triggered behaviour over coincidence.
- **The panic string has never been seen.** It's above the band on screen. NVRAM has no `aapl,panic-info`, and `/var/logs/CrashReporter/Panics` is empty.
- **The symbolization is shaky.** The slide was chosen because 5 of 6 LRs follow a BL/BLR, but the frames don't chain: the LR at 0x…72cd9c4 isn't preceded by a call, and no LR lies inside the function called at the next frame's call site. String-xref heuristics put 0x…72cd* near `tcp_timer.c` (`tp->t_pmtud_saved_maxopd > 0`), 0x…73dd* near `uipc_mbuf.c`, 0x…7293* near `in_arp.c`, and core 0 near `ah_hmac_sha2_256`. **All unconfirmed.**
- Context: Wi-Fi never comes up (`wifiFirmwareLoader` exits 1 every 10 s after "Found AppleBCMWLANCore"), so only loopback (and maybe USB) networking exists.
- **To do:**
  1. Get the panic string. Options: read the panic region (NVMe namespace 4 / "panic" on this device isn't exposed by the ramdisk); patch the kernel to print the panic string lower on screen or to NVRAM; or reproduce in the emulator, where serial shows the panic.
  2. Properly identify the functions by matching against xnu-3789.42.2 source (`bsd/netinet/tcp_timer.c` `tcp_timers()`, `in_arp.c`), e.g. using unique constants or string sequences.
  3. Ask whether an iOS 6 daemon makes TCP sockets with options iOS 10 handles differently, e.g. `TCP_KEEPALIVE` / PMTU or `setsockopt` structs with a different size or layout.

## 5. Issue C: userland daemons still failing

All of these come from `system.log` on the device.

| Daemon | Symptom | Notes / leads |
|---|---|---|
| `assetsd` | Crash-loops with SIGABRT: `Store configuration failed … Cocoa 260`, `Failed to fetch path to uuid mappings 21 unable to open database file`, then "Could not move store … NSSQLiteErrorDomain 14" and `NSInternalInconsistencyException: no persistent stores` | `/var/mobile/Media/PhotoData/Photos.sqlite`. Permissions look fine. Suspects: SQLite locking/shm (`-shm` mmap with 4K expectations on a 16K kernel?), a missing PhotoData dir, or file protection classes / AppleKeyStore (§ SEP). |
| `BTServer` | SIGSEGV crash-loop (thread 2 or 3) | Not investigated. Probably iOS 6 BT stack vs the iOS 10 BT kexts / UART / firmware loading. |
| `backupd` | Aborts: `MKBKeyBagCopyUUID error (-1)` | SEP/keybag: iOS 6 MobileKeyBag uses iOS 6 AppleKeyStore user-client selectors with no shim (FINDINGS §3.1). The emulator log also shows `AppleKeyStore: operation failed (pid 25 sel 17 ret e00002c2)`. |
| `wifiFirmwareLoader` | Exits 1 every 10 s | The iOS 6 loader vs the iOS 10 AppleBCMWLAN kext and firmware layout. Wi-Fi is down. |
| `tccd`, `backboardd`, `coresymbolicationd` | `Bug: 10B350: libxpc.dylib + 60405: 0x54` | libxpc assertion. A possible xpc/launchd mismatch. Check what libxpc+60405 asserts on (errno 0x54 = EOVERFLOW?). |
| ReportCrash | Hits its limit (noted earlier) | Noise from the crash loops. |
| Activation | Expected next: "No SIM" / activation screens | Needs a bypass. lockdownd already short-circuits to `[WildcardActivated]` in the emulator. |

## 6. Fixed this round (for context, don't redo)

- **CommCenter never launched:** iPhone8,4 wasn't in any `LimitLoadToHardware` list. Added to `com.apple.CommCenterLite.plist`, on the phone and in `prepare_se_rootfs.sh` step 3d. That fixed the Setup.app crash loop and the xpcd SIGKILL storm.
- **CoreData accessor-trampoline SIGBUS (accountsd/assetsd):**
  - Cause: a 4K-granular RW data page and RX code page shared one 16K hardware page.
  - Fix v2: allocate 48 KB, then remap the 16K template page at `a16+0x4000`. In `patch_dyld_cache_16k.py` and on the phone; verified that accountsd no longer crashes.
- **ubd** is parked: its plist was moved aside, to restore later.
- **Patch 11 swap translator** corrected (p22, §3.1).

## 7. Known environment facts that cause or hide bugs

- 32-bit tasks get 4K-granular vm maps over 16K pmap pages. Any iOS 6 code that mprotects or remaps 4K-adjacent pages with different protections inside one 16K page gets a single protection. Look for other trampolines or JIT-like code (JavaScriptCore, the objc vtable trampolines in libobjc, `vm_remap` users).
- Kernel patches so far cover: 16K user stack alignment, <16K Mach-O loading, IOSurface sMethods sizes, MIG 2811→2878, IOMFB sel 3/5/9, csops entitlements, `executable_path=` removal, and more. See the patcher comments.
- The emulator (`emu/Inferno`, n69u kernel) reaches backboardd but is very slow and stalls under lldb breakpoints. It shows early empty swaps (swapID 1–5, mask `0x80000007`, bg `0xff000000`). Its screen output is black, so the band can't be reproduced there.

## 8. Requested output from the research loop

For every issue: root cause with evidence (addresses, disassembly, source references), a concrete fix (kernel patch with VA and bytes, dyld cache patch, or rootfs change), and a test that confirms it with one tethered boot. Rank by how likely each one is to stop iOS 6 from booting to a usable UI.
