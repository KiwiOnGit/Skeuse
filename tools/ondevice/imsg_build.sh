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

# Builds and stages iOS 10.2.1 arm64 iMessage/Activation helpers under deploy/imessage/:
# 1. usr/lib/libSkeuSEAdidShim.dylib
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
OUT="$ROOT/deploy/imessage"
DSC64="$ROOT/work/se_staging_rootfs/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
SRC_ADID="$ROOT/work/mnt_ios10/usr/libexec/adid"
SRC_MAD="$ROOT/work/mnt_ios10/usr/libexec/mobileactivationd"

mkdir -p "$OUT/usr/lib" "$OUT/usr/libexec" "$OUT/System/Library/LaunchDaemons"

T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

gen_tbds() {
    local obj="$1"
    local dir="$2"
    rm -f "$dir"/*.tbd "$dir/undef.txt"
    nm -u "$obj" | sed 's/^ *//' | sort -u > "$dir/undef.txt"
    python3 - "$dir" <<'PY'
import sys

T = sys.argv[1]
syms = [l.strip() for l in open(f"{T}/undef.txt") if l.strip()]

cf = [s for s in syms if s.startswith(("_CF", "_kCF", "___CF"))]
sec = [s for s in syms if s.startswith(("_SecItem", "_kSec"))]
mg = [s for s in syms if s.startswith("_MGCopy")]
ct = [s for s in syms if s.startswith(("__CTServer", "_CTServer", "_kCT"))]
io = [s for s in syms if s.startswith(("_IO", "_kIO"))]
other = [s for s in syms if s not in cf and s not in sec and s not in mg and s not in ct and s not in io]
if "dyld_stub_binder" not in other:
    other.append("dyld_stub_binder")

def write_tbd(name, install_name, sym_list):
    if not sym_list:
        return
    with open(f"{T}/{name}.tbd", "w") as f:
        f.write("--- !tapi-tbd\n")
        f.write("tbd-version: 4\n")
        f.write("targets: [ arm64-ios ]\n")
        f.write(f"install-name: {install_name}\n")
        f.write("exports:\n")
        f.write("  - targets: [ arm64-ios ]\n")
        f.write("    symbols: [ " + ", ".join(sym_list) + " ]\n")
        f.write("...\n")

write_tbd("libSystem", "/usr/lib/libSystem.B.dylib", other)
write_tbd("CoreFoundation", "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", cf)
write_tbd("Security", "/System/Library/Frameworks/Security.framework/Security", sec)
write_tbd("MobileGestalt", "/usr/lib/libMobileGestalt.dylib", mg)
write_tbd("CoreTelephony", "/System/Library/Frameworks/CoreTelephony.framework/CoreTelephony", ct)
write_tbd("IOKit", "/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit", io)
PY
}

patch_macho64_dylinker_and_dylib() {
    local bin="$1"
    local dylib="$2"
    python3 - "$bin" "$dylib" <<'PY'
import struct, sys

p, dylib = sys.argv[1], sys.argv[2]
b = bytearray(open(p, "rb").read())
magic, cputype, cpusub, ft, ncmds, sizeofcmds, flags, res = struct.unpack_from("<8I", b, 0)
assert magic == 0xfeedfacf, f"{p}: not 64-bit Mach-O"

off = 32
min_sec_off = 1 << 30
patched_dylinker = False
already_has_dylib = False
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", b, off)
    if cmd == 0xe:  # LC_LOAD_DYLINKER
        no = struct.unpack_from("<I", b, off + 8)[0]
        cur = b[off + no:off + sz].split(b"\0", 1)[0]
        new = b"/usr/lib/dyld64\0"
        assert cur in (b"/usr/lib/dyld", b"/usr/lib/dyld64"), f"unexpected dylinker: {cur!r}"
        assert no + len(new) <= sz, f"LC_LOAD_DYLINKER too small ({sz})"
        b[off + no:off + sz] = new.ljust(sz - no, b"\0")
        patched_dylinker = True
    elif cmd == 0xc:  # LC_LOAD_DYLIB
        no = struct.unpack_from("<I", b, off + 8)[0]
        cur = b[off + no:off + sz].split(b"\0", 1)[0].decode("utf-8", "replace")
        if cur == dylib:
            already_has_dylib = True
    elif cmd == 0x19:  # LC_SEGMENT_64
        nsects = struct.unpack_from("<I", b, off + 64)[0]
        soff = off + 72
        for _ in range(nsects):
            sec_off = struct.unpack_from("<I", b, soff + 48)[0]
            if 0 < sec_off < min_sec_off:
                min_sec_off = sec_off
            soff += 80
    off += sz

assert patched_dylinker, f"{p}: no LC_LOAD_DYLINKER"

if not already_has_dylib:
    name_bytes = dylib.encode("utf-8") + b"\0"
    cmdsize = (24 + len(name_bytes) + 7) & ~7
    end_cmds = 32 + sizeofcmds
    assert end_cmds + cmdsize <= min_sec_off, f"{p}: insufficient header padding ({min_sec_off - end_cmds} < {cmdsize})"
    # LC_LOAD_DYLIB = 0xc, name offset = 24, timestamp = 2, current_version = 1.0.0, compat = 1.0.0
    lc = struct.pack("<IIIIII", 0xc, cmdsize, 24, 2, 0x00010000, 0x00010000) + name_bytes
    lc = lc.ljust(cmdsize, b"\0")
    b[end_cmds:end_cmds + cmdsize] = lc
    struct.pack_into("<II", b, 16, ncmds + 1, sizeofcmds + cmdsize)

open(p, "wb").write(b)
PY
}

echo "=== [1/5] Building libSkeuSEAdidShim.dylib ==="
xcrun clang -target arm64-apple-ios10.0 -O1 -fno-stack-protector -Wall -Wextra -Werror \
    -Wno-incompatible-sysroot \
    -c "$SCRIPT_DIR/imsg_adid_shim.c" -o "$T/imsg_adid_shim.o"
gen_tbds "$T/imsg_adid_shim.o" "$T"
xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -dylib \
    -not_for_dyld_shared_cache -no_warn_inits \
    -install_name /usr/lib/libSkeuSEAdidShim.dylib \
    -compatibility_version 1.0.0 -current_version 1.0.0 \
    -bind_at_load \
    -o "$OUT/usr/lib/libSkeuSEAdidShim.dylib" \
    "$T/imsg_adid_shim.o" "$T"/*.tbd
codesign -f -s - "$OUT/usr/lib/libSkeuSEAdidShim.dylib"

echo "=== [2/5] Building libSkeuSEMobileActivation10Shim.dylib ==="
xcrun clang -target arm64-apple-ios10.0 -O1 -fno-stack-protector -Wall -Wextra -Werror \
    -Wno-incompatible-sysroot \
    -c "$SCRIPT_DIR/imsg_mobileactivation_shim.c" -o "$T/imsg_mad_shim.o"
gen_tbds "$T/imsg_mad_shim.o" "$T"
xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -dylib \
    -not_for_dyld_shared_cache -no_warn_inits \
    -install_name /usr/lib/libSkeuSEMobileActivation10Shim.dylib \
    -compatibility_version 1.0.0 -current_version 1.0.0 \
    -bind_at_load \
    -o "$OUT/usr/lib/libSkeuSEMobileActivation10Shim.dylib" \
    "$T/imsg_mad_shim.o" "$T"/*.tbd
codesign -f -s - "$OUT/usr/lib/libSkeuSEMobileActivation10Shim.dylib"

echo "=== [3/5] Staging skeuse_adid10 & skeuse_mobileactivationd10 ==="
codesign -d --entitlements :- "$SRC_ADID" 2>/dev/null > "$OUT/adid10.entitlements.plist"
codesign -d --entitlements :- "$SRC_MAD" 2>/dev/null > "$OUT/mobileactivationd10.entitlements.plist"

cp -f "$SRC_ADID" "$OUT/usr/libexec/skeuse_adid10"
chmod 755 "$OUT/usr/libexec/skeuse_adid10"
patch_macho64_dylinker_and_dylib "$OUT/usr/libexec/skeuse_adid10" "/usr/lib/libSkeuSEAdidShim.dylib"
codesign -f -s - --entitlements "$OUT/adid10.entitlements.plist" "$OUT/usr/libexec/skeuse_adid10"

cp -f "$SRC_MAD" "$OUT/usr/libexec/skeuse_mobileactivationd10"
chmod 755 "$OUT/usr/libexec/skeuse_mobileactivationd10"
patch_macho64_dylinker_and_dylib "$OUT/usr/libexec/skeuse_mobileactivationd10" "/usr/lib/libSkeuSEMobileActivation10Shim.dylib"
codesign -f -s - --entitlements "$OUT/mobileactivationd10.entitlements.plist" "$OUT/usr/libexec/skeuse_mobileactivationd10"

cat > "$OUT/System/Library/LaunchDaemons/com.skeuse.adid10.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Disabled</key>
	<true/>
	<key>EnableTransactions</key>
	<true/>
	<key>GroupName</key>
	<string>mobile</string>
	<key>Label</key>
	<string>com.apple.adid</string>
	<key>MachServices</key>
	<dict>
		<key>com.apple.adid</key>
		<true/>
	</dict>
	<key>Program</key>
	<string>/usr/libexec/skeuse_adid10</string>
	<key>RunAtLoad</key>
	<false/>
	<key>StandardErrorPath</key>
	<string>/private/var/mobile/Library/Logs/skeuse_adid10.log</string>
	<key>UserName</key>
	<string>mobile</string>
</dict>
</plist>
PLIST

# Under skeuse_xpc6launch (launchd v2 translator) like CommCenter10; iOS 6 launchd serves its MachServices.
cat > "$OUT/System/Library/LaunchDaemons/com.skeuse.mobileactivationd10.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>com.apple.mobileactivationd</string>
	<key>MachServices</key>
	<dict>
		<key>com.apple.mobileactivationd</key>
		<true/>
		<key>com.apple.mobileactivationd.lockdown</key>
		<true/>
	</dict>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/skeuse_xpc6launch</string>
		<string>/usr/libexec/skeuse_mobileactivationd10</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>KeepAlive</key>
	<true/>
	<key>StandardErrorPath</key>
	<string>/private/var/mobile/Library/Logs/skeuse_mobileactivationd10.log</string>
	<key>UserName</key>
	<string>mobile</string>
</dict>
</plist>
PLIST

echo "=== [4/5] Verifying DSC64 exports for shims and staged daemons ==="
python3 - "$DSC64" \
    "$OUT/usr/lib/libSkeuSEAdidShim.dylib" \
    "$OUT/usr/lib/libSkeuSEMobileActivation10Shim.dylib" \
    "$OUT/usr/libexec/skeuse_adid10" \
    "$OUT/usr/libexec/skeuse_mobileactivationd10" <<'PY'
import mmap, struct, subprocess, sys

dsc_path = sys.argv[1]
bins = sys.argv[2:]
local_shims = {
    "/usr/lib/libSkeuSEAdidShim.dylib",
    "/usr/lib/libSkeuSEMobileActivation10Shim.dylib",
}

with open(dsc_path, "rb") as f:
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    mapping_off, mapping_cnt, images_off, images_cnt = struct.unpack_from("<IIII", mm, 16)
    mappings = []
    for i in range(mapping_cnt):
        addr, size, foff, maxp, initp = struct.unpack_from("<QQQII", mm, mapping_off + i * 32)
        mappings.append((addr, addr + size, foff))

    def va_to_off(va):
        for start, end, foff in mappings:
            if start <= va < end:
                return foff + (va - start)
        return None

    images = {}
    for i in range(images_cnt):
        addr, mtime, inode, path_off, pad = struct.unpack_from("<QQQII", mm, images_off + i * 32)
        end = mm.find(b"\0", path_off)
        images[mm[path_off:end].decode("utf-8", "replace")] = addr

    def read_uleb128(buf, pos):
        val, shift = 0, 0
        while True:
            b = buf[pos]; pos += 1
            val |= (b & 0x7f) << shift
            if not (b & 0x80):
                break
            shift += 7
        return val, pos

    export_cache, reexport_cache = {}, {}

    def get_image_exports(path):
        if path in export_cache:
            return export_cache[path], reexport_cache[path]
        va = images.get(path)
        if va is None:
            export_cache[path], reexport_cache[path] = set(), []
            return set(), []
        off = va_to_off(va)
        ncmds = struct.unpack_from("<I", mm, off + 16)[0]
        cur = off + 32
        exp_off = exp_sz = 0
        reexports = []
        for _ in range(ncmds):
            cmd, sz = struct.unpack_from("<II", mm, cur)
            if cmd in (0x22, 0x80000022):
                exp_off, exp_sz = struct.unpack_from("<II", mm, cur + 40)
            elif cmd == 0x8000001f:
                no = struct.unpack_from("<I", mm, cur + 8)[0]
                reexports.append(mm[cur + no:cur + sz].split(b"\0", 1)[0].decode("utf-8", "replace"))
            cur += sz
        syms = set()
        if exp_off and exp_sz:
            trie = mm[exp_off:exp_off + exp_sz]
            stack = [(0, "")]
            while stack:
                node_off, prefix = stack.pop()
                t_sz, t_pos = read_uleb128(trie, node_off)
                if t_sz > 0:
                    syms.add(prefix)
                p = t_pos + t_sz
                if p >= len(trie):
                    continue
                child_cnt = trie[p]; p += 1
                for _ in range(child_cnt):
                    nul = trie.find(b"\0", p)
                    edge = trie[p:nul].decode("utf-8", "replace")
                    p = nul + 1
                    child_off, p = read_uleb128(trie, p)
                    stack.append((child_off, prefix + edge))
        export_cache[path], reexport_cache[path] = syms, reexports
        return syms, reexports

    def resolve_symbol(dylib_path, sym, visited=None):
        if visited is None:
            visited = set()
        if dylib_path in visited:
            return None
        visited.add(dylib_path)
        syms, reexports = get_image_exports(dylib_path)
        if sym in syms:
            return dylib_path
        for sub in reexports:
            found = resolve_symbol(sub, sym, visited)
            if found:
                return found
        return None

    all_ok = True
    for bpath in bins:
        ot = subprocess.check_output(["otool", "-L", bpath], text=True)
        dylibs = []
        for line in ot.splitlines()[1:]:
            d = line.strip().split(" (", 1)[0]
            if not d or d in local_shims:
                continue
            if d not in images:
                print(f"MISSING DYLIB in DSC64 for {bpath}: {d}")
                all_ok = False
            else:
                dylibs.append(d)
        nm_out = subprocess.check_output(["nm", "-u", bpath], text=True)
        imports = [l.strip() for l in nm_out.splitlines() if l.strip()]
        missing = []
        for sym in imports:
            if sym == "dyld_stub_binder":
                sym_q = "dyld_stub_binder"
            else:
                sym_q = sym
            if not any(resolve_symbol(d, sym_q) for d in dylibs):
                missing.append(sym)
        print(f"{bpath}: {len(dylibs)} DSC64 dylibs OK, {len(imports)} imports checked, {len(missing)} missing")
        if missing:
            for m in missing[:20]:
                print(f"  MISSING: {m}")
            all_ok = False

    if not all_ok:
        sys.exit(1)
PY

echo "=== [5/5] Running host ASan/UBSan unit tests ==="
xcrun clang -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
    "$SCRIPT_DIR/imsg_host_test.c" -o "$T/imsg_host_test"
"$T/imsg_host_test"
echo "ALL BUILD & VERIFICATION CHECKS PASSED"
