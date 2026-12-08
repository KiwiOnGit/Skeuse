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

"""Derive kpf modules for `turdusra1n -K` from the user's own turdusra1n (nothing from it is stored in the repo).

  tools/make_kpf_variants.py [path/to/turdusra1n] [outdir=work/tm_mods]
    kpf_noop.bin    the `kpf-tethered` command handler returns at once: no kernel patches (for kernels that are
                    already patched; the stock module panics on any missing patch).
The module is a Mach-O kext whose __TEXT_EXEC file offsets equal their vm addresses; the handler is the 3rd
argument of the command_register("kpf-tethered", ...) call in module_entry.
"""
import hashlib, os, re, subprocess, sys

SHA384 = "168cb0e99d8684abe7a30e05a9fc9e27096e622fd0238f07f592fd86e21e147c6af997596eeea2a0d41bfb6b67bfdb80"  # kpf_tethered.bin.raw
BIN = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/Downloads/turdus_m3rula_v1.3_1fc7203b_macosx/bin/turdusra1n")
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "work/tm_mods")
KPF_TETHERED_CMD = 0x7134
RET = bytes.fromhex("c0035fd6")

d = open(BIN, "rb").read()
mod = None
for m in re.finditer(re.escape(b"\x28\xb5\x2f\xfd"), d):
    r = subprocess.run(["zstd", "-dc"], input=d[m.start():m.start() + 40000], capture_output=True)
    if r.stdout and hashlib.sha384(r.stdout).hexdigest() == SHA384:
        mod = r.stdout
        break
if mod is None:
    sys.exit("kpf_tethered module not found (different turdusra1n build?)")
os.makedirs(OUT, exist_ok=True)

a = bytearray(mod)
assert a[KPF_TETHERED_CMD:KPF_TETHERED_CMD + 4] == bytes.fromhex("ff4304d1"), "kpf-tethered handler prologue differs"
a[KPF_TETHERED_CMD:KPF_TETHERED_CMD + 4] = RET
open(f"{OUT}/kpf_noop.bin", "wb").write(a)

print("wrote kpf_noop.bin (4 bytes @0x7134) in", OUT)
