# Project SkeuSE — iOS 6.1.4 on iPhone SE (2016) Bring-Up & Deployment Guide

## 1. Architecture Summary

Project SkeuSE boots **iOS 6.1.4 (`10B350`, iPhone 5 `armv7s` ARM32 userspace)** natively on the **iOS 10.2.1 (`14D27`, `xnu-3789.42.2~1/RELEASE_ARM64_S8000`) iPhone SE (2016) ARM64 kernel** with native Apple A9 (`S8000` / `S8003`) drivers.

### Verified Emulated Bring-Up State
- **Kernel & A9 Drivers:** Clean boot through TZ1/KPP, `corecrypto.kext` FIPS POST, AMFI/CS bypass, AIC, GPIO, AES, SPI, I2C, MIPI-DSIM, `IOMobileFramebuffer` / `AppleDisplayPipe`, `AppleARMBacklight`, DARTs (`disp0`, `scaler`, `jpeg`, `apcie0..3`), `AppleS8000PCIe`, `AppleNVMeMMU`, `AppleEmbeddedNVMeController` (all 7 S3E NVMe namespaces validated, `Setting NAND status to Ready`), `AppleD2255PMU`, and `AppleSEPManager`.
- **Storage & Filesystems:** XNU mounts `SkeuSE_Root` (`disk0s2`, HFS+); iOS 6.1.4 `fsck_hfs` and `mount_hfs` verify and mount `/` (`disk0s2`) and `/private/var` (`disk0s3`, `Data`) cleanly.
- **Userspace:** iOS 6.1.4 `/sbin/launchd` (PID 1), `/bin/launchctl` (PID 2), `syslogd`, `notifyd`, `configd`, `fseventsd`, `keybagd`, `lockdownd`, `mediaserverd`, `mDNSResponder`, `powerd`, `UserEventAgent`, `installd`, `kbd`, **`backboardd`**, and **`SpringBoard`** all launch and stay running with **zero kernel panics** and **zero CrashReporter logs**.

---

## 2. iOS 6.1.4 -> iOS 10.2.1 XNU Kernel Compatibility Patches

All 20 kernel compatibility patches are verified on both **`N69uAP` (S8000, Samsung A9)** and **`N69AP` (S8003, TSMC A9)** via `tools/patch_kernelcache_se.py` (and applied live in the emulator by `emu/Inferno/hw/arm/apple-silicon/kernel_patches.c`):

| # | Patch | Kernel VA(s) | Root Cause Solved |
|---|-------|--------------|-------------------|
| 1 | **ARM32 Commpage `0xFFFF1000`** | `0xfffffff0070cb694`, `0x70cb6a8`, `0x70cb6bc` -> cave `0x74fb430` | iOS 6 ARM32 reads commpage at `0xFFFF1000`; iOS 10.2.1 maps 16KB commpage at `0xFFFF4000`. Maps at `0xFFFF0000` and offsets `commPagePtr` by `+0x1000`. |
| 2 | **`shared_region_map_and_slide_np`** | `0xfffffff007410e6c`, `0x7410f1c` | Skips `va_uid == 0` check (for host-built HFS+ images) and CS blob verification loop (iOS 6 cache has `cs_sz == 0`). |
| 3 | **`SHARED_REGION_BASE_ARM`** | `0xfffffff007387570`, `0x7387574` | Restores iOS 6's `0x30000000` base / `0x10000000` size for `CPU_TYPE_ARM` so it doesn't collide with iOS 6 `dyld` at `0x2fe00000`. |
| 4 | **`vm_fault_enter` `CS_KILLED` bypass** | `0xfffffff00711ba84`, `0x711bb30` | Prevents `CS_KILL`/`SIGKILL` when faulting patched/unsigned iOS 6 shared cache pages. |
| 5 | **Sub-16KB `mprotect` no-op (pre-alignment)** | `0xfffffff007395af0` -> cave `0x74fb440` | iOS 6 `libsystem_c` (`_create_scalable_zone` and `malloc` postlude guard pages) calls sub-16KB `mprotect`. Intercepted before alignment `EINVAL` so sub-16KB permission-restricting calls return `0` without `SIGBUS` or ASL log floods. |
| 6 | **32-bit `posix_spawn` ABI** | `0xfffffff00738a4c8..0x738a5dc` | iOS 6 `struct _posix_spawn_args_desc` is `0x18` bytes and `_posix_spawnattr_t` is `0x48` bytes with `psa_priority = -100` at `+0x40`, which iOS 10 misread as `POSIX_SPAWN_JETSAM_SET` (`memlimit = 0 MB`). Caps copyins to `0x18` / `0x3c` and zeroes tail fields. |
| 7 | **16KB `user_stack` alignment** | `0xfffffff007388854` -> cave `0x74fb470` | Aligns 4KB-slid `lresult.user_stack` down to 16KB before storing into `proc->user_stack`, fixing `copyout` `EFAULT` -> `SIGKILL` (`OS_REASON_EXEC 6`). |
| 8 | **`<16KB` Mach-O `load_machfile`** | `0xfffffff0073fc1c8` | Bypasses `resid != 0` (`LOAD_BADMACHO`) when 16KB header read exceeds `<16KB` iOS 6 binaries (`/sbin/fsck`, `/sbin/mount`, `/usr/sbin/nvram`). |
| 9 | **`IOSurfaceRootUserClient::sMethods`** | `0xfffffff006e8ce78` (`sel 0/2/4/6/7/13`, `__PLK_DATA_CONST`) | Relaxes `checkStructureOutputSize` on `sel 0/2/4/6/7` (`0x3c8 -> 0xffffffff` for 1352B iOS 6 `IOSurfaceLockResult`) and `sel 13` (`20 -> 0xffffffff` for `s_get_limits`). |
| 10 | **MIG 2811 `IORegistryEntryCreateCFProperties` XML** | `0xfffffff00715ec88`, `0x74c7628` | Routes stubbed MIG 2811 (`kIOReturnUnsupported`) to MIG 2878 (`get_properties_bin`) and skips `OSSerialize->binary = 1` so iOS 6 `IOCFUnserialize` receives valid XML. |
| 11 | **`IOMobileFramebuffer::s_swap_end` 216B->544B** | `0xfffffff006534b74` -> cave `0x6e528c0` (`__PLK_TEXT_EXEC`) | Translates iOS 6's 216-byte `IOMFBSwap` struct (`swapID` -> `[sp,#0x18]`, `surfaceID[0..2]`, `dstRect[0..2]`, `srcRect[0..2]`, `layer_mask`, `flags`) into iOS 10.2.1's 544-byte `IOMFBSwap` struct before calling `IOMobileFramebuffer::swap_submit`. |
| 12 | **`IOMobileFramebuffer::s_get_layer_default_surface` (`sel=3`)** | `0xfffffff006ea8658` (`__PLK_DATA_CONST`), `0xfffffff006534b00` -> cave `0x6e52980` | iOS 6 passes `scalarInputCount=0` while iOS 10.2.1 expects `2` (`surface, layer`). Relaxes `sMethods[3].checkScalarInputCount` to `0xffffffff` and defaults to `(0, 0)` when `scalarInputCount < 2`. |
| 13 | **`csops_internal` `CS_OPS_ENTITLEMENTS_BLOB`** | `0xfffffff00739a684`, `0x739aa18` | Bypasses iOS 10 Sandbox proc-info denial and `CS_VALID` gate so iOS 6 `SecTaskLoadEntitlements` (`backboardd`, `SpringBoard`, etc.) can read signed entitlement blobs via `csops_audittoken`. |
| 14 | **`apple[0]` raw executable path** | `0xfffffff00704a4d6` (`__TEXT.__cstring`, file off `0x464d6`) | NUL-terminates `"executable_path="` so iOS 6 `CFBundle`/`[NSBundle mainBundle]` receives the raw executable path instead of `executable_path=/System/...`. |
| 15 | **`IOMobileFramebuffer::sMethods[9]` VSync notifications** | `0xfffffff006ea86e0` -> cave `0x6e529c0` -> `0x6535b80` | Redirects stubbed `sel=9` (`IOMobileFramebufferEnableVSyncNotifications`, which returned `kIOReturnUnsupported` in iOS 10.2.1) to `0xfffffff006535b80` with `(callback, refcon, type=0, flags=0)`. |
| 16 | **Root fs read-write remount** | `0xfffffff0071bd518` | `mount_common` refuses `MNT_UPDATE` on `MNT_ROOTFS`; iOS 6 `launchctl` runs `mount -vat nonfs` and on failure writes `auto-boot=false` and reboots (display off). `ldrb w8,[x8,#0x71]` -> `mov x8,xzr`. |
| 17 | **mmap "fourk" for sub-16KB file segments** | hooks `0xfffffff007394fc4`, `0x7395624` -> cave `0x74fb480` | iOS 10 truncates `MAP_FIXED` addr/offset to 16KB, so dyld's 4KB-aligned segment maps of 290 iOS 6 dylibs/bundles got wrong bytes (SIGBUS/SIGSEGV in plug-ins). Splits the range into head / 16KB-aligned middle / tail and maps head and tail through the kernel's 4KB pager (flag 4), retrying once after `vm_map_remove` on `KERN_NO_SPACE`. See `docs/IOS6_ROUND2_FIXES.md`. |
| 18 | **Code-signature check of <16KB Mach-O headers** | `0xfffffff0073fc8ec`, `0x73fc8f4` | `parse_machfile` validates the 16KB-rounded header copy against the code directory; for files smaller than 16KB (lsd, filecoordinationd) the sub-pages past `codeLimit` have no hash -> `LOAD_FAILURE` -> exec SIGKILL. Both branches NOPed. See `docs/IOS6_ROUND2_FIXES.md`. |
| 19 | **`pthread_t` at stack top (PTHREAD_T_OFFSET 0)** | pthread.kext `_bsdthread_create`: n69u `0xfffffff006bac1dc`, `0x6bac340`; n69 `0xfffffff006ba71dc`, `0x6ba7340` (`__PLK_TEXT_EXEC`) | iOS 10 places `pthread_t` 0x3000 above stack top; iOS 6 libc frees `[pthread - stack - guard, ...)` on thread exit, which rounds out to 16KB and unmaps the live `pthread_t` (mediaserverd/ubd SIGSEGV). Offset set to 0. |
| 20 | **Misphased `MAP_FIXED` file mappings** | `0xfffffff007395090` -> cave `0x74fb7d8`, `0x7395394`, caveB `0x74fb4c0`/`0x74fb55c` -> cave `0x74fb780` | dyld maps segments whose vmaddr−fileoff isn't a 16KB multiple (after `__DATA` vmsize>filesize); iOS 10 mmap returned EINVAL (`__LINKEDIT` of VirtualAudio/USBEthernetSharing/spd, configd crash). Accept 4KB phase; map via the fourk pager. |

---

## 3. Userspace Compatibility Patches

1. **`dyld_shared_cache_armv7s` (`tools/patch_dyld_cache_16k.py`):**
   - **16KB mapping alignment:** Adjusts the 3 cache mapping headers to 16KB boundaries (`[0]` `0x30000000..0x393b0000` `r-x`, `[1]` `0x393b0000..0x3ae34000` `rwx`, `[2]` `0x3ae34000..0x3c94c000` `r--`, `codeSignatureOffset = 0x0e824000`, `slideInfo = 0`) without moving any bytes in the 244 MB cache.
   - **GCD `_pthread_wqthread` QoS-to-priority trampoline (`0x392ae6a0` -> `0x392a8620`):** Translates iOS 10.2.1 `pthread.kext` QoS classes (`0x21`/`0x19` -> `0 HIGH`, `0x15` -> `1 DEFAULT`, `0x11` -> `2 LOW`, `0x09` -> `3 BG`) back to iOS 6 `libdispatch` `0..3` priority queue indices.
   - **GCD `_dispatch_worker_thread2` all-root-queue drain + `dgq_pending = 0` (`0x3928a7c0` -> `0x392a8660`):** Clears `dgq_pending = 0` on all 8 `_dispatch_root_queues[0..7]` before draining non-empty queues, preventing `dgq_pending` stuck-1 / underflow-(-1) deadlocks in `notifyd`, `syslogd`, `backboardd`, and `SpringBoard`.
   - **IOKit OOL MIG routing (`0x1d58ff2`, `0x1d590a6`, `0x1d59138`, `0x1d591cc`, `0x1d592ac`):** Forces `IOServiceGetMatchingService`, `IOServiceGetMatchingServices`, `IOServiceMatchPropertyTable`, `IOServiceAddNotification`, and `IOServiceAddMatchingNotification` to always use the live OOL MIG variants (`2874`, `2857`, `2859`) instead of inline `<512B` XML variants stubbed with `0xe00002c7` in iOS 10.2.1 XNU.
   - **`Security.framework` `SecTaskLoadEntitlements` (`0x32e8fa6c` -> `0x32ebe090`):** Bridges iOS 6 `SecTaskLoadEntitlements` to `csops_audittoken(CS_OPS_ENTITLEMENTS_BLOB)` and strips XML/plist wrapper tags so `IOCFUnserialize` receives pure `<dict>...</dict>`.
   - **`libsystem_sandbox.dylib` `sandbox_init*` (`0x939b1dc`, `0x939af04`, `0x939b8c8`):** Returns `0` instead of passing incompatible iOS 6 profile blobs to iOS 10.2.1 `Sandbox.kext`.
   - **`IOSurface.framework` selector remapping (`0x34fe4e44..0x34fe68b8`):** Remaps 10 shifted `IOSurfaceRootUserClient` selectors between iOS 6 and iOS 10.2.1 (`Lookup 6->4`, `SetValue 11->9`, `CopyValue/CopyAll 12->10`, `RemoveValue 13->11`, `GetLimits 16->13`, `IncUse 17->14`, `DecUse 18->15`, `SetPurgeable 23->20`).
2. **`/usr/lib/dyld` 4KB-on-16KB plugin mapping fix (`0xdbc4`, `0xcb76`, `0xcc8a`):** Prevents `ImageLoaderMachO::mapSegments` and `_vm_protect` from stripping `PROT_WRITE` from 4KB-aligned `__DATA` segments that share a 16KB hardware page with `__TEXT`/`__LINKEDIT`.
3. **MobileGestalt Capabilities (`/System/Library/CoreServices/SpringBoard.app/`):** Copied `N41AP.plist` (iPhone 5 `640×1136`) to `N66AP.plist`, `N69uAP.plist`, `N69AP.plist`, `N69uDEV.plist`, `N69DEV.plist`, `iPhone8,4.plist`, `iPhone.plist`, and symlinked `MediaToolbox.framework/N69u|N69|N66 -> N41`.
4. **Native Apple A9 GPU & SE Hardware Drivers (`deploy/se_hardware/`):**
   - Extracted native 32-bit `armv7s` Apple A9 GPU userspace stack from iOS 10.2.1 SE (`AGXMetalA9.bundle` + 32 shaders, `AppleMetalGLRenderer.bundle` + `default.metallib`, `Metal.framework`, `IOAccelerator.framework`, `libmetal_timestamp.dylib`), plus SE multitouch (`N69.mtprops`) and Wi-Fi (`C-43452__s-A2`/`A3`) firmware.
   - Reconstructed full runnable `LC_DYLD_INFO` (`rebase` from `dyld_cache_slide_info2`, `bind`, `weak_bind`, `lazy_bind`, `export`) and fixed `LC_DYSYMTAB` via `tools/rebuild_gpu_dyld_info.py` (verified with Apple `dyld_info` with zero malformed warnings).
   - Built 16KB-aligned `armv7s` `/usr/lib/libSkeuSECompat.dylib` (`tools/skeuse_compat.c`) exporting all 18 iOS 10+ symbols (`___NSDictionary0__`, `os_log`, `_os_nospin_lock_*`, `os_activity`, `kdebug_trace_string`, `MGGetBoolAnswer`, `dispatch_queue_*`, `IOSurfaceAllowsPixelSizeCasting`, `fscache_*`), two-level linked only against iOS 6 `libSystem.B.dylib`, `CoreFoundation`, and `libMobileGestalt.dylib`, and rebound those 18 symbols cleanly in `AGXMetalA9`, `AppleMetalGLRenderer`, `Metal`, and `IOAccelerator`.
4. **`/usr/libexec/cc_fips_test`:** Replaced with an exit-0 stub (original saved at `/usr/libexec/cc_fips_test.orig`).
5. **`/etc/fstab`:** Updated for GPT partition layout (`/dev/disk0s2 / hfs rw 0 1`, `/dev/disk0s3 /private/var hfs rw,nosuid,nodev 0 2`).
6. **`/bin/launchctl` (emulator host-built HFS+ only):** Patched 2-byte `bne` at file offset `0x640c` (`0x32d1` -> `0x00bf` `nop`, original at `/bin/launchctl.orig`).

---

### Temporarily disabled features (to bring back later)

| Feature | What was done | Why | How to re-enable |
|---|---|---|---|
| **iCloud documents daemon `ubd`** (`com.apple.ubd`) | `tools/prepare_se_rootfs.sh` step 3c moves `com.apple.ubd.plist` to `/.skeuse_backup/disabled_daemons/` (emulator image too) | Without a network, iOS 6 CFNetwork's synchronous-request wait spins forever and burns CPU (`docs/IOS6_ROUND2_FIXES.md` §4d) | Move the plist back to `/System/Library/LaunchDaemons/` once networking works. **Goal: working iCloud.** |
| Cellular (full CommCenter) | `tools/prepare_se_rootfs.sh` step 3d lets the modem-less `CommCenterLite` load on iPhone8,4 instead | The full CommCenter expects an iPhone5,1 baseband; none would load on the SE at all, which crashed Setup.app (`docs/IOS6_ROUND2_FIXES.md` §4e) | Needs a baseband bring-up for the SE's modem |
| GPU acceleration | iOS 10 GPU userland parked in `/.skeuse_backup/gpu_overlay`, backboardd `CA_NO_ACCEL=1` | ABI mismatch (FINDINGS §2.3–2.6) | Needs a GPU shim; see FINDINGS |

## 4. Custom S8000 Emulator (`emu/Inferno`)

Built from ChefKiss Inferno with custom S8000 (Apple A9) bring-up additions:
- **A9 Twister CPU (`target/arm/apple-silicon/a9.c`, `a9.h`):** Added `HID0`, `HID1`, `HID2`, `HID6` sysregs required for XNU `ERET` into AArch32 EL0.
- **S8000 DART v0 & NVMeMMU (`hw/arm/apple-silicon/dart.c`, `hw/block/apple-silicon/nvme_mmu.c`):** Implemented S5L8960X/S8000 DART v0 registers, `vm-offset` (`0x80000000`) translation, DRAM passthrough, and `AppleNVMeMMU` TCB->SGL translation.
- **S3E NVMe + PCIe MSI (`hw/nvme/ctrl.c`, `hw/nvme/ns.c`, `hw/pci-host/apcie.c`, `hw/intc/apple_aic.c`):** Added 8-vector MSI, 64-byte SQES (`iosqes=6`), MSI doorbell at `0xbffff000`, edge-triggered MSI IACK, and S3E NAND capacity reporting across all 7 namespaces.
- **DeviceTree (`hw/arm/apple-silicon/boot.c`):** Pruned `dock,9pin`/`dock,0pin`/`iap` to prevent `IOAccessoryManager` NULL deref.

### Running the Emulator
```bash
# Standard clean boot:
/Users/elywright/SkeuSE/tools/run_emu.sh

# With AArch32 exec/spawn/mount/fault tracing enabled:
SKEUSE_TRACE=1 /Users/elywright/SkeuSE/tools/run_emu.sh

# Per-process AArch32 syscall trace (thread id, r0-r3, r7 frame-chain backtrace):
SKEUSE_SYSTRACE=lsd,backboardd,SpringBoard /Users/elywright/SkeuSE/tools/run_emu.sh
# Kernel debug traps (see docs/IOS6_ROUND2_FIXES.md):
#   SKEUSE_LOADFAIL_BRK=1  brk on Mach-O loader LOAD_FAILURE sites
#   SKEUSE_SIGKILL_BRK=1   spin on psignal_internal(SIGKILL); attach gdb, break 0xfffffff0074fb708

# Editing the hybrid disk image on macOS:
python3 /Users/elywright/SkeuSE/tools/gpt_mode.py 512 /Users/elywright/SkeuSE/work/emu_disk/skeuse_hybrid.img
# (attach, mount, edit, unmount, detach)
python3 /Users/elywright/SkeuSE/tools/gpt_mode.py 4k /Users/elywright/SkeuSE/work/emu_disk/skeuse_hybrid.img
```

---

## 5. Physical iPhone SE (2016) Deployment Artifacts & Next Steps

### Ready-to-Boot Artifacts in `deploy/`
- `deploy/kernelcache.skeuse.n69u.raw` — Patched iOS 10.2.1 kernelcache for **N69uAP (S8000, Samsung A9)** (all 15 patches applied)
- `deploy/kernelcache.skeuse.n69.raw` — Patched iOS 10.2.1 kernelcache for **N69AP (S8003, TSMC A9)** (all 15 patches applied)
- `deploy/DeviceTree.n69uap.raw` / `deploy/DeviceTree.n69ap.raw` — Decrypted iOS 10.2.1 SE DeviceTrees
- `deploy/se_hardware/` — Native 32-bit `armv7s` Apple A9 GPU driver stack (`AGXMetalA9.bundle`, `AppleMetalGLRenderer.bundle`, `Metal.framework`, `IOAccelerator.framework`, `libmetal_timestamp.dylib`, `GLEngine.bundle/GLEngine`), plus SE multitouch (`N69.mtprops`) and Wi-Fi (`C-43452__s-A2`/`A3`) firmware
- `tools/patch_kernelcache_se.py` — Reproducible 20-patch kernelcache patcher
- `tools/patch_dyld_cache_16k.py` — Reproducible `dyld_shared_cache_armv7s` patcher (16KB mappings, GCD QoS, IOKit OOL, SecTask, sandbox_init, IOSurface selectors, IOMFB VSync type=5)
- `tools/patch_dyld_4k.py` — Reproducible `/usr/lib/dyld` 4KB-on-16KB plugin mapping patcher
- `tools/prepare_se_rootfs.sh` — One-command rootfs preparer (runs all userspace patches + overlays `deploy/se_hardware/` + capabilities + fstab)

### Testing on a Physical iPhone SE (checkm8 / pongoOS / iCore)
1. **Determine your SE's SoC variant:** Check ECID/board config (`N69uAP` = Samsung S8000, `N69AP` = TSMC S8003) and select the matching `deploy/kernelcache.skeuse.*.raw` and `DeviceTree.*.raw`.
2. **Prepare rootfs partition on device (dual-boot via SSH ramdisk):**
   - Create a dedicated HFS+ root partition (e.g. `disk0s1s3`) and data partition (`disk0s1s4`) on the SE's NVMe NAND without touching your main iOS installation.
   - Extract iOS 6.1.4 (`iPhone5,1_6.1.4_10B350_Restore.ipsw`) rootfs preserving `root:wheel` ownership (`tar` / `asr`).
   - Run `./tools/prepare_se_rootfs.sh <mounted_ios6_rootfs> /dev/disk0s1s3 /dev/disk0s1s4` (which patches `dyld_shared_cache_armv7s`, patches `/usr/lib/dyld`, overlays `deploy/se_hardware/` with the native 32-bit `armv7s` Apple A9 GPU stack + multitouch + Wi-Fi firmware, installs `N69uAP`/`N69AP`/`iPhone8,4` capabilities, stubs `cc_fips_test`, and writes `/etc/fstab`).
   - Keep all LaunchDaemons enabled and ensure `com.apple.backboardd.plist` has **no** `CA_ENABLE_OGL=0` / `CA_NO_ACCEL=1` overrides so `OpenGLES.framework` automatically discovers `IOAcceleratorES` -> `AppleMetalGLRenderer` -> `AGXMetalA9` for full native A9 hardware acceleration.
3. **Boot via checkm8 + pongoOS / iCore:**
   - Enter DFU mode and exploit with `checkm8` (`ipwndfu` / `gaster` / `pongoOS`).
   - Load the patched kernelcache (`kernelcache.skeuse.n69u.raw` or `.n69.raw`) + matching DeviceTree with boot-args:
     `rd=disk0s1s3 -v debug=0x14e keepsyms=1 amfi_get_out_of_my_way=1 cs_enforcement_disable=1`
   - Connect a DCSD / Lightning serial cable to observe live verbose boot output.
