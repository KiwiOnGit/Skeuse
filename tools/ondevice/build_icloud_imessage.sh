#!/bin/bash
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

# Cross-compiles tools/ondevice/icloud_imessage_diag.c for armv7s-apple-ios6.0
# with -Wall -Wextra -Werror, ad-hoc signs it, and verifies all imports against
# work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
OUT_DIR="$ROOT_DIR/deploy/icloud_imessage/usr/local/bin"
OUT_BIN="$OUT_DIR/icloud_imessage_diag"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

mkdir -p "$OUT_DIR"

xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector \
  -Wall -Wextra -Werror -Wno-incompatible-sysroot \
  -c "$SCRIPT_DIR/icloud_imessage_diag.c" -o "$TMP_DIR/icloud_imessage_diag.o"

test -f "$TMP_DIR/icloud_imessage_diag.o"

xcrun ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main \
  -o "$OUT_BIN" "$TMP_DIR/icloud_imessage_diag.o" \
  "$SCRIPT_DIR/icloud_imessage_libSystem.tbd" \
  "$SCRIPT_DIR/icloud_imessage_CoreFoundation.tbd" \
  "$SCRIPT_DIR/icloud_imessage_Security.tbd"

codesign -f -s - "$OUT_BIN"

echo "Built: $OUT_BIN"
file "$OUT_BIN"
otool -L "$OUT_BIN"

DSC="$ROOT_DIR/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"
if [ -f "$DSC" ]; then
  echo "Verifying all undefined imports against dyld_shared_cache_armv7s..."
  python3 - "$OUT_BIN" "$DSC" <<'PY'
import struct, subprocess, sys

bin_path, dsc_path = sys.argv[1], sys.argv[2]
nm_out = subprocess.check_output(["nm", "-u", bin_path], text=True)
imports = [line.strip() for line in nm_out.splitlines() if line.strip()]

with open(dsc_path, "rb") as f:
    hdr = f.read(0x100)
    m_off, m_cnt, i_off, i_cnt = struct.unpack_from("<IIII", hdr, 0x10)
    f.seek(m_off)
    mappings = [struct.unpack("<QQQII", f.read(32)) for _ in range(m_cnt)]
    def va2fo(va):
        for addr, size, foff, mp, ip in mappings:
            if addr <= va < addr + size:
                return foff + (va - addr)
        return None
    f.seek(i_off)
    images = {}
    for _ in range(i_cnt):
        addr, mod, ino, poff, pad = struct.unpack("<QQQII", f.read(32))
        pos = f.tell()
        f.seek(poff)
        path = f.read(256).split(b"\x00", 1)[0].decode("utf-8", "replace")
        f.seek(pos)
        images[path] = addr

    def get_exports(path):
        va = images[path]
        fo = va2fo(va)
        f.seek(fo)
        magic, cputype, cpusub, ft, ncmds, sizeofcmds, flags = struct.unpack("<7I", f.read(28))
        syms = set()
        symtab = None
        for _ in range(ncmds):
            cpos = f.tell()
            cmd, cmdsize = struct.unpack("<II", f.read(8))
            if cmd == 0x2:
                symtab = struct.unpack("<4I", f.read(16))
            f.seek(cpos + cmdsize)
        if symtab:
            symoff, nsyms, stroff, strsize = symtab
            f.seek(stroff)
            strtab = f.read(strsize)
            f.seek(symoff)
            raw = f.read(nsyms * 12)
            for i in range(nsyms):
                n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from("<IBBHI", raw, i * 12)
                if (n_type & 0x01) and (n_type & 0x0e) != 0:
                    end = strtab.find(b"\x00", n_strx)
                    if end > n_strx:
                        syms.add(strtab[n_strx:end].decode("utf-8", "replace"))
        return syms

    exported = set()
    for p in images:
        if p in (
            "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation",
            "/System/Library/Frameworks/Security.framework/Security",
            "/usr/lib/libSystem.B.dylib",
        ) or p.startswith("/usr/lib/system/"):
            exported |= get_exports(p)

missing = [s for s in imports if s not in exported]
print(f"Checked {len(imports)} undefined symbols against dyld_shared_cache_armv7s: {len(missing)} missing.")
if missing:
    for s in missing:
        print(f"  MISSING: {s}")
    sys.exit(1)
PY
fi
