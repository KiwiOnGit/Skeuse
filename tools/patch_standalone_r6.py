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

"""Round 6 patches to standalone iOS 6 Mach-Os in a rootfs tree (idempotent, verified).
usage: patch_standalone_r6.py <rootfs>
Each patched binary is re-signed ad-hoc afterwards (same style as the on-device tools that run)."""
import sys, os, shutil, subprocess, tempfile
root = [a for a in sys.argv[1:] if not a.startswith("--")][0]
# The VirtualAudio patch below is OPT-IN (Dec 6 device test of the first two sites): with the N69 board ID mediaserverd
# builds the iPhone 5 "Codec" routing, ActivateRoute fails ("mute/outp/2 is not supported", 'nort'),
# mediaserverd stops answering, and SpringBoard/assistantd time out (~25 s freeze) and take
# SpringBoard down with them -> respring loop. Kept for reference; enable with --audio.
AUDIO = "--audio" in sys.argv
PATCHES = {} if not AUDIO else {
    # VirtualAudio (mediaserverd HAL plug-in). verified audio scout, verified (Dec 6).
    "Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio": [
        # PlatformExpert::GetProductID prefix table: "N42" -> "N69" (CFStringHasPrefix, so N69 and
        # N69u both become 'pn42', which every caller treats like 'pn41' = iPhone 5: N41 routing DB,
        # routing handlers, transducer DB, ProductIsAPhone). Only one xref to the cstring.
        (0x20d3d9, "4e343200", "4e363900", "GetProductID N42 -> N69"),
        # Device_Codec_Aspen InitializeANC (0x8256c, sole caller 0x816a2, result unused): it writes the
        # CS42L65 60-byte 'canc' ANC biquads, which the SE's AppleCS42L71Audio rejects with 'what';
        # the exception kills creation of the "Codec" PhysicalDevice (no volume control at all).
        (0x8256c, "90b5", "7047", "InitializeANC -> bx lr"),
        # Round 7: Device_Codec_Aspen::SetPropertyData (0x16cb0) threw 'who?' ("HAL Precondition
        # failure: Property [mute/outp/2] is not supported", line 582) when the N41 routing handler
        (0x16d12, "96e80700", "00f04fbd", "Codec SetPropertyData: unsupported property -> return"),
        # Scout #16: RoutingHandler_Base_N41::MuteAllOutputs reads Codec 'vold'/outp/0
        # (CS42L65 master volume) without HasProperty; the CS42L71 has no such control. Take the
        # function's own "volume is 0" path (beq at 0x17e9f6 -> 0x17ea14) instead of calling it.
        (0x17e9e8, "a847", "14e0", "MuteAllOutputs: skip Codec 'vold' get"),
    ],
}
# securityd built-in anchor table: 183 entries of
# {u32 DER length, u32 DER VA, u32 next-same-subject} at VA 0x4b04c (file offset = VA - 0x1000). Both users
_ANCHOR_TABLE_FO = 0x4a04c
_DISTRUST = [(45, 1019, "CNNIC EV Certificates Root"), (46, 857, "CNNIC ROOT"),
             (139, 1997, "StartCom CA (1)"), (140, 1931, "StartCom CA (2)")]
PATCHES["usr/libexec/securityd"] = [
    (_ANCHOR_TABLE_FO + 12 * i, n.to_bytes(4, "little").hex(), "00000000", f"distrust root #{i} {d}")
    for i, n, d in _DISTRUST]
# iOS 6.1.4 launchd's mask getter sets LOG_DEBUG, then restores the mask
# returned by runtime_setlogmask. The stock setter returns the new mask, so
# reading it leaves debug logging enabled and each drain generates more logs.
# Return the saved mask in r0. Use movw's zero extension to make room for the
# load and move, and adjust the literal delta for the earlier PC-relative add.
PATCHES["sbin/launchd"] = [
    (0x16c78, "48f6e061c0f2000179440860704700bf", "48f6e46179440a6808601046704700bf",
     "runtime_setlogmask: return the previous log mask"),
]
PRESERVE = {"usr/libexec/securityd", "sbin/launchd"}  # keep stock identifiers and entitlements

for rel, sites in PATCHES.items():
    p = os.path.join(root, rel)
    data = bytearray(open(p, "rb").read())
    changed = False
    for off, old, new, desc in sites:
        old, new = bytes.fromhex(old), bytes.fromhex(new)
        cur = bytes(data[off:off + len(old)])
        if cur == old:
            data[off:off + len(old)] = new; changed = True; print(f"{rel}: applied {desc}")
        elif cur == new:
            print(f"{rel}: {desc} already applied")
        else:
            sys.exit(f"{rel}: unexpected bytes for {desc} at 0x{off:x}: {cur.hex()}")
    if changed:
        st = os.stat(p)
        with tempfile.TemporaryDirectory() as td:
            t = os.path.join(td, os.path.basename(p))
            open(t, "wb").write(data)
            if rel in PRESERVE:   # keep the stock identifier and entitlements; only the code hash changes
                cmd = ["codesign", "-f", "-s", "-", "--preserve-metadata=identifier,entitlements"]
            else:
                cmd = ["codesign", "-f", "-s", "-", "--identifier", "com.apple.skeuse." + os.path.basename(p)]
            subprocess.run(cmd + [t], check=True, capture_output=True)
            shutil.copyfile(t, p)
        os.chmod(p, st.st_mode)
        print(f"{rel}: re-signed ad-hoc")
