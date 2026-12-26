# Skeuse

**Legacy iOS versions on A9**

Skeuse runs **iOS 6.1.4** on the **iPhone SE (1st generation)**, the **iPhone 6s** and the **iPhone 6s Plus**. The iPhone SE also runs **iOS 7.1.2**.

---

## Install it

Use **[Skeuse Manager](https://github.com/KiwiOnGit/SkeuseManager)**: it downloads Apple's firmware, builds the Skeuse image from this repo's release (`skeuse-overlay.tar`, `skeuse-kernel.delta`, `skeuse-tools.tar.gz` — Skeuse's own files plus binary patches against your copy of iOS 6.1.4 / 7.1.2 and 10.2.1), restores the phone, and boots it. It also handles the tethered boot after every power-off.

> **Heads up:** installing erases the phone, and Skeuse boots tethered, so after every power-off you start it again from a computer. Back up first.

---

## Supported targets

| Device | Chip | iOS Versions | State |
|---|---|---|---|
| iPhone SE (1st gen, `n69` / `iPhone8,4`) | A9 | iOS 6.1.4, iOS 7.1.2 | Supported |
| iPhone 6s (`n71` / `iPhone8,1`) | A9 | iOS 6.1.4 | [Tested on N71AP](docs/kernel_6s.md#tested), N71mAP untested |
| iPhone 6s Plus (`n66` / `iPhone8,2`) | A9 | iOS 6.1.4 | [Tested on N66AP](docs/kernel_6s.md#iphone-6s-plus), N66mAP untested |
| Additional devices & processors | — | — | Planned |

---

## What is this?

The iPhone SE, iPhone 6s and iPhone 6s Plus shipped with iOS 9. Skeuse runs older versions of iOS on their A9 hardware.

- **Kernel:** the iOS 10.2.1 `arm64` kernelcache for each device, patched at boot (`tools/patch_kernelcache_p28.py`, `p29`, `p30`, `p31_touch`, plus `tools/make_ios7_kernel.py` for iOS 7) so it can host 32-bit legacy iOS userlands: commpage and shared region compatibility, code-signing relaxations, 4K-on-16K memory handling, sandbox/AMFI compatibility, HID/multitouch power control, `IOSurfaceAccelerator` & `IOMobileFramebuffer` swap translation, `AppleKeyStore` shims, and more.
- **Userland:** real iOS 6.1.4 (`tools/prepare_se_rootfs.sh`) or iOS 7.1.2 (`tools/prepare_se_rootfs_7.sh`) root filesystems with 16K-aligned dyld shared caches.
- **Glue:** small on-device daemons and shims in `tools/ondevice/` (including `tools/ondevice/ios7/`) that bridge modern hardware and services to legacy iOS.

All devices require a tethered boot. Use Skeuse Manager to start the phone after each power-off.

---

## Status

Verified on a real iPhone SE (1st gen) unless marked otherwise.

| Area | iOS 6.1.4 | iOS 7.1.2 |
|---|---|---|
| Boot chain, SpringBoard, lock/unlock, hardware buttons | working | working |
| Multitouch (incl. sleep/wake LDO fix `p31_touch`), haptics, speaker, mic, Voice Memos | working | working |
| Wi-Fi (WPA2, DHCP, DNS), Bluetooth + audio | working | working |
| Accelerometer, gyroscope, compass (A9 AOP) | working | working |
| USB: `usbmuxd`, lockdown, SSH over `iproxy` | working | working |
| GPU: A9 hardware acceleration (Metal / OpenGL ES 2.0) | working | working |
| Maps (live tiles) | working (`CA_DISABLE_DETACHED=1`) | working |
| Weather & Stocks | working (live data) | working (live data) |
| Camera (Front & Rear photo/video + audio, flashlight) | working (on-device H.264 playback WIP) | working |
| Modern HTTPS everywhere | working (`skeuse_tlsd` BearSSL arm64) | working (`skeuse_tlsd` / `STBridge` + modern roots) |
| Modern web browsing in Safari | working for modern sites, WIP (`skeuse_webd2` / CyberKit 616.1.12; or the third-party Web Port, `WK26`, from Cydia or with `tools/push_webport.sh`; needs a kernel with `mapexec`) | working for modern sites, video playback WIP (`WK26` + 16K `bmalloc` shim) |
| Jailbreak: Cydia, MobileSubstrate tweaks, OpenSSH, AppSync | working | working |
| Veteris app store & sideloaded 32-bit apps | working | working |
| Cellular, iCloud/iMessage, Siri, App Store, AirDrop | in progress | in progress |

**iPhone 6s (iOS 6.1.4)** — The [N71AP test phone](docs/sep_live_boot_6s.md) reached the home screen. Touch, Wi-Fi, Bluetooth (including audio on the Murata module), both cameras and Voice Memos work. Cellular doesn't work.

**iPhone 6s Plus (iOS 6.1.4)** — The N66AP test phone reached Setup and the home screen. Touch, Wi-Fi, Bluetooth, the speaker and microphone, the full-screen layout, artwork, Settings, Photos, the full-width keyboard, the battery and charging indicator, the compass and both cameras work; the LED flash fires for photos and as a video light while recording. Vibration doesn't work. Cellular doesn't work; the gyroscope is untested.

The full, dated lists live in [WORKING.md](WORKING.md) (what works), [TODO.md](TODO.md) (what does not), and [docs/ios7_port.md](docs/ios7_port.md) (iOS 7 bring-up notes).

---

## How it works, in short

**Making a 64-bit kernel host legacy 32-bit iOS.** Legacy iOS userlands expect a 32-bit XNU; the A9 runs 64-bit XNU 16. The patch scripts add the missing pieces one at a time and are opt-in and re-runnable: `p28` (base + `--enable iosurf_accel,hw_jpeg,iomfb_gamma`), `p29` (Camera `IOSurfaceAccelerator` `sel=4`/`sel=0`), `p30` (Cydia AMFI/Sandbox exec), `p31_touch` (Multitouch `DisablePowerForUILock` sleep/wake fix), and `make_ios7_kernel.py` (restoring the stock commpage/shared region/HID layout and translating iOS 7's 312-byte `IOMobileFramebuffer` swap struct).

**Display and GPU.** QuartzCore scans out through `IOMobileFramebuffer` with the SE's physical layout (`CA_DISABLE_DETACHED=1`). The A9's Metal GPU is driven through a 64-bit compiler daemon (`skeuse_mtlcd`) plus compatibility shims, bringing real OpenGL ES 2.0 acceleration to 32-bit legacy iOS.

**A modern network stack.** Legacy iOS only speaks outdated TLS. `skeuse_tlsd` (BearSSL, `arm64`) and updated root CAs let system apps and daemons talk to modern HTTPS endpoints.

**Live data for dead services.** Apple's retired backends are answered on-device by small translators in `libSkeuSECompat.dylib` (iOS 6) and `skeuse_services7.dylib` (iOS 7):

- Weather: Yahoo YQL requests become Open-Meteo calls.
- Stocks: the old quote feed becomes Yahoo Finance v8.
- Maps: live tile manifests and signed requests.

**Modern web.** On iOS 6, `skeuse_webd2` / `skeuse_cyberkitd` run an `arm64` WebKit engine under `/usr/lib/dyld64` and publish frames via shared `IOSurface`s into stock MobileSafari (`libSkeuSESafari.c`). On iOS 7, modern WebKit runs with a 16K page-size / `madvise` / `munmap` compatibility shim (`skeuse_akoff.c`) and W^X-safe ARM/Thumb-2 hooking (`skeuse_mshook7.c`).

**Camera.** `H6ISP.mediacapture` drives the A9's real `AppleH6CamIn` ISP from user space; `AVCaptureSession.plist`, `p29`, and (on iOS 7) `skeuse_camfix.dylib` enable live Front & Rear photo and video capture with audio and torch.

---

## Repository layout

```text
tools/                  kernel patchers, rootfs builders (iOS 6 & 7), boot and flash scripts
tools/ondevice/         on-device daemons and helpers (TLS, WebKit, CyberKit, GPU, camera, Wi-Fi, AOP, Siri, Cellular, iMessage)
tools/ondevice/ios7/    iOS 7-specific shims, W^X hooker, camera/IOKit/Safari fixes
tools/libSkeuSE*.c      iOS 6 shim libraries merged into libSkeuSECompat.dylib
deploy/                 plists, scripts, and non-Apple configuration assets installed into the rootfs
docs/                   bring-up notes and research (including ios7_port.md)
WORKING.md  TODO.md     what works, what is left
credits.md              third-party project attributions
```

---

## Quick start

For the **iPhone 6s** and **iPhone 6s Plus**, use Skeuse Manager. See the [6s kernel patch notes](docs/kernel_6s.md) for the kernel files.

## Manual builds for iPhone SE

You need an iPhone SE (`iPhone8,4`), a Mac, and your own local iOS 10.2.1 (`iPhone8,4`) IPSW plus the target legacy IPSW (iOS 6.1.4 or iOS 7.1.2 for `iPhone5,1`).

### iOS 6.1.4

```bash
# 1. build on-device daemons and compatibility library from source
tools/build_compat.sh
tools/ondevice/build.sh
tools/ondevice/build_tlsd.sh
tools/ondevice/webkit10_build.sh
tools/ondevice/build_r21.sh

# 2. prepare the iOS 6.1.4 root filesystem and build the full kernelcache (Camera + Cydia + Touch)
tools/prepare_se_rootfs.sh
tools/build_kernel_se.sh p33_touch --full

# 3. put the phone in DFU, then boot (tethered)
tools/boot_skeuse_se.sh p33_touch
```

### iOS 7.1.2

```bash
# 1. build iOS 7 on-device shims and prepare the iOS 7.1.2 root filesystem
tools/ondevice/ios7/build.sh
tools/prepare_se_rootfs_7.sh

# 2. generate the iOS 7 kernelcache from the patched SE kernelcache
python3 tools/make_ios7_kernel.py <patched-se-kernel.im4p> <ios7-kernel.im4p>
```

### SSH over USB

```bash
iproxy 2222 22
ssh -o HostKeyAlgorithms=+ssh-rsa -p 2222 root@localhost
```

Booting is tethered: a hard reset returns to the normal OS, and a DFU boot is needed each time. A flashable image builder lives in `tools/build_flash_image.py`.

---

## Credits

- **[KiwiOnGit](https://github.com/KiwiOnGit)** — Maintainer
- **[erhoof](https://github.com/erhoof)** — Contributor
- **[nickshanks347](https://github.com/nickshanks347)** — Contributor
- **[TJDownchurch](https://github.com/TJDownchurch)** — Contributor

See [credits.md](credits.md) for full contributor and third-party attributions, including:

- **CyberKit** (Matthew Benedict / `UInt2048` & `CyberKitGroup`) and upstream **WebKit**.
- **[BearSSL](https://bearssl.org)** (Thomas Pornin), used in `skeuse_tlsd`.
- **AppSync Unified** (Karen/akemi) and **Cydia Substrate** (Jay Freeman).
- **Veteris** (Victor Lobe), **Inferno** (ChefKiss), **Capstone**, and the AirPods fixes by Dane Bentley.
- Everyone who reported bugs and sent logs.
- The legacy iOS / jailbreak research community.

---

## License

Skeuse — Legacy iOS versions on A9.  
Copyright (C) 2026  KiwiOnGit

This program is free software: you can redistribute it and/or modify it under the terms of the **GNU General Public License** as published by the Free Software Foundation, either **version 2 of the License, or (at your option) any later version** (`GPL-2.0-or-later`).

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See [LICENSE](LICENSE) for the full GNU General Public License text, or <https://www.gnu.org/licenses/>.

Contact: <https://github.com/KiwiOnGit/Skeuse>

Third-party components retain their respective licenses as noted in [credits.md](credits.md).
