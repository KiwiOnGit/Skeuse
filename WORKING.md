# Skeuse: what works (iOS 6.1.4 on iPhone SE n69, iOS 10.2.1 kernel)

The opposite of [TODO.md](TODO.md): everything confirmed working, for documentation. The details and the "why" for each item are in [docs/].
Last updated Dec 8 (Rounds 21 to 26 added at the end; the rest of this file is Round 10 and earlier). Active tested setup: kernel **`p29_r10_aop_aes`** (`p29_r10` + AOP + `--enable aes_0x835,aks_wrap`, `fat32`, Wi-Fi `GET 103`, `IOSurfaceSendRight`; unified next-boot kernel **`p29_r10_aop_a64_aes`** built via `tools/build_kernel_se.sh`), dyld cache and rootfs through Round 10. See [TODO.md](TODO.md).

The [iPhone 6s microphone test](docs/sep_live_boot_6s.md#microphone-on-n71ap) also confirmed Voice Memos recording and playback on N71AP running iOS 6.1.4.

Legend: ✅ seen on the phone · 📜 confirmed from the device log (no visible UI)

---

## Boot chain

- ✅ Tethered boot from DFU with `tools/boot_skeuse_se.sh`: patched iBSS/iBEC, n69 DeviceTree, patched iOS 10.2.1 kernelcache (img4 with IM4M).
- iOS 15 removed (Dec 6, `tools/replace_ios15.sh`): iOS 6 root on disk0s2, Data (/private/var) on the 12.5 GB disk0s1; the old 1 GB Data stays on disk0s3. (Before: ✅ dual boot with iOS 15.)
- 📜 (emulator only) iOS 6-only layouts: Data on a journaled HFS+ disk0s1 with root on disk0s2 boots to SpringBoard, both for the in-place iOS 15 removal and for the clean flash layout. Scripts: `tools/replace_ios15.sh`, `tools/flash_skeuse.sh`.
- ✅ The iOS 14.8 SSH ramdisk can mount, fsck and edit both iOS 6 volumes. Writes survive as long as you `/sbin/reboot` before going back to DFU.
- ✅ The original iOS 6 Apple logo shows at boot.
- 📜 launchd starts and loads all LaunchDaemons. The rootfs remount, fstab and Data volume mount at `/private/var` all work.

- ✅ Home and volume hardware buttons (kernel p28h HID fixes + IOHIDLib queue-lock fix, round 6).

- ✅ Power button: holding it shows iOS 6's "slide to power off", and the slider really shuts the phone down.
- ✅ Haptics (vibration) when flipping the ringer switch.

- ✅ Lock and wake: Power locks, Home/Power wake the screen, slide to unlock (after `tools/deploy_lockfix.sh`).
- ✅ 12 GB Data volume on disk0s1 (iOS 15 removed); About shows 12 GB capacity.

## Kernel (iOS 10.2.1 running 32-bit iOS 6 userland)

- 📜 32-bit commpage, iOS 6 shared region at 0x30000000, dyld cache mapping and slide.
- 📜 Code signing: CS_KILLED, header-page and sub-16K checks relaxed, so iOS 6 binaries run.
- 📜 4K-on-16K memory: mprotect, fourk mmap, misphased MAP_FIXED file mappings.
- 📜 Threads: pthread_t at the stack top (PTHREAD_T_OFFSET 0), so iOS 6 thread teardown works. bsdthread_register's 7th argument is zeroed.
- 📜 gettimeofday no longer writes to a garbage pointer (p28), and the clock is correct with the round 5 libc stub fix.
- ✅ AppleKeyStore shim (p27): no passcode prompt, device treated as "no passcode". With opt-in `--enable aes_0x835,aks_wrap` (`p29_r9_aes`), Keychain encrypt/decrypt (`AES 0x835` + `AKS sel 10/11` KeyWrap/KeyUnwrap) works end-to-end.
- ✅ Battery level: the AppleHDQGasGauge entitlement bypass (p28a) fills the battery icon.
- ✅ USB device enumeration (`PID 0x12a8`), `usbmuxd`, `lockdownd` (`6.1.4`, `10B350`), and live OpenSSH on port 22 via `iproxy 2222 22` (round 7/8b).
- ✅ Sandbox `mpo_cred_label_update_execve` seatbelt-profiles fix (`p28s`/`p28h`), `memorystatus_control` 12-byte ABI (`p28y`), and `sysent[365]` `_enosys` (`p28z`).
- ✅ `IOSurfaceSendRight::sMethods[0].count1` (`0x3c8 -> 0xffffffff`, `p29_r9`) fixing cross-process `IOSurfaceLookupFromMachPort` in `backboardd`, plus `IOSurfaceClient::get_info` multi-plane `0x28`-stride YUV cave.

## Connectivity & Hardware (Bluetooth, Wi-Fi, GPU Foundation)

- ✅ **Bluetooth (BCM43452A2 "Hans") — FULL HARDWARE & AUDIO WORKING (Round 9):** extracted HCD blobs from iOS 10 `BlueTool` into `/etc/bluetool/` with `n69ap`/`n69uap` `.boot.script`, `.init.script`, `.deepsleep.script` + unparked BT LaunchDaemons. Settings → Bluetooth turns ON, discovers nearby devices, **AirPods connect and play audio!**
- ✅ **Wi-Fi (BCM43452) — FULL INTERNET, 3-BAR STATUS ICON, WPA2, DHCP, DNS & ROUTING WORKING (Round 9/10, `p29_r9_aes`):** `skeuse_wifiloader` loads all 4 firmware/NVRAM/CLM/TxCap images (`FirmwareLoaded now: 1`), `wifid` scans real networks (`SCAN_RESULT` `+0x10` shift fix), saves WPA2 passwords to Keychain (`aes_0x835` + `aks_wrap`), associates (`Completed Apple80211AssociateAsync (0)`), reports active SSID via `GET IOC 103` 32-bit shim (3-bar status icon + Settings checkmark), gets DHCP IPv4 (`192.168.1.7`), and with `CaptiveNetworkSupport.bundle/Info.plist` `Enabled = false`, Safari and Cydia download cleanly at 1.3+ MB/s.
- ✅ **AOP / M9 Motion Sensors (Accelerometer / Screen Rotation, Gyroscope, Compass) — FULLY WORKING LIVE (Round 10, `p29_r10_aop_aes`):** `skeuse_aoploader` + `aopfw.bundle` + `com.skeuse.aoploader.plist` auto-boot the M9 coprocessor on every launch (`===( AOP IS READY )===`, `mpu6800`, `HSCDTD601A`, `AppleSPUHIDDriver`). **Screen rotation and Compass.app confirmed working live!**
- ✅ **Microphone & Voice Memos (`VirtualAudio.r10` +32 dB PGA + `N69/VAD` +9 dB `AUNBandEQ` + CoreData v3, Round 10):** `VoiceMemos` records, saves, and plays back real voice cleanly!
- ✅ **Camera ISP & Video Recording (Milestone 1 + Milestone 2 + `H264H2.videoencoder` LIVE & VERIFIED, Round 10):**
  - `H6ISP.mediacapture` (`tools/ondevice/h6isp_mediacapture.c`, pure 32-bit `armv7s`, zero kernel patches) drives both rear `IMX247` (`0x0247`) and front `OV9762` (`0x9762`) with hardware AE/AWB/CAF, outputs `'BGRA'` frames for live viewfinder preview under `CA_NO_ACCEL=1`, sets `CFNumber` 3A metadata (`AEStable`/`AWBStable`/`AFStable`/`AFStatus=4`), and delivers still frames to `StillImageBufferQueue` (verified live E2E `EXIT=0`!).
  - `H264H2.videoencoder` (`tools/ondevice/h264h2_videoencoder.c`, pure 32-bit `armv7s`, zero DSC/kernel patches) implements `H264H2EncoderRegister` (ITU-T H.264 Baseline Level 3.1 `I_PCM` for `'BGRA'`/`'420f'`/`'420v'`); verified live via `VTCompressionSessionCreate('avc1')` + `EncodeFrame` (`EXIT=0`) and bit-exact Apple `VTDecompressionSession` decode (`3/3` frames, `status=0`)!
  - All 8 N69 setfiles + `adc-poseidon.bin` + `H6ISP.mediacapture` + `H264H2.videoencoder` wired into `tools/prepare_se_rootfs.sh` and `tools/ondevice/build.sh`.
- ✅ **Apple A9 Hardware GPU Acceleration — Metal (M1/M2) + OpenGL ES 2.0 on Metal (M3) ALL PASSED LIVE (`p29_r10_aop_a64_aes`):**
  - `com.skeuse.mtlcd` (64-bit `arm64` `MTLCompiler`/`AGXCompilerCore` daemon, auto-started at boot) + `libSkeuSECompat.dylib` (16-byte aligned `_CFRuntimeCreateInstance` shim + fortified string/math helpers) + VA-compacted (`tools/compact_gpu_dylib.py`: **2.35 GB → 6.5 MB VA**) `IOAccelerat10`, `Metal`, `AGXMetalA9`, `AppleMetalGLRenderer`, `OpenGLE1`, `GLEngin1`, `libGFXShar10`, `libGLProgrammabilit1`.
  - Verified live via `skeuse_gputest` (`EXIT=0`: Stage A `AGXG5P_C0`, Stage B1 Blit `0x5a5a5a5a`, Stage B2 Hardware A9 Clear `0xff00ff40`) AND `skeuse_glestest` (`EXIT=0`: `GL_RENDERER = Apple A9 GPU`, `GL_VERSION = OpenGL ES 2.0 Metal - 38.3`, FBO `glClear` `0xFF00FF40`, and **live GLSL ES 2.0 vertex+fragment shader compile, link, and hardware quad draw** `0xFF8000FF`, `err=0x0`)! Wired into `tools/prepare_se_rootfs.sh`, `tools/deploy_gpu_m3.sh`, and `tools/build_kernel_se.sh`.

## Display and graphics

- ✅ Full-screen 640×1136 retina output with no band or wrap. The fix forces `iomfb_pa` physical scanout and relaxes the lock_surface size check (p26).
- ✅ Software-rendered QuartzCore (`CA_NO_ACCEL`) presenting through IOMobileFramebuffer swaps. **Animations are fluid.**
- ✅ Text, labels, buttons and alert boxes render correctly: QuartzCore Shmem uses 16K page masks (round 4).
- ✅ IOSurface lock/unlock for single-plane BGRA surfaces.
- ✅ VSync and swap notifications (IOMFB VSync type 5).
- ✅ **Brightness slider changes the real backlight** (Settings → Brightness & Wallpaper).
- ✅ Brightness & Wallpaper screen with wallpaper thumbnails (round 5, `_sandbox_check` stub → assetsd).

## Input

- ✅ Multitouch: N1 SPI firmware and calibration load, and touch works everywhere.
- ✅ **Speaker output:** keyboard clicks, the ringtone preview (Settings → Sounds) and alert tones (Tweet) all play. ⚠️ The volume is stuck at maximum (see TODO).
- ✅ **Vibration** worked (felt on failed passcode attempts during the p26/p27 boots).
- ✅ Notification Center pull-down, which is smooth.
- ✅ AssistiveTouch is there as a software Home / lock / volume / multitasking button. **Volume Up/Down does nothing yet**: sound plays, but always at full volume (see TODO.md, Audio).

## SpringBoard and system UI

- ✅ Setup.app runs from start to finish: language, country/region, activation step and the rest of setup.
- ✅ Activation is bypassed: lockdownd is short-circuited to WildcardActivated / "Activated", and purplebuddy SetupDone is set.
- ✅ Boots straight to an **unlocked home screen** and stays on: `SBDontLockEver`, auto-lock and auto-dim Never, and the stale passcode-lockout keys removed.
- ✅ Home screen, icons, wallpaper and the status bar (clock, battery).
- ✅ Swiping between home screen pages.
- ✅ Icon wiggle mode, moving icons and creating folders.
- ✅ Multitasking bar (AssistiveTouch → Multitasking): switching apps and force-closing them.
- ✅ Notification Center weather/stocks widgets load, ask for location and then show "Offline" (no network, expected).
- ✅ The Apple ID / alert popups appear and render properly.
- 📜 SpringBoard honours `SBDisableMailAutoLaunch`.

## Apps

- ✅ **Cydia (1.1.30) + Cydia Substrate + PreferenceLoader + Tweaks (Round 8b/9/10):** Cydia opens cleanly, installs/upgrades fat `[armv6/v7, arm64]` packages (`fat32` kernel fix), and auto-patches `SubstrateLoader.dylib` (`skeuse_patch_substrate` + `99skeuse-substrate` APT hook + `com.skeuse.substrate.plist`). Verified live: **StatusColor** appears in Settings and colors the status bar!
- ✅ **Settings (Preferences)** opens, scrolls and navigates:
  - Brightness & Wallpaper works, and **choosing a new wallpaper applies it**.
  - General → About shows iOS 6.1.4 (10B350), model MLLN2VC/A, 12 GB capacity, the real serial number, and the real Wi-Fi and Bluetooth MAC addresses.
  - Wi-Fi lists real nearby networks and joins WPA2 networks; Bluetooth toggles ON, discovers devices, and connects AirPods.
  - About → Diagnostics & Usage lists the log entries.
  - Usage: the battery percentage shows (99%).
- ✅ **Notes:** typing works, and a note survived closing the app from the multitasking bar and reopening it (saved to the Data volume).
- ✅ **Messages:** composing and "sending" to a number works. The message is still there after force-closing (stored locally; nothing actually sends without cellular).
- ✅ **Clock:** world clock shows the correct time; stopwatch and timer both work.
- ✅ **Keyboard:** appears and types correctly, **with key-click sounds**. (No emoji key: iOS 6 has no emoji keyboard until you add it in Settings → General → Keyboard → International Keyboards. Not a bug.)

## Power / thermal

- ✅ The battery percentage reads correctly and updates (dropped to 99% during testing).
- ✅ Only slightly warm after heavy testing with software rendering.

## Time

- ✅ The clock is correct (US Pacific is the default time zone).
- 📜 timed / CoreTime runs.
- 📜 No more epoch-0 timestamps (round 5).

## Daemons running normally (📜 from the log)

- launchd, configd (with the patch 20 fix), lockdownd, backboardd, SpringBoard, lsd, keybagd, mstreamd, installd, profiled, softwareupdated, searchd (indexes apps), timed, apsd, mDNSResponder, iaptransportd, ptpd, fud, misd, OTACrashCopier, awdd, UserEventAgent, mediaserverd (starts; audio device fails, see TODO).
- CommCenterLite (modem-less CommCenter) on iPhone8,4, so Setup no longer crash-loops.
- xpcd no longer SIGKILL-storms.
- syslogd writes `/var/log/system.log` on Data, which the ramdisk can read for debugging.
- ReportCrash writes crash reports to `/var/mobile/Library/Logs/CrashReporter`.

## Tooling

- `tools/patch_kernelcache_se.py` builds the base kernel. `tools/patch_kernelcache_p28.py` adds p26–p28 and checks every site; `--skip` lets you bisect.
- `work/se_boot/kc.norenames.bpatch` is the full stock → p28 diff.
- `tools/patch_dyld_cache_16k.py` is idempotent and checks every site. It covers 16K mappings, GCD, IOKit OOL, SecTask bridge, sandbox_init, IOSurface selectors, IOMFB VSync, CoreData v2, QuartzCore Shmem, `_sandbox_check` and the gettimeofday stub.
- `tools/prepare_se_rootfs.sh` prepares the rootfs end to end, including the round 4/5 rootfs and prefs changes.
- `tools/deploy_round4.sh` and `tools/deploy_round5.sh` write in place on the phone over the ramdisk SSH socket. They check before writing, back up first and reboot cleanly at the end.
- The emulator (`emu/Inferno`) boots the same userland, with SKEUSE_SYSTRACE and SIGKILL/LOADFAIL traps.

---

## Rounds 21-26 (Dec 7 evening to Dec 8, kernel `p30_r20_all`, then `p31_cam`)

Everything below was seen working on the phone.

- ✅ **Veteris app store** lists and installs apps (plain HTTP to its API plus `VeterisAuth`/`VeterisHelper` tweaks loaded by `tools/skeuse_veteris.c`). Angry Birds and Minecraft PE install and run; Minecraft runs very fast.
- ✅ **Unsigned/IPA installs via AppSync Unified** in installd. Substrate's `MSHookFunction` does nothing on this kernel, so `skeuse_veteris.c` carries its own Thumb-2 hooker (trampolines in a reserved `__TEXT` block patched with `vm_protect`) and redirects `MSHookFunction` to it. installd also gets a `host_info` interposer that reports armv7s (the iOS 10 kernel says arm64, which made every 32-bit IPA fail with "Incorrect architecture").
- ✅ **Notification Center weather** with live data (clouds over the moon): `skeuse_weather.c` answers the dead Yahoo YQL host through `skeuse_tlsd`; `CPNetworkObserver` is remapped so NC never flips to "offline".
- ✅ **Safari with a modern WebKit**: `skeuse_webd2` (arm64, iOS 10.2.1 WebKitLegacy under `/usr/lib/dyld64`) renders into IOSurfaces that `libSkeuSESafari` shows inside stock MobileSafari (typed URLs, drag scrolling). Google, Wikipedia and Hacker News paint. Limit: no ES modules or ES2020, so YouTube and the apple.com hero fail.
- ✅ **iFile opens** (its CFBundleExecutable was a bash launcher the sandbox refuses to exec; the real `iFile5` binary now sits in its place, setuid root).
- ✅ **Deleting an app from the home screen (tap the X)** no longer freezes touch and buttons: `tools/skeuse_sbfix.c` answers MobileBackup's `LBGetApplicationDocumentUsageInformation` immediately (SpringBoard was waiting on its completion block forever).
- ✅ **Camera hardware path**: ISP streams, `IOSurfaceAccelerator` selector 4 works on `p31_cam`, and `AVCaptureSession` presets 640x480, 960x540, 1280x720, High and 352x288 deliver frames and start the preview layer. (Camera.app's default Photo preset still fails, see TODO.md r24.)
- ✅ Cydia, OpenSSH, Substrate loader, PreferenceLoader, Barrel (3D springboard), MobileSafety are in the image build (`tools/build_jb_bootstrap.py` plus `deploy/user_payload/`).
- ✅ Live-edit helpers: `tools/pull_user_payload.sh` snapshots what you install on the phone into the repo.
- ✅ **Camera works (user-confirmed Dec 8 ~04:00, kernel `p31_cam` + r24 `H6ISP.mediacapture` live on the phone and in the repo/image build).** `p32_cam` (selector-0 VideoToolbox transfer cave) was not needed for this result and has not been booted; keep it as an option if Photo/Medium/Low presets still fail in some app.
