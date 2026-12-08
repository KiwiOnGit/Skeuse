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

"""Idempotent, verified N69 board-ID patches for iOS 6.1.4 (10B350) locationd,
CoreLocation, and CoreMotion (in dyld_shared_cache_armv7s).

Maps N69AP / N69uAP to kHardwareN41 (0x14) by repurposing the unused N43 (0x16)
slot in CLPlatformInfo::getSystemHardware() across all three copies.

Usage:
  patch_locationd_n69.py [--dry-run] <rootfs>
"""
import os
import shutil
import subprocess
import sys
import tempfile

DRY_RUN = "--dry-run" in sys.argv
args = [a for a in sys.argv[1:] if not a.startswith("--")]
if len(args) != 1:
    sys.exit(f"usage: {sys.argv[0]} [--dry-run] <rootfs>")
root = args[0]

PATCHES = {
    "usr/libexec/locationd": {
        "resign": True,
        "sites": [
            (0x0038A07D, "4e343300", "4e363900", "locationd CLPlatformInfo N43 -> N69"),
            (0x000FABC8, "1620", "1420", "locationd getSystemHardware() 0x16 -> 0x14 (kHardwareN41)"),
        ],
    },
    "System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s": {
        "resign": False,
        "sites": [
            (0x0165CC5E, "4e343300", "4e363900", "CoreLocation CLPlatformInfo N43 -> N69"),
            (0x0162C140, "1620", "1420", "CoreLocation getSystemHardware() 0x16 -> 0x14 (kHardwareN41)"),
            (0x017770E1, "4e343300", "4e363900", "CoreMotion CLPlatformInfo N43 -> N69"),
            (0x01715778, "1620", "1420", "CoreMotion getSystemHardware() 0x16 -> 0x14 (kHardwareN41)"),
        ],
    },
}


def patch_file(rel: str, cfg: dict) -> None:
    path = os.path.join(root, rel)
    if not os.path.exists(path):
        sys.exit(f"missing target: {path}")

    mode = "rb" if DRY_RUN else "r+b"
    changed = False
    with open(path, mode) as f:
        for off, old_hex, new_hex, desc in cfg["sites"]:
            old = bytes.fromhex(old_hex)
            new = bytes.fromhex(new_hex)
            f.seek(off)
            cur = f.read(len(old))
            if cur == old:
                if DRY_RUN:
                    print(f"[dry-run] {rel}: WOULD apply {desc} @ 0x{off:x} ({old_hex} -> {new_hex})")
                else:
                    f.seek(off)
                    f.write(new)
                    changed = True
                    print(f"{rel}: applied {desc} @ 0x{off:x}")
            elif cur == new:
                print(f"{rel}: {desc} already applied @ 0x{off:x}")
            else:
                sys.exit(f"{rel}: unexpected bytes for {desc} @ 0x{off:x}: got {cur.hex()}, expected {old_hex}")

    if changed and cfg["resign"]:
        st = os.stat(path)
        with tempfile.TemporaryDirectory() as td:
            ent_plist = os.path.join(td, "entitlements.plist")
            ent_proc = subprocess.run(
                ["codesign", "-d", "--entitlements", ":-", path],
                check=True,
                capture_output=True,
            )
            with open(ent_plist, "wb") as ef:
                ef.write(ent_proc.stdout)
            tmp_bin = os.path.join(td, os.path.basename(path))
            shutil.copyfile(path, tmp_bin)
            cmd = [
                "codesign", "-f", "-s", "-",
                "--identifier", "com.apple." + os.path.basename(path),
                "--entitlements", ent_plist,
                tmp_bin,
            ]
            subprocess.run(cmd, check=True, capture_output=True)
            shutil.copyfile(tmp_bin, path)
        os.chmod(path, st.st_mode)
        print(f"{rel}: re-signed ad-hoc with preserved entitlements")


for rel_path, spec in PATCHES.items():
    patch_file(rel_path, spec)
