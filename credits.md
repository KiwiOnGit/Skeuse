# Project Skeuse — Credits & Attribution

Project Skeuse gratefully acknowledges its contributors and the open-source projects, community researchers, and developers whose work makes modern functionality on legacy iOS possible.

---

## Maintainer & Contributors

- **[KiwiOnGit](https://github.com/KiwiOnGit)** — Maintainer & Creator
- **[erhoof](https://github.com/erhoof)** — Contributor (cellular support: CommCenter10 startup, baseband provisioning, signal and carrier status, SMS routing, LTE/3G mobile data; plus iOS 6 FSEvents RPC timeout, `launchd` log mask fix, A9 Metal `IOSurface` alignment, workqueue QoS/overcommit translation, and rear camera autofocus, exposure and stills)
- **[nickshanks347](https://github.com/nickshanks347)** — Contributor (iPhone 6s port: kernel patch tool, camera with autofocus and rotation fix, Bluetooth, microphone, full-screen apps and per-app screen fixes; Skeuse Manager iPhone 6s support)
- **[TJDownchurch](https://github.com/TJDownchurch)** — Contributor (Touch ID and Touch ID & Passcode, touch recovery after wake and respring, 60 fps OpenGL, faster H.264 decoder, AVWriter fix, `/bin/launchctl` boot-args gate patch, per-phone `sshd` host key generation, and iOS 15 SSH ramdisk `mount_hfs` fix)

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
