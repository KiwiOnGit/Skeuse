# Skeuse TODO: iOS 6.1.4 on iPhone SE (n69)

See [WORKING.md](WORKING.md) for what already works. Open work collected from [docs/], [TODO.md](TODO.md), [docs/], `docs/` and on-device testing.
Last updated Dec 7. **Current tested kernel: `work/se_boot/kernelcache.skeuse.n69.p29_r10_aop_aes.img4`** (unified next-boot kernel ready: **`work/se_boot/kernelcache.skeuse.n69.p29_r10_aop_a64_aes.img4`**, built in one command via `tools/build_kernel_se.sh`). Confirmed live on device: **Wi-Fi**, **Bluetooth + AirPods**, **AOP/M9 Motion Sensors (Rotation + Compass)**, **Cydia + Substrate + PreferenceLoader + Tweaks (StatusColor)**, **Microphone + Voice Memos (records/saves/plays back)**, **Camera ISP (`H6ISP.mediacapture` BGRA live preview + `StillImageCaptureNow` verified E2E PASS + `H264H2.videoencoder` verified PASS & Apple VT decode 3/3)**, and **GPU Milestone 1 Stage A PASS (`AGXG5P_C0`, `1339 MB`) + Milestone 2 100% staged**. Default safe kernel without opt-in keychain shims: `kernelcache.skeuse.n69.p29_r9.img4`.

Legend: **P0** breaks basic use · **P1** breaks major features · **P2** hardware/features · **P3** polish/log spam

---

## 0. Deploy and test what's already done (round 4)

- [x] Round 4 deployed to the phone (QuartzCore 43/0d/0d, USB config, itdbprep parked; clean reboot).
- [x] Home screen and clean labels/alerts confirmed on p28a. Still to check: USB enumeration, battery icon, no epoch-0 timestamps (gettimeofday).
- [x] **HID button fix confirmed on the phone (Dec 6, p28h + IOHIDLib unlock): Home and volume buttons work.** Power works too (holding it shows "slide to power off"); a press does nothing only because of our SBDontLockEver pref. **Deployed and confirmed Dec 6:** Power locks, Home/Power wake, slide to unlock works. Auto-lock can be set normally now. removes SBDontLockEver/SBDontDimOrLockOnAC/SBDisableIdleSleep/SBDisableAutoDim (auto-lock stays Never); staging and prepare_se_rootfs.sh 5b already updated. Original notes: Cause found: QueueSize=0 sensors (temperature sensors, gas gauge) got no IOHIDEventQueue. IOConnectMapMemory then failed, and iOS 6 IOHIDLib's `IOHIDEventServiceClass::start` returned with `_queueLock` still held, so the next `open` deadlocked backboardd's HID thread. Fixes: kernel p28h (`::start` always allocates a 16K queue) and the cache's IOHIDLib branch to the unlock path (0x284850, in deploy_round6). If backboardd still hangs after `ALS: open`, boot `p28s_seatbelt`.
- [x] CrashReporter cleared (106 logs moved to `/private/var/.skeuse_backup_round4/crash_old/`).
- [x] p28a: the lock screen turned off after 9 s (lock-screen idle timer). SpringBoard no-lock/no-dim prefs written to the phone and to `prepare_se_rootfs.sh` 5b. **Verified:** boots to the unlocked home screen and stays on.
- [x] **Jailbreak (round 8b/9/10): Cydia + OpenSSH + Cydia Substrate + PreferenceLoader + Tweaks working live on device.** Live SSH over USB (`iproxy 2222 22`, `ssh -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa -p 2222 root@localhost`). Cydia black screen fixed in `p29_r9` (`IOSurfaceSendRight::sMethods[0].count1`), `/usr/libexec/cydia/firmware.sh` (`uname -p` fallback) generates `firmware` (`6.1.4`), 79 `gsc.*`, and 5 `cy+*` virtual dpkg packages, `fat32` kernel patch (`exec_fat_imgact`) fixes `Killed: 9` on fat `[armv6/v7, arm64]` Cydia maintainer scripts (`mobilesubstrate` `extrainst_`), and `/usr/sbin/skeuse_patch_substrate` + `/etc/apt/apt.conf.d/99skeuse-substrate` + `com.skeuse.substrate.plist` (`launchctl setenv DYLD_INSERT_LIBRARIES`) keep 4K-aligned tweaks (verified with **StatusColor** in Settings + SpringBoard) working across Cydia upgrades/reinstalls and reboots!
- [x] **P0 USB: FIXED, confirmed Dec 6 on p28z: the Mac enumerates the phone (PID 0x12a8), usbmuxd lists it, lockdownd answers (ProductVersion 6.1.4, 10B350).** stdMuxPTPEthValIDA was a copy of standardMuxPTP. Its PTP interface needs ptpd, which can't register on iOS 10 (IOUSBDeviceInterfaceUserClient selector 8: 2 vs 3 scalars), so IOUSBDeviceController never starts the stack and D+ stays low. It is now a copy of standardMuxOnly (AppleUSBMux only). Test: `idevice_id -l`. Old notes:  (the Mac sees no device; kernel says "cable connected, but don't have device configuration yet"). The plist entry didn't fix it. Check configd's USBDeviceConfiguration bundle and the iOS 6 ↔ iOS 10 IOUSBDeviceController user-client ABI.
- [x] Battery icon filled; clock correct (US Pacific).
- [x] Epoch-0 timestamps: iOS 6 `___gettimeofday` stub overwrote the kernel's timeval. Fixed (round 5).
- [x] **P3** `nfsconf` exits 2 and `lskdrl` exits 102 — **FIXED (Round 10):** parked both in `prepare_se_rootfs.sh` and live on SE (`com.apple.lskdd` on-demand MachService kept intact).
- [x] **P2 Mail** — **CONFIRMED FIXED (`p28h` `seatbelt`):** `MobileMail` runs continuously with zero SIGKILLs; obsolete `SBDisableMailAutoLaunch` removed from `prepare_se_rootfs.sh`.
- [x] **P3 Battery voltage log:** verified harmless early-boot race (`BOOT_TIME + 8s`, before first PMU sample; never fires again).
- [x] Boot with p28/p29 and test (all verified live on SE: QuartzCore labels/alerts, HID buttons/HUDs, Power/Home lock & wake, Battery %, Keychain AES/AKS, USB `idevice_id`, normal Auto-Lock restored in `prepare_se_rootfs.sh`).

---

## 0b. App test results (Dec 6, user testing on p28a + round 5)

- [x] **Mail** (`MobileMail`): **FIXED by `p28h` `seatbelt`** — running stably with zero crashes; obsolete `SBDisableMailAutoLaunch` removed from `prepare_se_rootfs.sh`.
- [x] **Calendar** (`MobileCal`): **FIXED by `p28h` `seatbelt`** — launches and stays alive with zero crash logs (`Calendar.sqlitedb` healthy).
- [x] **Photos** (`MobileSlideShow`): **Root causes fixed** (`assetsd` clean with `_sandbox_check`, `Photos.sqlite` populated with 23 assets, `seatbelt` fixes `GSCapabilities` timeout). Needs quick tap to confirm UI.
- [ ] **Maps:** No longer sandbox-killed (`p28h` `seatbelt`), stays alive; canvas needs GPU Milestone 2 (OpenGL ES) + an iOS 6 `GeoServices` tile proxy (`gspa21.ls.apple.com` times out).
- [ ] **AssistiveTouch → Lock Screen does nothing.** Most likely our own `SBDontLockEver` pref, which blocks all locking. **Leave it this way until the hardware buttons work (HID):** if the screen locks and goes dark, there's no Home or power button to wake it (touch can't), so you'd be stuck until a forced reboot. Once HID works, remove SBDontLockEver and let the AssistiveTouch lock work again.
- [x] **Bluetooth WORKS (Round 9, Dec 6):** Extracted `BCM43452A2` ("Hans") HCDs into `/etc/bluetool/` + `n69ap`/`n69uap` `.boot.script`, `.init.script`, `.deepsleep.script`, unparked BT LaunchDaemons, and fixed Keychain `aks_wrap` (`sel 10/11`). Settings → Bluetooth toggles ON, discovers devices, and **AirPods connect and play sound!**
- [x] **Wi-Fi WORKS END-TO-END (Round 9, Dec 6):** `skeuse_wifiloader`, `wifid` scanning (`p29_r9` `SCAN_RESULT` `sp+#0xb0`/`31` fix), WPA2 association (`Completed Apple80211AssociateAsync (0)`), Keychain password save (`aes_0x835` + `aks_wrap`), DHCP (`192.168.1.7`), and Global IPv4/DNS (`CaptiveNetworkSupport.bundle/Info.plist` `Enabled = false` so `en0` is no longer pinned to `PrimaryRank = Never`) all work live — `scutil -r apple.com` = `Reachable`, `resolver #1 = 192.168.1.1`!
- [x] **Audio volume & Codec routing (`VirtualAudio.r10`, Round 10 — LIVE & VERIFIED):** `Device_Codec_Aspen` loads cleanly, hardware HID volume buttons work, and `AVSystemController` `getVolume`/`setVolumeTo` verified live over SSH (`1.000 -> 0.500`, `ok=1`).
- [x] **Data volume expanded to 12.5 GB (`disk0s1`, iOS 15 removed, Dec 6):** Confirmed `About` shows 12 GB.
- [x] **Notes & SMS databases verified live on disk via SSH:** `/var/mobile/Library/Notes/notes.sqlite` (`72K`, `mobile:mobile`) and `/var/mobile/Library/SMS/sms.db` (`116K`, `mobile:mobile`).

## 1. Kernel

- [x] **P0 Sandbox.kext seatbelt-profiles: confirmed fixed (p28s/p28h/p29).** `MobileMail` and `assetsd` no longer SIGKILL/crash-loop.
- [x] **P2 Multi-plane YUV IOSurface (`p29_r9`):** 16-word `IOSurfaceClient::get_info` cave (`0xfffffff0064d264c -> 0xfffffff006e53300`) emits iOS 6 `0x28`-stride planes + `plane_shared_ro` directly from kernel `IOSurface::planes` (`0x50`).
- [x] **P2 IOSurface seed (`tools/patch_dyld_cache_16k.py`):** 4-byte DSC patch added (`0x4fe5112`: `8068->4068`, `0x4fe522c`: `8268->4268`, `+8 -> +4`); ready to deploy on next DSC update.
- [x] **P2 Camera ISP (Milestone 1 + Milestone 2 LIVE, Round 10!):**
  - **Milestone 1 PASSED (`EXIT=0`):** `skeuse_camtest` captured crisp full-color 1280×720 AE/AWB/CAF frames from rear `IMX247` (`0x0247`) with zero kernel patches.
  - **Milestone 2 LIVE (`H6ISP.mediacapture` + 3-byte `Celestial` DSC patch + `N69/AVCaptureSession.plist` `HDR=false`):** Both rear `IMX247` (`cfgIdx=5` + FES) and front `OV9762` (`cfgIdx=0`) stream 2,500+ consecutive frames (`qcnt=0`, zero crashes) into stock `Camera.app`. Added fast NV12→BGRA8888 output for live viewfinder preview under `CA_NO_ACCEL=1` + `CFNumber` 3A metadata (`AEStable`/`AFStatus=4`) + `AFOperationCompleted` fix + 2-byte `Celestial` SW JPEG fallback (`0x03e0092e`). All 8 N69 setfiles + `adc-poseidon.bin` wired into `prepare_se_rootfs.sh`.
  - [x] **Video Recording (`H264H2.videoencoder`, Round 10 — LIVE & VERIFIED!):** Built pure 32-bit `armv7s` `/System/Library/VideoEncoders/H264H2.videoencoder` (`tools/ondevice/h264h2_videoencoder.c`, zero DSC/kernel patches) exporting `H264H2EncoderRegister` (ITU-T H.264 Baseline Profile Level 3.1 `I_PCM`, accepts `'BGRA'`/`'420f'`/`'420v'`). Verified live via `VTCompressionSessionCreate('avc1')` + `EncodeFrame` (`EXIT=0`) and bit-exact Apple `VTDecompressionSession` decode (`3/3` frames, `status=0`)! Wired into `tools/ondevice/build.sh` and `tools/prepare_se_rootfs.sh`.
  - [x] **Live E2E Verification (`H6ISP.mediacapture`, Round 10):** Verified live on SE via `skeuse_cam_e2e` (`EXIT=0`): rear `IMX247` streams `640x480` `'BGRA'` frames with valid `CFNumber` 3A metadata (`AEStable=1`, `AWBStable=1`, `AFStable=1`, `AFStatus=4`, `AELimitsReached=0`) and delivers `'BGRA'` still frames to `StillImageBufferQueue` on `StillImageCaptureNow`!
- [ ] **P2 Video HW codec:** iOS 6 looks for `AppleVXD375`/`AppleVXE380`; n69 has `AppleVXD393`/`AppleAVE`. Playback falls back to software decode, and recording fails.
- [ ] **P2 AppleJPEGDriverUserClient** (`0xfffffff006edecf8`) enforces 64-bit struct sizes (falls back to software libjpeg).
- [x] **P1 AES + AKS Keychain (opt-in `--enable aes_0x835,aks_wrap`, confirmed live in `p29_r9_aes`):** `AES_CAVE` remaps unregistered S8003 handle `0x835` -> fixed 128-bit custom key, and `AKS_WRAP_CAVE` (`0xfffffff006e53380`) implements `sel 10` (`KeyWrap`) + `sel 11` (`KeyUnwrap`). Fixed Wi-Fi password saving and Bluetooth `LE Security Manager`! (Kept opt-in in `patch_kernelcache_p28.py`.)
- [ ] **P1 AppleKeyStore sel 22** (keybagd `unregister_backup_bag` / `backupd`): implemented as opt-in `--enable aks_sel22` in `patch_kernelcache_p28.py` (off by default).
- [x] **P2 HID "Unknown event 13" (`p29_r10_aop_aes`):** 0 occurrences in current boot syslog (`Dec 7 00:34` onward).
- [x] **P2 `task_name_for_pid` (`p29_r10_aop_aes`):** 0 `Unable to obtain a task name port right` errors in current boot syslog (`Dec 7 00:34` onward).
- [ ] **P3 IOMFB sel 17** `SetGammaTable` (0xc00 vs 0xc0c), **sel 21 / 32** (NEW_FINDINGS §4.6).
- [x] **P3 launchd `memorystatus_control`: CONFIRMED FIXED LIVE (p28y/p29):** 0 `memorystatus` errors across entire `/var/log/system.log`.
- [x] **P3 ReportCrash SIGSYS (`Bad system call: 12`, stackshot -308): CONFIRMED FIXED LIVE (p28z/p29):** 0 `ReportCrash` SIGSYS crashes across entire `/var/log/system.log`.
- [ ] **P3** Remove the p25 panic-header newlines diagnostic (fo 0x1c009..0x1c024) once it's no longer needed.

## 2. dyld shared cache (`tools/patch_dyld_cache_16k.py`)

- [x] **P1 assetsd SIGABRT crash-loop:** confirmed fixed (`_sandbox_check` stub at `0x3939b1f0`; `assetsd` no longer crash-loops).
- [x] **P1 libobjc `_imp_implementationWithBlock`:** fixed in `patch_dyld_cache_16k.py` and verified active on device (48 KB/16K-page cave at `0x38e74104`).
- [x] **P1 SecTaskLoadEntitlements:** confirmed fixed on device (`0x2e8fa06 -> 00 20 00 bf`, 0 `e00002e2` hits).
- [x] **P1 JavaScriptCore:** fixed in `patch_dyld_cache_16k.py` (`_getpagesize -> 0x4000`) and verified active on device.
- [x] **P1 CoreData `@dynamic` Accessors v3 (Round 10, `patch_dyld_cache_16k.py`):** Fixed `vm_remap` 16K truncation of Template 1 (`0x30fe1001`, ALL `@dynamic` `NSManagedObject` getters/setters!) + `-0x4000` RW slot stride (`0x30f20304`, `0x30f20376`, `0x30fe0006`, `0x30fe100a`). Fixes VoiceMemos saving/VU meter and every CoreData app OS-wide; ready to deploy with updated DSC!
- [x] **P3 `libxpc + 60405: 0x54` log spam — FIXED (Round 10, `patch_dyld_cache_16k.py`):** 2-byte patch at `0x093abbea` (`08bf -> 00bf`) keeps `_proc_importance_assertion_complete` running while suppressing `__os_assumes_log(EOVERFLOW)` spam across all daemons.

## 3. Daemons and rootfs (`tools/prepare_se_rootfs.sh`)

- [x] **P2 BTServer / Bluetooth (Round 9, Dec 6):** FIXED & LIVE — `BCM43452A2` HCDs + `/etc/bluetool/<product-id>.{boot,init,deepsleep}.script` + unparked LaunchDaemons + `aks_wrap`. AirPods connect and play audio!
- [x] **P2 wifiFirmwareLoader (`skeuse_wifiloader.c`):** working on device (`FirmwareLoaded now: 1`).
- [x] **P2 Audio & Mic (Round 10 — +20 dB gain live, CoreData save fix built):** `VirtualAudio.r10` (`0x1773cc`: `+21 -> +32 dB` CS42L71 hardware PGA max) + `/Library/Audio/Tunings/N69/VAD/` (`+9.0 dB` `AUNBandEQ` pre-limiter boost on 4 mic austrips) deployed live and wired into `prepare_se_rootfs.sh`. Hardware mic captures real speech cleanly (~30 dB SNR); VoiceMemos CoreData save + VU meter fixed by CoreData v3 DSC patch above (ready to deploy).
- [ ] **P2 Sensors:** change the CoreLocation/CoreMotion board IDs to N69, and the locationd model table (fo `0x38a07d`). That table has no direct pointers, so confirm what the swap selects before patching.
- [ ] **P2 iCloud:** re-enable `ubd` once networking works (parked in `.skeuse_backup/disabled_daemons/`). The CFNetwork no-network busy-loop needs a fix first.
- [ ] **P2 Cellular:** full CommCenter and baseband bring-up for the SE modem (currently CommCenterLite). Expect "Searching..." until then.
- [ ] **P2 lockdownd FairPlay/certificates:** `create_cesm_context`, `extract_cesm_certificate -42032`, `retryFairplay: Could not find context in ark`. App Store and iTunes will need this.
- [x] **P2 Wi-Fi stack (Round 9/10, `p29_r9`/`p29_r10`):** `wifid` power/scan/associate/DHCP/DNS all working end-to-end (3-bar status icon, Safari, Cydia downloads).
- [ ] **P3 lockbot** `switch_user: Could not reset setreuid/setregid to 0` (harmless, logged on lockdownd client teardown).
- [x] **P3 lskdrl** — parked in Round 10 (`prepare_se_rootfs.sh` and live on SE).
- [ ] **P3 kbd** `Timed out trying to acquire capabilities data`; mediaserverd `GSCapabilities` shared memory missing (one-shot early boot).
- [x] **P3 Battery voltage log (`UserEventAgent`):** verified harmless one-shot early-boot timing race (`BOOT_TIME + 8s`, before PMU first sample; never fires again).
- [x] **P3 `AdditionalLanguages.plist`, `purplebuddy` (`SetupVersion=3`), normal Auto-Lock, and `$ROOT -> $REPO` fix:** all wired into `tools/prepare_se_rootfs.sh` for clean fresh installs on every SE!
- [ ] **P3 iaptransportd** `IOAccessoryManagerRevokeHighCurrent` error; IOAccessoryDock9Pin console spam.
- [ ] **P3 itdbprep:** parked. Restore it if iTunes media sync is ever wanted.
- [x] **P3 CaptiveNetworkSupport:** cleanly disabled (`Enabled = false` in `Info.plist`; `configd` skips it cleanly with zero wrong-arch load failure, and fixes Wi-Fi Global IPv4 routing).
- [ ] **P3 Thermal (CLTM):** passive (`thermal model not present for this device`); intentionally left passive rather than copying N41 watchdog thresholds (risk of false thermal shutdown). Phone stays only slightly warm.

## 4. GPU / rendering

- [x] **P1 GPU acceleration — Milestone 1 (Stage A) + Milestone 2 (Stage B1 Blit + Stage B2 Hardware A9 Clear) PASSED LIVE ON A9 HARDWARE (`p29_r10_aop_a64_aes`, `EXIT=0`)!**
  - **Root causes fixed:**
    1. `-marm` in `tools/build_compat.sh` (fixed `libSkeuSECompat.dylib` `SIGSYS`).
    2. `dyld_shared_cache_arm64` moved onto rootfs `/System/Library/Caches/com.apple.dyld/` (xnu `shared_region_map_and_slide_np` returns `EPERM` if off-rootfs on `/private/var`).
    3. 16-byte aligned `_CFRuntimeCreateInstance` shim in `tools/skeuse_compat.c` rebound into `IOAccelerat10` via `tools/link_se_gpu_compat.py` (fixed `EXC_ARM_DA_ALIGN` `SIGBUS` on `ldrexd` at `IOAccelDevice+0x248` caused by iOS 6's `0x...4` CF allocation offset).
  - **Live verified:** `com.skeuse.mtlcd` daemon running (`MTLCompiler` loaded on `arm64`), `MTLCreateSystemDefaultDevice()` = `'Apple A9 GPU'`, `[dev newCommandQueue]` OK, **Stage B1 Blit** (`status=4`, `0x5a5a5a5a` verified), **Stage B2 Clear** into `IOSurface` (`status=4`, `0xff00ff40` verified — **`*** HARDWARE A9 GPU CLEAR VERIFIED! ***`**).
  - [x] **Milestone 3 (OpenGL ES 2.0 → Metal — PASSED LIVE ON A9 HARDWARE, `EXIT=0`!):**
    - Extracted & reconstructed un-shadowed iOS 10 `armv7s` GL-on-Metal stack (`OpenGLE1`, `GLEngin1`, `libGFXShar10`, `libGLProgrammabilit1`, `AppleMetalGLRenderer`) via `tools/extract_gles10.py` + `tools/rebuild_gpu_dyld_info.py --gles10` + `tools/link_se_gpu_compat.py`.
    - Built `tools/compact_gpu_dylib.py` to eliminate 436 MB DSC virtual-address gaps across all 8 GPU/GL dylibs (**2.35 GB → 6.5 MB total VA**!), relocating Thumb-2 `movw/movt + add pc`, ARM `__picsymbolstub4`/`__stub_helper`, rebase pointers, and export tries.
    - **Live verified (`skeuse_glestest`, `EXIT=0`):** `GL_VENDOR = Apple Inc.`, `GL_RENDERER = Apple A9 GPU`, `GL_VERSION = OpenGL ES 2.0 Metal - 38.3`, FBO `glClear` (`0xFF00FF40`, `err=0x0`), and **live GLSL ES 2.0 vertex+fragment shader compile, link, and hardware quad draw** (`0xFF8000FF`, `err=0x0`)! Wired into `tools/prepare_se_rootfs.sh` and `tools/deploy_gpu_m3.sh`.
  - [ ] **Milestone 4 live on the phone (Dec 7, backboardd `CA_NO_ACCEL=0` + `CA_ENABLE_OGL=1`, DSC un-shadows OpenGLES): composites on the A9 but small layers shear diagonally, the UI runs ~1 min behind, and the log repeats `CoreAnimation: rendering error 500`.** Root cause: iOS 6 QuartzCore uploads layer bitmaps with `pixelStorei(GL_UNPACK_ROW_BYTES_APPLE 0x8A16, rowBytes)` + `GL_UNPACK_CLIENT_STORAGE_APPLE 0x85B2` through the GL dispatch (`+784` pixelStorei, `+1208` texImage2D, `+1232` texSubImage2D = GLEngine slots `0x30c/0x4b4/0x4cc`). iOS 10 GLEngine's full pixelStorei accepts and drops `0x8A15..0x8A18`; its ES2 variant rejects both with `GL_INVALID_ENUM` (= error 500). Padded rows are read as packed → shear (640 px full-width images have no padding, so they look right). **Fix live and confirmed by the user (Dec 7): renders correctly, no error 500.** `tools/skeuse_gl_rowbytes.c` (in libSkeuSECompat) swaps the 10 GLEngin1 dispatch-source pointers (UUID + every value checked, all-or-nothing) for wrappers that track row bytes per context and repack padded uploads. Deploy/revert: `tools/deploy_gpu_m4_rowbytes.sh push|check|revert`.
  - [ ] **M4 compositing extremely slow (~1 fps)** (user, Dec 7). **Cause confirmed**: iOS 6 `IOMFBDisplay` reuses the on-screen surface for single-shape updates (QuartzCore 0x32df87d8); AppleMobileADBE0's read fence makes each AGX write wait the full 1 s. **Fix ready, not on the phone yet:** 4-byte DSC patch (0x2df87d6 `33d1->33e0`, 0x2df8852 `0529->0121`), in `patch_dyld_cache_16k.py` and the staging cache; deploy from the ramdisk: `tools/deploy_gpu_m4_frontbuf_rd.sh <sock> [revert]` (the live `tools/deploy_gpu_m4_frontbuf.sh` copy-and-rename failed safely: system partition full, ENOSPC). the 2nd site 0x2df9df8 is the mirroring path, left alone. Profiler `tools/skeuse_prof.c` crashed backboardd (SIGBUS: 4-byte-aligned u64 under `ldrexd`); fixed locally (aligned(8)), phone copy inert while `/private/var/tmp/skeuse_prof` is absent.
    - Dec 7 03:38 update: front-buffer patch confirmed live (33e0/0121) but still slow. dmesg (4 KB ring) is flooded by `AppleKeyStore: operation failed (pid 32 sel 2)`, so "0 fence timeouts" is not conclusive. Next: (a) kernel `p29_r10_aop_a64_aes_f8` (= live kernel + IOFence::blockingWait 1000 -> 8 ms, `tools/patch_kernelcache_fence.py`, `build_kernel_se.sh --fence-ms`), (b) 7 shifted IOSurface selectors incl. BindAccel 14->12.
    - Dec 7 03:50: selector fixes deployed; `_f8` kernel = fast but uneven motion (no tearing); dmesg still full of timeouts in runs on one surface (5x5, 6, 7x4) -> the display's read fences are stale, never completed. Next test: `p29_r10_aop_a64_aes_f2q` (2 ms + no IOLog/dumpFences, `--fence-quiet`). Real fix still open: why AppleMobileADBE0 never completes read fences for iOS 6 swaps (suspect the p25 #11 s_swap_end 216->544 B translation / swap-complete path).
    - Dec 7 (later): `_f2q` = smoother, still a bit uneven. Kernel trace (iOS 10 AppleMobileADBE0) rules out the translator and the display: #11 maps iOS 6 0xb8 layer mask -> iOS 10 0xa0 (`[swap+328]`) correctly (iOS 6 SwapBegin clears ids+masks, SetLayer sets mask bits); fences are added at submit (0x653be50), handed to the display on promote (0x653c99c moves `swap+232+8i` -> `display+2288+8i`), completed when the next swap replaces that layer (0x653c6b4) or the swap is dropped (0x653c7e0). Stock iOS 10 also adds them blocking (flags bit0 only with the debug fake-benchmark timer `[display+0xc98]` or `[display+0xae4]` bit4). swap_wait (0x6539d54) returns NotReady while a swap is in flight, queued or displayed, which matches iOS 6 reap_slots. So the read fence is correct and the 4 KB dmesg ring means "~10 timeouts" = every frame: QuartzCore renders (or emits a GPU write via AppleMetalGLRenderer) into the surface the display still holds, runs of the same id (5x5) included. Which path is not settled statically -> opt-in swap trace `tools/skeuse_swaptrace.c` (wraps QuartzCore's pre-bound IOMFB pointers; `tools/deploy_gpu_m4_rowbytes.sh trace`, decode with `tools/decode_swaptrace.py`): frame intervals, surface per swap, SwapWait results.
    - Dec 7 04:27 live trace (r13, `work/gpu_m4_prof/trace_20261207_042605`): 0 of 1522 swaps reuse the previous surface (5/6/7 rotate cleanly), 0 swap errors, but animation locks into 3 frames per 4 vsyncs (45 fps, End->End 40.9/9.3/16.7 ms): the 1st frame of each triplet follows a skipped vsync and spends ~7.5-8.8 ms between SwapWait and SwapBegin (others 0.2-0.9 ms). r13 scouts: VSync ABI/timestamps clean; IOAcceleratorFamily2 (real one at 0xfffffff006b36cfc, not R12's 0x6e4294c) fences only write-flagged resources; only non-debug path binding the displayed surface is OGLDisplay::collect (0x32df6784). Open: is the ~8 ms inside GPU submit (4 x 2 ms fence timeouts) or CPU? `skeuse_swaptrace.c` now also times Metal's IOAccelCommandQueueSubmitCommandBuffers (lazy ptr 0x1d0f81cc) -> rerun `trace`.
    - **Dec 7 05:17 root cause:**
      - iOS 6 QuartzCore never glFlush()es before SwapBegin: 1 gldFlushContext in 2450 frames. PowerVR kicked the render on every framebuffer change; AppleMetalGLRenderer `gldUpdateDrawFramebuffer` only ends the pass.
      - So 2 of 3 frames were swapped with **no GPU submit** (the screen showed a 3-frame-old image).
      - Every 3rd frame, `gldFinishObject` flushed the whole batch and its submit blocked ~5.6 ms on the display read fences.
    - **Fix live since Dec 7 05:29: `tools/skeuse_ca_flush.c`** (libSkeuSECompat; backboardd only; off switch `/private/var/tmp/skeuse_no_caflush`).
      - It owns QuartzCore's SwapBegin pointer and calls the renderer's gldFlushContext for the CA thread's GL context first.
      - gld* entry points are wrapped via libGFXShar10's `_dlsym` slot plus a small registry shared with the trace.
      - Result (trace_20261207_052948): 1950 submits in 1962 frames, submit median 0.27 ms (was 5.6), gldFinishObject 0 ms (was 7.9), no 3-vsync gaps.
      - Frames now run 16.7/16.7/33.4 ms: still 45 fps but evenly timed. CA idles one vsync before every reuse of surface 6, the frame that also calls glFinishObjectAPPLE.
      - Next: trace the blocking IOMobileFramebufferSwapWait and the vsync callback (hooks added); verified.md`).
  - [ ] **Milestone 4 (Next — System-Wide QuartzCore & App Hardware Acceleration):** Redirect iOS 6 `OpenGLES.framework` imports (in `dyld_shared_cache_armv7s` or `QuartzCore`) to `OpenGLE1.framework` and test flipping `CA_NO_ACCEL=0` so `backboardd`, `SpringBoard`, `Maps`, and 3D games render at 60 fps on the A9 GPU!
- [x] **FIXED (round 5, `_sandbox_check`)**: **P1 Settings → Brightness & Wallpaper freezes** (the row stays highlighted). The log shows backboardd killed it: `Preferences has active assertions beyond permitted time` → forced crash report → SIGKILL. The main thread was blocked; suspect a backlight/brightness API (IOMFB/AppleARMBacklight selector) or the wallpaper image path. Get its stack (the crash log wasn't saved because CrashReporter is full).
- [ ] **P2 CoreAnimation** `timed out fence`, `missing mask layer`, `serialization error from context`, plus one `BKSendGSEvent … (ipc/send) timed out`. Re-check after the Shmem fix.
- [ ] **P2 App-exit (Home) zoom animation usually skipped** (user, Dec 6): the app "teleports" to the home screen. Software QuartzCore drops the frames; the boot log also has `backboardd: CoreAnimation: timed out fence`. Real fix = GPU (§4 P1); first check whether the fence timeouts have a specific cause.
- [ ] **P2 Settings scrolling lags:** software rendering cost. Profile after the QuartzCore fix; GPU work above is the real fix.
- [ ] **P2 Brushed-metal texture noise** seen in Setup. Re-check after the QuartzCore Shmem fix.

## 5. Display, power, input

- [x] **Screen wakes after locking (confirmed Dec 6).** Old note: **P0 Screen can't wake after auto-lock** (buttons were dead). Expected fixed by p28 HID; verify. If the display pipe doesn't come back, check `AppleH7DisplayPipe::start_hardware` re-applying `iomfb_pa`, and the backlight power path.
- [ ] **P2 ALS / auto-brightness** events (type 12) go through the same HID path. Verify that the payload layout matches iOS 6.
- [x] **P2 Vibrator:** works for the ringer switch AND `AudioServicesPlaySystemSound(kSystemSoundID_Vibrate = 4095)` verified OK live over SSH!

## 6. Boot chain, firmware, SEP

- [x] **P2 AOP / M9 motion coprocessor — CONFIRMED WORKING LIVE (Round 10, `p29_r10_aop_aes`):** `AppleSPUFirmwareService::start` (`0xfffffff006a9bd9c: _loadMode = 1`) + `RTBuddyImage4::decode` + `aopfw.bundle` + `skeuse_aoploader` + `com.skeuse.aoploader.plist` auto-boot the M9 coprocessor on every launch (`===( AOP IS READY )===`, `mpu6800`, `HSCDTD601A`). **Screen rotation, Accelerometer, Gyroscope, and Compass all confirmed working live!** Enabled by default in `patch_kernelcache_p28.py` and `prepare_se_rootfs.sh`.
- [ ] **P2 SEP:** iOS 15 sepOS vs the 10.2.1 kernel (FINDINGS §3.1). The AKS shim fakes "no passcode". Real passcode/keybag support needs a working SEP or a full software keybag.
- [ ] **P3 Backlight/NVRAM** values written by iOS 15 (FINDINGS §3.3).
- [ ] **P3 Intermittent panic (~120 s / 18.6 min, Issue B):** the TCP-timer/mbuf path, possibly over the USB network interface. Watch for it again now that the display is full-screen.

## 7. Tooling and docs

- [ ] **Flashable image: built, emulator-verified, not yet run on a phone.** `tools/build_flash_image.py` → `work/flash/root.tar` + `data.tar` (stock iOS 6 ownership); `tools/flash_skeuse.sh <sock>` erases the phone and writes the clean iOS 6-only layout (disk0s2 root 3 GiB, disk0s1 Data the rest) in two ramdisk runs. After `replace_ios15.sh` has pulled `work/flash/phone_root.tar`, rebuild with `--root-tar work/flash/phone_root.tar` so the image is exactly what boots on the phone. In the emulator the Mac-built flash disk hangs in iOS 6's root fsck quick check in 2 of 3 runs (FINDINGS); not yet run on a device. Rebuild from phone_root.tar and debug the fsck stall before relying on it.

- [x] **Unified single-command kernel build pipeline (`tools/build_kernel_se.sh`, Round 10):** `tools/build_kernel_se.sh p29_r10_aop_a64_aes --aes --arm64ul` runs `patch_kernelcache_p28.py` → `patch_kernelcache_arm64ul.py` → `pyimg4` (LZSS + 49 KB KPP `extra.n69.bin` + `IM4M`) in one command; SHA256 verified bit-for-bit identical! GPU Milestone 2 binaries (`libSkeuSECompat`, `Metal`, `AGXMetalA9`, `IOAccelerat10`, `libmetal_timestamp`, `dyld64`, `skeuse_mtlcd`, `AGXCompilerCore`) and Camera plugins (`H6ISP.mediacapture`, `H264H2.videoencoder`) are all wired into `tools/prepare_se_rootfs.sh`.
- [ ] Re-sync `work/se_staging_rootfs` with the phone: ubd park (the flash builder parks it), lockdownd, purplebuddy, auto-lock. Simplest: use the phone_root.tar that `replace_ios15.sh` pulls.
- [x] `docs/` line 193 updated to point to `TODO.md`/`WORKING.md`.
- [ ] Emulator (`emu/Inferno`): port the p26–p28 patches into `kernel_patches.c` so it matches the device.

### Handoff 2026-12-07 ~05:45 (usage limit hit mid-iteration)
- Trace #4 (work/gpu_m4_prof/trace_20261207_054006, vsync fill on): 1161 1-vsync / 573 2-vsync frames, median 16.7 ms. Only 6 fills fired; real CA ticks arrive with counter step 2 in 577 cases. The userland fill did not fix the 45 fps cadence; the kernel patch (0x65396b8 / 0x65396ec → 0x65397a0) is still the candidate. It needs a user kernel boot.
- verified.md): ROOT CAUSE of the missing flush. AMGL gldSetInteger (0x32f6b650) silently ignores pname 0x2c1 (swap token), but advertises support (info[+9] bit0, 0x32f60e00). So QC clears needs_flush (0x32df985a) and skips EAGLServer::flush_command_stream. NEXT: wrap gldSetInteger in the skeuse_gld_wrap registry and call gldFlushContext on 0x2c1; drop the SwapBegin hook. Alternative: clear info[+9] bit0.
- verified.md): fix P0 (w_begin reads g_thr ctx twice; a destroy can race it) plus 4 P1s before baking. These may go away with the gldSetInteger approach.
- r15 Q1: a direct gldFlushContext is SAFE (GLEngin1 glFlush_Exec is a tail call to it for ES FBO contexts). r15 TLS: both CFNetwork sites and the ubd cave VERIFIED.
- Still open: bake root CAs, DSC patches, libSkeuSECompat, fairplayd plist into the flash image; r14 leftovers (locationd, ALS, P3 logs).
- Background servers still running on the Mac: s_server :4433 (task bi4u8g0ph), profile server (bwm2pyljo).

### Dec 7 ~08:00 update (r16)
- **Flush moved to the swap token (live since 07:57):** `tools/skeuse_ca_flush.c` wraps `gldSetInteger` and flushes that context on pname 0x2c1, where QuartzCore expects it (AMGL 0x32f6b650 has no 0x2c1 case; checked). SwapBegin flush is only a fallback until the first token. Q4 P0 fixed (single read + CAS in destroy); first-renderer-only `g_flush_outer`. trace_20261207_075349: `F+` every frame, 1743 submits, 0 errors, median 0.31 ms, 0 CA rendering errors. User reports GPU acceleration works.
- **Vsync fill now opt-in** (`/private/var/tmp/skeuse_vsyncfill`): 0 fills even with the timer in the callback's current run loop mode. ~30% of frames still take 2 vsyncs.
- **Kernel vsync patch built, NOT booted:** `tools/patch_kernelcache_vsync.py`, `build_kernel_se.sh ... --vsync` → `work/se_boot/kernelcache.skeuse.n69.p29_r10_aop_a64_aes_f2qv.img4` (= live f2q + this patch only; raw verified byte-identical to f2q + patch, idempotent). Notifies on idle vblanks (cbz → notify block) and busy vblanks (cave 0x6e534c0). Boot: `tools/boot_skeuse_se.sh p29_r10_aop_a64_aes_f2qv` (user does DFU). Then run `tools/deploy_gpu_m4_rowbytes.sh trace`: 2-vsync frames should drop toward 0.
- **Image (`tools/prepare_se_rootfs.sh`):** step 3b now enables hardware compositing (CA_NO_ACCEL=0, CA_ENABLE_OGL=1, CA_ENABLE_TILING=0; unparks the overlay), 3b2 fairplayd.N41 on iPhone8,4, 3b3 5 root CAs via `deploy/rootcas/TrustStore.sqlite3` (5 rows from the live store, cert bytes = SHA256SUMS). Staging re-prepared (backup clone `work/se_staging_rootfs.pre_r16`). Run prepare with an ABSOLUTE staging path (the self-copy guard compares strings).
- Not baked on purpose: the lockdownd activation patch (r14 item 3) stays out of the script (activation bypass, keep opt-in). Note: staging already carries a patched lockdownd from earlier. ubd stays parked (CFNetwork cave is in the DSC but not live-tested with ubd).
- Flash image rebuilt 08:01: work/flash/root.tar (2.42 GB, sha bce26ca4…, fits --root-mib 3072 with ~600 MB spare) + data.tar (374101bb…); previous tars in work/flash/prev_r15. Not flashed.
- verified.md`.
- App GL (3D games) path, static so far: iOS 10 OpenGLE1 renderbufferStorage:fromDrawable: (0x1d0f6d5d) calls `[layer nativeWindow]`. iOS 6 CAEAGLLayer implements it (`_CAEAGLNativeWindow`, EAGLNativeWindowObject vtable). AMGL gldAttachDrawable (0x32f6bd64) is a stub returning 0, so GLEngin1 itself drives the window callbacks. Whether the iOS 6 window ABI (version + 6 callbacks, CAImageQueue) matches what iOS 10 GLEngin1 expects is still open; asked verified in r16_brief §4. Needs a live game test.
- iCloud sign-in: TLS, roots, absinthe and qualify all reach Apple. The "incorrect password" error is a 2FA account answering iOS 6 Basic Auth. User action: enter the password with a 6-digit code appended (Settings → [Name] → Sign-In & Security → Get Verification Code on a trusted device).
- verified.md): tars "READY TO FLASH". Fixed in prepare_se_rootfs.sh:
  - P1: TrustStore owner 64:0, plus `chown -R` after the final `chown -R 0:0`.
  - P2: locationd/CoreLocation/CoreMotion N69 patch now runs as step 1b (`tools/patch_locationd_n69.py`).
  - P2: aoploader is installed from tools/ondevice/out.
  - P3: stale comments.
  Re-run is idempotent: staging DSC is byte-identical to root.tar's. Not adopted: P2 lockdownd activation patch (kept opt-in). Waiting for r16 GPU/kernel/app-GL reports.
- **r16 kernel review (work/team/r16_kernel_vsync_patch.md), verified:** my vsync kernel patch hit the WRONG function. 0x6539698 is reached only via stub 0x656fe08 from 4 display-off/power sites. The real vblank path (AppleH7DisplayPipe::interruptHandler_gated 0x65465b8 → 0x65466b0 → stub 0x656fd48 → notify_vsync 0x6539b08) already notifies every vblank. Patch withdrawn: the script refuses to run; the img4 is renamed `.WITHDRAWN_DO_NOT_BOOT`.
- **New root-cause candidate for the 45 fps cadence:** notify_vsync → 0x653d000 sends with `sendAsyncResult64WithOptions(..., 6 args, options=1 = kIOUserNotifyOptionCanDrop)`, so a tick is dropped when the client port's queue is full. Userland fix built (NOT yet deployed, phone unplugged): `skeuse_ca_flush.c` owns iOS 6 IOMobileFramebuffer's IONotificationPortCreate/GetMachPort pointers (0x3a69b090/0x3a69b098, checked) and raises those ports' qlimit to 64, logging the old limit ("IOMFB notification port … qlimit A -> 64"). Off switch `/private/var/tmp/skeuse_no_qlimit`. Next with the phone back: `tools/deploy_gpu_m4_rowbytes.sh trace`, then read the old qlimit in syslog and the counter steps (2-vsync frames should drop toward 0). If it holds, rebuild staging/flash with this lib (the image still has the 07:57 lib).
- **r16 app GL review (r16_app_eagl_caeagllayer.md):** iOS 6 CAEAGLLayer native window v3 + 6 callbacks is compatible with iOS 10 GLEngin1 (version-gated). presentRenderbuffer flushes before win->swap. Formats BGRA/L565 OK. Watch: landscape RGB565 (2272 B/row) is not 64 B aligned for AMGL IOSurface textures. First live game test (Quake 3 Arena HD etc.) pending USB.
- **r16b:** the qlimit hook was useless. IOMFB resets the vsync port qlimit to 16 at 0x34fe042e, the port is vsync-only, and IOMFB's trampoline 0x34fe2f3c keeps only the newest tick. Hook removed.
- **Real cause of the 2-vsync frames (97.7-99.5%):** CA's vsync callback 0x32dfba80 calls DisableVSyncNotifications every third tick during animation. The kernel then has no type-5 listener for the next vblank (AppleH7DisplayPipe 0x654669c), and CA re-enables one vblank late.
- **Fix built, NOT deployed** (phone unplugged): "vsync grace" in skeuse_ca_flush.c, default on. A disable starts a 30-tick grace that keeps the kernel subscription and swallows ticks. A re-enable with the same fb/cb/refcon just ends the grace; after it, the real disable runs. A spinlock orders tick/disable/enable. Off switch `/private/var/tmp/skeuse_no_vsyncgrace`. Ticks now reach the trace observer even with fill off.
- **Next with USB:** `tools/deploy_gpu_m4_rowbytes.sh trace`. Expect 2-vsync frames near 0 and counter steps all +1. Still open: why CA's set_next_update (0x32dfbda8) does not reset the countdown during animation.
- **User confirmation (Dec 7 morning):** with the 07:57 build (swap-token flush, fill off), the phone is "super smooth" and scrolling (e.g. Settings) no longer feels like 30 Hz. The vsync grace build (for the remaining 2-vsync frames) is still undeployed: the phone is not on USB / SSH :2222.

## r16c (09:25): vsync grace P1 fixes applied, built, NOT deployed
- Spinlock -> pthread mutex (dlsym'd, imports unchanged); grace scoped to first-enabled fb; refcon check in w_vscb.
- Root cause: DisplayTimer::callback passes next_time=+INF during client-driven animation, so set_next_update returns at 0x32dfbdec without reloading the 3-tick countdown.
- Next: phone on USB -> `tools/deploy_gpu_m4_rowbytes.sh trace`; expect the share of 2-vsync frames near 0. Also check why the phone was dead (panic logs, battery).

## r17 (09:40): dead-phone cause found and fixed in the kernel (built, NOT booted)
- verified, verified: the base kernel still had the Dec 5 bring-up `b .` in IOPlatformExpert/IODTPlatformExpert::haltRestart (fo 0x4aee90 / 0x4b047c). Every halt, restart and panic left the screen off with the CPU spinning: no power-off, no recovery, battery drained to 0. The live phone also still has SBAutoLockTime/SBAutoDimTime = -1 (Auto-Lock Never); the image is already clean.
- Fix: tools/patch_kernelcache_halt.py, now a default step in build_kernel_se.sh (opt-out --halt-hang).
  - halt / UPS halt / restart -> PMU power-off
  - panic -> stock warm reset (keeps the panic log; shows recovery)
  - hang / panic-sync / other types -> stock
- Kernel `p29_r10_aop_a64_aes_f2qh` = live f2q + only this fix (byte-verified). verified. The user boots it via DFU.
- When the phone is back: fix Auto-Lock on the live phone (delete the 2 keys, as step 5b does), then run the r17 Q2 postmortem checklist.
- iMessage (r17 Q4): the only blocker is this SE's own genuine activation record + device key (wiped with iOS 15). Getting them needs a temporary stock iOS 15 activation and a backup: user decision. FaceTime on iOS 6 is server-retired (2014).
- vsync grace (r17 Q1): READY TO DEPLOY.
- r17b: f2qh READY TO BOOT. Power-off goes through the D2255 PMU GO_STDBY bit (a true off); panic goes through the stock watchdog warm reset (panic log kept). On USB power the PMU does a stock restart, so it lands on recovery; on battery it powers off. From off, go straight to DFU (a short Power press starts iBoot, which shows recovery).
- prepare_se_rootfs.sh: now creates /var/mobile/Library/FairPlay and Media/iTunes_Control/iTunes (r17 Q3 blocker 1). Minor: its DATA_DEV default is still /dev/disk0s3 (build_flash_image.py overrides it).
- r18 sent to verified: native 2FA prompt (GrandSlam), App Store without tweaks, FaceTime via the 6.1.6 fix, legit Setup.app activation, untether research, goto-fail (CVE-2014-1266) port.
- Activation decision (user, Dec 7): report a supported iOS version (prefer 10.2.1) with the SE's real identity only (serial, IMEI from its own modem, ECID, iPhone8,4). Idea: run iOS 10.2.1's own mobileactivationd on our arm64 userland, then hand the genuine record to iOS 6 lockdownd. Separately, a local-only iPhone 5 identity for apps is OK; never send it to Apple. The user reviews the exact request before anything is sent.
- [ ] **P3 Per-app iPhone 5 identity (user, Dec 7):** only third-party apps (processes under /var/mobile/Applications) see `iPhone5,2` from hw.machine / uname / MobileGestalt ProductType+HardwareModel, via a hook in libSkeuSECompat. System daemons and anything that talks to Apple (lockdownd, itunesstored, apsd, imagent, accountsd) keep the true `iPhone8,4`. Why: some iOS 6-era games pick graphics quality from a model table, and `iPhone8,4` is unknown to them. Capabilities already come from N41AP. Trigger: build it if the 3D game test shows a game choosing low quality or misbehaving on the unknown model. First verify live what apps see now.
- r18 E (untether): no public cold-boot untether for patched-kernel A9 in 2026 (no persistent A9 iBoot bug; kloader64 does not work on A9 because of KPP). Practical path: a pocket booter (Pi Zero 2 W / Android OTG) running our gaster+irecovery DFU boot. Candidate project task.
- r18 F (TLS security), verified and added to tools/patch_dyld_cache_16k.py (tested idempotent on a DSC copy; not yet in the image or on the phone):
  - CVE-2014-1266 goto fail: hook 0x2e97a6e -> 52 B cave 0x2ebe120 (SHA1 final + sslRawVerify)
  - CVE-2015-1067 FREAK: tbh 0x2e976d4 -> error exit
  - CVE-2014-3566 POODLE: default min TLS 1.0
- r18 A (2FA): the legacy endpoints can't tell a wrong password from 2FA-needed. Plan:
  - GrandSlam SRP (gsa.apple.com) -> au=trustedDeviceSecondaryAuth -> /auth/verify/trusteddevice push -> native code alert only on HTTP 200 -> validate -> PET token -> retry the legacy endpoint.
  - Anisette from iOS 10.2.1's genuine adid (arm64) + a skeuse_gsad helper.
  - Shared dialog via libSkeuSE2FA (Preferences, Setup, itunesstored, imagent).
  - TODO: implement (needs the phone to test).
- r18 C (FaceTime): legacy ESS FaceTime servers are still live. The 2014 break = 3 hardcoded certs (iPhone Device CA expired 2014-04-16) in SimpleKeyExchange + AVConference; portable natively after activation (item D). iOS 6<->iOS 6 / older works; iOS 6<->modern iOS drops after ~5 s (protocol, unfixable on our side).
- r18 B (App Store, no tweaks): the HTML storefront is still live. Fixes needed:
  - bag hosts
  - the bag cert, which Apple's server corrupts (UTF-8 mangled)
  - storefront ,22 -> ,16
  - authenticateAccount trailing /
  - MZStore -> MZSearch
  - dv6 -> dv7 JS via NSURLProtocol
  - EV check -> normal SecTrust
  - capability check (last compatible version)
  Plan: tools/skeuse_appstore.c in libSkeuSECompat (AppStore, MobileStore, itunesstored), with itunesstored getting DYLD_INSERT_LIBRARIES.
  fairplayd.N41 uses AES key handle 0xbb8 (slot 8) with a 0x6c struct. That needs AES_CAVE widening plus a narrow allowlist (r18b 3: vnode-path gate).
- r18 D (activation): iOS 10.2.1 mobileactivationd needs a live SEP (aks attestation); our SEP is iOS 15 sepOS, ABI-mismatched, so it is blocked.
  - Path 1 = temporary stock iOS 15 activation + backup of the genuine record/key. Waiting on r18b 2: is the key exportable or SEP-bound?
  - Lockdown CA PEMs are identical in 10.2.1 and 6.1.4. Gaps: AccountTokenCertificate, keychain vs PEM, MismatchedIMEI.
- skeuse_appstore.c (10:12): r18 B in C on the ObjC runtime, all CF/objc via dlsym (imports unchanged). Built into deploy lib. Bag-cert item waits on r18b 1 (pinned cert). itunesstored injection undecided (r18c 4). verified. NOT deployed.

## r18d (Dec 7, ~10:40)
- [x] tools/skeuse_appstore.c v2: r18c fixes (read-only S[] table, trustEval re-dlsym, +1 helpers with CFRelease, BOOL signed char, case-insensitive host) + hook 8 bag-cert pin (-[ISCertificate setCertificateData:] -> pinned clean cert, verify date 2017-01-01; Apple's isValid + RSA check unchanged). Built; imports unchanged; deploy lib rebuilt 10:36 (backup in scratchpad libSkeuSECompat.pre_as2.dylib).
- [x] patch_kernelcache_p28.py: AES_CAVE handles the 32-bit 0x6c wrapped-key request (extraLen 0x20 -> 0x78-byte copy, wrapped key at +0x54); 0x4c now forces extraLen 0 like native. New opt-in group aes_bb8 (on with build_kernel_se.sh --aes): key handle 0xbb8 only for uid 501 whose p_textvp resolves to /usr/sbin/fairplayd.N41; cave 0xfffffff006e53600.
- [x] Built work/se_boot/kernelcache.skeuse.n69.p29_r10_aop_a64_aes_f2qhf.img4 (= f2qh + the above). Not booted.
- [ ] verified.md) of both, then decide f2qh vs f2qhf for the next boot.
- [ ] Live: App Store browse/buy test with skeuse_appstore + f2qhf (fairplayd 0xbb8 path).

## r18d result + r19 roadmap (Dec 7, ~10:50; user's "modern iOS 6" direction)
- [x] verified, kernel f2qhf READY (0 P1). P2-1 (store orig IMP before swap) and P2-2 (NULL byte ptr guard) applied; deploy lib rebuilt 10:49.
- [ ] Boot f2qhf (user DFU) -> live tests (App Store, FairPlay 0xbb8, vsync trace, game test, postmortem checklist).

### Modern iOS 6 — full implementation goals (user's direction, Dec 7; model: OS X "Sorbet Leopard")
Goal: iOS 6.1.4 on the SE modernised the way Sorbet Leopard modernised Leopard. Original look and apps, with services restored, components updated and security hardened. Each item ends in working, shipped code baked into the image, not just a report. Research rounds (r19 A–G) are only step one of each.

- [ ] **Security hardening (top priority)**
  - Backport every remotely reachable fix from Apple's security notes, iOS 6.1.6 → 10.3.4 (and 12.5.x where it maps), as DSC / binary patches. Areas: WebKit/JSC, SecureTransport, Security cert parsing, ImageIO, CoreText, libxml2, mDNSResponder, Mail, Messages, CoreGraphics/PDF, libarchive, libc, configd.
  - Modern TLS policy: no SSLv3, RC4 or 3DES; reject SHA-1 certificates; current root store. tlsroot certs are already baked in.
  - Backport protections described in Apple's platform security guides where feasible.
  - Audit all our own patches (kernel p26–p29, AES/AKS opt-ins, arm64ul, sandbox, libSkeuSECompat).
  - Recurring independent AI audits until clean. (r19 B)
- [ ] **SEP / Secure Enclave:** use Blackbird / Turdus Merula research to run a matching sepOS (iOS 10.2.1) on the SE. Unblocks activation, a proper keychain (replaces the aes_0x835 / aks_wrap opt-ins), FairPlay and genuine anisette for 2FA. Steps that need the user's hands are flagged before doing them. (r19 A)
- [ ] **Cellular / LTE:** modem on, then IMEI, SIM, registration, calls, SMS and MMS, then LTE data, in iOS 6's own Phone / Messages / Settings. The user tests with a real SIM (it worked on 10.3.3 on this SE). (r19 C)
- [ ] **Siri (preferred route, Dec 7):** iOS 6 Siri UI on Apple's real Siri servers, through iOS 10.2.1's own arm64 Siri client (assistantd) run with the SE's genuine identity, plus a translator: iOS 6 requests in, iOS 10 replies mapped back to objects iOS 6 can render. Needs activation. User confirmed iOS 10.3.3 Siri worked on this same SE (10.2.1 likely too, from memory), so Apple still serves it. Fallback below.
- [ ] **Siri:** working Siri in iOS 6's own UI against a self-hostable replacement for the retired Assistant server. Covers speech-to-text, answers, and weather / timers / messages / calls. Pinned trust for that host only. (r19 D)
- [ ] **Weather:** native fix, with a replacement data source mapped to the Weather app's format (Yahoo is dead). (r19 E)
- [ ] **Stocks:** correction (r19 E live probe): iOS 6's iphone-wu.apple.com is dead (TCP drop). Native swap to Yahoo Finance v8/v1 JSON via an NSURLProtocol (tools/skeuse_stocks.c). (r19 E)
  - [x] Built into libSkeuSECompat. XML layouts verified from Stocks.framework disassembly (chart `<point>` attributes, `<meta>` inside `<list count>`, news `<feed><list><item>`). Mac harness: all 4 calls OK, output well-formed.
  - [ ] On-device test: quotes, 1d–10y charts, search adds a stock, news, NC ticker.
  - [ ] shortcut: marketcap / P/E / dividend yield / avg volume / realtime* / status omitted (no keyless source in the v8 chart). Read the realtime/status consumers, or use quoteSummary if it stays keyless.
- [ ] **YouTube:** working native YouTube app (dead GData API → current endpoints), modelled on the community tweaks, done natively in libSkeuSECompat. (r19 E)
- [ ] **Maps:** working iOS 6 Apple Maps (tiles, search, directions), using existing community efforts as reference, done natively. (r19 E)
- [ ] **FaceTime:** research the protocol changes up to iOS 10.2.1 and restore iOS 6 FaceTime calling. Includes the 6.1.6 cert port, and calls to modern devices (today they drop after ~5 s). Native patch, no tweak. (r18 C, after activation)
- [ ] **Safari / WebKit:** integrate a newer WebKit engine into the existing MobileSafari experience, so iOS 6 Safari renders the modern web. Step 1 is TLS 1.2+ / SNI / ECDSA fixes in SecureTransport; step 2 is the newer engine behind the iOS 6 UI. Community sideloaded modern-WebKit apps are references. (r19 F)
- [ ] **Jailbreak and tweaks:** built-in Cydia works. Make older iOS 6 tweaks and the iOS 6 jailbreak tools' payloads work on our iOS 10 kernel underneath, fixing API / kernel differences in the compat layer. (goal item: "many different iOS 6 jailbreaks work")
- [ ] **Already in flight (keep):** native 2FA (r18 A), App Store (skeuse_appstore + f2qhf), Setup.app activation (r18 D, needs SEP / modem), iMessage, GPU / 3D games (vsync grace, r17 Q5; r19 G lists the live measurements).
- Approaches per feature (every route, preferred/blocked/rejected): docs/APPROACHES.md — update it whenever a route changes.

## r19 B security work (Dec 7, ~11:15)
- [x] DSC patcher: 5 new backports, each site/branch/cave re-verified; applied on a DSC copy: idempotent, diff = exactly the TLS + r19 sites. Not yet in the image:
  - FORCEDENTRY JBIG2 off;
  - Logjam DHE ≥ 1024;
  - triple handshake (no HelloRequest);
  - no NULL/RC2/RC4/DES/3DES;
  - libxml2 xmlStrncat overflow.
- [x] CRITICAL own bug fixed: skeuse_mtlcd only loads realpath == AGXCompilerCore plugin; peer uid must be 0/501. Rebuilt (tbd64 + getpeereid, memcmp, realpath$DARWIN_EXTSN).
- [x] __strlcpy_chk / __strlcat_chk trap when len > dstlen; swaptrace dump O_NOFOLLOW, 0600. Compat lib rebuilt, imports unchanged.
- [ ] Root store: distrust StartCom + CNNIC (Apple fully distrusted them). Symantec family NOT blanket-denied: Apple exempted the sub-CAs its own servers used. FIRST verify that iOS 6 securityd honours a Deny tset row for a built-in anchor. If it only checks row presence, a "deny" row would make the root MORE trusted. Alternative: patch the anchor out of securityd.
- [ ] TLS 1.2 default minimum (fo 0x2e93efc -> 40f20331) after r19 F's compatibility check.
- [ ] SHA-1 rejection for SSL-policy evaluations only (compat-lib SecTrustEvaluate hook, exempting non-SSL policies).
- [ ] Split DSC mapping #1 (26.5 MB RWX) -> 16 KB rwx + rw- rest (W^X).
- [ ] Kernel: gate HID queues (backboardd vnode), Apple80211 + AOP loader (uid 0), arm64ul dylinker (dyld/dyld64 only), arm64ul LV scope. Reuse the aes_bb8 vnode-gate pattern.
- [ ] Production boot-args without debug=0x14e / wdt=-1, once bring-up is stable.
- [ ] Rebuild mDNSResponder + bootp (IPConfiguration) from patched Apple open source for armv7s.
- [ ] Seatbelt profiles for Safari / Mail / mDNSResponder instead of the global sandbox-off.
- [ ] Move /private/var/tmp/skeuse_* flag files to a mobile-owned 0700 dir.

## r19 H jailbreak / tweak compat
- [x] Gap 1: `/Library/LaunchDaemons` never loaded at boot (stock iOS 6 launchd). `com.skeuse.substrate.plist` now runs `launchctl load /Library/LaunchDaemons` after the Substrate setenv (`tools/build_jb_bootstrap.py`). Built into the bootstrap generator only; needs an image rebuild and a reboot test (f.lux / WinterBoard daemon starts).
- [ ] Gap 2 (Substrate env via `/etc/launchd.conf`): **rejected for now**. If Substrate is removed, a stale `setenv DYLD_INSERT_LIBRARIES` makes dyld abort every process, so the phone bootloops. The race (installd/AppSync before setenv) hasn't been seen live. Revisit only with a dpkg postrm hook that removes the line, plus a boot test of the uninstall path.
- [ ] Gap 3 (f.lux): IOMFB gamma sel 17/27 is 3×256 on iOS 6 vs 3×257 on iOS 10. The standalone `work/team/patches/patch_iomfb_selectors.py` caves collide with the wlan caves in `patch_kernelcache_p28.py`, so it is not mergeable as is. Port as an opt-in group with a free cave (check 0x6e53700+ against every cave in p28 first).
- [ ] Untether guard: add `Conflicts:` for evasi0n / p0sixspwn untether packages so Cydia never installs them (they target the 32-bit iOS 6 kernel and would hang boot).
- [ ] Verify (UNVERIFIED in r19_h): Substrate 0.9.6301 treats "process is not CS_VALID" as non-fatal; MSHookFunction uses vm_protect(VM_PROT_COPY), so the DSC __DATA rw- split is safe.

## r19b / r20 review applied
- [x] **P0 Weather XML** (`tools/skeuse_weather.c`): Weather.framework reads leaves as XML *attributes* (`0x37086f50` = xmlHasProp + xmlNodeGetContent; confirmed: stub targets walk node->properties). Rewrote every element: `<location woeid city ...>`, `<currently ... timezone="GMT%+d">`+`<condition code/>`, `<forecast><extended_forecast_url/><day dayOfWeek poP><temp high low/><condition code/></day>`, hourly `<location woeid><hourlyforecast><hour time24><condition code poP temp/>`. Multi queries now carry `<meta><meta><weather><units tempUnits distanceUnits/>..</meta><meta>..</meta></meta>` (no units = "Malformed units"). LocationUpdater's nested `woeid in (select woeid ... query='X' limit 1)` now geocodes. Mac harness: 5/5 queries well-formed against live Open-Meteo.
  - shortcut: half-hour time zones round to the hour (parser does intValue*3600); GPS-located city name blank (no reverse geocoder without sending location to another third party).
- [x] **P1 netproto re-entrant cancel** (`tools/skeuse_netproto.h`): the load stays pending until all callbacks finish; each callback re-checks, so a cancel inside didReceiveResponse:/didLoadData: stops the rest.
- [x] **P1 mtlcd** runs as `mobile` (`UserName`, as `deploy_gpu_m2.sh` already did live), log in `/private/var/mobile/Library/Logs/`, socket moved to `/private/var/mobile/Library/Caches/skeuse_mtlcd.sock` (0600) in both daemon and client. Rebuilt `tools/ondevice/out/skeuse_mtlcd` + libSkeuSECompat (12:57). Works only while the sandbox has no seatbelt profiles; revisit with per-app profiles.
- [x] **P2 libxml2 `_xmlStrncatNew`** overflow cave added to `patch_dyld_cache_16k.py` (cave 0x3915e578, hook 0x391db618). Tested on a DSC copy: applies, idempotent, diff = only the two libxml2 caves + hook.
- [x] **P0 TrustStore**: iOS 6 securityd treats *any* tsettings row as an anchor. Never use it for distrust; we only add the 5 intended roots. Distrusting old/compromised roots must be done by removing them from the system anchor set.
- [x] **f.lux gamma** (`--enable iomfb_gamma` in `patch_kernelcache_p28.py`, from `drafts/r20_gamma_p28.diff`): cave 0x6e53700.. checked free against every cave in p28 and the vsync patcher (0x6e53460..540). Built on p27: only the 2 hooks, 2 table sizes and 2 caves change; idempotent; disassembly of hooks/caves looks right. **Kernel only, opt-in, never booted**, so it is not in any deployed kernel yet. Add `iomfb_gamma` to `build_kernel_se.sh` only for a kernel the user will boot.
- [x] **Maps** (`tools/skeuse_maps.c` from `drafts/skeuse_maps.c`, in libSkeuSECompat; geod plist gets `DYLD_INSERT_LIBRARIES` via `prepare_se_rootfs.sh` 3b4, backup in `.skeuse_backup/r20`). Compiles clean for armv7s, no new imports. The hook selectors and their ObjC type encodings were spot-checked in the iOS 6 DSC (urlForTileKey:, tileStyleForMapLayer:, getIconForName:..., dataForResourceWithName:...) and the signing salt exists in both caches. **UNVERIFIED on a phone:** whether Apple accepts the accessKey signature, and the multi-tile / VectorKit risks in `r20_maps.md`. Kill switch `/private/var/tmp/skeuse_no_maps`.
- [ ] Image rebuilt again 13:07 with Maps (root.tar sha256 9abc35e4…, data.tar b1e37c33…). Not flashed.
- [ ] Still unreviewed verified.md`), `r20_gpu_firstboot.sh`, and the later scouts (cellular bbd, FaceTime, gsad, live SEP, Safari webd, camera, codecs, 2FA, fsck, model5). Nothing from those is applied.
- [x] Image rebuilt (13:10): `prepare_se_rootfs.sh` (all 7 r19 security sites applied to staging DSC, new lib + mtlcd + mobile plist staged) → `build_flash_image.py` → `work/flash/root.tar` sha256 c7da5665…, `data.tar` 8eca6db3…. Previous image in scratchpad `flash_prev/`. **Not flashed.**
- [x] Jailbreak now in the flash image: `build_flash_image.py` appends `work/jb/out/{root,data}.tar` (Cydia, Substrate, OpenSSH, apt…; rebuilt with the /Library/LaunchDaemons fix) under deploy_round8's no-overwrite rule; `--no-jb` to leave it out. A fresh flash comes up jailbroken.

## Resume here (Dec 7 ~11:45, paused for usage limit)
- verified is running r19b review (brief: work/team/r19b_brief.md) → read work/team/r19b_report.md, verify each claim, apply P0 fixes.
- Stocks module done; libSkeuSECompat rebuilt with weather+stocks.
- Next after review: rebuild image (prepare_se_rootfs.sh + build_jb_bootstrap.py), then Maps / YouTube / Siri bridge per APPROACHES.md.
- [ ] Substrate is not bundled (only its 16K patcher + boot plist): first boot needs Cydia → install Cydia Substrate (auto-patched by the APT hook). Bundling mobilesubstrate .deb needs a download → ask the user first.


## r20 draft review (2026-12-07)
- securityd distrusts CNNIC x2 + StartCom x2 (patch_standalone_r6.py); DSC mapping 1 is now rw- (W^X; `SKEUSE_DSC_WX=0` restores rwx for bisecting). Image must be rebuilt (prepare_se_rootfs.sh then build_flash_image.py) to include both.
- New opt-in kernel groups: `hw_jpeg` (0x6e53900), `iosurf_accel` (0x6e53a00); gamma stays 0x6e53700. See work/team/r20_review.md.
- Deferred: live_sep diff (apply when SEP boots), camera iris plist, userland drafts line-by-line review (gsad/2FA handle passwords), Symantec-family distrust.

## r21 (Dec 7, deadline 16:00 device test) — BUILT, NOT VERIFIED ON DEVICE
Image: work/flash/root.tar sha256 cf477173…80c4, data.tar 959470e5…462b (Substrate 0.9.6301 + safemode bundled; all drafts wired). Kernels: SAFE p29_r10_aop_a64_aes_f2qhf, TEST p30_r20_all (+iomfb_gamma,hw_jpeg,iosurf_accel).
- [x] Cydia Substrate 0.9.6301 bundled (MD5 matches Saurik index) — built, not verified on device.
- [x] skeuse_facetime (mediaserverd/imagent CA substitution), skeuse_model5 (iPhone 5 identity), libSkeuSE2FA, libSkeuSESafari: merged into libSkeuSECompat (tools/build_compat.sh), injected via prepare_se_rootfs.sh 3b5 — built, not verified on device. Off-switches in /private/var/tmp: skeuse_no_facetime, skeuse_no_safari, (see each .c).
- [x] arm64 daemons skeuse_bbd (cellular probe stage 1), skeuse_webd (Safari helper), skeuse_gsad (Apple ID helper; launchd job Disabled=true until adid/akd are staged) — tools/ondevice/build_r21.sh; stub tbds are generated from undefined symbols (symbol→dylib mapping UNVERIFIED vs the iOS 10.2.1 DSC).
- [ ] Emulator dyld-load check of all of the above: subagent, work/team/r21_emu/REPORT.md.
- [ ] verified: r21_cover.md (symbol export check, bug diffs), r21_pw_review.md (gsad/2FA password handling), host unit tests (r21_tests/), Siri Stage 1 build (deploy/siri, tools/ondevice/build_siri.sh).
- [ ] Not built at all yet: Siri bridge stage 2+ (skeuse_siribridge down-mapper, audio helper), SEP live boot, cellular stage 2 (QMI data/voice), real WebKit rendering in skeuse_webd (phase 2), YouTube, iCloud/iMessage.
- [x] Emulator check (work/team/r21_emu/REPORT.md, tools/emu_r21_test.sh): libSkeuSECompat loads in imagent (2FA hooks install) and mediaserverd (FaceTime CA rebind) with no dyld errors/panics. arm64 daemons (bbd/webd/gsad and even known-good mtlcd) die Killed: 9 in the emulator (image has no dyld64/arm64 cache setup; cause unverified, try BOOT_ARGS cs_debug=1) → arm64 daemons still need the phone. itunesstored/MobileSafari/Preferences/Setup injection never launched in emu. Check /private/var/mobile/Library/Logs is mobile-writable on the phone.
- NOTE: 2FA hook is default OFF (touch /private/var/tmp/skeuse_enable_2fa to enable) until r21_pw_review P0s are fixed. Applied by hand: Safari overflow/deadlock/SIGPIPE/stale-id fixes, bbd socket → /var/run 0666+getpeereid. Not applied yet: 2FA UAF fixes, gsad timeout UAF, webd leak.

## r21 first boot result (Dec 7 ~16:35): BOOTED into iOS 6 on the fresh flash with kernel f2q
- Root cause of the 3 stuck boots: tools/build_flash_image.py skipped all 464 directory symlinks (os.walk puts them in dirnames): no /etc, /var, /tmp, Library/Preferences… so launchd skipped the fstab mounts and fsck_hfs stalled after its banner. Fixed in the builder (root.tar now 54,938 entries); the phone got the 464 links by hand from the ramdisk. Original /sbin/fsck and /sbin/mount are back (debug stubs kept as /sbin/fsck.skeuse, /sbin/mount.skeuse; originals as *.orig).
- Kernel f2q boots with the new image (Substrate bundle, W^X dyld mapping, securityd distrust, libSkeuSECompat injections, arm64 daemons). NOT yet tested: f2qhf, p30_r20_all, any feature.
- TODO: entry-count check in flash_skeuse.sh false-fails on duplicate tar dirs (dedupe in builder); verify the whole r21 feature list on the phone.

## r22 live on-phone debugging (2026-12-07 evening) — verified on device unless marked

Phone runs kernel `p30_r20_all` (booted OK, touch works). Image NOT rebuilt yet; live edits can be lost on reboot (see memory ondevice-writes-lost-on-reboot) so the build scripts are the source of truth.

FIXED / VERIFIED ON DEVICE
- Weather crash on open: cause was `launchctl setenv DYLD_INSERT_LIBRARIES /Library/MobileSubstrate/MobileSubstrate.dylib` (sandbox stat() EPERM aborts dyld). Now `/usr/lib/libSkeuSECompat.dylib` (build_jb_bootstrap.py, com.skeuse.substrate job). Substrate tweaks therefore do NOT load globally until Substrate lives somewhere the sandbox allows (TODO).
- Maps striped garbage: QuartzCore detaches live CAEAGLLayer surfaces to a display overlay that scans non-contiguous memory under the iomfb_pa kernel patch. Fix `CA_DISABLE_DETACHED=1` in backboardd plist (prepare_se_rootfs.sh). Verified.
- Safari checkerboard: skeuse_webd phase-1 smoke renderer, switched off with /private/var/tmp/skeuse_no_safari (still opt-out by file; make default-off in image TODO).
- Notification Center weather: shows data (43 deg, H/L) after: tlsd TLS helper + /etc/hosts `127.0.0.1 apple-mobile.query.yahooapis.com` (Weather reachability check on the dead Yahoo host) + compat lib in SpringBoard.
- Weather/Open-Meteo "-1200": Open-Meteo requires AEAD suites; iOS 6 SecureTransport has none. New `tools/ondevice/skeuse_tlsd.c` (BearSSL, `build_tlsd.sh`, roots deploy/skeuse_tlsd/cacert.pem -> /usr/share/skeuse/) on unix socket /private/var/tmp/skeuse_tlsd.sock and 127.0.0.1:19480; `skeuse_netproto.h fetch_json` uses it. iOS 10 NSURLSession/SecTrust cannot be used on this system (securityd is iOS 6, result Invalid). Expired/self-signed/wrong-host/untrusted-root certs are rejected (host and phone).
- Deploy gotcha: overwrite-in-place of an arm64 binary gives `Killed: 9` (code-signature vnode cache); always write a new file and mv. Also do NOT link with -dead_strip.

STILL BROKEN
- Weather.app: opens blank, then exits by itself, no crash log; its process does not appear in the np trace and sends nothing to tlsd (library not loaded or sandbox blocks trace/socket). verified.
- Camera on p30_r20_all: iris closed; reopen = black preview. r22b_camera2 working. (r22_camera.md: scaler/JPEG patches now booted; Bug A front formats, Bug B BGRA vs 420v, Gap C staged artifacts.)
- Safari still old WebKit; real WebKit needs a rewritten skeuse_webd (r22_safari.md). r22b_safari2 writing tools/ondevice/webkit10_*.
- Stocks Notification Center row shows odd values (-1.00 / 0.00) though Yahoo data returned 200; Stocks.app itself works. YHOO is a dead ticker (404, expected).
- Veteris cannot load apps (private server, blocks automated clients; client config did load once). Cause not established.
- iCloud sign-in, cellular, FaceTime etc. unchanged from r21 status.

TODO NEXT
- Rebuild image with: prepare_se_rootfs.sh (hosts, CA_DISABLE_DETACHED, tlsd+roots), build_jb_bootstrap.py (compat env), kernel p30_r20_all or later, then flash only with the user present.
- Fix builder tar duplicate dirs; keep skeuse_no_safari default-off.

## r22 Veteris + weather2 (done in source, live-tested partly)
- Veteris uses its own libcurl+mbedTLS (BBHTTP) over plain HTTP to api.victorlobe.me:80; NSURLProtocol never sees it. tools/skeuse_veteris.c interposes getaddrinfo/connect/recv/read (log host/port/first bytes only) and, in Veteris only, dlopens MobileSubstrate + VeterisAuth + VeterisHelper (Substrate is not global any more). VeterisAuth logs "session ready" ~2 s after launch; requests made before that are unsigned. List still failed after that: next test = wait 10 s then refresh in-app. Off switches: /private/var/tmp/skeuse_no_veteris, skeuse_no_veteris_tweaks. Debug: skeuse_veteris_stderr.log, skeuse_np.log. Do not forge/bypass the app's attestation.
- Applied verified.query... -> api.open-meteo.com), multi-woeid query, "Current Location" fallback name, HTTP/1.1 response version, 1-arg CFURLCopyPath. Needs on-phone verify (NC no longer flips to offline).
- compat_tbd/libSystem.tbd gained _getaddrinfo _getprogname _inet_ntop _snprintf _recv _dlerror _dup2 _setenv.
- webd2 cache dir /var/mobile/Library/Caches/skeuse_webd2 (mobile) must exist: add to prepare_se_rootfs.sh

## r23 AppSync / Veteris installs (FIXED in source, live-verified 02:54)
- Cause: Substrate's MSHookFunction (CydiaSubstrate 2016) silently does nothing on this kernel (no patch, *old=NULL), and MobileSubstrate.dylib loads tweaks in its own initializer. AppSync Unified's installd tweak therefore never hooked MISValidateSignatureAndCopyInfo => installd error 0xe8008001.
- Fix (tools/skeuse_veteris.c, installd only, off switch /private/var/tmp/skeuse_no_appsync): load CydiaSubstrate framework FIRST, redirect its MSHookFunction to our minimal Thumb-2 patcher (8-byte `ldr.w pc` + trampoline kept in our own __TEXT block: anonymous mmap pages are NOT executable here even when mapped RWX), then dlopen MobileSubstrate.dylib. Only Thumb prologues of push/add r7,sp/push.w/mov/sub sp are relocatable; others log "ms-hook ... not relocatable" and are skipped.
- The same Substrate-function-hook limit applies to any other tweak that uses MSHookFunction (MSHookMessageEx on ObjC worked: VeterisAuth). Generalising = hook MSHookFunction in every process that loads tweaks; do it per process like installd.
- Veteris install now fails only with "Incorrect architecture" for arm64-only IPAs (Minecraft PE). Not a system bug.
- Remove the diagnostic blocks (installd-mis, installd-vmprot, installd-mmap, ms-lookup) before the final image.
- r23: "Incorrect architecture" on every 32-bit IPA fixed: installd read CPU from host_info(HOST_BASIC_INFO) = ARM64 (iOS 10 kernel). tools/skeuse_veteris.c interposes host_info in installd only to report type 12 / subtype 11 (armv7s). Angry Birds installs (02:57). Switch: /private/var/tmp/skeuse_no_cpufix. Other processes still see ARM64 from host_info/sysctl (hw.cputype 16777228): watch for apps/installd-like code that checks it (MobileGestalt CPUArchitecture not yet checked).
- r23: iFile (Cydia, /Applications/iFile.app) flashed and closed: its CFBundleExecutable is a /bin/bash launcher that execs iFile5; app sandbox denies the second exec (dmesg: SandboxViolation bash process-exec* .../iFile5; /Applications is under /private/var/db/stash/_.xxx). Fix live: iFile.script.bak saved, real iFile5 copied over iFile (4755 root). Any other Cydia app with a script launcher needs the same. A dpkg upgrade of iFile would restore the script. Not in the image build yet.

## Touch/buttons dead after tapping X to delete an app (fixed, Dec 8)
- Cause: SpringBoard's main thread called MobileBackup `LBGetApplicationDocumentUsageInformation(app, queue, block)` and then `dispatch_semaphore_wait(FOREVER)` (SpringBoard 0x24c64). Nothing ever calls the block here, so SpringBoard hangs. backboardd and the kernel were fine (its crash log showed every thread idle).
- Fix: `tools/skeuse_sbfix.c` (in `build_compat.sh`) interposes that call in SpringBoard only and invokes the block with a nil result. Off switch: `/private/var/tmp/skeuse_no_sbfix`. Verified on the phone: the delete prompt appears and touch stays alive.
- Method that found it: `kill -ABRT <pid>` on a frozen SpringBoard writes a crash log with all thread stacks.


## Repo sync (Dec 8, ~03:40): what the repo and the phone now agree on, and what is still open
Synced (phone file checksums vs repo, whole `/usr/libexec`, `/usr/sbin`, LaunchDaemons, camera/GPU/Metal frameworks, SpringBoard plists, N69 media plists):
- `tools/ondevice/out/skeuse_webd2` was older than the phone's; replaced with the phone's build (md5 37566b86...).
- `deploy/se_hardware/usr/lib/libSkeuSECompat.dylib` rebuilt from current source (includes `skeuse_sbfix.c`; installd diagnostics removed from `skeuse_veteris.c`). The phone still runs the build with the diagnostics (installd logging only; no behaviour difference).
- **Apps and tweaks installed live on the phone were NOT in any build script** (a fresh image would have lost AppSync, Veteris, iFile, Barrel...). Now captured in `deploy/user_payload/` (`userpayload.tar`, `files.list`, `dpkg_status_fragment`) and merged by `tools/build_jb_bootstrap.py` (checked: builds, no duplicate packages or paths). Refresh with `tools/pull_user_payload.sh`. iFile's real binary fix is inside that tar.
- `tools/prepare_se_rootfs.sh` now creates `/var/mobile/Library/Caches/skeuse_webd2` (webd2 socket/cache dir).
- Everything else that differed was generated by the scripts (launchd plists, N69 media plists, hosts, apt hook).

Still open (not fixed anywhere yet):
- **Touch dies ~20 min after every boot** (SpringBoard and backboardd alive, DFU boot restores it). Unexplained. Diagnose with `kill -ABRT <SpringBoard pid>` and read the stacks (see memory note freeze-diagnosis-kill-abrt); the delete-X freeze was a different bug (fixed above).
- **Camera.app preview still black on the default Photo preset:** `choose_isp_preset` picks 4032x3024 unbinned for 3264x2448, which overflows the ISP SIF (0 frames, then -11819). Fix is built (`tools/ondevice/out/H6ISP.mediacapture`, source `h6isp_mediacapture.c`; clamps rear 4:3 to cfgIdx 5 + FES, 1024x768) and is picked up by the next image, but is NOT deployed to the phone (it lives in /System and needs a mediaserverd restart). `p32_cam` kernel (built, not booted) is not needed for this.
- **Weather.app blank, killed by 0x8badf00d:** Weather and WebViewService are the only stock apps with `com.apple.private.security.container-required`; the kernel sandbox then rejects "bad address" and the app cannot even write its own container. Proposed fix (not applied): re-sign `/Applications/Weather.app/Weather` ad hoc without that entitlement (entitlements listed in `work/team/r25_weather.md` section 3), then check `wprobe` lines in `skeuse_tlsd.log`. NC weather is unaffected.
- **Cydia apps out of the box:** script launchers, setuid helpers, process-exec from sandboxed apps. iFile only works because of the binary swap.
- **Safari modern engine:** recommends CyberKit single-process WebKitLegacy backport (+ PoomSmart/Polyfills as a quick win) and a touch/click/scroll/keyboard diff for `libSkeuSESafari.c` (report section 5). Not applied.
- **Minecraft crash 02:59** (uncaught ObjC exception, SIGABRT), undiagnosed.
- `skeuse_veteris.c` still has the Veteris-only observers (`vet-first-bytes` logs response bodies to the app's cache dir) and the `installd-tweak`/`ms-hook` trace lines; harmless but should be gated or removed for a release.
- Leftover debug stubs on the phone only: `/sbin/fsck.skeuse`, `/sbin/mount.skeuse`, `/usr/lib/libSkeuSECompat.dylib.{r24bak,r25bak,pre_sbfix}`, `/usr/libexec/skeuse_*.r2?bak`. Not in the repo or image.
- Long-standing: cellular, iCloud/iMessage, Siri, App Store, Stocks NC row values, untethered boot, replace the AppSync hook with a direct libmis patch.
- Before publishing the repo: `/Users/you` appears in about 8 files and device identifiers appear in many text files.

## Installs broke after reboot (fixed Dec 8 ~03:40, repo + phone)
- Symptom: Veteris installs fail with `MISValidateSignatureAndCopyInfo failed ... 0xe8008018` (mobile_installation.log). Cause: installd is launched before `com.skeuse.substrate` runs `launchctl setenv DYLD_INSERT_LIBRARIES`, so after any reboot it ran without libSkeuSECompat (no AppSync hook, no host_info CPU fix). Restarting it by hand had hidden this.
- Fix: `com.apple.mobile.installd.plist` now carries `EnvironmentVariables/DYLD_INSERT_LIBRARIES` (phone: live plist, original saved at /private/var/tmp/installd.plist.orig; repo: `prepare_se_rootfs.sh` step 3b5 + staging plist). Same trap applies to any other daemon that starts before the substrate job: give it its own env if it needs the library.
- Also this turn: Weather.app re-signed without `container-required` (phone only so far; the repo step is still to do after the user confirms it works), camera `H6ISP.mediacapture` r24 build is on the phone.

## Camera "Failed to start session" (Dec 8 ~03:45) and p32_cam
- Third-party FastCamera shows "Failed to start session". H6ISP log: earlier sessions streamed fine (977 frames at 640x480, cfgIdx 5 + FES, so the r24 H6ISP build is live and OK), but the failing session sets FormatIndex 0 and then stops with frames=0 and NO StreamStart, i.e. Celestial gives up before asking the ISP to stream.
- verified, 0x38 B) which iOS 10's AppleM2ScalerCSCDriver answers `kIOReturnUnsupported` (0xe00002c7); Celestial drops every frame/fails the session whenever capture size != ISP stream size. Fix = kernel `p32_cam` (`tools/patch_kernelcache_p29.py`, selector-0 cave). Probes: `r24_vt_probe`, `r24_vdo_probe` staged in /private/var/tmp on the phone.
- Weather re-sign is now in `prepare_se_rootfs.sh` (+ `deploy/weather_nocontainer.ent.plist`) as well as on the phone.

## Veteris 4.1.3 -> 4.1.4 update (Dec 8 03:49)
- Updated through Cydia; app launched ("Veteris Auth: session ready") and the user reports it loads now. No system change was needed. Seen in dmesg: `Veteris deny file-map-executable /private/var/tmp/cy-*.dylib` (Substrate's temporary tweak copy cannot be mapped by a sandboxed app); harmless here, but if a tweak ever fails to load in an app, look there.
- Rule: app updates must never need app-side patches (see memory no-app-binary-patches). iFile's real-binary swap (sandbox refuses the bash launcher) is still an app-level workaround; the system fix is the r26 Cydia-apps kernel/sandbox work.
- Exception to the no-app-patch rule (user, Dec 8): stock Apple apps such as Weather.app may be re-signed or patched, as long as it is done in `prepare_se_rootfs.sh` and on the phone. Third-party and Cydia apps may not.

- **Camera confirmed working by the user (Dec 8 ~04:00)** on `p31_cam` with the r24 H6ISP build. `p32_cam` stays unbooted and optional. Remaining camera checks: shutter/still capture, front/rear flip, video recording.

## Touch death investigation (Dec 8 04:25)
- Buttons keep working, touch dies: input fails below backboardd. SpringBoard main thread idle (ABRT stacks); restarting backboardd + SpringBoard does not revive touch; kernel log (filtered) shows nothing from AppleMultitouchSPI (no killDevice/doom-timer lines, driver still in the registry with its user client owned by backboardd).
- Kernel driver has a reset "doom timer" and a bootload-retry/kill path (`strings` of p31_cam.raw); the userland MultitouchHID plugin defers detection-mode changes until "bootloaded". No evidence yet which fires.
- Added: `/private/var/mobile/Library/Logs/backboardd.log` (stderr of backboardd via its launchd plist, repo: prepare_se_rootfs.sh), `tools/ondevice/skeuse_mtprobe.c` (dumps multitouch registry entries; needs a healthy-boot baseline to compare), watcher script /private/var/tmp/tw.sh -> touchwatch.log (phone only).
- Next: after a DFU boot take a baseline with `skeuse_mtprobe`, then test whether a display sleep/wake (power button) triggers the death (display off/on events precede the 04:23 death; 04:03 sleep/wake survived).

## Touch death ROOT CAUSE — fix awaiting morning boot
- iOS 6 MultitouchSupport only power-cycles the N1 touch IC across display sleep when IORegistry `DisablePowerForUILock=true` is on AppleMultitouchN1SPI; the iOS 10 N69.mtprops dropped it. Without it the LCD LDO goes off under a still-powered touch IC and the controller wedges (`work/team/r27_touch.md`).
- Fix A (userland, repo + phone): `DisablePowerForUILock` added to N69.mtprops C1F57,5 (deploy/se_hardware, staging, phone). Effective at the next boot via mtmergeprops; p31_cam is enough.
- Fix B (optional, kernel): `tools/patch_kernelcache_p31_touch.py` -> p33_touch.img4, layered on the unbooted p32_cydia; do not use for the first daily boot.
- TEST (needs user): after DFU boot, lock/unlock a few times, expect dmesg `dpmuLDOSelect=0x2 enable=0/1` on every sleep/wake and touch alive after 60+ min.

## iMessage / activation — blocked on user DFU
- Activation via the iOS 10.2.1 mobileactivationd10 (no iCloud account needed) is staged and verified under dyld64, but needs SEP (aks_sik_collection etc.) and baseband IMEI, neither up on p31_cam. Needs a live-SEP boot (deploy/sep/boot_skeuse_se_sep.sh) with the user in DFU. See work/team/r27_imessage.md.
- Hotspot: join the user's hotspot SSID in Settings > Wi-Fi on first use (not known to us).
- Touch fix C (userland, live now): `tools/skeuse_mtpower.c` in libSkeuSECompat answers `DisablePowerForUILock=true` for backboardd's IORegistryEntryCreateCFProperty, so the fix does not depend on the boot-time mtmergeprops or a kernel (mtmergeprops only edits the IOKit personality; a live run did not change the running driver). Deployed on the phone 05:11 (backup /private/var/tmp/libSkeuSECompat.pre_mtpower), backboardd restarted, repo lib updated. Unverified: needs one screen wake + lock; expect dmesg dpmuLDOSelect=0x2 enable=0/1 on each sleep/wake. Off switch skeuse_no_mtpower.
- Touch fix C (user confirmed touch works) verified in part (05:20): `tools/ondevice/skeuse_hidkey 12 48` injects a Power key press from SSH; with skeuse_mtpower live every sleep/wake now toggles touch LDO `dpmuLDOSelect=0x2` (enable=0 then 1), no "Killing device" errors over 8 cycles. Still needs the user's finger to confirm touch responds after wake and stays alive 60+ min.
- `tools/ondevice/skeuse_launch <bundle-id>` launches apps over SSH (SBSLaunchApplicationWithIdentifier); returns error 1 while the lock screen is up, so app launch sweeps need the screen unlocked first (needs the user).
- Touch IC state (05:25, `tools/ondevice/skeuse_mtstate`): screen asleep -> isPowerEnabled=0 and getReport fails (e00002e3, as designed); after a Power-key wake -> isPowerEnabled=1 and the firmware answers getReport(0x70). Before the fix the IC stayed powered in sleep. Finger test still pending.
- **Touch confirmed working by the user (Dec 8)** after the skeuse_mtpower live fix. Still to confirm: it survives 60+ min and repeated lock cycles.

## Live-SEP boot prepared (Dec 8 05:30) — waiting for the user in DFU
- Staged: `work/se_tools/turdus_merula/turdusra1n` (v1.1.1 from sep.lol, only the A9 tool, not the restore binary), `pongoterm` (built from pongoOS/scripts), SEP firmware extracted + SHA-verified from the local 14D27 IPSW.
- Kernel: `tools/r27_livesep_kernel.py` turns p31_cam into `p31_livesep` (stock AppleKeyStore body, sel 10/11 keywrap shim and the r21c sel-17 lock-state bridge kept; SEP-less stub removed). img4: work/se_boot/kernelcache.skeuse.n69.p31_livesep.img4. UNBOOTED; iOS 6 keybagd/securityd behaviour against a live SEP is untested (risk: keychain/passcode).
- `deploy/sep/capture_sep_blocks.sh` now calls the real turdusra1n flags (`-g`, then `-g -i sep.img4 -C shcblock`); output file names are unverified. It needs two DFU entries (user) and may take retries.
- Then: `deploy/sep/boot_skeuse_se_sep.sh p31_livesep` (also unverified). Fallback if it fails: `tools/boot_skeuse_se.sh p31_cam`.
- Blocks captured (user, turdus_merula --get-shcblock / --get-pteblock, 06:07/06:13); copied to work/se_boot/sep_blocks/{shcblock,pteblock}.n69.bin. SEPROM exploit succeeded in the pteblock run. Earlier turdusra1n -g failures: same binary as the user working copy; the user ran `-D` from Terminal and it worked first try. boot_skeuse_se_sep.sh stage 1 now `turdusra1n -X -P pte -p sep.im4p` (untested).
- How the SEP blocks were captured: docs/sep_live_boot.md.
- Flash image rebuilt Dec 8 06:25 with every tonight fix (mtpower lib, N69.mtprops, installd env, Weather re-sign, camera, user payload): root.tar sha256 e9814a71…8e20 (2.53 GB), data.tar bdeded19…933e; previous tars in work/flash/prev_r27/. Not flashed. Plan: after the tethered 10.2.1 restore + post-restore blocks, flash with tools/flash_skeuse.sh, boot with live SEP.

## Dec 8: Skeuse IPSW
- [x] `tools/build_skeuse_ipsw.py` -> `work/ipsw/SkeuSE_iPhoneSE_iOS6_14D27.ipsw` (1.5 GB). turdus_merula `--ipsw-info` parses it; OS dmg has Apple's GPT map, clean `fsck_hfs`, all 56k owners verified. See docs/skeuse_ipsw.md.
- [ ] Restore it on the phone (needs DFU) and check restore steps (ASR, fixup var), then `-TP` boot; kpf vs our patched kernel is the main unknown.
- [x] `tools/make_kpf_variants.py` -> `work/tm_mods/kpf_noop.bin`; accepted by `turdusra1n -K` validation. [ ] On-device: `-TP <pte> -K kpf_noop.bin` with our kernelcache installed (IPSW restore installs it; ramdisk-flashed phone needs it copied to /System/Library/Caches/com.apple.kernelcaches/kernelcache).
- [x] docs/activation_test_plan.md (gated plan; image still carries the old forced-Activated lockdownd patch: swap to stock + 3 fixes before the genuine test, user decision), docs/baseband_imei_notes.md, Linux IPSW path notes in docs/skeuse_ipsw.md. Dropped (user/safety): building a partial kpf from kpf_tethered's patches; the no-op kpf stays.

## Dec 11: generic tweak loader + camera findings
- [x] `tools/skeuse_tweaks.c` (in libSkeuSECompat): reads every `/Library/MobileSubstrate/DynamicLibraries/*.plist`, applies Filter (Bundles/Executables/Classes/Mode/CoreFoundationVersion) and dlopens matches in any process, after redirecting MSHookFunction. Replaces the per-app special cases; any future tweak loads with no code change. Log `/private/var/tmp/skeuse_tweaks.log`; off `skeuse_no_tweaks`; skip list `skeuse_tweaks_skip`; crash-loop guard (2 deaths within 20 s => none). `MobileSafety` is skipped (its alert loops via `killall backboardd` because Substrate's bootstrap never sets MSSafeMode). Was: StatusColor/PreferenceLoader never loaded, so no StatusColor in Settings.
- [ ] Verify StatusColor entry in Settings and that sandboxed Settings can read `/Library/PreferenceBundles` (not yet seen: Settings was not opened after the loader went in).
- [x] `tools/skeuse_camtrace.c` (Camera only): logs `captureStillImageAsynchronouslyFromConnection:` and its completion to `/private/var/tmp/skeuse_camtrace.log`.
- [ ] Camera iris stays closed / no stills: phone runs kernel `p34_amfi` (cmp vs `p34_amfi_cam`: 93 bytes = the IOSurfaceAccelerator sel 0 hook). Boot `p34_amfi_cam` (needs DFU). Camera.app crash on video end: nil path in `-[PLVideoView _updatePosterImageView]`.
## Dec 17: escrow bag (Manager issue 38)
- [x] lockdownd `_create_escrow_bag` failed with AppleKeyStore -536870207 (0xe00002c1, not privileged): the iOS 10 kernel gates escrow bag creation on `com.apple.keystore.escrow.create`. Added to `tools/ondevice/lockdownd.ent.plist` (prepare_se_rootfs 5b3 signs it). Signed copy staged on the phone at `/usr/libexec/lockdownd` (original `.pre_escrow`); takes effect after a reboot.
- [ ] Verify after a tethered boot: `idevicepair pair` and Finder no longer say "passcode protected", syslog has no `_create_escrow_bag` errors. NOT verified yet. Restarting lockdownd live hangs it while CommCenter10 is up (it blocks in a CoreTelephony call); on Dec 17 it only recovered after unloading `skeuse_cc_service.plist`, so the modem stays off until the next reboot. `idevicepair pair` succeeded with the new signed lockdownd but no `/Library/Lockdown/escrow_records` appeared, so the escrow fix is unconfirmed (needs Finder/iTunes or a pair with escrow).
