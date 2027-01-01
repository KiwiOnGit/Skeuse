# Project Skeuse — Credits & Attribution

Project Skeuse gratefully acknowledges its contributors and the open-source projects, community researchers, and developers whose work makes modern functionality on legacy iOS possible.

---

## Maintainer & Contributors

- **[KiwiOnGit](https://github.com/KiwiOnGit)** — Maintainer & Creator
- **[erhoof](https://github.com/erhoof)** — Contributor (cellular support: CommCenter10 startup, baseband provisioning, signal and carrier status, SMS routing, LTE/3G mobile data; plus iOS 6 FSEvents RPC timeout, `launchd` log mask fix, A9 Metal `IOSurface` alignment, workqueue QoS/overcommit translation, and rear camera autofocus, exposure and stills)
- **[nickshanks347](https://github.com/nickshanks347)** — Contributor (iPhone 6s port: kernel patch tool, camera with autofocus and rotation fix, Bluetooth, microphone, full-screen apps and per-app screen fixes; Skeuse Manager iPhone 6s support)
- **[TJDownchurch](https://github.com/TJDownchurch)** — Contributor (Touch ID and Touch ID & Passcode, touch recovery after wake and respring, 60 fps OpenGL, faster H.264 decoder, AVWriter fix, `/bin/launchctl` boot-args gate patch, per-phone `sshd` host key generation, and iOS 15 SSH ramdisk `mount_hfs` fix)

### Bug reports & testing

Thanks to everyone who filed issues and sent logs in Skeuse and Skeuse Manager: [AMOGUS01-ux](https://github.com/AMOGUS01-ux), [aqua96](https://github.com/aqua96), [Ayeris23](https://github.com/Ayeris23), [colaclscls](https://github.com/colaclscls), [dfrutos95](https://github.com/dfrutos95), [GeometryMan150](https://github.com/GeometryMan150), [godbot100](https://github.com/godbot100), [grizzogor](https://github.com/grizzogor), [ifrenchphone](https://github.com/ifrenchphone), [ironmjp](https://github.com/ironmjp), [Kanapek8](https://github.com/Kanapek8), [MTVEFN95](https://github.com/MTVEFN95), [ordinatuer-max](https://github.com/ordinatuer-max), [Qrty132](https://github.com/Qrty132), [tolikes](https://github.com/tolikes), [victorlobe](https://github.com/victorlobe), [zwbwhkkpv2-cyber](https://github.com/zwbwhkkpv2-cyber).

---

## Modern Web Engine

- **CyberKit** — Matthew Benedict (`UInt2048`) & `CyberKitGroup`
  - Repository: https://github.com/CyberKitGroup/CyberKit (original: https://github.com/UInt2048/CyberKit)
  - License: BSD 2-Clause License and GNU Library General Public License (LGPL) v2.1 (inherited from WebKit)
  - Usage: Backported modern WebKit (`JavaScriptCore`, `WebCore`, `WebKitLegacy`, `WebKit`) frameworks evaluated and integrated for Skeuse's out-of-process `arm64` `skeuse_webd` daemon.

- **WebKit** — Apple Inc. and WebKit Contributors
  - Repository: https://github.com/WebKit/WebKit
  - License: BSD 2-Clause License and GNU Library General Public License (LGPL) v2.1
  - Usage: Upstream open-source browser rendering and JavaScript engine.

- **Web Port** (`me.lululab.wk`, tweak `WK26`) — lululab
  - Website: https://lululab.net
  - Usage: Optional third-party WebKit 7624 for 32-bit Safari. Not included; users install it from its own source.

---

## Other Components & Tools

- **BearSSL** — Thomas Pornin
  - Website: https://bearssl.org
  - License: MIT (`tools/ondevice/bearssl/LICENSE.txt`)
  - Usage: TLS for `skeuse_tlsd`.

- **ChefKiss Inferno** — ChefKiss Inc.
  - Repository: https://github.com/ChefKissInc/Inferno
  - License: derivative of QEMU, GPL and LGPL (see `emu/Inferno/`)
  - Usage: base of the custom S8000 (Apple A9) emulator in `emu/Inferno` used for bring-up.

- **ios6-airpods-fix** — Dane Bentley
  - License: MIT
  - Usage: the A2DP clock and hands-free battery report fixes in `skeuse_btfix.c` (AirPods) were found and described there.

- **AppSync Unified** — Karen / akemi
  - Usage: shipped in the jailbreak bootstrap (`build_jb_bootstrap.py`) so unsigned packages install.

- **Cydia Substrate** — Jay Freeman (saurik)
  - Usage: tweak injection for Skeuse's iOS 6 extensions.

- **Veteris** — Victor Lobe
  - Usage: the App Store replacement offered during setup in Skeuse Manager.

- **turdus_merula** (`sep.lol`)
  - Usage: restore and tethered boot.

- **Legacy iOS Kit** — LukeZGD
  - License: GPLv3
  - Usage: only its SSH ramdisk, to copy activation files (Skeuse Manager).

- **Capstone** — Nguyen Anh Quynh and contributors
  - Usage: disassembly in `tools/dsc_dis.py`.

- **pymobiledevice3** — doronz88 and contributors
  - Usage: device communication in Skeuse Manager.

- The legacy iOS and jailbreak research community, whose public write-ups made this possible.
