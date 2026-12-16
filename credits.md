# Project Skeuse — Credits & Attribution

Project Skeuse gratefully acknowledges its contributors and the open-source projects, community researchers, and developers whose work makes modern functionality on legacy iOS possible.

---

## Maintainer & Contributors

- **[KiwiOnGit](https://github.com/KiwiOnGit)** — Maintainer & Creator
- **[erhoof](https://github.com/erhoof)** — Contributor (iOS 6 FSEvents RPC timeout, `launchd` log mask fix, A9 Metal `IOSurface` alignment, and workqueue QoS/overcommit translation)
- **[TJDownchurch](https://github.com/TJDownchurch)** — Contributor (`/bin/launchctl` boot-args gate patch, per-phone `sshd` host key generation, and iOS 15 SSH ramdisk `mount_hfs` fix)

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
