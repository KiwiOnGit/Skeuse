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

# build_cellular.sh — Cross-compile cellular_bbd2 (Stage 2 skeuse_bbd) for arm64-apple-ios10.0
# using generated stub .tbd files (no iOS SDK required), patch LC_LOAD_DYLINKER -> /usr/lib/dyld64,
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
DSC_PATH="$REPO_ROOT/work/mnt_ios10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"

cd "$SCRIPT_DIR"
mkdir -p out
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

SRCS=(cellular_qmi.c cellular_state.c cellular_bbd2.c)
OBJS=()

echo "[1/5] Compiling arm64-apple-ios10.0 objects..."
for src in "${SRCS[@]}"; do
    obj="$T/${src%.c}.o"
    xcrun clang -target arm64-apple-ios10.0 -O1 -fno-stack-protector -Wall -Wextra \
        -c "$src" -o "$obj" 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
    OBJS+=("$obj")
done

echo "[2/5] Generating stub .tbd from undefined symbols..."
nm -u "${OBJS[@]}" | sed 's/^ *//' | grep -v '^$' | grep -v ':$' | sort -u > "$T/undef.txt"
python3 - "$T" <<'PY'
import sys
T = sys.argv[1]
syms = [l.strip() for l in open(T + "/undef.txt") if l.strip()]
# Filter out symbols defined across our own translation units
defined = set()
import subprocess
out = subprocess.check_output(["nm", "-g", "--defined-only",
                               T + "/cellular_qmi.o",
                               T + "/cellular_state.o",
                               T + "/cellular_bbd2.o"], text=True)
for line in out.splitlines():
    parts = line.split()
    if len(parts) >= 3:
        defined.add(parts[-1])
ext = sorted(set(s for s in syms if s not in defined))
open(T + "/ext_undef.txt", "w").write("\n".join(ext) + "\n")
sy = ext + ["dyld_stub_binder"]
open(T + "/libSystem.tbd", "w").write(
    "--- !tapi-tbd\n"
    "tbd-version: 4\n"
    "targets: [ arm64-ios ]\n"
    "install-name: /usr/lib/libSystem.B.dylib\n"
    "exports:\n"
    "  - targets: [ arm64-ios ]\n"
    "    symbols: [ %s ]\n"
    "...\n" % ", ".join(sy)
)
print(f"  External undefined symbols ({len(ext)}): {', '.join(ext)}")
PY

echo "[3/5] Linking out/cellular_bbd2 and patching LC_LOAD_DYLINKER -> /usr/lib/dyld64..."
xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -bind_at_load -e _main \
    -o out/cellular_bbd2 "${OBJS[@]}" "$T/libSystem.tbd"

python3 - out/cellular_bbd2 <<'PY'
import struct, sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
ncmds = struct.unpack_from("<I", b, 16)[0]
off = 32
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0xe:  # LC_LOAD_DYLINKER
        no = struct.unpack_from("<I", b, off + 8)[0]
        new = b"/usr/lib/dyld64\0"
        assert b[off + no:off + no + 14] == b"/usr/lib/dyld\0", "unexpected dylinker"
        b[off + no:off + sz] = new.ljust(sz - no, b"\0")
        break
    off += sz
else:
    sys.exit("no LC_LOAD_DYLINKER")
open(p, "wb").write(b)
PY

echo "[4/5] Ad-hoc signing out/cellular_bbd2..."
codesign -f -s - out/cellular_bbd2

echo "[5/5] Verifying external symbols against iOS 10.2.1 dyld_shared_cache_arm64..."
if [ -f "$DSC_PATH" ]; then
    python3 - "$DSC_PATH" "$T/ext_undef.txt" <<'PY'
import struct, sys

dsc_path, undef_path = sys.argv[1], sys.argv[2]
want = [l.strip() for l in open(undef_path) if l.strip()]

with open(dsc_path, "rb") as f:
    hdr = f.read(128)
    mapping_off, mapping_cnt, img_off, img_cnt = struct.unpack_from("<IIII", hdr, 16)
    f.seek(mapping_off)
    mappings = [struct.unpack("<QQQII", f.read(32)) for _ in range(mapping_cnt)]

    def va_to_off(va):
        for addr, size, foff, _, _ in mappings:
            if addr <= va < addr + size:
                return foff + (va - addr)
        return None

    # Locate libSystem.B.dylib and its re-exported sub-libraries in DSC
    f.seek(img_off)
    images = []
    for _ in range(img_cnt):
        addr, mtime, inode, path_off, pad = struct.unpack("<QQQII", f.read(32))
        images.append((addr, path_off))

    target_prefixes = ("/usr/lib/libSystem.B.dylib", "/usr/lib/system/")
    found = {}

    def walk_trie(trie, node_off, prefix, out_set):
        p = node_off
        # read uleb128 terminal_size
        term = 0; shift = 0
        while True:
            b = trie[p]; p += 1
            term |= (b & 0x7f) << shift
            if not (b & 0x80): break
            shift += 7
        if term != 0:
            out_set.add(prefix)
            p += term
        child_cnt = trie[p]; p += 1
        for _ in range(child_cnt):
            end = trie.index(0, p)
            edge = trie[p:end].decode("ascii", errors="ignore")
            p = end + 1
            child_off = 0; shift = 0
            while True:
                b = trie[p]; p += 1
                child_off |= (b & 0x7f) << shift
                if not (b & 0x80): break
                shift += 7
            walk_trie(trie, child_off, prefix + edge, out_set)

    for addr, path_off in images:
        f.seek(path_off)
        raw = f.read(256).split(b"\0", 1)[0].decode("ascii", errors="ignore")
        if not raw.startswith(target_prefixes):
            continue
        moff = va_to_off(addr)
        if moff is None:
            continue
        f.seek(moff)
        mh = f.read(32)
        magic, _, _, _, ncmds, sizeofcmds, _, _ = struct.unpack("<IIIIIIII", mh)
        if magic != 0xfeedfacf:
            continue
        cmds = f.read(sizeofcmds)
        off = 0
        export_off = export_size = 0
        for _ in range(ncmds):
            cmd, sz = struct.unpack_from("<II", cmds, off)
            if cmd in (0x22, 0x80000022):  # LC_DYLD_INFO(_ONLY)
                export_off, export_size = struct.unpack_from("<II", cmds, off + 40)
                break
            off += sz
        if export_off and export_size:
            f.seek(export_off)
            trie = f.read(export_size)
            syms = set()
            walk_trie(trie, 0, "", syms)
            for s in want:
                if s in syms and s not in found:
                    found[s] = raw

missing = [s for s in want if s not in found]
print(f"  Verified {len(found)}/{len(want)} symbols in iOS 10.2.1 DSC libSystem/system/*")
if missing:
    print("  MISSING SYMBOLS:", ", ".join(missing))
    sys.exit(1)
PY
else
    echo "  WARNING: DSC not found at $DSC_PATH (skipping DSC export check)"
fi

ls -lh out/cellular_bbd2
otool -l out/cellular_bbd2 | grep -A2 LC_LOAD_DYLINKER

if [ "${1:-}" = "--test" ]; then
    echo "[host-test] Compiling & running ASan/UBSan unit tests + fuzzer..."
    xcrun clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra \
        -I"$SCRIPT_DIR" \
        "$REPO_ROOT/work/team/r21_cellular/test_cellular_qmi.c" \
        "$SCRIPT_DIR/cellular_qmi.c" \
        "$SCRIPT_DIR/cellular_state.c" \
        -o "$T/test_cellular_qmi"
    "$T/test_cellular_qmi"
fi
