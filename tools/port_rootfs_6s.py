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

"""iPhone 6s / 6s Plus (N71AP / N71mAP, iPhone8,1; N66AP / N66mAP, iPhone8,2) hardware step for a staged Skeuse rootfs.
iOS 6.1.4 boots on the 6s's N71AP and the 6s Plus's N66AP; N71mAP and N66mAP are untested.

  tools/port_rootfs_6s.py --stage DIR --ios10 DIR [--owners owners.json] [--dry-run] [--device 6s|6splus]
  tools/port_rootfs_6splus.py --stage DIR --ios10 DIR [--owners owners.json] [--dry-run]   (same as --device 6splus)

Run after `overlay.py apply` (SkeuseManager does) or after prepare_se_rootfs.sh. --stage is the iOS 6.1.4 + Skeuse
tree; --ios10 is the phone's own iOS 10.2.1 system (058-67253-028.dmg of iPhone_4.7_10.2.1_14D27_Restore.ipsw for the
6s, 058-66993-028.dmg of iPhone_5.5_10.2.1_14D27_Restore.ipsw for the 6s Plus), mounted or extracted. The overlay
itself stays based on the SE's 10.2.1 (it checks every file it takes from there); this adds what differs on the 6s
family (PROFILES below holds the per-device values):

  1. MobileGestalt / SpringBoard capabilities: N71AP, N71mAP, N71DEV, N71mDEV, iPhone8,1 (6s) or N66AP, N66mAP,
     N66DEV, N66mDEV, iPhone8,2 (6s Plus) = the SE's N69AP.plist (itself N41AP, the iPhone 5). It has no screen size:
     that comes from the display, so no letterbox by itself.
  2. MediaToolbox.framework and Library/Audio/Tunings: N71, N71m (6s) or N66, N66m (6s Plus) -> N69 (like N69u).
  3. Multitouch: the phone's N71.mtprops (6s) or N66.mtprops (6s Plus) from its own 10.2.1, with
     DisablePowerForUILock=true (the SE's p31_touch sleep/wake fix).
  4. Wi-Fi: the phone's BCM4350 firmware (usr/share/firmware/wifi/C-4350__s-*) next to the SE's C-43452.
  5. CoreLocation / CoreMotion / locationd / VirtualAudio: change the SE's "N69" prefix to "N71" or "N66" (both
     boards). Not needed to boot: skipped with a warning when the bytes are not the expected ones (or codesign is
     missing).

  6. SkeuseFullScreen and Settings controls for full-screen or native iOS 6 app layouts; SkeuseTorchFix for the
     LED torch during video recording (mediaserverd asks libsystem_c for the thermal level before it passes the
     torch level to the camera, and gets "unavailable" on the port).
  7. Camera: H6ISP.mediacapture built from tools/ondevice/h6isp_mediacapture.c (rear orientation + autofocus).
     Needs a Mac with Xcode tools; skipped with a warning otherwise.
  8. Bluetooth: the phone's BCM4350C5 (Albarossa) HCD firmware, taken out of its iOS 10.2.1 BlueTool, and
     /etc/bluetool/<product-id>.{boot,init,deepsleep}.script for both boards (iOS 6 BlueTool looks the scripts
     up by the device tree's /product/product-id; the overlay only has the SE's). Like the SE's, the boot script
     always loads the Murata build; the USI build is installed next to it. Skipped with a warning when BlueTool
     is not the expected one.
  9. 4" artwork: the iOS 6 base (the iPhone 5's) ships some full-screen images only as -568h@2x. SpringBoard asks
     the 6s family for <name>-<H>h-<W>w@2x (SBModifiedFullscreenImageNameForName; -667h-375w@2x on the 6s), so the
     app switcher, folders and Notification Center got no linen. Extend the two linen textures to the panel and
     link other -568h images. Apps look up the plain name instead: Compass gets Background@2x.png (as
     prepare_se_rootfs.sh step 5b1 does for new releases). The SE asks for neither name.

  10. FairPlay: let fairplayd.N41 load on this model (the SE overlay only adds iPhone8,4). Without it atc has no
     Grappa session and every iTunes sync fails.
  11. Touch after wake (6s): skeuse_mtwatch and its launchd job, which the release overlay does not carry.
  12. Headphones: mute the CS42L71 output that iOS 6 cannot reach and that silences the right channel.
  13. Touch ID: the SE's iOS 10.2.1 biometrickitd + AppleMesaLib.plugin are byte-identical on the 6s. Installs what
     tools/touchid/build_touchid.sh put in tools/touchid/out (same files as prepare_se_rootfs.sh step 5c2); skipped
     with a warning if it has not been run.
  14. Taptic Engine vibration: libSkeuSE6sVibe.dylib built from tools/ondevice/skeuse_6s_vibe.c and injected into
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
import struct
import subprocess
import sys
import tempfile
import zlib

SB = "System/Library/CoreServices/SpringBoard.app"
DL = "Library/MobileSubstrate/DynamicLibraries"   # 6s-family full-screen Substrate tweak lives here
FS_DYLIB = "SkeuseFullScreen.dylib"
FS_PLIST = "SkeuseFullScreen.plist"
TF_DYLIB = "SkeuseTorchFix.dylib"      # 6s-family mediaserverd tweak (video-recording torch)
TF_PLIST = "SkeuseTorchFix.plist"
VIBE_DYLIB = "libSkeuSE6sVibe.dylib"
MEDIASERVERD_PLIST = "System/Library/LaunchDaemons/com.apple.mediaserverd.plist"
SKEUSE_PANE = "Applications/Preferences.app/Skeuse.plist"
MT = "System/Library/Frameworks/MediaToolbox.framework"
TUN = "Library/Audio/Tunings"
VIRTUAL_AUDIO = "Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio"
WIFI = "usr/share/firmware/wifi"
DSC = "System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"
LOCATIOND = "usr/libexec/locationd"
CAMERA = "System/Library/MediaCapture/H6ISP.mediacapture"
COMPASS = "Applications/Compass.app"
PLF = "System/Library/PrivateFrameworks/PhotoLibrary.framework"
# Camera shutter iris art: the closed-aperture image the iris view shows while
# the shutter animates. The stock files are the 320x480 / 320x568 pt @2x art and
# the iris view draws them at their natural size, so on a wider panel the blades
# only cover the left 320 pt. The tall (568h) art has this panel's aspect; it is
# resampled to the panel's 2x pixel size for both names.
IRIS_ART = "PLCameraClosedIrisSmall-Portrait@2x.png"
IRIS_ART_TALL = "PLCameraClosedIrisSmall-Portrait_2only_-568h@2x.png"
IRIS_ART_TALL_SHA256 = "ff457965d19822ef439e7e712f5de922d8e6243bf3cae2531322101856240614"
TALL = "-568h@2x"   # SpringBoard's image-name suffix on the SE (320x568pt)
# Board prefixes in the SE overlay. CoreLocation, CoreMotion and locationd use the old N43 slots.
BOARD_SITES = [(DSC, 0x165CC5E, "CoreLocation CLPlatformInfo"), (DSC, 0x17770E1, "CoreMotion CLPlatformInfo"),
               (LOCATIOND, 0x0038A07D, "locationd CLPlatformInfo"),
               # VirtualAudio.r10 maps N69 to the iPhone 5 routing database via GetProductID's
               # former N42 slot. Without this match, recording sessions fail with 'nohw'.
               (VIRTUAL_AUDIO, 0x20D3D9, "VirtualAudio GetProductID")]
N69 = b"N69\0"
FAIRPLAYD = "System/Library/LaunchDaemons/com.apple.fairplayd.N41.plist"
MTWATCH = "usr/libexec/skeuse_mtwatch"
MTWATCH_PLIST = "System/Library/LaunchDaemons/com.skeuse.mtwatch.plist"
# VirtualAudio.r10's stubbed Device_Codec_Aspen::InitializeANC (see Port.headphones): offset, size and sha256 of the
# old body, and the code that replaces it (armv7s Thumb, padded with nop).
ANC_OFF, ANC_LEN = 0x8256C, 90
ANC_OLD_SHA256 = "5a16257a486818990aaaa36664adf391719f528007100e381558dfc9d39beaea"
ANC_NEW = bytes.fromhex("90b501af86b0044647f26540c6f6755047f27041c6f67571052203900491059201"
                        "2202922168896b20468847042102aacde9001203a900220023a6f174ea06b090bd") + b"\x00\xbf" * 12
BT_DIR = "private/etc/bluetool"   # /etc is a link to private/etc; owners.json uses the real path
BLUETOOL = "usr/sbin/BlueTool"
# HCD images inside the 10.2.1 BlueTool (the same file in the SE's, the 6s's and the 6s Plus's 10.2.1): name, offset,
# size, sha256.
BT_HCDS = [("BCM4350C5_14.3.188.3719_Albarossa_OS_MUR_BM_MCC_20161108.hcd", 0x2227CC, 78093,
            "3e33bed930f820f4d26d5f72b00eb24244520d4a3d27d9fa57e1dbf1d07a84e6"),
           ("BCM4350C5_14.3.188.3720_Albarossa_OS_USI_BM_MCC_20161108.hcd", 0x2358DA, 78094,
            "4f4e6ca1509f408c1e245c0eec1605117fd0af0405deb88d899c7183ce9b12d3")]
# Same steps as the SE's scripts in prepare_se_rootfs.sh (iOS 10 BlueTool's own template), with the 6s firmware.
BT_SLEEP = "bcm -s 0x01,0x00,0x00,0x01,0x01,0x00,0x01,0x00,0x00,0x00,0x00,0x01"
BT_SCRIPTS = {
    "boot": ("device -D\nwake on\npower off\nmsleep 100\npower on\nmsleep 100\nhci reset\nbcm -B\nmsleep 200\n"
             f"bcm -w /etc/bluetool/{BT_HCDS[0][0]}\nmsleep 200\ndevice -s 115200\nmsleep 200\nbcm -B\nmsleep 200\n"
             f"hci reset\nbcm -A\nbcm -N\n{BT_SLEEP}\nmsleep 200\nquit\n"),
    "init": "quit\n",
    "deepsleep": f"device -D -S\nwake on\nhci reset\n{BT_SLEEP}\nwake off\nquit\n",
}

# Everything that differs between the 6s and the 6s Plus. screen = panel size in points (the 10.2.1 board name is
# written over the SE overlay's N69 at BOARD_SITES). bt_ids: /product/product-id from the 10.2.1 DeviceTree of the
# two boards (the 6s's read the same on a live phone).
PROFILES = {
    "6s": dict(
        name="iPhone 6s",
        caps=("N71AP.plist", "N71mAP.plist", "N71DEV.plist", "N71mDEV.plist", "iPhone8,1.plist"),
        board=b"N71\0", aliases=("N71", "N71m"),
        mtprops="usr/share/firmware/multitouch/N71.mtprops",
        bt_ids=("58d9c8f15fe9815df57e1e03ee6c1c54214bcbe2", "cf6ae0d725548493801a64450abffb4626a6dc34"),
        screen=(375, 667),      # 750x1334 px @2x
        scale=2,
    ),
    "6splus": dict(
        name="iPhone 6s Plus",
        caps=("N66AP.plist", "N66mAP.plist", "N66DEV.plist", "N66mDEV.plist", "iPhone8,2.plist"),
        board=b"N66\0", aliases=("N66", "N66m"),
        mtprops="usr/share/firmware/multitouch/N66.mtprops",
        bt_ids=("f2281db3d48d320762314a16f0b2d337d5705cac", "da743fdfcc2a22982c4961e06474a9baa478752b"),
        screen=(360, 640),      # 1080x1920 px @3x, UIKit canvas 360x640 pt (kPanels in skeuse_fullscreen.c)
        scale=3,
    ),
}
DEFAULT_DEVICE = "6s"


# The 6.1.4 SpringBoard resources are opaque, unfiltered BGRA CgBI PNGs. Only
# expand these two known inputs. Other builds keep the original artwork links.
# Values: stock sha256, and the expanded size in pixels on this panel (sw, sh),
# or None to keep the stock resource size.
LINEN = {
    "FolderSwitcherBG-568h@2x~iphone.png": ("327f2c5837fe1aee7e13ba2f4a13d1dc6650b58390e305df755cd41f3e0ef399",
                                            lambda sw, sh: (sw, 834)),
    "BulletinListLinen-568h@2x.png": ("1f03fc44f0aae174e302f13ba1f77593b6780c626c2ac5ce096ed8b139d2d047",
                                      lambda sw, sh: (sh, sh)),
}
# SpringBoard draws the folder/app-switcher linen pixel for pixel (the
# FolderSwitcherLinen.N cache tiles are slices of the image at its own pixel
# size), so on a 3x panel the 2x texture only covers two thirds of the screen.
# These are enlarged by scale/2 to panel pixels (720x834 -> 1080x1251 on N66).
LINEN_PANEL_PIXELS = {"FolderSwitcherBG-568h@2x~iphone.png"}


def expand_linen(png, width, height):
    """Extend the weave without scaling it. Caller verifies the stock resource hash."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    out = bytearray(png[:8])
    pos = 8
    compressed = bytearray()
    while pos < len(png):
        size, kind = struct.unpack_from(">I4s", png, pos)
        data = png[pos + 8:pos + 8 + size]
        pos += size + 12
        if kind == b"IHDR":
            w, h = struct.unpack_from(">II", data)
            out += chunk(kind, struct.pack(">II", width, height) + data[8:])
        elif kind == b"IDAT":
            compressed += data
        elif kind not in (b"iDOT", b"IEND"):  # iDOT indexes the old compressed stream
            out += chunk(kind, data)

    raw = zlib.decompress(compressed, -15)
    stride = 1 + 4 * w
    pad = (width - w) // 2
    rows = []
    for i in range(0, len(raw), stride):
        pixels = memoryview(raw)[i + 1:i + stride].cast("I")
        rows.append(bytes(pixels[:pad][::-1]) + bytes(pixels) + bytes(pixels[-pad:][::-1]))

    # Notification Center uses a square in both orientations. Continue the
    # bottom gradient with a second strip, matching its mean colour at the join.
    if height > h:
        strip = rows[-(height - h):]
        def mean(lines, channel):
            return sum(sum(row[channel::4]) for row in lines) / (len(lines) * width)
        offsets = [round(mean(rows[-16:], c) - mean(strip[:16], c)) for c in range(3)]
        tables = [bytes(max(0, min(255, v + delta)) for v in range(256)) for delta in offsets]
        for row in strip:
            extended = bytearray(row)
            for c, table in enumerate(tables):
                extended[c::4] = row[c::4].translate(table)
            rows.append(extended)

    encoder = zlib.compressobj(wbits=-15)
    stream = encoder.compress(b"".join(b"\0" + row for row in rows)) + encoder.flush()
    for i in range(0, len(stream), 32768):
        out += chunk(b"IDAT", stream[i:i + 32768])
    return out + chunk(b"IEND", b"")


class Port:
    def __init__(self, stage, ios10, owners_path, dry, device=DEFAULT_DEVICE):
        self.stage, self.ios10, self.dry = stage, ios10, dry
        self.owners_path = owners_path
        self.owners = json_load(owners_path) if owners_path else {}
        self.warnings = []
        self.device = device
        self.p = PROFILES[device]
        # SpringBoard's image-name suffix for this panel, e.g. -667h-375w@2x on the 6s (375x667pt).
        self.sixs = "-%dh-%dw@2x" % (self.p["screen"][1], self.p["screen"][0])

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
        for name in self.p["caps"]:
            self.copy(src, f"{SB}/{name}")
        # N41AP.plist carries no screen size: iOS 6 takes it from the display (750x1334 on the 6s, 640x1136 on the SE).
        self.say(f"capabilities: {', '.join(self.p['caps'])} <- N69AP.plist")

    # 2
    def aliases(self):
        names = self.p["aliases"]
        for base in (MT, TUN):
            if not os.path.isdir(self.s(f"{base}/N69")):
                sys.exit(f"missing {base}/N69: run this on a staged Skeuse rootfs")
            for name in names:
                self.link(f"{base}/{name}", "N69")
            self.say(f"aliases: {base}/{', '.join(names)} -> N69")

    # 3
    def multitouch(self):
        mtprops = self.p["mtprops"]
        src = os.path.join(self.ios10, mtprops)
        if not os.path.isfile(src):
            sys.exit(f"missing {mtprops} in --ios10: is it the {self.p['name']}'s iOS 10.2.1?")
        d = plistlib.load(open(src, "rb"))
        n = 0
        for v in d.values():
            if isinstance(v, dict):
                v["DisablePowerForUILock"] = True
                n += 1
        if not n:
            sys.exit(f"{mtprops}: no touch controller entries")
        self.mkdirs(os.path.dirname(mtprops))
        if not self.dry:
            with open(self.s(mtprops), "wb") as f:
                plistlib.dump(d, f, fmt=plistlib.FMT_XML)
            os.chmod(self.s(mtprops), 0o644)
        self.own(mtprops, 0o644, stat.S_IFREG)
        self.say(f"multitouch: {os.path.basename(mtprops)} ({', '.join(sorted(k for k, v in d.items() if isinstance(v, dict)))}), "
                 "DisablePowerForUILock=true")

    # 4
    def wifi(self):
        src_root = os.path.join(self.ios10, WIFI)
        chips = sorted(x for x in os.listdir(src_root) if x.startswith("C-4350"))
        if not chips:
            sys.exit(f"no C-4350* Wi-Fi firmware in --ios10/{WIFI}: is it the {self.p['name']}'s iOS 10.2.1?")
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
        want = self.p["board"]
        want_name = want[:3].decode()
        changed = set()
        for rel, off, desc in BOARD_SITES:
            p = self.s(rel)
            if not os.path.isfile(p):
                self.warn(f"{desc}: {rel} missing, skipped")
                continue
            with open(p, "rb") as f:
                f.seek(off)
                cur = f.read(4)
            if cur == want:
                self.say(f"board name: {desc} already {want_name}")
                continue
            if cur != N69:
                self.warn(f"{desc}: unexpected bytes {cur.hex()} at 0x{off:x} in {rel} (want {N69.hex()}), skipped")
                continue
            if rel in (LOCATIOND, VIRTUAL_AUDIO) and not shutil.which("codesign"):
                self.warn(f"{desc}: no codesign here to re-sign {rel}, skipped")
                continue
            if not self.dry:
                if rel == VIRTUAL_AUDIO:
                    patch_virtual_audio(p, off, want)
                else:
                    with open(p, "r+b") as f:
                        f.seek(off)
                        f.write(want)
            changed.add(rel)
            self.say(f"board name: {desc} N69 -> {want_name} at 0x{off:x}")
        if LOCATIOND in changed and not self.dry:
            resign(self.s(LOCATIOND))
            self.say("board name: locationd re-signed ad hoc with its entitlements")

    # 6
    def fullscreen(self):
        """Install the full-screen Substrate tweak so apps use the whole panel instead of the 640x960
        letterbox. 6s-family only: the dylib picks the panel size from the board, so it is installed here and
        never on the SE. A stand-alone tweak, not a libSkeuSECompat module -- libSkeuSECompat's injection does
        not reach SpringBoard-launched apps (verified on-device); Substrate's com.apple.UIKit filter does. See
        tools/skeuse_fullscreen.c and docs/sep_live_boot_6s.md."""
        tools = os.path.dirname(os.path.abspath(__file__))
        src_dir = os.path.join(os.path.dirname(tools), "deploy", "fullscreen")
        dylib, plist = os.path.join(src_dir, FS_DYLIB), os.path.join(src_dir, FS_PLIST)
        builder = os.path.join(tools, "build_fullscreen.sh")
        sources = [builder, os.path.join(tools, "skeuse_fullscreen.c"), os.path.join(tools, "skeuse_respring.m"),
                   os.path.join(tools, "skeuse_weather_layout.m"), os.path.join(tools, "skeuse_lockbar_layout.m"),
                   os.path.join(tools, "skeuse_setup_layout.m"), os.path.join(tools, "skeuse_keyboard_layout.m"),
                   os.path.join(tools, "skeuse_wallpaper_heal.m")]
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
        self.say(f"full-screen: {FS_DYLIB} + {FS_PLIST} -> {DL} ({self.p['name']} only)")

    def torchfix(self):
        """Install the video-torch Substrate tweak (mediaserverd). Before Celestial sends the torch level to
        the camera stream it refreshes the live source's maximum torch level from OSThermalNotificationCurrentLevel();
        with the thermal notification state unavailable (-1) the cap stays 0.0 and the request is skipped, so the
        LED never lights while recording. The tweak answers 0 (normal) when the real call is unavailable. See
        tools/skeuse_torchfix.c."""
        tools = os.path.dirname(os.path.abspath(__file__))
        src_dir = os.path.join(os.path.dirname(tools), "deploy", "torchfix")
        dylib, plist = os.path.join(src_dir, TF_DYLIB), os.path.join(src_dir, TF_PLIST)
        builder = os.path.join(tools, "build_torchfix.sh")
        sources = [builder, os.path.join(tools, "skeuse_torchfix.c")]
        if (not os.path.isfile(dylib) or not os.path.isfile(plist) or
                any(os.path.isfile(p) and os.path.getmtime(p) > os.path.getmtime(dylib) for p in sources)):
            if self.dry or not shutil.which("xcrun") or not os.path.isfile(builder):
                self.warn("torch tweak not built (run tools/build_torchfix.sh on a Mac); skipped")
                return
            try:
                subprocess.run(["bash", builder], check=True, capture_output=True)
            except subprocess.CalledProcessError as e:
                self.warn("tools/build_torchfix.sh failed: " + (e.stderr or b"").decode(errors="replace")[-200:])
                return
            if not (os.path.isfile(dylib) and os.path.isfile(plist)):
                self.warn("torch tweak still missing after build; skipped")
                return
        self.mkdirs(DL)
        self.copy(dylib, f"{DL}/{TF_DYLIB}", 0o755)
        self.copy(plist, f"{DL}/{TF_PLIST}", 0o644)
        self.say(f"torch: {TF_DYLIB} + {TF_PLIST} -> {DL} ({self.p['name']} only)")

    def display_settings(self):
        path = self.s(SKEUSE_PANE)
        if not os.path.isfile(path):
            self.warn("Settings: Skeuse.plist missing, skipped display controls")
            return
        with open(path, "rb") as f:
            pane = plistlib.load(f)
        items = pane["items"]
        added = []
        if not any(item.get("key") == "fullscreen" for item in items):
            items[:0] = [
                {"cell": "PSGroupCell", "label": "Display",
                 "footerText": "Turn off for the original iOS 6 layout with black borders. "
                               "Quit and reopen apps to apply. Calculator and Notes keep their own layouts."},
                {"cell": "PSSwitchCell", "label": "Full-Screen Apps", "default": True,
                 "defaults": "com.skeuse.enhancements", "key": "fullscreen"},
                {"cell": "PSButtonCell", "label": "Respring", "action": "skeuseConfirmRespring:"},
            ]
            added.append("Full-Screen Apps")
        if not any(item.get("key") == "fullwidthkeyboard" for item in items):
            at = next((i + 1 for i, item in enumerate(items)
                       if item.get("action") == "skeuseConfirmRespring:"), 0)
            items[at:at] = [
                {"cell": "PSGroupCell", "label": "Keyboard",
                 "footerText": "Stretch the keyboard across the whole screen. Turn off for the standard "
                               "320-point keyboard, centred. Takes effect the next time a keyboard appears."},
                {"cell": "PSSwitchCell", "label": "Full-Width Keyboard", "default": True,
                 "defaults": "com.skeuse.enhancements", "key": "fullwidthkeyboard"},
            ]
            added.append("Full-Width Keyboard")
        if not added:
            return
        if not self.dry:
            with open(path, "wb") as f:
                plistlib.dump(pane, f, fmt=plistlib.FMT_BINARY)
        self.say("Settings: added " + ", ".join(added) + " to Skeuse")

    # 7
    def camera(self):
        """Install the camera plugin built from tools/ondevice/h6isp_mediacapture.c. The overlay's copy rotates the
        rear camera for the SE, so on the 6s family its preview is upside down and it lacks the 6s autofocus. Built
        here from source each time, so a stale tools/ondevice/out/ build is never installed."""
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
        self.say(f"camera: {CAMERA} built from tools/ondevice/h6isp_mediacapture.c (6s-family rear orientation + autofocus)")

    # 8
    def iris_artwork(self):
        """Resample the camera's closed-iris art (PhotoLibrary.framework) to the
        panel's 2x pixel size so the shutter animation covers the whole preview."""
        sw, sh = self.p["screen"]
        w, h = 2 * sw, 2 * sh
        src_rel = f"{PLF}/{IRIS_ART_TALL}"
        if not os.path.isfile(self.s(src_rel)):
            self.warn(f"iris: {src_rel} missing, skipped (shutter animation stays 320 pt wide)")
            return
        with open(self.s(src_rel), "rb") as f:
            png = f.read()
        if png[:8] != b"\x89PNG\r\n\x1a\n":
            self.warn(f"iris: {IRIS_ART_TALL} is not a PNG, skipped")
            return
        if struct.unpack(">II", png[16:24]) == (w, h):
            self.say(f"iris: {IRIS_ART} already {w}x{h}")
            return
        if hashlib.sha256(png).hexdigest() != IRIS_ART_TALL_SHA256:
            self.warn(f"iris: unrecognised {IRIS_ART_TALL}, keeping stock art")
            return
        self.say(f"iris: {IRIS_ART} {w}x{h} from {IRIS_ART_TALL}")
        if self.dry:
            return
        with tempfile.TemporaryDirectory() as td:
            src, out = os.path.join(td, "src.png"), os.path.join(td, "out.png")
            with open(src, "wb") as f:
                f.write(png)
            subprocess.run(["sips", "-z", str(h), str(w), src, "--out", out], check=True, capture_output=True)
            with open(out, "rb") as f:
                data = f.read()
        for name in (IRIS_ART, IRIS_ART_TALL):
            rel = f"{PLF}/{name}"
            if not os.path.isfile(self.s(rel)):
                continue
            fd, tmp = tempfile.mkstemp(dir=self.s(PLF))
            with os.fdopen(fd, "wb") as f:
                f.write(data)
            os.chmod(tmp, 0o644)
            os.replace(tmp, self.s(rel))
            self.own(rel, 0o644, stat.S_IFREG)

    # 9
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
        first, other = self.p["bt_ids"]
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
        b0, b1 = self.p["aliases"]
        self.say(f"bluetooth: {', '.join(n for n, _ in blobs)}; scripts for {b0}AP ({first[:8]}) and {b1}AP ({other[:8]})")

    @staticmethod
    def enlarge_linen(data, tmp, width, height):
        """Decode the CgBI PNG from expand_linen and write it as a normal RGBA
        PNG at width x height (sips resample, as the 6s Plus texture was made)."""
        src = tmp + ".cgbi.png"
        out = tmp + ".big.png"
        with open(src, "wb") as f:
            f.write(data)
        subprocess.run(["sips", "-s", "format", "png", src, "--out", out], check=True, capture_output=True)
        subprocess.run(["sips", "-z", str(height), str(width), out, "--out", src], check=True, capture_output=True)
        with open(src, "rb") as f:
            return f.read()

    # 9
    def linen(self, name, tall):
        expected, size = LINEN[name]
        sw, sh = 2 * self.p["screen"][0], 2 * self.p["screen"][1]
        width, height = size(sw, sh)
        scale = self.p.get("scale", 2)
        enlarge = name in LINEN_PANEL_PIXELS and scale > 2
        with open(self.s(f"{SB}/{name}"), "rb") as f:
            png = f.read()
        if hashlib.sha256(png).hexdigest() != expected:
            self.warn(f"unrecognised {name}, keeping stock dimensions")
            return False

        final = (width * scale // 2, height * scale // 2) if enlarge else (width, height)
        self.say(f"linen: {tall} {final[0]}x{final[1]}")
        if self.dry:
            return True
        # Replace the old alias atomically. Opening it for writing would overwrite
        # the iPhone 5 resource it points to.
        rel = f"{SB}/{tall}"
        with tempfile.TemporaryDirectory(dir=self.s(SB)) as td:
            tmp = os.path.join(td, tall)
            data = expand_linen(png, width, height)
            if enlarge:
                data = self.enlarge_linen(data, tmp, *final)
            with open(tmp, "wb") as f:
                f.write(data)
            os.chmod(tmp, 0o644)
            os.replace(tmp, self.s(rel))
        self.own(rel, 0o644, stat.S_IFREG)

        plain = tall.replace("~iphone", "")
        if plain != tall:
            alias = f"{SB}/{plain}"
            if os.path.islink(self.s(alias)) and os.readlink(self.s(alias)) == name:
                os.unlink(self.s(alias))
            self.link(alias, tall)
        return True

    def tall_artwork(self):
        links = 0
        for name in sorted(os.listdir(self.s(SB))):
            if TALL not in name or not name.endswith(".png"):
                continue
            tall = name.replace(TALL, self.sixs)
            if name in LINEN and self.linen(name, tall):
                continue
            for alias in dict.fromkeys((tall, tall.replace("~iphone", ""))):
                if not os.path.lexists(self.s(f"{SB}/{alias}")):
                    self.link(f"{SB}/{alias}", name)
                    links += 1
        self.say(f"4\" artwork: {links} SpringBoard {self.sixs} links")
        # SpringBoardUI's default wallpaper path is
        # /Library/Wallpaper/iPhone/<SBModifiedFullscreenImageNameForName("default")>.png, i.e.
        # default-640h-360w.png on the 6s Plus (-667h-375w.png on the 6s). The base only has
        # default-568h@2x.png, so a fresh install had no wallpaper cache and stayed black until
        # one was picked in Settings.
        wdir = "Library/Wallpaper/iPhone"
        wdef = f"{wdir}/default{self.sixs.replace('@2x', '')}.png"
        if os.path.isfile(self.s(f"{wdir}/default-568h@2x.png")) and not os.path.lexists(self.s(wdef)):
            self.link(wdef, "default-568h@2x.png")
            self.say(f"wallpaper: {wdef} -> default-568h@2x.png")
        src = f"{COMPASS}/Background-568h@2x.png"
        if os.path.isfile(self.s(src)) and not os.path.lexists(self.s(f"{COMPASS}/Background@2x.png")):
            self.link(f"{COMPASS}/Background@2x.png", "Background-568h@2x.png")
            self.say("4\" artwork: Compass Background@2x.png")

    # 10
    def fairplay(self):
        """prepare_se_rootfs.sh step 3b2 for this model. atc (iTunes sync) asks com.apple.fairplayd for its Grappa
        device info. With no fairplayd the first request fails and leaves a FairPlay rwlock held, so atc sends no
        Capabilities, answers RequestingSync with SyncFailed (4), and hangs on the next connection."""
        machine = self.p["caps"][-1][:-len(".plist")]   # iPhone8,1 / iPhone8,2
        p = self.s(FAIRPLAYD)
        if not os.path.isfile(p):
            self.warn(f"{FAIRPLAYD} missing; iTunes sync will not work")
            return
        with open(p, "rb") as f:
            d = plistlib.load(f)
        machines = d.setdefault("LimitLoadToHardware", {}).setdefault("machine", [])
        if machine not in machines:
            machines.append(machine)
            if not self.dry:
                with open(p, "wb") as f:
                    plistlib.dump(d, f, fmt=plistlib.FMT_BINARY)
        self.own(FAIRPLAYD, 0o644, stat.S_IFREG)
        self.say(f"fairplay: fairplayd.N41 allowed on {machine}")

    # 11
    def touch_wake(self):
        """prepare_se_rootfs.sh step 3j1: the touch controller is not power-cycled across display sleep, so
        MultitouchHID waits for "device bootloaded" forever and touch is dead after a wake. Plugging in USB wakes
        the screen too. Tested on the 6s only."""
        if self.device != "6s":
            return
        builder = os.path.join(os.path.dirname(os.path.abspath(__file__)), "build_mtwatch.sh")
        if self.dry or not shutil.which("xcrun") or not shutil.which("codesign") or not os.path.isfile(builder):
            self.warn("skeuse_mtwatch not built (needs a Mac with Xcode tools); touch may be dead after a wake")
            return
        with tempfile.TemporaryDirectory() as td:
            out = os.path.join(td, "skeuse_mtwatch")
            r = subprocess.run(["bash", builder, out], capture_output=True)
            if r.returncode != 0 or not os.path.isfile(out):
                self.warn("tools/build_mtwatch.sh failed: " + (r.stderr or b"").decode(errors="replace")[-200:])
                return
            self.mkdirs(os.path.dirname(MTWATCH))
            self.copy(out, MTWATCH, 0o755)
        log = "/var/log/skeuse_mtwatch.log"
        with open(self.s(MTWATCH_PLIST), "wb") as f:
            plistlib.dump({"Label": "com.skeuse.mtwatch", "ProgramArguments": ["/" + MTWATCH],
                           "EnvironmentVariables": {"DYLD_INSERT_LIBRARIES": ""}, "RunAtLoad": True,
                           "KeepAlive": True, "ThrottleInterval": 30, "StandardOutPath": log,
                           "StandardErrorPath": log}, f)
        os.chmod(self.s(MTWATCH_PLIST), 0o644)
        self.own(MTWATCH_PLIST, 0o644, stat.S_IFREG)
        self.say("touch: skeuse_mtwatch installed")

    # 12
    def headphones(self):
        """Right headphone channel. In AppleCS42L71Audio, whenever a mute changes, an unmuted output 5 writes its own
        volume to the mixer register the right headphone channel uses. iOS 6 takes mute/outp/5 for the dock connector's
        line out: Device_Codec_Aspen::SetPropertyData passes it to the accessory code and never to the codec, so it
        stays unmuted at -62 dB. VirtualAudio.r10 stubs out InitializeANC, which runs once per codec; replace its
        body with AudioObjectSetPropertyData(GetObjectID(), {'mute', 'outp', 5}, 0, NULL, 4, &one)."""
        p = self.s(VIRTUAL_AUDIO)
        if not os.path.isfile(p):
            self.warn(f"{VIRTUAL_AUDIO} missing, headphone fix skipped")
            return
        with open(p, "rb") as f:
            f.seek(ANC_OFF)
            cur = f.read(ANC_LEN)
        if cur == ANC_NEW:
            self.say("headphones: already patched")
            return
        if hashlib.sha256(cur).hexdigest() != ANC_OLD_SHA256:
            self.warn(f"headphones: unexpected code at 0x{ANC_OFF:x} in {VIRTUAL_AUDIO}, skipped")
            return
        if not shutil.which("codesign"):
            self.warn(f"headphones: no codesign here to re-sign {VIRTUAL_AUDIO}, skipped")
            return
        if not self.dry:
            patch_virtual_audio(p, ANC_OFF, ANC_NEW)
        self.say("headphones: codec output 5 muted, right channel on")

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

    # 13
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

    # 14
    def taptic_vibe(self):
        """Build and install libSkeuSE6sVibe.dylib (Taptic Engine vibration bridge in mediaserverd)."""
        tools = os.path.dirname(os.path.abspath(__file__))
        builder = os.path.join(tools, "build_6s_vibe.sh")
        if self.dry or not shutil.which("xcrun") or not shutil.which("codesign") or not os.path.isfile(builder):
            self.warn("Taptic Engine vibration not built (needs a Mac with Xcode tools); skipped")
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

    def run(self):
        self.capabilities()
        self.aliases()
        self.multitouch()
        self.wifi()
        self.board_names()
        self.fullscreen()
        self.torchfix()
        self.camera()
        self.iris_artwork()
        self.bluetooth()
        self.tall_artwork()
        self.fairplay()
        self.touch_wake()
        self.headphones()
        self.touchid()
        self.taptic_vibe()
        if self.owners_path and not self.dry:
            tmp = self.owners_path + ".tmp"
            with open(tmp, "w") as f:
                import json
                json.dump(self.owners, f)
            os.replace(tmp, self.owners_path)
        print(f"{self.p['name']} rootfs step done{' (dry run)' if self.dry else ''}, {len(self.warnings)} warning(s)",
              flush=True)


def json_load(p):
    import json
    with open(p) as f:
        return json.load(f)


def patch_virtual_audio(path, off, data):
    """Write data at off and re-sign. A copy is signed first so a failed attempt leaves the original intact."""
    with tempfile.TemporaryDirectory() as td:
        tmp = os.path.join(td, "VirtualAudio")
        shutil.copyfile(path, tmp)
        with open(tmp, "r+b") as f:
            f.seek(off)
            f.write(data)
        subprocess.run(["codesign", "-f", "-s", "-", "--digest-algorithm=sha1,sha256",
                        "--preserve-metadata=identifier", tmp], check=True)
        shutil.copyfile(tmp, path)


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


def main(device=DEFAULT_DEVICE):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stage", required=True, help="staged iOS 6.1.4 + Skeuse rootfs")
    ap.add_argument("--ios10", required=True, help="the phone's own iOS 10.2.1 system, mounted or extracted")
    ap.add_argument("--owners", help="owners.json from overlay.py apply; added files are recorded in it")
    ap.add_argument("--device", choices=sorted(PROFILES), default=device,
                    help="which board: 6s (N71AP/N71mAP) or 6splus (N66AP/N66mAP); default %(default)s")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()
    for d in (a.stage, a.ios10):
        if not os.path.isdir(os.path.join(d, "System")):
            sys.exit(f"{d}: not a root filesystem")
    Port(a.stage, a.ios10, a.owners, a.dry_run, a.device).run()


if __name__ == "__main__":
    main()
