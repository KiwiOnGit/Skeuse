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

# Cross-compiles tools/ondevice/jailbreak_compat_segalign.c for:
# 1. arm64-apple-ios10.0 (LC_LOAD_DYLINKER -> /usr/lib/dyld64) -> deploy/jailbreak_compat/usr/local/bin/jailbreak_compat_segalign
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
SRC="$SCRIPT_DIR/jailbreak_compat_segalign.c"
OUT_BIN_DIR="$ROOT_DIR/deploy/jailbreak_compat/usr/local/bin"
WORK_DIR="$ROOT_DIR/work/team/r21b_jailbreak_compat"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

mkdir -p "$OUT_BIN_DIR" "$WORK_DIR"

# Helper to generate a minimal TBD v4 stub from nm -u output
gen_tbd() {
  local obj="$1" target="$2" out_tbd="$3"
  nm -u "$obj" | sed 's/^ *//' | sort -u > "$TMP_DIR/undef.txt"
  python3 - "$TMP_DIR/undef.txt" "$target" "$out_tbd" <<'PY'
import sys
undef_path, target, out_tbd = sys.argv[1], sys.argv[2], sys.argv[3]
syms = [l.strip() for l in open(undef_path) if l.strip()]
if "dyld_stub_binder" not in syms:
    syms.append("dyld_stub_binder")
with open(out_tbd, "w") as f:
    f.write(f"--- !tapi-tbd\ntbd-version: 4\ntargets: [ {target} ]\n"
            f"install-name: /usr/lib/libSystem.B.dylib\n"
            f"exports:\n  - targets: [ {target} ]\n    symbols: [ {', '.join(syms)} ]\n...\n")
PY
}

echo "=== [1/4] Building arm64-apple-ios10.0 (dyld64) ==="
xcrun clang -target arm64-apple-ios10.0 -O2 -fno-stack-protector \
  -Wall -Wextra -Werror -Wno-incompatible-sysroot \
  -c "$SRC" -o "$TMP_DIR/segalign64.o"
gen_tbd "$TMP_DIR/segalign64.o" "arm64-ios" "$TMP_DIR/libSystem64.tbd"
xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main \
  -o "$OUT_BIN_DIR/jailbreak_compat_segalign" \
  "$TMP_DIR/segalign64.o" "$TMP_DIR/libSystem64.tbd"

# Patch LC_LOAD_DYLINKER -> /usr/lib/dyld64
python3 - "$OUT_BIN_DIR/jailbreak_compat_segalign" <<'PY'
import struct, sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
ncmds = struct.unpack_from("<I", b, 16)[0]
off = 32
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0xe:
        no = struct.unpack_from("<I", b, off + 8)[0]
        new = b"/usr/lib/dyld64\0"
        assert b[off + no:off + no + 14] == b"/usr/lib/dyld\0", "unexpected dylinker"
        b[off + no:off + sz] = new.ljust(sz - no, b"\0")
        break
    off += sz
else:
    sys.exit("no LC_LOAD_DYLINKER found")
open(p, "wb").write(b)
PY
codesign -f -s - "$OUT_BIN_DIR/jailbreak_compat_segalign"

echo "=== [2/4] Building armv7s-apple-ios6.0 (native dyld) ==="
xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector \
  -Wall -Wextra -Werror -Wno-incompatible-sysroot \
  -c "$SRC" -o "$TMP_DIR/segalign32.o"
gen_tbd "$TMP_DIR/segalign32.o" "armv7s-ios" "$TMP_DIR/libSystem32.tbd"
xcrun ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main \
  -o "$OUT_BIN_DIR/jailbreak_compat_segalign32" \
  "$TMP_DIR/segalign32.o" "$TMP_DIR/libSystem32.tbd"
codesign -f -s - "$OUT_BIN_DIR/jailbreak_compat_segalign32"

echo "=== [3/4] Building host macOS ASan+UBSan binary ==="
xcrun clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror \
  "$SRC" -o "$WORK_DIR/jailbreak_compat_segalign_host_asan"

echo "=== [4/4] Verifying undefined imports against real iOS 10.2.1 arm64 & iOS 6.1.4 armv7s DSCs ==="
DSC64="$ROOT_DIR/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
DSC32="$ROOT_DIR/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"

python3 - "$OUT_BIN_DIR/jailbreak_compat_segalign" "$DSC64" "$OUT_BIN_DIR/jailbreak_compat_segalign32" "$DSC32" <<'PY'
import struct, subprocess, sys

def verify_against_dsc(bin_path, dsc_path, is64):
    nm_out = subprocess.check_output(["nm", "-u", bin_path], text=True)
    imports = [l.strip() for l in nm_out.splitlines() if l.strip()]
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
            pos = f.tell(); f.seek(poff)
            path = f.read(256).split(b"\x00", 1)[0].decode("utf-8", "replace")
            f.seek(pos)
            images[path] = addr

        def read_uleb(buf, off):
            res = 0; shift = 0
            while off < len(buf):
                b = buf[off]; off += 1
                res |= (b & 0x7f) << shift
                if not (b & 0x80): break
                shift += 7
            return res, off

        def parse_export_trie(buf):
            syms = set()
            if not buf: return syms
            stack = [(0, "")]
            while stack:
                off, prefix = stack.pop()
                if off >= len(buf): continue
                term_sz, p = read_uleb(buf, off)
                if term_sz != 0:
                    syms.add(prefix)
                    p += term_sz
                if p >= len(buf): continue
                nchild = buf[p]; p += 1
                for _ in range(nchild):
                    end = buf.find(b"\x00", p)
                    if end < 0: break
                    edge = buf[p:end].decode("utf-8", "replace")
                    child_off, p = read_uleb(buf, end + 1)
                    stack.append((child_off, prefix + edge))
            return syms

        def get_exports(path):
            fo = va2fo(images[path])
            f.seek(fo)
            if is64:
                magic, ct, cs, ft, ncmds, sc, fl, _ = struct.unpack("<8I", f.read(32))
            else:
                magic, ct, cs, ft, ncmds, sc, fl = struct.unpack("<7I", f.read(28))
            syms = set(); symtab = None; export_info = None
            for _ in range(ncmds):
                cpos = f.tell()
                cmd, cmdsize = struct.unpack("<II", f.read(8))
                if cmd == 0x2:
                    symtab = struct.unpack("<4I", f.read(16))
                elif cmd in (0x22, 0x80000022):
                    # rebase_off, rebase_sz, bind_off, bind_sz, weak_off, weak_sz, lazy_off, lazy_sz, export_off, export_sz
                    vals = struct.unpack("<10I", f.read(40))
                    if vals[8] and vals[9]:
                        export_info = (vals[8], vals[9])
                f.seek(cpos + cmdsize)
            if symtab:
                symoff, nsyms, stroff, strsize = symtab
                f.seek(stroff); strtab = f.read(strsize)
                f.seek(symoff)
                entsz = 16 if is64 else 12
                raw = f.read(nsyms * entsz)
                fmt = "<IBBHQ" if is64 else "<IBBHI"
                for i in range(nsyms):
                    n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from(fmt, raw, i * entsz)
                    if (n_type & 0x01) and (n_type & 0x0e) != 0:
                        end = strtab.find(b"\x00", n_strx)
                        if end > n_strx:
                            syms.add(strtab[n_strx:end].decode("utf-8", "replace"))
            if export_info:
                eoff, esz = export_info
                f.seek(eoff)
                syms |= parse_export_trie(f.read(esz))
            return syms

        exported = set()
        for p in images:
            if p == "/usr/lib/libSystem.B.dylib" or p.startswith("/usr/lib/system/"):
                exported |= get_exports(p)

    missing = [s for s in imports if s not in exported]
    arch = "arm64 (iOS 10.2.1 DSC)" if is64 else "armv7s (iOS 6.1.4 DSC)"
    print(f"  [{arch}] {len(imports)} imports checked: {len(missing)} missing")
    if missing:
        for s in missing:
            print(f"    MISSING: {s}")
        sys.exit(1)

verify_against_dsc(sys.argv[1], sys.argv[2], True)
verify_against_dsc(sys.argv[3], sys.argv[4], False)
PY

echo "=== Build Summary ==="
file "$OUT_BIN_DIR/jailbreak_compat_segalign" "$OUT_BIN_DIR/jailbreak_compat_segalign32"
otool -l "$OUT_BIN_DIR/jailbreak_compat_segalign" | grep -A 2 LC_LOAD_DYLINKER
otool -L "$OUT_BIN_DIR/jailbreak_compat_segalign" "$OUT_BIN_DIR/jailbreak_compat_segalign32"
