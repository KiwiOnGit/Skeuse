# Skeuse

**iOS 6.1.4 on an iPhone SE (1st gen, A9).**
A skeuomorphic daily-driver experiment: the original iOS 6 userland (32-bit `armv7s`) running on a patched iOS 10.2.1 `arm64` kernel, tethered-booted from DFU.

Leather, linen, felt, glossy glass. On a phone that is still fast enough to use.

---

## Install it

Use **Skeuse Manager** (https://github.com/KiwiOnGit/SkeuseManager): it downloads Apple's firmware, builds the Skeuse image from this repo's release (`skeuse-overlay.tar`, `skeuse-kernel.delta`, `skeuse-tools.tar.gz`: Skeuse's own files plus binary patches against your copy of iOS 6.1.4 / 10.2.1), restores the phone and boots it. It also does the tethered boot after every power-off.

> **Heads up:** installing erases the phone, and Skeuse boots tethered, so after every power-off you start it again from a computer. Back up first.

---

## What is this?

The iPhone SE (`n69`) never shipped with iOS 6. Skeuse makes it boot and run the real iOS 6.1.4 system anyway:

- **Kernel:** the iOS 10.2.1 kernelcache for the SE, patched at boot (`tools/patch_kernelcache_p28.py`, `p29`, `p30`, `p31_touch`) so it can host a 32-bit iOS 6 userland: commpage and shared region, code-signing relaxations, 4K-on-16K memory, sandbox/AMFI compatibility, HID/multitouch power-control, IOSurfaceAccelerator, AppleKeyStore shims, and more.
- **Userland:** iOS 6.1.4 root filesystem, prepared and tuned by `tools/prepare_se_rootfs.sh`, with a rebuilt dyld shared cache for 16K pages.
- **Glue:** small daemons and shims, mostly in `tools/ondevice/`, that make 2026 hardware and servers talk to a 2013 operating system.

Boot is tethered: the phone is put in DFU and `tools/boot_skeuse_se.sh` sends the patched iBSS/iBEC, DeviceTree, and kernelcache.

---

## Status

Verified on a real iPhone SE unless marked otherwise.

| Area | State |
|---|---|
| Boot chain, SpringBoard, lock/unlock, buttons | working |
| Multitouch (incl. sleep/wake LDO fix `p31_touch`), haptics, speaker, mic, Voice Memos | working |
| Wi-Fi (WPA2, DHCP, DNS), Bluetooth + audio | working |
| Accelerometer, gyroscope, compass (A9 AOP) | working |
| USB: `usbmuxd`, lockdown, SSH over `iproxy` | working |
| GPU: A9 hardware acceleration (Metal and OpenGL ES 2.0) | working |
| Maps (live tiles, `CA_DISABLE_DETACHED=1`) | working |
| Weather.app & Notification Center weather + Stocks | working (live data) |
| Camera (Front & Rear photo capture, Front & Rear video + live mic audio) | working (on-device H.264 playback WIP) |
| Modern HTTPS everywhere (`skeuse_tlsd` BearSSL arm64 helper) | working |
| Safari with modern WebKit (`skeuse_webd2` / CyberKit 616.1.12 over `IOSurface`) | working for modern sites, in progress |
| Jailbreak: Cydia, MobileSubstrate tweaks, OpenSSH, AppSync Unified | working |
| Veteris app store (optional, installed by Skeuse Manager) and sideloaded 32-bit apps | working |
| Cellular, iCloud/iMessage (live 10.2.1 SEP + `adid10`/`mobileactivationd10`), Siri, App Store | in progress |

The full, dated lists live in [WORKING.md](WORKING.md) (what works) and [TODO.md](TODO.md) (what does not).

---

## How it works, in short

**Making the kernel host iOS 6.** The iOS 6 userland expects a 32-bit XNU. The SE kernel is 64-bit XNU 16. The patch scripts add the missing pieces one at a time and are written to be opt-in and re-runnable: `p28` (base + `--enable iosurf_accel,hw_jpeg,iomfb_gamma`), `p29` (Camera `IOSurfaceAccelerator` `sel=4`/`sel=0`), `p30` (Cydia AMFI/Sandbox exec), and `p31_touch` (Multitouch `DisablePowerForUILock` sleep/wake fix).

**Display and GPU.** iOS 6 QuartzCore scans out through IOMobileFramebuffer with the SE's physical layout (`CA_DISABLE_DETACHED=1`). The A9's Metal GPU is driven through a 64-bit compiler daemon (`skeuse_mtlcd`) plus `libSkeuSECompat`, giving real OpenGL ES 2.0 to a 32-bit system.

**A modern network stack.** iOS 6 only speaks old TLS. `skeuse_tlsd` (BearSSL, arm64) is a local helper that fetches HTTPS with current ciphers and Mozilla roots.

**Live data for dead services.** Apple's retired backends are answered on-device by small `NSURLProtocol` translators in `libSkeuSECompat.dylib`:

- Weather: Yahoo YQL requests become Open-Meteo calls.
- Stocks: the old quote feed becomes Yahoo Finance v8.
- Maps: live tile manifests and signed requests.

**A modern browser.** `skeuse_webd2` / `skeuse_cyberkitd` run an `arm64` WebKit engine under `/usr/lib/dyld64` next to the 32-bit system and publish frames through shared `IOSurface`s into stock iOS 6 MobileSafari (`libSkeuSESafari.c`).

**Camera.** `H6ISP.mediacapture` drives the A9's real `AppleH6CamIn` ISP from user space; `AVCaptureSession.plist` + `p29` (`IOSurfaceAccelerator` `sel=4`/`sel=0`) enable live Front & Rear photo and video capture with live mic audio.

---

## Repository layout

```text
tools/                 kernel patchers, rootfs builder, boot and flash scripts
tools/ondevice/        on-device daemons and helpers (TLS, WebKit, CyberKit, GPU, camera, Wi-Fi, AOP, Siri, Cellular, iMessage)
tools/libSkeuSE*.c     shim libraries merged into libSkeuSECompat.dylib
deploy/                plists, scripts, and non-Apple configuration assets installed into the rootfs
docs/                  bring-up notes and research
WORKING.md  TODO.md    what works, what is left
credits.md             third-party project attributions
```

---

## Quick start

You need an iPhone SE (`iPhone8,4`), a Mac, and your own local iOS 6.1.4 (`iPhone5,1`) and iOS 10.2.1 (`iPhone8,4`) IPSWs.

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

# 4. SSH over USB
iproxy 2222 22
ssh -o HostKeyAlgorithms=+ssh-rsa -p 2222 root@localhost
```

Booting is tethered: a hard reset returns to the normal OS, and a DFU boot is needed each time. A flashable image builder lives in `tools/build_flash_image.py`.

---

## Credits

- **[KiwiOnGit](https://github.com/KiwiOnGit)** — Maintainer
- **[TJDownchurch](https://github.com/TJDownchurch)** — Contributor

See [credits.md](credits.md) for full contributor and third-party attributions, including:

- **CyberKit** (Matthew Benedict / `UInt2048` & `CyberKitGroup`) and upstream **WebKit**.
- **[BearSSL](https://bearssl.org)** (Thomas Pornin), used in `skeuse_tlsd`.
- **AppSync Unified** (Karen/akemi) and **Cydia Substrate** (Jay Freeman).
- **Veteris** (Victor Lobe).
- The iOS 6 / jailbreak research community.

---

## License

Skeuse — iOS 6.1.4 on iPhone SE (1st gen, A9).  
Copyright (C) 2026  KiwiOnGit

This program is free software: you can redistribute it and/or modify it under the terms of the **GNU General Public License** as published by the Free Software Foundation, either **version 2 of the License, or (at your option) any later version** (`GPL-2.0-or-later`).

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See [LICENSE](LICENSE) for the full GNU General Public License text, or <https://www.gnu.org/licenses/>.

Contact: <https://github.com/KiwiOnGit/Skeuse>

Third-party components retain their respective licenses as noted in [credits.md](credits.md).
