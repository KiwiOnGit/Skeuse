#!/usr/bin/env python3
# Skeuse - GPL-2.0-or-later. dt_dump.py <DeviceTree.raw> [node-path]: print properties of a device tree node.
import struct, sys
d = open(sys.argv[1], "rb").read()
want = sys.argv[2] if len(sys.argv) > 2 else "/"

def node(o, path):
    np_, nc = struct.unpack_from("<II", d, o); o += 8
    props = {}
    for _ in range(np_):
        name = d[o:o + 32].split(b"\0")[0].decode(); ln = struct.unpack_from("<I", d, o + 32)[0] & 0x7FFFFFFF
        props[name] = d[o + 36:o + 36 + ln]; o += 36 + ((ln + 3) & ~3)
    nm = props.get("name", b"").split(b"\0")[0].decode()
    here = "/" if not path else (path.rstrip("/") + "/" + nm)
    if here == want:
        for k, v in props.items(): print(f"{k:32} {v[:64]!r}{'...' if len(v) > 64 else ''} ({len(v)})")
    for _ in range(nc): o = node(o, here)
    return o
node(0, "")
