#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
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

"""iPhone 6s (N71AP / N71mAP, iPhone8,1) hardware step for a staged Skeuse rootfs. iOS 6.1.4 boots on N71AP. N71mAP is untested.

  tools/port_rootfs_6s.py --stage DIR --ios10 DIR [--owners owners.json] [--dry-run]

Run after `overlay.py apply` (SkeuseManager does) or after prepare_se_rootfs.sh. --stage is the iOS 6.1.4 + Skeuse
tree; --ios10 is the iPhone 6s's own iOS 10.2.1 system (058-67253-028.dmg of iPhone_4.7_10.2.1_14D27_Restore.ipsw),
mounted or extracted. The overlay itself stays based on the SE's 10.2.1 (it checks every file it takes from there);
this adds what differs on the 6s:

  1. MobileGestalt / SpringBoard capabilities: N71AP, N71mAP, N71DEV, N71mDEV, iPhone8,1 = the SE's N69AP.plist
     (itself N41AP, the iPhone 5). It has no screen size: that comes from the display, so no letterbox by itself.
  2. MediaToolbox.framework and Library/Audio/Tunings: N71, N71m -> N69 (like N69u).
  3. Multitouch: N71.mtprops from the 6s's 10.2.1, with DisablePowerForUILock=true (the SE's p31_touch sleep/wake fix).
  4. Wi-Fi: the 6s's BCM4350 firmware (usr/share/firmware/wifi/C-4350__s-*) next to the SE's C-43452.
  5. CoreLocation / CoreMotion / locationd / VirtualAudio: change the SE's "N69" prefix to "N71" (both 6s boards).
     Not needed to boot: skipped with a warning when the bytes are not the expected ones (or codesign is missing).

  6. Display Zoom (preferred): libSkeuSEZoom.dylib built from tools/ondevice/skeuse_6s_zoom.c and injected into
     com.apple.backboardd.plist. Reports 640x1136 (320x568@2x) to iOS 6 and hardware-scales SwapSetLayer dstRect
     to 750x1334 via the A9 display controller so every app renders native 4" layouts edge-to-edge at 60 fps.
     Off switch: /private/var/tmp/skeuse_no_zoom. Falls back to SkeuseFullScreen when xcrun/codesign is unavailable.
  7. Camera: H6ISP.mediacapture built from tools/ondevice/h6isp_mediacapture.c (6s rear orientation + autofocus + flash).
     Needs a Mac with Xcode tools; skipped with a warning otherwise.
  8. Bluetooth: the 6s's BCM4350C5 (Albarossa) HCD firmware, taken out of the 6s's iOS 10.2.1 BlueTool, and
     /etc/bluetool/<product-id>.{boot,init,deepsleep}.script for N71AP and N71mAP (iOS 6 BlueTool looks the scripts
     up by the device tree's /product/product-id; the overlay only has the SE's). Like the SE's, the boot script
     always loads the Murata build; the USI build is installed next to it. Skipped with a warning when BlueTool
     is not the expected one.
  9. 4" artwork: the iOS 6 base (the iPhone 5's) ships some full-screen images only as -568h@2x. SpringBoard asks
     the 6s for <name>-667h-375w@2x (SBModifiedFullscreenImageNameForName), so the app switcher, folders and
     Notification Center got no linen: each -568h image in SpringBoard.app gets -667h-375w links. Apps look up
     the plain name instead: Compass gets Background@2x.png (as prepare_se_rootfs.sh step 5b1 does for new
     releases). The SE asks for neither name.

  10. Touch ID: the SE's iOS 10.2.1 biometrickitd + AppleMesaLib.plugin are byte-identical on the 6s. Installs what
     tools/touchid/build_touchid.sh put in tools/touchid/out (same files as prepare_se_rootfs.sh step 5c2); skipped
     with a warning if it has not been run.
  11. Taptic Engine vibration: libSkeuSE6sVibe.dylib built from tools/ondevice/skeuse_6s_vibe.c and injected into
     com.apple.mediaserverd.plist (bridges system vibration calls to audio-actuator / CS35L19/CS35L21).
     Off switch: /private/var/tmp/skeuse_no_vibe.

Not done yet: AOP firmware, cellular.
--owners: the owners.json overlay.py wrote; entries for every added file are put in it (root:wheel).
"""
import argparse
import hashlib
import os
import plistlib
import shutil
import stat
import subprocess
import sys
import tempfile

SB = "System/Library/CoreServices/SpringBoard.app"
DL = "Library/MobileSubstrate/DynamicLibraries"   # 6s full-screen Substrate tweak lives here
FS_DYLIB = "SkeuseFullScreen.dylib"
FS_PLIST = "SkeuseFullScreen.plist"
ZOOM_DYLIB = "libSkeuSEZoom.dylib"
VIBE_DYLIB = "libSkeuSE6sVibe.dylib"
BACKBOARDD_PLIST = "System/Library/LaunchDaemons/com.apple.backboardd.plist"
MEDIASERVERD_PLIST = "System/Library/LaunchDaemons/com.apple.mediaserverd.plist"
SKEUSE_PANE = "Applications/Preferences.app/Skeuse.plist"
MT = "System/Library/Frameworks/MediaToolbox.framework"
TUN = "Library/Audio/Tunings"
VIRTUAL_AUDIO = "Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio"
MTPROPS_SRC = "usr/share/firmware/multitouch/N71.mtprops"
WIFI = "usr/share/firmware/wifi"
DSC = "System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"
LOCATIOND = "usr/libexec/locationd"
CAMERA = "System/Library/MediaCapture/H6ISP.mediacapture"
COMPASS = "Applications/Compass.app"
TALL, SIXS = "-568h@2x", "-667h-375w@2x"   # SpringBoard's image name suffix on the SE / on the 6s (375x667pt)
CAPS = ("N71AP.plist", "N71mAP.plist", "N71DEV.plist", "N71mDEV.plist", "iPhone8,1.plist")
# Board prefixes in the SE overlay. CoreLocation, CoreMotion and locationd use the old N43 slots.
BOARD_SITES = [(DSC, 0x165CC5E, "CoreLocation CLPlatformInfo"), (DSC, 0x17770E1, "CoreMotion CLPlatformInfo"),
               (LOCATIOND, 0x0038A07D, "locationd CLPlatformInfo"),
               # VirtualAudio.r10 maps N69 to the iPhone 5 routing database via GetProductID's
               # former N42 slot. Without this match, recording sessions fail with 'nohw'.
               (VIRTUAL_AUDIO, 0x20D3D9, "VirtualAudio GetProductID")]
N69, N71 = b"N69\0", b"N71\0"
BT_DIR = "private/etc/bluetool"   # /etc is a link to private/etc; owners.json uses the real path
BLUETOOL = "usr/sbin/BlueTool"
# HCD images inside the 6s's iOS 10.2.1 BlueTool (the same file in the SE's 10.2.1): name, offset, size, sha256.
BT_HCDS = [("BCM4350C5_14.3.188.3719_Albarossa_OS_MUR_BM_MCC_20161108.hcd", 0x2227CC, 78093,
            "3e33bed930f820f4d26d5f72b00eb24244520d4a3d27d9fa57e1dbf1d07a84e6"),
           ("BCM4350C5_14.3.188.3720_Albarossa_OS_USI_BM_MCC_20161108.hcd", 0x2358DA, 78094,
            "4f4e6ca1509f408c1e245c0eec1605117fd0af0405deb88d899c7183ce9b12d3")]
# /product/product-id from the 10.2.1 DeviceTree.n71ap / .n71map (N71AP read the same on a live 6s).
BT_IDS = ("58d9c8f15fe9815df57e1e03ee6c1c54214bcbe2", "cf6ae0d725548493801a64450abffb4626a6dc34")
# Same steps as the SE's scripts in prepare_se_rootfs.sh (iOS 10 BlueTool's own template), with the 6s firmware.
BT_SLEEP = "bcm -s 0x01,0x00,0x00,0x01,0x01,0x00,0x01,0x00,0x00,0x00,0x00,0x01"
BT_SCRIPTS = {
    "boot": ("device -D\nwake on\npower off\nmsleep 100\npower on\nmsleep 100\nhci reset\nbcm -B\nmsleep 200\n"
             f"bcm -w /etc/bluetool/{BT_HCDS[0][0]}\nmsleep 200\ndevice -s 115200\nmsleep 200\nbcm -B\nmsleep 200\n"
             f"hci reset\nbcm -A\nbcm -N\n{BT_SLEEP}\nmsleep 200\nquit\n"),
    "init": "quit\n",
    "deepsleep": f"device -D -S\nwake on\nhci reset\n{BT_SLEEP}\nwake off\nquit\n",
}


class Port:
    def __init__(self, stage, ios10, owners_path, dry):
        self.stage, self.ios10, self.dry = stage, ios10, dry
        self.owners_path = owners_path
        self.owners = json_load(owners_path) if owners_path else {}
        self.warnings = []

    def s(self, rel):
        return os.path.join(self.stage, rel)

    def say(self, msg):
        print(("[dry-run] " if self.dry else "") + msg, flush=True)

    def warn(self, msg):
        self.warnings.append(msg)
        print("WARNING: " + msg, flush=True)

    def own(self, rel, mode, fmt):
        self.owners[rel] = [0, 0, mode, fmt]

    def mkdirs(self, rel):
        parts = rel.split("/")
        for i in range(1, len(parts) + 1):
            d = "/".join(parts[:i])
            if not os.path.isdir(self.s(d)):
                if not self.dry:
                    os.mkdir(self.s(d), 0o755)
                self.own(d, 0o755, stat.S_IFDIR)

    def copy(self, src, rel, mode=0o644):
        if not self.dry:
            if os.path.lexists(self.s(rel)):
                os.remove(self.s(rel))
            shutil.copyfile(src, self.s(rel))
            os.chmod(self.s(rel), mode)
        self.own(rel, mode, stat.S_IFREG)

    def link(self, rel, target):
        p = self.s(rel)
        if os.path.islink(p) and os.readlink(p) == target:
            self.own(rel, 0o755, stat.S_IFLNK)
            return
        if os.path.lexists(p):
            sys.exit(f"{rel} exists and is not a link to {target}; refusing to replace it")
        if not self.dry:
            os.symlink(target, p)
        self.own(rel, 0o755, stat.S_IFLNK)

    # 1
    def capabilities(self):
        src = self.s(f"{SB}/N69AP.plist")
        if not os.path.isfile(src):
            sys.exit(f"missing {SB}/N69AP.plist: run this on a staged Skeuse rootfs")
        plistlib.load(open(src, "rb"))   # must parse
        for name in CAPS:
            self.copy(src, f"{SB}/{name}")
        # N41AP.plist carries no screen size: iOS 6 takes it from the display (750x1334 on the 6s, 640x1136 on the SE).
        self.say(f"capabilities: {', '.join(CAPS)} <- N69AP.plist")

    # 2
    def aliases(self):
        for base in (MT, TUN):
            if not os.path.isdir(self.s(f"{base}/N69")):
                sys.exit(f"missing {base}/N69: run this on a staged Skeuse rootfs")
            for name in ("N71", "N71m"):
                self.link(f"{base}/{name}", "N69")
            self.say(f"aliases: {base}/N71, N71m -> N69")

    # 3
    def multitouch(self):
        src = os.path.join(self.ios10, MTPROPS_SRC)
        if not os.path.isfile(src):
            sys.exit(f"missing {MTPROPS_SRC} in --ios10: is it the iPhone 6s's iOS 10.2.1?")
        d = plistlib.load(open(src, "rb"))
        n = 0
        for v in d.values():
            if isinstance(v, dict):
                v["DisablePowerForUILock"] = True
                n += 1
        if not n:
            sys.exit(f"{MTPROPS_SRC}: no touch controller entries")
        self.mkdirs(os.path.dirname(MTPROPS_SRC))
        if not self.dry:
            with open(self.s(MTPROPS_SRC), "wb") as f:
                plistlib.dump(d, f, fmt=plistlib.FMT_XML)
            os.chmod(self.s(MTPROPS_SRC), 0o644)
        self.own(MTPROPS_SRC, 0o644, stat.S_IFREG)
        self.say(f"multitouch: N71.mtprops ({', '.join(sorted(k for k, v in d.items() if isinstance(v, dict)))}), "
                 "DisablePowerForUILock=true")

    # 4
    def wifi(self):
        src_root = os.path.join(self.ios10, WIFI)
        chips = sorted(x for x in os.listdir(src_root) if x.startswith("C-4350"))
        if not chips:
            sys.exit(f"no C-4350* Wi-Fi firmware in --ios10/{WIFI}: is it the iPhone 6s's iOS 10.2.1?")
        files = 0
        for chip in chips:
            for root, dirs, names in os.walk(os.path.join(src_root, chip)):
                rel_dir = os.path.relpath(root, self.ios10)
                self.mkdirs(rel_dir)
                for nm in names:
                    self.copy(os.path.join(root, nm), f"{rel_dir}/{nm}")
                    files += 1
        self.say(f"wifi: {', '.join(chips)} ({files} files)")

    # 5
    def board_names(self):
        changed = set()
        for rel, off, desc in BOARD_SITES:
            p = self.s(rel)
            if not os.path.isfile(p):
                self.warn(f"{desc}: {rel} missing, skipped")
                continue
            with open(p, "rb") as f:
                f.seek(off)
                cur = f.read(4)
            if cur == N71:
                self.say(f"board name: {desc} already N71")
                continue
            if cur != N69:
                self.warn(f"{desc}: unexpected bytes {cur.hex()} at 0x{off:x} in {rel} (want {N69.hex()}), skipped")
                continue
            if rel in (LOCATIOND, VIRTUAL_AUDIO) and not shutil.which("codesign"):
                self.warn(f"{desc}: no codesign here to re-sign {rel}, skipped")
                continue
            if not self.dry:
                if rel == VIRTUAL_AUDIO:
                    # Sign a copy first so a failed signing attempt leaves the original intact.
                    with tempfile.TemporaryDirectory() as td:
                        tmp = os.path.join(td, "VirtualAudio")
                        shutil.copyfile(p, tmp)
                        with open(tmp, "r+b") as f:
                            f.seek(off)
                            f.write(N71)
                        subprocess.run(["codesign", "-f", "-s", "-", "--digest-algorithm=sha1,sha256",
                                        "--preserve-metadata=identifier", tmp], check=True)
                        shutil.copyfile(tmp, p)
                else:
                    with open(p, "r+b") as f:
                        f.seek(off)
                        f.write(N71)
            changed.add(rel)
            self.say(f"board name: {desc} N69 -> N71 at 0x{off:x}")
        if LOCATIOND in changed and not self.dry:
            resign(self.s(LOCATIOND))
            self.say("board name: locationd re-signed ad hoc with its entitlements")

    # 6
    def fullscreen(self):
        """Install the full-screen Substrate tweak so apps use the whole 6s panel (375x667pt) instead of the
        640x960 letterbox. 6s-only: the dylib hard-codes the panel size, so it is installed here and never on
        the SE. A stand-alone tweak, not a libSkeuSECompat module -- libSkeuSECompat's injection does not reach
        SpringBoard-launched apps (verified on-device); Substrate's com.apple.UIKit filter does. See
        tools/skeuse_fullscreen.c and docs/sep_live_boot_6s.md."""
        tools = os.path.dirname(os.path.abspath(__file__))
        src_dir = os.path.join(os.path.dirname(tools), "deploy", "fullscreen")
        dylib, plist = os.path.join(src_dir, FS_DYLIB), os.path.join(src_dir, FS_PLIST)
        builder = os.path.join(tools, "build_fullscreen.sh")
        sources = [builder, os.path.join(tools, "skeuse_fullscreen.c"), os.path.join(tools, "skeuse_respring.m")]
        if (not os.path.isfile(dylib) or not os.path.isfile(plist) or
                any(os.path.isfile(p) and os.path.getmtime(p) > os.path.getmtime(dylib) for p in sources)):
            if self.dry or not shutil.which("xcrun") or not os.path.isfile(builder):
                self.warn(f"full-screen tweak not built (run tools/build_fullscreen.sh on a Mac); skipped")
                return
            try:
                subprocess.run(["bash", builder], check=True, capture_output=True)
            except subprocess.CalledProcessError as e:
                self.warn("tools/build_fullscreen.sh failed: " + (e.stderr or b"").decode(errors="replace")[-200:])
                return
            if not (os.path.isfile(dylib) and os.path.isfile(plist)):
                self.warn("full-screen tweak still missing after build; skipped")
                return
        self.mkdirs(DL)
        self.copy(dylib, f"{DL}/{FS_DYLIB}", 0o755)
        self.copy(plist, f"{DL}/{FS_PLIST}", 0o644)
        self.display_settings()
        self.say(f"full-screen: {FS_DYLIB} + {FS_PLIST} -> {DL} (iPhone 6s only)")

    def display_settings(self):
        path = self.s(SKEUSE_PANE)
        if not os.path.isfile(path):
            self.warn("Settings: Skeuse.plist missing, skipped display controls")
            return
        with open(path, "rb") as f:
            pane = plistlib.load(f)
        items = pane["items"]
        if any(item.get("key") == "fullscreen" for item in items):
            return
        items[:0] = [
            {"cell": "PSGroupCell", "label": "Display",
             "footerText": "Turn off for the original iOS 6 layout with black borders. "
                           "Quit and reopen apps to apply. Calculator and Notes keep their own layouts."},
            {"cell": "PSSwitchCell", "label": "Full-Screen Apps", "default": True,
             "defaults": "com.skeuse.enhancements", "key": "fullscreen"},
            {"cell": "PSButtonCell", "label": "Respring", "action": "skeuseConfirmRespring:"},
        ]
        if not self.dry:
            with open(path, "wb") as f:
                plistlib.dump(pane, f, fmt=plistlib.FMT_BINARY)
        self.say("Settings: added Full-Screen Apps and Respring to Skeuse")

    def inject_dylib(self, plist_rel, dylib_path):
        """Append dylib_path to EnvironmentVariables.DYLD_INSERT_LIBRARIES in a LaunchDaemon plist."""
        path = self.s(plist_rel)
        if not os.path.isfile(path):
            self.warn(f"{plist_rel} missing, skipped injecting {dylib_path}")
            return False
        with open(path, "rb") as f:
            pl = plistlib.load(f)
        env = pl.setdefault("EnvironmentVariables", {})
        cur = env.get("DYLD_INSERT_LIBRARIES", "")
        libs = [x for x in cur.split(":") if x]
        if dylib_path not in libs:
            libs.append(dylib_path)
            env["DYLD_INSERT_LIBRARIES"] = ":".join(libs)
            if not self.dry:
                with open(path, "wb") as f:
                    plistlib.dump(pl, f, fmt=plistlib.FMT_BINARY)
        return True

    # 6a
    def display_zoom(self):
        """Build and install libSkeuSEZoom.dylib (640x1136 -> 750x1334 hardware scaling in backboardd)."""
        tools = os.path.dirname(os.path.abspath(__file__))
        builder = os.path.join(tools, "build_6s_zoom.sh")
        if self.dry or not shutil.which("xcrun") or not shutil.which("codesign") or not os.path.isfile(builder):
            self.warn("Display Zoom not built (needs a Mac with Xcode tools); falling back to SkeuseFullScreen")
            return False
        with tempfile.TemporaryDirectory() as td:
            out = os.path.join(td, ZOOM_DYLIB)
            r = subprocess.run(["bash", builder, out], capture_output=True)
            if r.returncode != 0 or not os.path.isfile(out):
                self.warn("tools/build_6s_zoom.sh failed: " + (r.stderr or b"").decode(errors="replace")[-200:])
                return False
            self.mkdirs("usr/lib")
            self.copy(out, f"usr/lib/{ZOOM_DYLIB}", 0o755)
        if not self.inject_dylib(BACKBOARDD_PLIST, f"/usr/lib/{ZOOM_DYLIB}"):
            return False
        self.say(f"display zoom: /usr/lib/{ZOOM_DYLIB} -> {BACKBOARDD_PLIST} (iPhone 6s only)")
        return True

    # 11
    def taptic_vibe(self):
        """Build and install libSkeuSE6sVibe.dylib (Taptic Engine bridge in mediaserverd)."""
        tools = os.path.dirname(os.path.abspath(__file__))
        builder = os.path.join(tools, "build_6s_vibe.sh")
        if self.dry or not shutil.which("xcrun") or not shutil.which("codesign") or not os.path.isfile(builder):
            self.warn("Taptic Engine vibration library not built (needs a Mac with Xcode tools); skipped")
            return
        with tempfile.TemporaryDirectory() as td:
            out = os.path.join(td, VIBE_DYLIB)
            r = subprocess.run(["bash", builder, out], capture_output=True)
            if r.returncode != 0 or not os.path.isfile(out):
                self.warn("tools/build_6s_vibe.sh failed: " + (r.stderr or b"").decode(errors="replace")[-200:])
                return
            self.mkdirs("usr/lib")
            self.copy(out, f"usr/lib/{VIBE_DYLIB}", 0o755)
        if self.inject_dylib(MEDIASERVERD_PLIST, f"/usr/lib/{VIBE_DYLIB}"):
            self.say(f"vibration: /usr/lib/{VIBE_DYLIB} -> {MEDIASERVERD_PLIST} (iPhone 6s Taptic Engine)")

    # 10
    def touchid(self):
        """Touch ID, as prepare_se_rootfs.sh step 5c2 does for the SE, from tools/touchid/out."""
        repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        out, daemon = os.path.join(repo, "tools", "touchid", "out"), os.path.join(repo, "tools", "touchid", "daemon")
        need = ["skeuse_biometrickitd10", "skeuse_touchidd", "tidctl"]
        if not all(os.path.isfile(os.path.join(out, n)) for n in need) or not os.path.isdir(os.path.join(out, "AppleMesaLib.plugin")):
            self.warn("Touch ID not built (run tools/touchid/build_touchid.sh); skipped")
            return
        for n in ("usr/libexec", "usr/bin", "usr/share/skeuse", "private/var/skeuse", "private/var/skeuse/biometrickitd10",
                  "System/Library/LaunchDaemons", "System/Library/Extensions/AppleBiometricSensor.kext/PlugIns"):
            self.mkdirs(n)
        self.copy(os.path.join(out, "skeuse_biometrickitd10"), "usr/libexec/skeuse_biometrickitd10", 0o755)
        self.copy(os.path.join(out, "skeuse_touchidd"), "usr/libexec/skeuse_touchidd", 0o755)
        self.copy(os.path.join(out, "tidctl"), "usr/bin/tidctl", 0o755)
        plugin = "System/Library/Extensions/AppleBiometricSensor.kext/PlugIns/AppleMesaLib.plugin"
        if not self.dry and os.path.isdir(self.s(plugin)):
            shutil.rmtree(self.s(plugin))
        for root, dirs, files in os.walk(os.path.join(out, "AppleMesaLib.plugin")):
            rel = plugin + ("/" + os.path.relpath(root, os.path.join(out, "AppleMesaLib.plugin")) if root != os.path.join(out, "AppleMesaLib.plugin") else "")
            self.mkdirs(rel)
            for f in files:
                src = os.path.join(root, f)
                self.copy(src, f"{rel}/{f}", 0o755 if os.access(src, os.X_OK) else 0o644)
        for n in ("com.skeuse.biometrickitd10.plist", "com.skeuse.touchidd.plist"):
            self.copy(os.path.join(daemon, n), f"System/Library/LaunchDaemons/{n}", 0o644)
        if os.path.isfile(os.path.join(out, "touchid_ridges.txt")):
            self.copy(os.path.join(out, "touchid_ridges.txt"), "usr/share/skeuse/touchid_ridges.txt", 0o644)
        if os.path.isfile(os.path.join(out, "SkeuseTouchIDSB.dylib")):
            self.mkdirs(DL)
            for t in ("SkeuseTouchIDSB", "SkeuseTouchIDPasscode"):
                self.copy(os.path.join(out, t + ".dylib"), f"{DL}/{t}.dylib", 0o755)
                self.copy(os.path.join(out, t + ".plist"), f"{DL}/{t}.plist", 0o644)
        else:
            self.warn("Touch ID iOS 6 tweaks not built (THEOS unset when running build_touchid.sh): no Lock screen / Settings UI")
        self.say("Touch ID: biometrickitd10 + skeuse_touchidd + AppleMesaLib.plugin + iOS 6 tweaks")

    # 7
    def camera(self):
        """Install the camera plugin built from tools/ondevice/h6isp_mediacapture.c. The overlay's copy rotates the
        rear camera for the SE, so on the 6s its preview is upside down and it lacks the 6s autofocus. Built here
        from source each time, so a stale tools/ondevice/out/ build is never installed."""
        ondev = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ondevice")
        src, tbd = os.path.join(ondev, "h6isp_mediacapture.c"), os.path.join(ondev, "tbd", "libSystem.tbd")
        if self.dry or not shutil.which("xcrun") or not shutil.which("codesign"):
            self.warn("camera plugin not built (needs a Mac with Xcode tools); the rear camera stays upside down")
            return
        with tempfile.TemporaryDirectory() as td:
            obj, out = os.path.join(td, "h6isp.o"), os.path.join(td, "H6ISP.mediacapture")
            steps = [["xcrun", "clang", "-target", "armv7s-apple-ios6.0", "-O2", "-marm", "-fno-stack-protector",
                      "-c", src, "-o", obj],
                     ["xcrun", "ld", "-arch", "armv7s", "-dylib", "-platform_version", "ios", "6.0", "6.0",
                      "-install_name", "/" + CAMERA, "-exported_symbol", "_H6ISPCaptureDeviceCreate", "-o", out, obj, tbd],
                     ["codesign", "-f", "-s", "-", out]]
            for cmd in steps:
                r = subprocess.run(cmd, capture_output=True)
                if r.returncode != 0:
                    self.warn(f"camera plugin build failed ({cmd[1]}): " + r.stderr.decode(errors="replace")[-200:])
                    return
            self.copy(out, CAMERA, 0o755)
        self.say(f"camera: {CAMERA} built from tools/ondevice/h6isp_mediacapture.c (6s rear orientation + autofocus)")

    # 8
    def bluetooth(self):
        src = os.path.join(self.ios10, BLUETOOL)
        if not os.path.isfile(src):
            self.warn(f"bluetooth: {BLUETOOL} missing in --ios10, skipped (Bluetooth stays off)")
            return
        data = open(src, "rb").read()
        blobs = []
        for name, off, size, sha in BT_HCDS:
            blob = data[off:off + size]
            if hashlib.sha256(blob).hexdigest() != sha:
                self.warn(f"bluetooth: {name} is not at 0x{off:x} in {BLUETOOL}: not the 10.2.1 BlueTool? skipped")
                return
            blobs.append((name, blob))
        if not os.path.isdir(self.s(BT_DIR)):
            self.mkdirs(BT_DIR)
        for name, blob in blobs:
            rel = f"{BT_DIR}/{name}"
            if not self.dry:
                with open(self.s(rel), "wb") as f:
                    f.write(blob)
                os.chmod(self.s(rel), 0o644)
            self.own(rel, 0o644, stat.S_IFREG)
        first, other = BT_IDS
        for st, text in BT_SCRIPTS.items():
            rel = f"{BT_DIR}/{first}.{st}.script"
            if not self.dry:
                if os.path.lexists(self.s(rel)):
                    os.remove(self.s(rel))
                with open(self.s(rel), "w") as f:
                    f.write(text)
                os.chmod(self.s(rel), 0o644)
            self.own(rel, 0o644, stat.S_IFREG)
            self.link(f"{BT_DIR}/{other}.{st}.script", f"{first}.{st}.script")
        self.say(f"bluetooth: {', '.join(n for n, _ in blobs)}; scripts for N71AP ({first[:8]}) and N71mAP ({other[:8]})")

    # 9
    def tall_artwork(self):
        links = 0
        for name in sorted(os.listdir(self.s(SB))):
            if TALL not in name or not name.endswith(".png"):
                continue
            for alias in dict.fromkeys((name.replace(TALL, SIXS), name.replace(TALL, SIXS).replace("~iphone", ""))):
                if not os.path.lexists(self.s(f"{SB}/{alias}")):
                    self.link(f"{SB}/{alias}", name)
                    links += 1
        self.say(f"4\" artwork: {links} SpringBoard -667h-375w links")
        src = f"{COMPASS}/Background-568h@2x.png"
        if os.path.isfile(self.s(src)) and not os.path.lexists(self.s(f"{COMPASS}/Background@2x.png")):
            self.link(f"{COMPASS}/Background@2x.png", "Background-568h@2x.png")
            self.say("4\" artwork: Compass Background@2x.png")

    def run(self):
        self.capabilities()
        self.aliases()
        self.multitouch()
        self.wifi()
        self.board_names()
        if not self.display_zoom():
            self.fullscreen()
        self.camera()
        self.bluetooth()
        self.tall_artwork()
        self.touchid()
        self.taptic_vibe()
        if self.owners_path and not self.dry:
            tmp = self.owners_path + ".tmp"
            with open(tmp, "w") as f:
                import json
                json.dump(self.owners, f)
            os.replace(tmp, self.owners_path)
        print(f"iPhone 6s rootfs step done{' (dry run)' if self.dry else ''}, {len(self.warnings)} warning(s)", flush=True)


def json_load(p):
    import json
    with open(p) as f:
        return json.load(f)


def resign(path):
    """Same as patch_locationd_n69.py: ad-hoc signature that keeps the binary's entitlements."""
    st = os.stat(path)
    with tempfile.TemporaryDirectory() as td:
        ent = os.path.join(td, "entitlements.plist")
        out = subprocess.run(["codesign", "-d", "--entitlements", ":-", path], check=True, capture_output=True).stdout
        open(ent, "wb").write(out)
        tmp = os.path.join(td, os.path.basename(path))
        shutil.copyfile(path, tmp)
        subprocess.run(["codesign", "-f", "-s", "-", "--identifier", "com.apple." + os.path.basename(path),
                        "--entitlements", ent, tmp], check=True, capture_output=True)
        shutil.copyfile(tmp, path)
    os.chmod(path, st.st_mode)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stage", required=True, help="staged iOS 6.1.4 + Skeuse rootfs")
    ap.add_argument("--ios10", required=True, help="the iPhone 6s's iOS 10.2.1 system, mounted or extracted")
    ap.add_argument("--owners", help="owners.json from overlay.py apply; added files are recorded in it")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()
    for d in (a.stage, a.ios10):
        if not os.path.isdir(os.path.join(d, "System")):
            sys.exit(f"{d}: not a root filesystem")
    Port(a.stage, a.ios10, a.owners, a.dry_run).run()


if __name__ == "__main__":
    main()
