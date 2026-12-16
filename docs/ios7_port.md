# iOS 7.1.2 on the iPhone SE (experimental, IPSW built, nothing booted yet)

Same idea as iOS 6.1.4: the patched 10.2.1 arm64 kernel hosts a 32-bit `armv7s` userland. Source image: **iPhone5,1 7.1.2 (11D257)**
(A6, armv7s, no SEP in its userland; the A7 image is 64-bit-first and carries Touch ID userland).

## Pipeline (all static; no device run yet)
    tools/fetch_ios7_rootfs.sh                    # IPSW -> vfdecrypt.py -> hfsx.py extract -> work/ios7/rootfs
    tools/prepare_se_rootfs_7.sh work/ios7/rootfs # cache + dyld + locationd patches, fips, SEP loader, fstab
    tools/build_flash_image.py --staging work/ios7/rootfs --stock-mount work/ios7/rootfs --stock-owners work/ios7/owners.json \
        --out work/ios7/flash --no-jb
    tools/venv/bin/python tools/make_ios7_kernel.py work/ipsw_build/kernelcache.skeuse.n69 work/ios7/kc/kernelcache.ios7.n69
    tools/build_skeuse_ipsw.py --stock-ipsw ipsw/iPhoneSE_10.2.1_14D27_Restore.ipsw --flash work/ios7/flash --workdir work/ios7/ipsw_build \
        --kernel-im4p work/ios7/kc/kernelcache.ios7.n69 --out work/ipsw/SkeuSE_iPhoneSE_iOS7_14D27.ipsw

## Done (verified by disassembly against the stock iOS 6.1.4 patch sites)
- `patch_dyld_cache7_16k.py`: 7.1.2 cache has 4K-aligned file offsets (iOS 6's were aligned). Zero padding is inserted before mappings 1/2
  (VAs unchanged, so pointers and LINKEDIT-relative offsets stay valid); slide info dropped (no slide, like iOS 6).
- `patch_dyld_cache7.py` (idempotent, asserts stock bytes): sandbox_init*/sandbox_check -> 0, ___gettimeofday, _NXGetLocalArchInfo -> armv7s,
  IOKit OOL MIG variants (5 sites), IOSurface selector renumbering (Lookup, LockPlane, Set/Copy/CopyAll/RemoveValue, SetPurgeable, IsTiled)
  and seed offset, `_pthread_wqthread` QoS->priority cave, `_dispatch_worker_thread2` pending-reset+drain cave.
- `patch_dyld7_4k.py`: mapSegments keeps PROT_WRITE on non-r-x segments.
- 7.1.2 already calls csops(7) in SecTaskLoadEntitlements, so the iOS 6 AMFI/csops bridge is not needed.
- Tools: `dsc_syms.py` (exports + local syms), `dsc_dis.py` / `bin_dis.py` (Thumb-2 disassembly).

- Ported from iOS 6 (re-derived on the 7.1.2 binaries): IOMFB VSync notification 0 -> 5 (`_IOMobileFramebufferGetVSyncRunLoopSource` helper),
  libobjc block-IMP trampolines to 16K (templates sit at 0x37c5a000/0x37c5b000, so the cave offsets are +0x2000/+0x3000, not iOS 6's +0x1000/+0x2000),
  JavaScriptCore `_getpagesize` stub -> 0x4000, AudioToolbox mediaserverd self-kill nop, SystemConfiguration 2s cellular wait,
  Celestial H4 -> H6 camera strings.
- MobileGestalt: 7.1.2 has no per-model plist; the model is found by matching the 20-byte device-tree `/product product-id` against a hash table.
  The SE's product-ids (N69AP, N69uAP) are written over table entries 24/25 (the real iPhone5,1 entry is unknown, the two entries were
  picked arbitrarily; capabilities come mostly from the device tree).
- CoreLocation `CLPlatformInfo::getSystemHardware` (linear search over 20-byte hashes, enum = index) returns kHardwareN41 (0x14) directly;
  the same function in `/usr/libexec/locationd` is patched by `prepare_se_rootfs_7.sh` (step 2b).
- Nothing to patch in 7.1.2: dyld has no `vm_protect`/`mprotect` callers; `IOHIDEventServiceClass::start` takes no `_queueLock`; QuartzCore
  `Shmem::new_shmem` rounds to the global page size; CoreData no longer has the iOS 6 accessor-trampoline allocator (its template pages are unused).
- `tools/build_skeuse_ipsw.py` takes `--flash` / `--workdir`; the iOS 7 IPSW builds, the OS dmg mounts with the patched cache and the 0-mismatch owner check.
- Applying both cache patchers to the stock cache reproduces the shipped cache byte for byte.

## Not done / unknown (needs a device run)
- Nothing was restored or booted. Expect the first boot to turn up more (launchd/daemon crashes, kernel-side iOS 7 userland assumptions).
- IOSurface selectors new in iOS 7 (WrapClientImage/Memory, SetSurfaceNotify, GetTileFormat, CopyDataValueBytes, SetTimestamp, Lock and the
  static IncrementUseCount/GetLimits/BindAccel/SetTiled/YCbCr sites) are untouched; the sites are not located.
- MobileGestalt entry choice (above) and the CL/CM enum (kHardwareN41 = 0x14, taken from iOS 6) are unverified.
- GPU/audio/Wi-Fi overlays (`deploy/se_hardware`, `libSkeuSECompat`) are iOS 6 QuartzCore/binary specific and are not applied; TLS/CVE
  backports and the remaining optional iOS 6 patches (CFNetwork sync timeout, libxpc log spam) are not ported.
- The 7.1.2 RootFS key comes from theiphonewiki (Sochi 11D257 iPhone5,1); it decrypted the dmg and `hfsx.py` parsed the HFS volume, so it is right.

## First emulator boot (Dec 12): the blank screen
The phone showed verbose kernel logs, then black. `tools/emu_build_ios7_image.sh` + `SKEUSE_IOS7=1 tools/run_emu.sh` (emulator reads
`SKEUSE_IOS7` in `kernel_patches.c`) reproduced it: launchd's dyld died at once. Causes, in order found:
- **commpage**: the iOS 6 kernel patch maps the 32-bit commpage at 0xFFFF1000; 7.1.2 reads the stock 0xFFFF4000 (SIGSEGV in dyld right after the cache map).
- **shared region**: iOS 6 patch sets base 0x30000000; 7.1.2's cache is at 0x2c000000. `tools/make_ios7_kernel.py` reverts the commpage patch and sets 0x2c000000+0x14000000.
- **cache code signature**: dyld maps fileSize-codeSignatureOffset as a 4th mapping; the 16K padder left it unaligned (kernel rejects: "Library not loaded: libbsm"). Now padded to 16K.
- **mediaserverd** crash-loop: VirtualAudio.plugin __DATA ends mid 16K page before __LINKEDIT (relocation write faults). Plugin parked (no audio for now).
- backboardd gets CA_NO_ACCEL=1 (software compositing, as iOS 6).
With these the emulator boots all of launchd's daemons incl. SpringBoard and backboardd with no crash reports. The emulator cannot show the UI, so the real picture is unverified.

## Separation from the iOS 6 code (Dec 13)
iOS 6 sources and tools are untouched; everything iOS 7-specific lives in `tools/ondevice/ios7/` (`build.sh`, outputs in `ios7/out`) and `tools/prepare_se_rootfs_7.sh`. The iOS 6 `skeuse_seploader.c` is back at git HEAD and its binary was rebuilt from it.

## What iOS 7 expects (verified on the phone)
- Kernel: stock shared region 0x2c000000+0x14000000 and the stock commpage (`tools/make_ios7_kernel.py`). The stale region made launchd SIGSEGV.
- `/usr/standalone/firmware/sep-firmware.img4` must exist (the restore does not place it); pass `SEP_IMG4` to the prep script.
- AppleKeyStore never gets a SEP endpoint, so every open blocks; `skeuse_akoff.dylib` hands AppleKeyStore openers a stand-in connection and answers MobileKeyBag locally (open succeeds; lock-state selectors 17/35 report no passcode = 3; the rest unsupported), injected into every launch daemon. With plain failure lockdownd saw lock state -1 and refused pairing (`PasswordProtected`). The real cause of the silent SEP is unresolved (AKS power state stays 0, MachineState 27).
- USB gadget: iOS 7 has no `usb_device_arbitrator`/usbmuxd job; `skeuse_usbprobe fix standardMuxOnly` creates the mux interface.
- SpringBoard: the A9 has no iOS 7 GL context and CoreImage dereferences null; `CI_NO_ACCEL=1` forces the software path. Afterwards `CVMCompiler` (GLSL compiler) crash-loops and the display still shows the console: next blocker.
- Dev only (not in the prep script): loopback root shell on 127.0.0.1:2323 over USB (it dies a few minutes after boot, cause unknown), OpenSSH (sshd resets before its banner).

## Dec 13 night: where the boot stands
Booted with the stand-in AppleKeyStore shim: lockdownd pairs (`handle_pair ... succeeded`), `ideviceinfo` works (Activated, 11D257), SpringBoard/backboardd/mediaserverd/securityd stay up, no SpringBoard crash. Console text stays on screen.

Next blocker (found statically, not yet confirmed on the phone): iOS 7's IOMobileFramebuffer builds its own swap struct. `IOMobileFramebufferSwapEnd` -> vtable slot +0x1e0 -> `IOConnectCallStructMethod(conn, 5, this+0x10, 0x138)`: **312 bytes**, selector 5. The kernel translator (`patch_kernelcache_se.py` patch 11) only knows iOS 10's 544-byte struct and iOS 6's 216-byte one, so every iOS 7 swap is rejected and nothing is ever shown. Layer data in the iOS 7 struct: surface ids from struct+0x1c (4 x u32), src rect floats at +0x2c (16 B per layer), dst rect at +0xcc (16 B per layer). Needed: a third case in the swap hook (`make_ios7_kernel.py`, never the iOS 6 patch) that maps the 312-byte layout to the 544-byte one, plus checking `IOMobileFramebufferGetLayerDefaultSurface` and the VSync selectors the same way (patch_dyld_cache7.py already remaps VSync 0 -> 5).
Also open: the real SEP never wakes (AppleKeyStore power state 0, MachineState 27); sshd resets before its banner; the loopback shell stops answering a few minutes after boot; CVMCompiler crashed once running its own generated code before GL was disabled globally.

## Dec 13 late: Setup reached, touch fixed, open issue list
- Touch died after display sleep: iOS 7 MultitouchSupport power-cycles the touch IC only if the driver publishes `DisablePowerForUILock`; `skeuse_akoff` now answers it true in backboardd (same fix as the iOS 6 `skeuse_mtpower`). Setup's Agree page then worked.
- Kernel HID wire format: the iOS 6 serializer hooks are undone for iOS 7 (`HID_REV` in `tools/make_ios7_kernel.py`).
- Dev only (remove before release): Setup watchdog thread in akoff (`/private/var/tmp/skeuse_th.log`), `com.skeuse.setenv` job (did not take effect at boot, set by hand with `launchctl setenv`), loopback shell.
- Open: (1) GPU, (2) sound, (3) wallpapers, (4) Wi-Fi, (5) Bluetooth, (6) camera, (7) flash/torch, (8) after leaving an app, home icons first sit too high with wide spacing and then slide down (find which way is right and stop it).

## Dec 14: fixed and still open
Fixed:
- **Wallpaper** needs the kernel's System Policy `file-map-executable` (op 13) set to allow (`make_ios7_kernel.py`); SpringBoard otherwise hangs mapping OpenCL `clprogram.*.dylib`.
- **Bluetooth**: BTServer picks its Device-ID record by device-tree `product-id`; the SE's id is not in the 39-entry table so registration fails. `skeuse_akoff` returns table entry 38 for BTServer.
- **Sound**: `VirtualAudio.plugin` `__LINKEDIT` moved to a 16K boundary (`tools/patch_linkedit16k.py`).
- **Icons low after closing an app**: `-[SBRootFolderView setIdleText:]` created `_idleTextView` for empty text, and `effectiveStatusBarHeight` adds 20pt while it exists. akoff wraps `setIdleText:` to ignore empty text. Stock layout is the higher one (scroll view top 20, height 436).
- Kernel updates can go over the ramdisk, wrapped with the phone's own IM4M.

Open:
- **Wallpaper intermittently black** with no crash, empty `com.apple.opencl` cache; recovered by `launchctl unload`/`load` of `com.apple.cvmsCompAgent_armv7` then restarting SpringBoard. Suspect the agent wedges after a `CVMCompiler` crash (libCLVMCPUPlugin reading the LLVM bitcode buffer). Root cause not found.
- **Ringer slider**: the Sounds slider saves the Ringtone volume (celestial plist `volumes.broadcast.Ringtone`, min 0.0625) but ringtone loudness does not change. `tools/ondevice/ios7/skeuse_snd` (dev tool, plays a ringtone via AudioServicesPlayAlertSound after `AVSystemController setVolumeTo:forCategory:`) is the test; playback path ignoring the Ringtone category is unproven. Test quietly, not at night.
- Camera (needs an iOS 7 `H6ISP.mediacapture` plus `AVCaptureSession.plist`), flash/torch, GPU.
- Not yet in the build script: this session's rootfs changes need a rebuilt image; remove dev-only items (setenv job, loopback shell, sepdiag) before release.

## Dec 14: camera bring-up status
- iOS 7 Celestial loads `/System/Library/MediaCapture/H6ISP.mediacapture` (`H6ISPCaptureDeviceCreate`, same interface as iOS 6). `tools/ondevice/ios7/h6isp_mediacapture7.c` is a copy of the iOS 6 plugin with the 720p format advertised up to 120 fps: Camera.app's `_mogulFormatFromDevice:` needs a 1280x720 420v format covering `mogulFrameRate` (60, or 120 when the default is unset) or it asserts.
- Photo preview crashed mediaserverd in `HDR.videoprocessor`: `OpenGLWrapper` reads `GL_MAX_TEXTURE_IMAGE_UNITS` into a heap field only if a GL context exists; with none the field is uninitialised and `new float[n]` throws. akoff zeroes `operator new` in mediaserverd (dev experiment, needs GPU for real HDR).
- Video preview: plugin StreamStart failed `CVPixelBufferCreate` -6662 inside mediaserverd, though the same call works from a root shell (`tools/ondevice/ios7/skeuse_cvtest`). Not explained yet; `skeuse_surf.log` probe in akoff.
- With the zeroed-new change the next Camera launch restarted the phone (Apple logo, tethered boot needed); no panic text was recovered. iosurf_accel kernel patch is present in the iOS 7 kernel.
- **Boot-breaking lesson (Dec 14)**: interposing `_Znwj`/`_Znaj`/`IOSurfaceCreate` in akoff (injected into every daemon) left the phone on verbose boot; fixed over the ramdisk. The zero-`operator new` hack for `HDR.videoprocessor` now lives in `skeuse_camfix.dylib` but is NOT enabled: libc++ is not loaded when mediaserverd starts (`Symbol not found: __Znaj`), and a weak NULL replacee corrupts pointers. It needs `_dyld_register_func_for_add_image` patching of that plugin's symbol pointers.

## Dec 14 overnight: camera streams, torch/flash, status of the rest
Camera (verified on the phone with `tools/ondevice/ios7/skeuse_avcap`, a headless AVCaptureSession that runs its own runloop and counts frames):
- Presets Photo/High/Low/640x480/1280x720/1920x1080 all stream at about 30 fps through mediaserverd; no crash; `mediaserverd` pid stable. The Camera app preview itself was not looked at (the phone was locked, `skeuse_launch` is refused on the lock screen).
- Causes found, in order: (1) the plug-in needs `adc-poseidon.bin` and the sensor set files in `/System/Library/MediaCapture/H6ISP/` (the iOS 6 script extracts them from the iOS 10 rootfs; `prepare_se_rootfs_7.sh` now does too). (2) `akoff` leaked one fd per failed IOKit call (the ioerr logger never closed it), so the second stream could not open the firmware (EMFILE). (3) iOS 7's M2Scaler transfer (`IOSurfaceAcceleratorTransferSurface`, BGRA preview buffer to the 420v frame a data output asks for) has no selector in the iOS 10 kernel (`AppleM2ScalerCSCDriver` sel 1, e00002c2); `skeuse_camfix.dylib` (mediaserverd only) does that conversion on the CPU. (4) iOS 7 IOSurface use-count selectors 0x11/0x12/0x13 are 14/15/16 on iOS 10; `akoff` remaps them for IOSurfaceRoot connections in every process. (5) The ISP runs the 640x480 config near 134 fps; the plug-in now publishes about 30 fps (flooding mediaserverd starved the data output). (6) HDR.videoprocessor's uninitialised GL limit: `skeuse_camfix.dylib` swaps the zeroing allocator into that image only (add-image patching of the symbol pointers, no `__interpose` entries).
- A test app must run its runloop; with `sleep()` AVFoundation delivers only a handful of frames (looks like a driver stall, is not).
- The lens saw a dark room: Y plane mostly 0, so luma statistics are not a quality check. Colour/orientation of the picture are unverified.
- `H3ISP` style torch: ISP command 0x0603 `{ch, level 1..6}` on, 0x0602 `{ch}` off (read from the iOS 10 H6ISP plug-in, `SetTorchLevel` at 0x95f8). The plug-in now supports stream property `TorchLevel` (and `FlashMode`: forced/auto flash lights the LED at full power 250 ms before the still frame and switches it off after it, posts PreFlashComplete/FlashFired). Verified: `setTorchModeOnWithLevel:` reached the plug-in and the ISP accepted TorchOn/TorchOff (kr 0). Whether the LED lit, and the flash during a still capture, are unverified (nobody watching the phone).
- Slow motion is not real: the 720p 120 fps format is advertised so Camera's mogul check passes; frames are still paced to about 30 fps.

Ringer slider (silent checks only, no audio played at night): `AVSystemController` getVolume/setVolume for category `Ringtone` read back what was set, so the control plane works; `MediaToolbox.framework/Default` is used (no N69 directory) and its `SystemSoundMaximumVolume`/`SystemSoundVolumeAdjustment` differ from N41's (N41 has per-sound VAD ratios and a 0.59-0.65 speaker cap). Tried (effect on the ringer not heard, no audio at night): an N69 directory copied from N41 (also in `prepare_se_rootfs_7.sh` step 4b3, N69u linked to it); the camera still streams with it.

GPU: see "GPU on iOS 7" below (the earlier plan to enlarge the rootfs was wrong: the 830 MB arm64 cache lives on /private/var, which has 12 GB).

Wallpaper black: unchanged; `skeuse_cvmfix` probe (mach_vm_map in CVMCompiler) is installed on the phone only and has logged nothing yet.

Dev-only items still on the phone: `/var/tmp/{snd,cvt,ap,gv,avcap,pt,launch}`, `skeuse_cvmfix` in the cvmsCompAgent plist, ioerr/wifi/bt/surf logs, `/mnt1/kernelcache.orig.bak`.

## Dec 14 early morning: SpringBoard hangs found (no fix for the wallpaper one yet)
Two different hangs left SpringBoard's main thread blocked with a fresh process each time (`kill -9` has no effect on the stuck `CVMCompiler`; `launchctl remove <label>` in the background gets rid of the jobs; `skeuse_tstack <pid>` shows the stacks, `tools/dsc_syms.py` symbolises them against `work/ios7/dsc_armv7s.orig`):
- **Wallpaper / cvms (the "black wallpaper" cause).** SpringBoard builds the treated wallpaper through CoreImage's OpenCL CPU path (`CI::CLDAGHelper`, `clBuildProgram`, `_cld_createkernels`, `_init_cvms`), which does a synchronous XPC to `cvmsServ`, which does one to `CVMCompiler`. A `CVMCompiler` thread then sticks in the kernel (thread state 4) at `cvmsPluginElementBuild+0x174`, the first `ldrb [r0]` of the bitcode buffer returned by `llvm::MemoryBuffer::getMemBuffer` (r0 = 0x450b19b0, not inside any mapping seen by `skeuse_cvmfix`). Everything waiting on it hangs for good. Pre-faulting the two client mappings in `skeuse_cvmfix` does not help. Not fixed.
- **Fresh SpringBoard stuck in `applicationDidFinishLaunching`** waiting on a dispatch semaphore for `misd` (MobileInternetSharing); `misd` was stuck in `asl_server_query` (syslogd). `launchctl remove` of SpringBoard, MobileInternetSharing and syslogd, then loading syslogd, MobileInternetSharing and SpringBoard in that order cleared it.
- On this boot apps launched from SpringBoard die with signal 9 about ten seconds after starting (launchd label `UIKitApplication:(null)[...]`), so the Camera app preview could not be exercised. Apps started from the shell as root are not killed except Calculator/Safari ("Sandbox: ... failure in upcall to containermanagerd when a container is required" in `dmesg`).
- A dev trigger (Darwin notifications `com.skeuse.dev.{unlock,camera,settings,act,dump}` handled in SpringBoard by akoff) worked for unlocking, which is how the above was found; it is not in the tree.

## Dec 14 morning: Camera.app preview fixed, app-launch recovery

- **Camera.app preview crashed mediaserverd.** The preview layer calls `IOSurfaceAcceleratorBlitSurface`, which has no selector on the iOS 10 kernel (`e00002c2`). The first camfix wrapper forwarded only 4 stack words, but the real function reads 15, so it crashed in `IOSurfaceGetID`. camfix now forwards 20 stack words and does the Blit in software: src is arg 1, dst is the 5th stack word, reads 420v/420f/BGRA, writes 420v/420f/BGRA, scales, and rotates 90° clockwise when dst is the transposed src (rear sensor is landscape, the preview portrait). Rotation direction and the front-camera mirror are unverified (no screen capture). With this, Camera.app keeps the stream running (plugin published 840+ frames, mediaserverd stable).
- The camera is exclusive: a running Camera.app makes a headless `skeuse_avcap` fail with `running=0`. Kill the app first.
- HDR: camfix also zeroes `_Znwm`/`_Znam` (the real iOS 7 HDR plugin is armv7s so `_Znwj`/`_Znaj` are what it uses; both are patched).
- **Apps launched from SpringBoard die ~15 s later with label `UIKitApplication:(null)[..]`** after SpringBoard has been restarted: backboardd keeps stale state. `kill -9` backboardd (launchd restarts it and SpringBoard) and launches get proper labels again. Restart order for SpringBoard: remove SpringBoard, MobileInternetSharing, syslogd; load syslogd, MobileInternetSharing, SpringBoard (misd otherwise wedges in `_asl_server_query` and SpringBoard blocks in `applicationDidFinishLaunching`).
- Still open: wallpaper treatment hang (CVMCompiler thread stuck uninterruptibly after `MemoryBuffer::getMemBuffer`), GPU (rootfs too small for the 830 MB arm64 dyld cache, needs a larger flash image), sound loudness effect of the new N69 config unverified, flash/torch from the Camera UI unverified.
- Wallpaper hang repro attempts (Dec 14 morning): the CL compile is only reached by the folder/dock blur treatment (`SBFStaticWallpaperView _newTreatedImage`), and none of a fresh SpringBoard start, lock/unlock, a CIImage-backed `UIImage drawInRect:` through `skeuse_ci` (needs `CI_NO_ACCEL=1 CA_NO_ACCEL=1`, else it crashes in `CI::GLESContext::init`) reached CVMCompiler. `skeuse_cvmfix` now also logs `mach_vm_remap`, `mach_make_memory_entry_64` and `mmap` in CVMCompiler to `/var/log/skeuse_cvm.log` for the next time it hangs. Wallpaper files on the phone are intact.
- **Flash stills killed mediaserverd (fixed).** With flash on or auto, the plug-in posted `PreFlashComplete` synchronously from inside `SetProperty(StillImageCaptureNow)`; the observer calls back into the stream, so the RPC hung until CoreMedia's `FigRPCTimeoutServer_KillAndForceCrashReport` sent mediaserverd SIGKILL (no crash log, `AVFoundationErrorDomain -11800`). The post now runs on its own thread. camfix's software fallback also covers any 420/BGRA pair on Transform/Transfer (not only BGRA to 420), which is what plain stills needed (`still sb` was nil with `e00002c2`). Verified headless with `AVCAP_STILL=0|1|2 skeuse_avcap`: all three flash modes return a sample buffer, mediaserverd keeps its pid, and the plug-in lights the LED for the flash still (command-level; the light itself unobserved).
- `IOSurface couldn't read limits` in clients is the iOS 7 IOSurface init calling selector 0x10, which the iOS 10 kernel rejects; harmless.

## GPU on iOS 7 (Dec 14)

The 830 MB `dyld_shared_cache_arm64` goes on `/private/var/skeuse64` with a symlink in `/System/Library/Caches/com.apple.dyld/` (the data partition has 12 GB; the xnu "must be on rootfs" worry from iOS 6 did not apply). Staged with `tools/ondevice/ios7/gpu_push.sh` (dyld64, `skeuse_mtlcd`, AGXCompilerCore, `libSkeuSECompat`, Metal, AGXMetalA9, IOAccelerat10; the cache itself in 16 MB base64 parts through the loopback shell, about 30 min) and `gpu_push_gles.sh` (OpenGLE1, GLEngin1, AppleMetalGLRenderer, `skeuse_glestest`). The iOS 6 build outputs in `deploy/se_hardware` and `tools/ondevice/out` are only read. `com.skeuse.mtlcd` runs as a launchd daemon.

Verified on the phone under iOS 7 userland: `skeuse_gputest` stages A and B (IOAccelerat10 handshake, Metal device "Apple A9 GPU", hardware clear and blit read back correctly) and `skeuse_glestest` ("OpenGL ES 2.0 Metal - 38.3", FBO, glClear and a GLSL quad draw read back correctly, result PASS). Stage C (runtime Metal source compile) needs the GPUCompiler PCH files, which GLES does not use.

System integration: like iOS 6, the cache's OpenGLES LC_ID path is renamed (`OpenGLES` to `OpenGL6S`, file offsets 58070809 and 58070828) so dyld loads the Metal-backed `/System/Library/Frameworks/OpenGLES.framework/OpenGLES` from disk. `tools/ondevice/ios7/gpu_toggle.sh on|off` does that. A running system keeps its mapped cache, so the rename only shows per process with `DYLD_SHARED_REGION=private` (then `skeuse_ci`, a CIImage-backed `UIImage drawInRect:`, no longer crashes in `CI::GLESContext::init` and draws; `DYLD_PRINT_LIBRARIES` shows GLEngin1 and libSkeuSECompat loaded) and for all processes after the next boot. backboardd with `CA_NO_ACCEL=0 CA_ENABLE_OGL=1 CA_ENABLE_TILING=0 DYLD_SHARED_REGION=private` stayed up with a normal main loop, but I could not see the screen (the fbshot and frame-counter tools give nothing usable), so compositing on the GPU is unverified and the live system was put back to `CA_NO_ACCEL=1` with the stock cache path. To try it: `gpu_toggle.sh on`, set the backboardd env as above (iOS 6 `prepare_se_rootfs.sh` step 3b), and boot.

## Dec 15: AOP motion sensors, microphone, and camera video encoder (pushed & verified live)
- **AOP / M9 motion sensors**: installed `/usr/standalone/firmware/aopfw.bundle`, `/usr/sbin/skeuse_aoploader`, and `com.skeuse.aoploader.plist` (wired into `prepare_se_rootfs_7.sh` step 4i). `dmesg` confirmed `===( AOP IS READY )===`, `mpu6800`, `HSCDTD601A`, and all 7 `AppleSPUHIDDriver` services registered in `IOHIDEventSystem`. `CoreMotion`'s own copy of `CLPlatformInfo::getSystemHardware` at VA `0x2da825c0` (`dyld_shared_cache_armv7s` offset `0x1a825c0`) was unpatched; patching `f0b503af -> 14207047` (`kHardwareN41`, now in `patch_dyld_cache7.py`) made `CMMotionManager` report `accel=1 gyro=1 mag=1 deviceMotion=1` with live readings (`accel=(0.01, -0.02, -1.00)` under `DYLD_SHARED_REGION=private`; system-wide after next reboot).
- **Microphone & VirtualAudio**: iOS 7 `VirtualAudio.plugin` maps `MGGetProductType()` (`0x67bcb3cc` from MobileGestalt table entry 24, unknown to `VirtualAudio`) to `enum 0`, leaving `AVAudioSession.inputAvailable = 0` (`'nohw'`). Patched `VirtualAudio` at `0x157e0` (`GetProductID -> 19`, iPhone5,1 / N41), `0x1844e` (`SetPropertyData` unsupported property `[mute/outp/2]` -> return instead of throwing `'who?'`), and `0x19c62` (`GetPropertyData` unsupported property `[vold/outp/0]` -> return), plus `/Library/Audio/Tunings/N69 -> N41` (wired into `prepare_se_rootfs_7.sh` step 4b). Verified live with `AVAudioRecorder`: `inputAvailable=1`, `MicrophoneBuiltIn` routed, captured 239 KB of real 44.1 kHz PCM (`avg=-46 to -52 dB`, `peak=-39.9 dB`).
- **Camera video encoder & session setup**: installed `/System/Library/VideoEncoders/H264H2.videoencoder` (probed by iOS 7 `VideoToolbox`, wired into `prepare_se_rootfs_7.sh` step 4b2). Previously `Camera.app` initialized `H6ISPCaptureDevice` and immediately finalized without calling `StreamStart` (while mic input was unavailable and `H264H2.videoencoder` was missing). Verified live: `AVCaptureSession` with video + mic + `AVCaptureStillImageOutput` + `AVCaptureMovieFileOutput` + `AVCaptureVideoPreviewLayer` recorded a real H.264 `.mov` (1,449 frames) and `AVCaptureSessionPresetPhoto` streamed 121 frames cleanly. On-screen `Camera.app` UI preview still needs visual verification on the phone (and GPU compositing may be needed for live preview/filters).
- **Modern HTTPS (`skeuse_tlsd` + `TrustStore.sqlite3`)**: deployed `/usr/libexec/skeuse_tlsd`, `/usr/share/skeuse/cacert.pem`, `com.skeuse.tlsd.plist`, and `/private/var/Keychains/TrustStore.sqlite3` (wired into `prepare_se_rootfs_7.sh` step 4j). Verified live: `skeuse_tlsd` loaded 120 anchors and returned HTTP 200 for both `api.open-meteo.com` and `query1.finance.yahoo.com`.
- **Legacy Apple services (`skeuse_services7.dylib`)**: built from `skeuse_weather.c`, `skeuse_stocks.c`, and iOS 7-adapted `tools/ondevice/ios7/skeuse_maps7.c` (rewrites `gspa35-ssl.ls.apple.com -> gspe35-ssl.ls.apple.com`, which serves the live 62 KB iOS 7.1.2 manifest), pushed to `/usr/lib/skeuse_services7.dylib`, and injected into `geod`, `SpringBoard`, and app launch env. Verified live: `SkeuSEWeatherProtocol` and `SkeuSEStocksProtocol` register and match `apple-mobile.query.yahooapis.com` / `iphone-wu.apple.com`, and `GEOResourceManifestServerLocalProxy _manifestURL` rewrites to `https://gspe35-ssl.ls.apple.com/...`.
- **Keychain**: verified live via `skeuse_kctest` — `SecItemAdd`, `SecItemCopyMatching`, and `SecItemDelete` (plain + `AfterFirstUnlock`) all return `0`; `aes_0x835` + `aks_wrap` are already present in `kernelcache.ios7.n69` via `kernelcache.skeuse.n69`.
- **Wallpaper (`CVMCompiler`)**: `com.apple.cvmsCompAgent_armv7` with `skeuse_cvmfix.dylib` (page pre-faulting) completed 3 compilations cleanly (`exit 0`, zero hangs) and `LockBackground.cpbitmap` / `OriginalLockBackground.cpbitmap` are intact; enabling GPU acceleration will also move CoreImage off the OpenCL CPU path.
- **Bluetooth**: verified live via `BluetoothManager` — `BTServer` + `BlueTool` (`BCM43452A2`) are powered on (`available=1 enabled=1 powered=1`) and discover nearby Classic/BLE devices. End-to-end A2DP audio playback still needs a real BT audio sink (macOS does not expose a Bluetooth A2DP Audio Sink profile).
- **OpenSSH**: switched `/System/Library/LaunchDaemons/com.openssh.sshd.plist` from `sshd-keygen-wrapper` + `inetdCompatibility` (`-i`) to standalone `/usr/sbin/sshd -D` (`KeepAlive=true`). Verified full root SSH login over `iproxy 2222 22` (`SSH_LOGIN_OK`, `Darwin iPhone 16.3.0`).
- **GPU acceleration enabled on phone (ready for reboot)**: flipped `gpu_toggle.sh on` (`OpenGLES -> OpenGL6S` at cache offsets 58070809/58070828), verified `skeuse_glestest` PASS (`Apple A9 GPU`, `OpenGL ES 2.0 Metal - 38.3`), updated `com.apple.backboardd.plist` to `CA_NO_ACCEL=0 CA_ENABLE_OGL=1 CA_ENABLE_TILING=0 CA_DISABLE_DETACHED=1`, and removed `CI_NO_ACCEL`/`CA_NO_ACCEL` from `com.apple.SpringBoard.plist` (`.nogpu` backups kept). Needs tethered reboot + visual verification on screen.
- **Jailbreak (Cydia, Substrate, PreferenceLoader, AppSync Unified, Veteris, iFile)**: pushed `work/jb/out/{root,data}.tar` over SSH with `Cydia.app`, `Veteris.app`, `iFile.app`, and `BarrelSettings.app` stashed on `/private/var/stash/Applications/` (58 MB free on `/`, 12 GB free on `/private/var`), preserving standalone `com.openssh.sshd.plist`. Verified `dpkg -l` (49 packages) and `su mobile -c /usr/bin/uicache`. Built and deployed `/usr/lib/skeuse_jb7.dylib` (`skeuse_veteris.c` + `skeuse_tweaks.c`) into `com.apple.mobile.installd.plist` and app env.
- **Modern WebKit — CyberKit 616.1.12 / Safari 16.4 (`skeuse_cyberkitd` + `skeuse_safari7.dylib` + `skeuse_akoff64.dylib`)**:
  - Built arm64 `tools/ondevice/ios7/skeuse_akoff64.c` -> `/usr/lib/skeuse_akoff64.dylib` (AppleKeyStore fail-fast for arm64 helpers on silent SEP).
  - Fixed CyberKit 616.1.12 (`tools/ondevice/cyberkit_webd.c`): `CyberCore` (Debug build) asserted `pthread_main_np()` in `WebSQLiteDatabaseTrackerClient` and `ObjectIdentifierMainThreadAccessTraits` because `ipc_server_thread` ran on a background pthread. Running `ipc_server_thread` directly on the main thread (which already pumps `CFRunLoopRunInMode`), pre-initializing `WebSQLiteDatabaseTrackerClient` after `WebKitInitialize()`, dropping poll latency from 50 ms to 16 ms (60 FPS), and coalescing queued `WEB_CMD_SCROLL` events before rasterizing fixed all crashes and scroll lag.
  - Verified live on the phone: `skeuse_cyberkitd` (CyberKitLegacy 616.1.12 / Safari 16.4, ICU 73, 109 fonts, `skeuse_tlsd` BearSSL) fetched, executed JS (`s.js`), laid out (`640x2788`), and painted `https://example.com/` (`title='Example Domain'`, `FRAME_READY sid=8 gen=5`) cleanly into `IOSurface`. `/usr/lib/skeuse_safari7.dylib` (`libSkeuSESafari.c`) hooks iOS 7 `MobileSafari` (`BrowserController`/`TabDocument`).

## Dec 16: Full GPU UI, System Networking, Camera, Maps, Veteris, and lululab Web Port (`me.lululab.wk`)
- **GPU Acceleration & Texture Shearing (`skeuse_ca_flush7.dylib`, `skeuse_akoff.dylib`, iOS 7 `libSkeuSECompat.dylib`)**:
  - Added missing `IOSurfaceRoot` selector remaps (`5->3`, `7->5`, `14->12`, `16->13`, `17..19->14..16`, `24->21`) in `tools/ondevice/ios7/skeuse_akoff.c`.
  - Built `tools/ondevice/ios7/skeuse_ca_flush7.c` -> `/usr/lib/skeuse_ca_flush7.dylib` (for `backboardd`): hooks `libGFXShar10.dylib` `_dlsym` for `0x2c1` swap-token `gldFlushContext` flush + vsync disable grace, and repacks 32-byte-aligned `CA::Render::Image` uploads in `CA::OGL::GLContext::update_image` (`0x2f975380`) to 4-byte-aligned stride (fixing diagonal texture shearing).
  - Built clean iOS 7 `/usr/lib/libSkeuSECompat.dylib` (excluding iOS 6 app shims).
- **System App Launch & Networking (`skeuse_netd7.dylib`, `connectx`)**:
  - Un-stashed `/Applications`, created `/.cydia_no_stash`, and stripped `com.apple.private.security.container-required` (adding `com.apple.private.security.no-container = true`) on 9 system apps on fresh inodes.
  - Built `tools/ondevice/ios7/skeuse_netd7.c` -> `/usr/lib/skeuse_netd7.dylib` (for `networkd`): interposes `FSEventStreamStart` / `FSEventsGetCurrentEventId` to prevent `fseventsd` deadlock.
  - Added `connectx() -> connect()` interpose in `skeuse_akoff.c` (iOS 7's 8-arg `connectx` collided with iOS 10 syscall #447 `EINVAL`). Verified Cydia `apt-get update` and `apt-get check` pass with 0 errors.
- **ARM/Thumb-2 `MSHookFunction` for iOS 10 W^X (`skeuse_mshook7.c` in `skeuse_jb7.dylib`)**:
  - Replaced the minimal 5-opcode hooker for iOS 7 with `tools/ondevice/ios7/skeuse_mshook7.c`: uses a 16 KB-guarded `__TEXT` trampoline pool, inline `svc #0x80` (`mach_msg_trap` `vm_protect` `0x13 RW|COPY -> 0x5 RX`, safe even when hooking `libsystem_kernel.dylib`), and full ARM + 2/4-byte-aligned Thumb-2 prologue relocation.
- **Safari (`me.lululab.wk` Web Port + `STBridge`) & Video Playback (`H264H2.videodecoder`)**:
  - Replaced CyberKit with `me.lululab.wk` (WebKit 7624.5.1.10.3), `me.lululab.stbridge` (OpenSSL 3.5.8 TLS 1.3), `me.lululab.libvlc`, `me.lululab.prefs`, `RocketBootstrap`, and `AppList`.
  - Fixed 16 KB-vs-4 KB `bmalloc` crashes (`sysconf(_SC_PAGESIZE)` returning `4096` caused 4 KB `madvise`/`munmap` to zero/unmap live adjacent sub-pages): interposed `sysconf(29) -> 16384` and inward-16KB-aligned `madvise`/`munmap` for WebKit processes in `skeuse_akoff.c`. Verified 160,000-object `JavaScriptCore` + `bmalloc` scavenger stress test passes with 0 errors.
  - Installed `/System/Library/VideoDecoders/H264H2.videodecoder`, enabled `STBridge` in `com.apple.mediaserverd.plist`, and added 12 modern root CAs to `/private/var/Keychains/TrustStore.sqlite3`. Verified live `AVPlayer` H.264 playback (`status=1, rate=1.0, err=none`) and YouTube video playback in Safari.
- **Maps, Veteris, Camera, Flashlight, and AWDL**:
  - **Maps**: enabled `STBridge` in `com.apple.geod.plist` and removed the header-stripping `SkeuSEMapsTLSProtocol` from `skeuse_maps7.c`; verified `geod` downloads vector tiles (`op_fin: len=3740/9562/711`) and renders roads/buildings.
  - **Veteris**: added `tools/ondevice/ios7/skeuse_appsync7.c` -> `/usr/lib/skeuse_appsync7.dylib` in `installd` (interposing `MISValidateSignature*`); verified app install & launch (`minecraftpe`).
  - **Camera & Flashlight**: updated `tools/ondevice/ios7/skeuse_camfix.c` to invoke `IOSurfaceAcceleratorBlitSurface`'s async completion callback (`s12(s13, 0, s14)`), scale mismatched `src`/`dst` dimensions in `w_TransformSurface`/`w_TransferSurface` (eliminating Photo mode's green area & top-right crop), and rotate whenever landscape↔portrait (fixing Video mode stretch). Verified live: Photo + Preview + Still + Torch (`121 frames`, `luma min=15`, `still err=0x0`) and 720p Video + Preview (`62 frames`, `luma min=16`).
  - **AWDL / AirDrop**: added 32→36-byte non-`en0` `Apple80211` ioctl widening and `SET 0x78` 24→32-byte 64-bit struct translation in `skeuse_akoff.c`; `awdl0` comes up (`0x8843`, IPv6 `fe80::...`) and Mac Finder sees `iPhone`, though AirDrop transfers remain blocked by `sharingd` not binding port `8770` and iOS 7 AWDL v1 vs modern macOS AWDL v2 radio sync.
  - **Housekeeping**: parked crash-looping `com.apple.corecaptured.plist` and cleaned `/Library/Logs/CrashReporter` (169 MB → 17 MB; 11 GB free on `/private/var`).
  - **App Deletion Freeze**: parked `com.apple.librariand.plist` (whose `Ubiquity.framework` query timed out for 10.0s while `SpringBoard`'s `-[SBDeleteIconAlertItem _checkDocumentsInCloudStateIfNeeded]` blocked the main thread on `LBGetApplicationDocumentUsageInformation`); verified call latency dropped from `10.007s` to `0.001s`.
  - **Setting Wallpapers**: added missing `IOSurfaceRoot` selector `8` (`create_surface_fast_path`) → `6` remap in `tools/ondevice/ios7/skeuse_akoff.c`; previously `sel 8` failed with `0xe00002c2` (`kIOReturnBadArgument`), causing `SBSUIWallpaperPreviewViewController` to write all-zero `.cpbitmap` files. Verified live (`nz=65536` pixel data written).
  - **Battery Drain**: parked crash-looping `com.apple.sandboxd.plist` (was `SIGABRT`-looping every 10s, waking `ReportCrash`/`coresymbolicationd`) in `tools/prepare_se_rootfs_7.sh` and on-device, parked leftover dev daemon `com.skeuse.dmlog.plist` (`dmesg`/`sync` every 2s), and scoped third-party `WK26.plist` on-device from `com.apple.UIKit` to Safari/Web bundles only.
