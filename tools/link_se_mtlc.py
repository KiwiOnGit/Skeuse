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

"""Rebind iOS 10 Metal's compiler-service XPC connection calls to libSkeuSECompat (GPU Milestone 2).

Only Metal: IOAccelerat10 also uses xpc_connection_* for a real mach service and must keep libxpc.
libSkeuSECompat (tools/skeuse_mtlc_client.c) hands "com.apple.MTLCompilerService" to the arm64 helper
skeuse_mtlcd and forwards every other connection/object to the real libxpc.

Run after tools/rebuild_gpu_dyld_info.py (which links Metal to libSkeuSECompat). Idempotent.
usage: link_se_mtlc.py <Metal>
"""
import struct
import subprocess
import sys
import link_se_gpu_compat as L

MTLC_SYMS = {
    b"_xpc_connection_create",
    b"_xpc_connection_set_event_handler",
    b"_xpc_connection_set_instance",
    b"_xpc_connection_resume",
    b"_xpc_connection_send_message_with_reply",
    b"_xpc_connection_cancel",
    b"_xpc_release",
}


def already_done(path):
    out = subprocess.run(["nm", "-m", path], capture_output=True, text=True, check=True).stdout
    lines = [l for l in out.splitlines() if "(undefined)" in l and l.split()[-3].encode() in MTLC_SYMS]
    return len(lines) == len(MTLC_SYMS) and all("(from libSkeuSECompat)" in l for l in lines)


def main(path):
    if already_done(path):
        print(f"{path}: already rebound")
        return
    # Drop the ad-hoc signature first so a grown bind stream can be appended at the end of __LINKEDIT.
    subprocess.run(["codesign", "--remove-signature", path], check=True)
    buf = bytearray(open(path, "rb").read())
    ncmds = struct.unpack_from("<I", buf, 16)[0]
    off, nlibs, compat_ord, di_off, symtab_off, le_off = 28, 0, None, None, None, None
    for _ in range(ncmds):
        cmd, sz = struct.unpack_from("<II", buf, off)
        if cmd in (0xc, 0x18, 0x80000018, 0x8000001f):
            nlibs += 1
            name = buf[off + struct.unpack_from("<I", buf, off + 8)[0]:off + sz].split(b"\0")[0]
            if name == L.COMPAT_PATH:
                compat_ord = nlibs
        elif cmd in (0x22, 0x80000022):
            di_off = off
        elif cmd == 2:
            symtab_off = off
        elif cmd == 1 and buf[off + 8:off + 24].split(b"\0")[0] == b"__LINKEDIT":
            le_off = off
        off += sz
    if compat_ord is None or di_off is None:
        sys.exit(f"{path}: not linked to libSkeuSECompat / no LC_DYLD_INFO (run rebuild_gpu_dyld_info.py first)")

    L.COMPAT_SYMS = MTLC_SYMS   # rewrite_bind_stream reads the module global
    di = list(struct.unpack_from("<10I", buf, di_off + 8))
    total = 0
    for i_off, i_sz, lazy in ((2, 3, False), (6, 7, True)):
        boff, bsz = di[i_off], di[i_sz]
        if not (boff and bsz):
            continue
        new, n = L.rewrite_bind_stream(buf[boff:boff + bsz], compat_ord, is_lazy=lazy)
        if new == bytes(buf[boff:boff + bsz]):
            continue
        total += n
        if len(new) <= bsz:
            buf[boff:boff + bsz] = new + b"\0" * (bsz - len(new))
            di[i_sz] = len(new)
        else:                       # append at the end of __LINKEDIT (it is the last segment)
            while len(buf) % 8:
                buf.append(0)
            di[i_off], di[i_sz] = len(buf), len(new)
            buf.extend(new)
    struct.pack_into("<10I", buf, di_off + 8, *di)
    vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<IIII", buf, le_off + 24)
    if len(buf) - fileoff > filesize:
        assert fileoff + filesize <= len(buf) and vmaddr
        struct.pack_into("<II", buf, le_off + 28, max(vmsize, (len(buf) - fileoff + 0x3fff) & ~0x3fff), fileoff)
        struct.pack_into("<I", buf, le_off + 36, len(buf) - fileoff)
    # nlist n_desc library ordinals (what nm / dyld's symbol lookups by ordinal report)
    symoff, nsyms, stroff, _ = struct.unpack_from("<IIII", buf, symtab_off + 8)
    for i in range(nsyms):
        strx, ntype, _, desc, _ = struct.unpack_from("<IBBHI", buf, symoff + i * 12)
        if (ntype & 0x0e) == 0 and (ntype & 1):
            sym = bytes(buf[stroff + strx:buf.index(0, stroff + strx)])
            if sym in MTLC_SYMS:
                struct.pack_into("<H", buf, symoff + i * 12 + 6, (desc & 0xff) | (compat_ord << 8))
    open(path, "wb").write(buf)
    subprocess.run(["codesign", "-f", "-s", "-", "-i", "com.apple.Metal", path], check=True)
    print(f"{path}: {total} bind entries -> libSkeuSECompat (ord {compat_ord})")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
