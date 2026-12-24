#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone 5s (A7).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

"""iPhone 5s (N51AP, iPhone6,1) hardware step for a staged Skeuse rootfs. EXPERIMENTAL: not booted yet.

  tools/port_rootfs_5s.py --stage DIR --ios10 DIR --owners owners.json

Run after `overlay.py apply`. --ios10 is the 5s's own iOS 10.2.1 system (058-67191-028.dmg of
iPhone_4.0_64bit_10.2.1_14D27_Restore.ipsw). What differs from the SE:

  1. MobileGestalt / SpringBoard capabilities N51AP, N51DEV, iPhone6,1 = N69AP.plist (itself the iPhone 5's).
     The panel is 640x1136 like the iPhone 5's, so none of the 6s display work is needed.
  2. MediaToolbox.framework and Library/Audio/Tunings: N51 -> N69.
  3. Multitouch: N51.mtprops, with DisablePowerForUILock=true.
  4. Wi-Fi: BCM43342 (usr/share/firmware/wifi/43342a0).
  5. Board prefix N69 -> N51 in CoreLocation, CoreMotion, locationd, VirtualAudio.
  6. Bluetooth: BCM43342A1 "Chardonnay" HCDs from the 5s's BlueTool, scripts for product-id dcd1fcb1...
  7. Software compositing. A7 has no GL-on-Metal: iOS 10 drives it with AGXGLDriver, and the overlay's
     AGXMetalA9/AppleMetalGLRenderer are for the A9. skeuse_mtlcd (its shader compiler) is parked as well.
  8. AOP: the A7 has none (its motion coprocessor is Oscar, on uart2): skeuse_aoploader is parked.
  9. The SE's sepOS must not stay in the image; the restore writes the phone's own sep-firmware.img4.

Not done: GPU, camera sensors, motion (Oscar), Touch ID, cellular.
"""
import argparse
import hashlib
import os
import plistlib
import shutil
import stat
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import port_rootfs_6s as P6

N51 = b"N51\0"
CAPS = ("N51AP.plist", "N51DEV.plist", "iPhone6,1.plist")
MTPROPS = "usr/share/firmware/multitouch/N51.mtprops"
WIFI = "usr/share/firmware/wifi/43342a0"
LD = "System/Library/LaunchDaemons"
PARK = ".skeuse_backup/n51_disabled"
BT_ID = "dcd1fcb1ee141995ffe4c593b7fdce9a30b5ab01"   # /product/product-id in DeviceTree.n51ap
BT_HCDS = [("BCM43342A1_14.3.1090.2393_Chardonnay_OS_MUR_20161108.hcd", 0xF082A, 68645, "55afbd4d5e42525b"),
           ("BCM43342A1_14.3.1090.2394_Chardonnay_OS_TDK_20161108.hcd", 0x101450, 68642, "3124cbd3d66d4918"),
           ("BCM43342A1_14.3.1090.2395_Chardonnay_OS_USI_20161108.hcd", 0x112073, 68642, "093f3ad67b1c2dc7")]


class Port5s(P6.Port):
    def park(self, rel):
        if not os.path.lexists(self.s(rel)):
            self.warn(f"{rel} missing, nothing to park")
            return
        self.mkdirs(PARK)
        dst = f"{PARK}/{os.path.basename(rel)}"
        os.replace(self.s(rel), self.s(dst))
        self.owners[dst] = self.owners.pop(rel, [0, 0, 0o644, stat.S_IFREG])
        self.say(f"parked {rel}")

    def write_plist(self, rel, d):
        mode = stat.S_IMODE(os.stat(self.s(rel)).st_mode)
        with open(self.s(rel), "wb") as f:
            plistlib.dump(d, f, fmt=plistlib.FMT_BINARY)
        os.chmod(self.s(rel), mode)

    def capabilities(self):
        src = self.s(f"{P6.SB}/N69AP.plist")
        plistlib.load(open(src, "rb"))
        for n in CAPS:
            self.copy(src, f"{P6.SB}/{n}")
        self.say("capabilities: " + ", ".join(CAPS))

    def aliases(self):
        for base in (P6.MT, P6.TUN):
            if not os.path.isdir(self.s(f"{base}/N69")):
                sys.exit(f"missing {base}/N69: run this on a staged Skeuse rootfs")
            self.link(f"{base}/N51", "N69")
        self.say("aliases: N51 -> N69")

    def multitouch(self):
        d = plistlib.load(open(os.path.join(self.ios10, MTPROPS), "rb"))
        ctl = [v for v in d.values() if isinstance(v, dict)]
        if not ctl:
            sys.exit(f"{MTPROPS}: no touch controller entries")
        for v in ctl:
            v["DisablePowerForUILock"] = True
        self.mkdirs(os.path.dirname(MTPROPS))
        with open(self.s(MTPROPS), "wb") as f:
            plistlib.dump(d, f, fmt=plistlib.FMT_XML)
        os.chmod(self.s(MTPROPS), 0o644)
        self.own(MTPROPS, 0o644, stat.S_IFREG)
        self.say(f"multitouch: {', '.join(k for k, v in d.items() if isinstance(v, dict))}")

    def wifi(self):
        self.mkdirs(WIFI)
        self.own(WIFI, 0o755, stat.S_IFDIR)
        names = sorted(os.listdir(os.path.join(self.ios10, WIFI)))
        if "chardonnay.trx" not in names:
            sys.exit(f"{WIFI}/chardonnay.trx missing in --ios10")
        for n in names:
            self.copy(os.path.join(self.ios10, WIFI, n), f"{WIFI}/{n}")
        self.say(f"wifi: {len(names)} files")

    def board_names(self):
        for rel in dict.fromkeys(r for r, _, _ in P6.BOARD_SITES):
            sites = [(o, d) for r, o, d in P6.BOARD_SITES if r == rel]
            with open(self.s(rel), "r+b") as f:
                for off, desc in sites:
                    f.seek(off)
                    cur = f.read(4)
                    if cur not in (P6.N69, N51):
                        sys.exit(f"{desc}: unexpected bytes {cur.hex()} at 0x{off:x}")
                    f.seek(off)
                    f.write(N51)
            if rel != P6.DSC:
                P6.resign(self.s(rel))
            self.say(f"board name: {rel} -> N51 ({len(sites)})")

    def bluetooth(self):
        data = open(os.path.join(self.ios10, P6.BLUETOOL), "rb").read()
        self.mkdirs(P6.BT_DIR)
        for name, off, size, sha in BT_HCDS:
            blob = data[off:off + size]
            if hashlib.sha256(blob).hexdigest()[:16] != sha:
                sys.exit(f"bluetooth: {name} is not at 0x{off:x}")
            with open(self.s(f"{P6.BT_DIR}/{name}"), "wb") as f:
                f.write(blob)
            os.chmod(self.s(f"{P6.BT_DIR}/{name}"), 0o644)
            self.own(f"{P6.BT_DIR}/{name}", 0o644, stat.S_IFREG)
        for st, text in P6.BT_SCRIPTS.items():
            rel = f"{P6.BT_DIR}/{BT_ID}.{st}.script"
            with open(self.s(rel), "w") as f:
                f.write(text.replace(P6.BT_HCDS[0][0], BT_HCDS[0][0]))
            os.chmod(self.s(rel), 0o644)
            self.own(rel, 0o644, stat.S_IFREG)
        self.say("bluetooth: Chardonnay firmware + scripts")

    def software_rendering(self):
        rel = f"{LD}/com.apple.backboardd.plist"
        d = plistlib.load(open(self.s(rel), "rb"))
        env = d.setdefault("EnvironmentVariables", {})
        env.update({"CA_NO_ACCEL": "1", "CA_ENABLE_OGL": "0", "CI_NO_ACCEL": "1"})
        self.write_plist(rel, d)
        self.park(f"{LD}/com.skeuse.mtlcd.plist")
        self.say(f"backboardd: {env}")

    def sepos(self):
        rel = "usr/standalone/firmware/sep-firmware.img4"
        if os.path.lexists(self.s(rel)):
            self.park(rel)
        else:
            self.say("no sep-firmware.img4 in the stage (expected)")

    def run(self):
        self.capabilities()
        self.aliases()
        self.multitouch()
        self.wifi()
        self.board_names()
        self.bluetooth()
        self.software_rendering()
        self.park(f"{LD}/com.skeuse.aoploader.plist")
        self.sepos()
        import json
        with open(self.owners_path + ".tmp", "w") as f:
            json.dump(self.owners, f)
        os.replace(self.owners_path + ".tmp", self.owners_path)
        print(f"iPhone 5s rootfs step done, {len(self.warnings)} warning(s)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stage", required=True)
    ap.add_argument("--ios10", required=True)
    ap.add_argument("--owners", required=True)
    a = ap.parse_args()
    for d in (a.stage, a.ios10):
        if not os.path.isdir(os.path.join(d, "System")):
            sys.exit(f"{d}: not a root filesystem")
    Port5s(a.stage, a.ios10, a.owners, False).run()


if __name__ == "__main__":
    main()
