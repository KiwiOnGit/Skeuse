#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# GPL-2.0-or-later, see LICENSE.
"""Port the Skeuse kernel patch from the n69 kernelcache to the iPhone 6s (n71 / n71m). Experimental.

  port_kernel_n71.py --stock-n69 N69.raw --stock-target N71.raw --delta kernel.delta --out kernel-n71.delta

Same SKR1 format as the release's own deltas. Raw = pyimg4 im4p extract output of kernelcache.release.n69 (from
iPhoneSE_10.2.1_14D27_Restore.ipsw) and kernelcache.release.n71 / .n71m (from iPhone_4.7_10.2.1_14D27_Restore.ipsw).
Needs numpy.

Unlike n69 -> n69u (port_kernel_n69u.py: one region shifted), the 6s kernelcache is laid out differently throughout.
Every patched region is mapped from n69 to the target by matching code with the PC-relative address fields masked
out. The PC-relative instructions in the patch bytes (b/bl, b.cond/cbz/tbz, ldr literal, adr, adrp plus its add/ldr)
and the 64-bit kernel pointers are re-encoded so each points at the same code or data in the target. Code caves
whose place is taken in the target are split where no branch crosses and moved into free gaps (on the 6s, one cave:
0x136e8c0, 5524 bytes)."""
import argparse
import collections
import re
import struct
import sys
import types

import numpy as np

# ---------------- mach-o segments + kext ownership
def segments(b, base=0):
    ncmds = struct.unpack_from("<I", b, base + 16)[0]
    off, out = base + 32, []
    for _ in range(ncmds):
        cmd, sz = struct.unpack_from("<II", b, off)
        if cmd == 0x19:
            name = b[off + 8:off + 24].rstrip(b"\0").decode()
            vm, vs, fo, fs = struct.unpack_from("<QQQQ", b, off + 24)
            out.append((name, vm, vs, fo, fs))
        off += sz
    return out


def kext_map(b):
    segs = segments(b)
    def v2f(va):
        for _, vm, vs, fo, fs in segs:
            if vm <= va < vm + fs:
                return va - vm + fo
    pi = [s for s in segs if s[0] == "__PRELINK_INFO"][0]
    xml = b[pi[3]:pi[3] + pi[4]].split(b"\0")[0].decode("utf-8", "replace")
    ranges = []
    for d in xml.split("<dict>"):
        m = re.search(r"<key>CFBundleIdentifier</key><string>([^<]+)</string>", d)
        a = re.search(r"<key>_PrelinkExecutableLoadAddr</key><integer[^>]*>(0x[0-9a-f]+)</integer>", d)
        if m and a:
            fo = v2f(int(a.group(1), 16))
            if fo is not None and b[fo:fo + 4] == b"\xcf\xfa\xed\xfe":
                for name, vm, vs, sfo, fs in segments(b, fo):
                    f = v2f(vm)
                    if f is not None and fs:
                        ranges.append((f, f + fs, m.group(1), name))
    for name, vm, vs, fo, fs in segs:
        if name in ("__TEXT", "__DATA_CONST", "__TEXT_EXEC", "__KLD", "__DATA", "__LAST"):
            ranges.append((fo, fo + fs, "kernel", name))
    ranges.sort()
    return segs, ranges


def owner(ranges, o):
    best = None
    for a, e, k, s in ranges:
        if a <= o < e and (best is None or e - a < best[1] - best[0]):
            best = (a, e, k, s)
    return (best[2], best[3]) if best else ("?", "?")


# ---------------- masked words + index
def masked(b):
    w = np.frombuffer(b[:len(b) // 4 * 4], dtype="<u4").astype(np.uint32)
    m = w.copy()
    sel = (w & 0x7c000000) == 0x14000000; m[sel] = w[sel] & 0xfc000000          # b/bl
    sel = np.isin(w & 0x9f000000, [0x90000000, 0x10000000]); m[sel] = w[sel] & 0x9f00001f  # adrp/adr
    sel = ((w & 0xff000010) == 0x54000000) | ((w & 0x7e000000) == 0x34000000) | ((w & 0x3b000000) == 0x18000000)
    m[sel] = w[sel] & 0xff00001f                                                # b.cond / cbz / ldr lit
    sel = (w & 0x7e000000) == 0x36000000; m[sel] = w[sel] & 0xfff8001f          # tbz
    # add/ldr imm12 after adrp carry page offsets that move with layout: mask imm12
    sel = ((w & 0xff800000) == 0x91000000) | ((w & 0xbfc00000) == 0xb9400000) | ((w & 0xffc00000) == 0xf9400000) | ((w & 0xffc00000) == 0xf9000000) | ((w & 0xbfc00000) == 0xb9000000)
    m[sel] = w[sel] & 0xffc003ff
    # 64-bit pointers (kernel VAs 0xfffffff0...) in data: mask low half when high half is 0xfffffff0
    hi = np.zeros_like(w, dtype=bool); hi[1:] = w[1:] == 0xfffffff0
    lo = np.zeros_like(hi); lo[:-1] = hi[1:]
    m[lo] = 0
    return w, m


K = 6
def keys(m):
    m64 = m.astype(np.uint64)
    k = np.zeros(len(m) - K + 1, dtype=np.uint64)
    for j in range(K):
        k = k * np.uint64(0x100000001b3) ^ m64[j:len(m) - K + 1 + j]
    # weak keys: mostly zero words
    nz = np.zeros(len(k), dtype=np.int32)
    for j in range(K):
        nz += (m[j:len(m) - K + 1 + j] != 0)
    k[nz < 4] = 0
    return k


def build_map(ms, mt):
    ks, kt = keys(ms), keys(mt)
    order = np.argsort(kt, kind="stable"); kts = kt[order]
    uk, first, cnt = np.unique(kts, return_index=True, return_counts=True)
    idx = np.searchsorted(uk, ks)
    idx[idx >= len(uk)] = 0
    hit = (uk[idx] == ks) & (cnt[idx] == 1) & (ks != 0)
    tpos = np.full(len(ks), -1, dtype=np.int64)
    tpos[hit] = order[first[idx[hit]]]
    delta = np.where(tpos >= 0, tpos - np.arange(len(ks)), np.iinfo(np.int64).min)
    return delta  # in words, per source word index


def local_delta(delta, wi, rad=64):
    a, e = max(0, wi - rad), min(len(delta), wi + rad)
    d = delta[a:e]; d = d[d != np.iinfo(np.int64).min]
    if not len(d):
        return None, 0
    c = collections.Counter(d.tolist()).most_common(2)
    return c[0][0], c[0][1] / max(1, len(d))


def pcrel(w, o):
    def sx(v, b): return v - (1 << b) if v >> (b - 1) else v
    if w & 0x7c000000 == 0x14000000: return o + sx(w & 0x3ffffff, 26) * 4
    if w & 0x9f000000 == 0x90000000: return ((o >> 12) + sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21)) << 12
    if w & 0x9f000000 == 0x10000000: return o + sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21)
    if w & 0xff000010 == 0x54000000 or w & 0x7e000000 == 0x34000000 or w & 0x3b000000 == 0x18000000:
        return o + sx((w >> 5) & 0x7ffff, 19) * 4
    if w & 0x7e000000 == 0x36000000: return o + sx((w >> 5) & 0x3fff, 14) * 4



def runs(blob):
    assert blob[:4] == b"SKR1"
    out, p = [], 4
    while p < len(blob):
        o, n = struct.unpack_from("<QI", blob, p); p += 12
        out.append((o, blob[p:p + n])); p += n
    return out


an = types.SimpleNamespace(segments=segments, masked=masked, build_map=build_map, local_delta=local_delta, runs=runs)


def port(S, T, runs, tgt, log=print):
    """S, T: stock n69 and target kernelcache bytes; runs: the n69 delta's runs. Returns the target delta (SKR1)."""
    P = bytearray(S)
    for o, x in runs: P[o:o + len(x)] = x
    NONE = np.iinfo(np.int64).min
    segS, segT = an.segments(S), an.segments(T)
    wS, mS = an.masked(S); wT, mT = an.masked(T)
    dmap = an.build_map(mS, mT)
    log("segments (n69 -> %s):" % tgt)
    for a, b in zip(segS, segT):
        log(f"  {a[0]:16s} vm {a[1]:#x}->{b[1]:#x}  fo {a[3]:#x}->{b[3]:#x}  size {a[4]:#x}->{b[4]:#x}")


    def f2v(segs, f):
        for n, vm, vs, fo, fs in segs:
            if fs and fo <= f < fo + fs: return vm + f - fo
    def v2f(segs, v):
        for n, vm, vs, fo, fs in segs:
            if fs and vm <= v < vm + fs: return v - vm + fo
    def seg_of(segs, f):
        for n, vm, vs, fo, fs in segs:
            if fs and fo <= f < fo + fs: return n

    run_of = lambda f: next(((o, x) for o, x in runs if o <= f < o + len(x)), None)
    shift_cache = {}
    def fshift(f):
        """file-offset shift n69 -> target for offset f."""
        r = run_of(f)
        key = r[0] if r else f // 0x400
        if key in shift_cache: return shift_cache[key]
        base = r[0] if r else f
        for rad in (64, 256, 1024, 4096, 16384):
            ld, conf = an.local_delta(dmap, base // 4, rad)
            if ld is not None and conf >= 0.6: break
        v = None if ld is None else ld * 4
        shift_cache[key] = v
        return v


    def sx(v, b): return v - (1 << b) if v >> (b - 1) else v
    def decode(w, pc):
        if w & 0x7c000000 == 0x14000000: return "b", pc + sx(w & 0x3ffffff, 26) * 4
        if w & 0x9f000000 == 0x90000000: return "adrp", ((pc >> 12) + sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21)) << 12
        if w & 0x9f000000 == 0x10000000: return "adr", pc + sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21)
        if w & 0xff000010 == 0x54000000 or w & 0x7e000000 == 0x34000000 or w & 0x3b000000 == 0x18000000:
            return "i19", pc + sx((w >> 5) & 0x7ffff, 19) * 4
        if w & 0x7e000000 == 0x36000000: return "t14", pc + sx((w >> 5) & 0x3fff, 14) * 4
        return None, None
    def encode(w, kind, pc, t):
        if kind == "b":
            dd = (t - pc) // 4; assert -(1 << 25) <= dd < (1 << 25); return (w & 0xfc000000) | (dd & 0x3ffffff)
        if kind in ("adrp", "adr"):
            dd = ((t >> 12) - (pc >> 12)) if kind == "adrp" else t - pc
            assert -(1 << 20) <= dd < (1 << 20)
            return (w & 0x9f00001f) | ((dd & 3) << 29) | (((dd >> 2) & 0x7ffff) << 5)
        dd = (t - pc) // 4
        if kind == "i19": assert -(1 << 18) <= dd < (1 << 18); return (w & 0xff00001f) | ((dd & 0x7ffff) << 5)
        assert -(1 << 13) <= dd < (1 << 13); return (w & 0xfff8001f) | ((dd & 0x3fff) << 5)
    def lo12(w):
        """(kind, scale) if w is add-imm / ldr / str unsigned-offset using an imm12 page offset."""
        if w & 0xffc00000 == 0x91000000: return "add", 1
        if w & 0x3b000000 == 0x39000000:  # load/store unsigned imm
            size = w >> 30; v = (w >> 26) & 1; opc = (w >> 22) & 3
            scale = 1 << (size | ((opc & 2) << 1)) if v and size == 0 and opc & 2 else 1 << size
            return "ldst", scale
        return None, None


    def map_target(vt, src_patched):
        """VA in n69 -> VA in target, via file offsets."""
        ft = v2f(segS, vt)
        if ft is None: return None, "target outside segments"
        sh = fshift(ft)
        if sh is None: return None, "target region unmapped"
        vt2 = f2v(segT, ft + sh)
        if vt2 is None: return None, "mapped target outside target segments"
        # verify the code/data at the target matches (masked), unless the target is itself patched
        if not run_of(ft):
            a, b = (ft & ~3) // 4, (ft & ~3) // 4 + 8
            if (ft + sh) % 4 != ft % 4: return vt2, "TARGET-SHIFT-NOT-4-ALIGNED"
            a2 = ((ft + sh) & ~3) // 4
            same = (mS[a:b] == mT[a2:a2 + 8]).mean()
            if same < 0.75: return vt2, "TARGET-MISMATCH %.2f" % same
        return vt2, "ok"


    stats = collections.Counter(); problems = []; out_runs = []

    # Data runs outside code (e.g. the kernelcache UUID string in __PRELINK_INFO): place them by unique context match.
    for o, x in runs:
        if seg_of(segS, o) == "__PRELINK_INFO":
            ctx = S[o - 48:o + len(x) + 48]
            hits = [i for i in range(len(T)) if False]
            i, found = -1, []
            while True:
                i = T.find(ctx, i + 1)
                if i < 0: break
                found.append(i)
            if len(found) == 1:
                shift_cache[o] = found[0] + 48 - o
            else:
                # fall back to the shortest unique context around the bytes
                for w in (32, 24, 16, 12):
                    ctx = S[o - w:o + len(x) + w]
                    f = [m for m in range(len(T)) if False]
                    j, f = -1, []
                    while True:
                        j = T.find(ctx, j + 1)
                        if j < 0: break
                        f.append(j)
                    if len(f) == 1:
                        shift_cache[o] = f[0] + w - o; break
            log(f"PRELINK_INFO run 0x{o:x}: context hits {found[:3]} -> shift {shift_cache.get(o)}")

    # Caves whose mapped place is occupied in the target: move them to free zero space in the same segment.
    def free_space(segname, need, prefer):
        n, vm, vs, fo, fs = next(s for s in segT if s[0] == segname)
        best = None; i = fo
        end = fo + fs
        while i < end:
            j = T.find(b"\0" * 64, i, end)
            if j < 0: break
            k = j
            while k < end and T[k] == 0: k += 1
            a = (j + 0x3f) & ~0x3f
            if k - a >= need + 0x100:
                cand = a + 0x40
                if best is None or abs(cand - prefer) < abs(best - prefer): best = cand
            i = k + 1
        return best
    def zero_gaps(segname, minlen=0x200):
        import re
        n, vm, vs, fo, fs = next(s for s in segT if s[0] == segname)
        out = []
        for m in re.finditer(rb"\0{%d,}" % minlen, T[fo:fo + fs]):
            a = (fo + m.start() + 0x3f) & ~0x3f; e = fo + m.end() - 0x20   # keep a little slack on both sides
            if e - a >= minlen: out.append((a, e))
        return out

    used_gaps = set()
    def split_cave(o, x):
        """Split a cave run into pieces at points no branch crosses; place each piece in a free gap of the target."""
        n = len(x) // 4
        base = o
        tgts = {}
        for i in range(n):
            w = struct.unpack_from("<I", x, 4 * i)[0]
            k, t = decode(w, base + 4 * i)  # file offsets are fine inside one segment
            if k and k != "adrp" and base <= t < base + len(x): tgts[i] = (t - base) // 4
        def ok_split(j):   # split before word j
            w = struct.unpack_from("<I", x, 4 * (j - 1))[0]
            terminal = (w & 0xfc000000 == 0x14000000) or w in (0xd65f03c0,) or (w & 0xfffffc1f == 0xd61f0000)
            if not terminal: return False
            return all((i < j) == (t < j) for i, t in tgts.items())
        gaps = [g for g in zero_gaps(seg_of(segS, o)) if g not in used_gaps]
        gaps.sort(key=lambda g: -(g[1] - g[0]))
        pieces, start = [], 0
        for g in gaps:
            if start >= n: break
            cap = (g[1] - g[0]) // 4
            if n - start <= cap:
                pieces.append((start, n, g)); start = n; break
            cut = max((j for j in range(start + 1, min(n, start + cap) + 1) if ok_split(j)), default=None)
            if cut is None: continue
            pieces.append((start, cut, g)); start = cut
        if start < n: return None
        out = []
        for a, b, g in pieces:
            used_gaps.add(g)
            so = o + 4 * a
            shift_cache[so] = g[0] - so
            out.append((so, x[4 * a:4 * b]))
        return out

    for o, x in list(runs):
        if len(x) >= 16 and S[o:o + len(x)].count(0) >= 0.9 * len(x):
            sh = fshift(o)
            o2 = o + sh
            if T[o2:o2 + len(x)].count(0) < 0.9 * len(x) and (o % 4 == 0):
                parts = split_cave(o, x)
                if parts:
                    i = runs.index((o, x)); runs[i:i + 1] = parts
                    for so, sx_ in parts:
                        log(f"cave 0x{o:x}: piece 0x{so:x} ({len(sx_)} bytes) -> {tgt} 0x{so + shift_cache[so]:x}")
                    continue
            if T[o2:o2 + len(x)].count(0) < 0.9 * len(x):
                seg = seg_of(segS, o)
                # keep the same alignment within a 4 KiB page as the original
                new = free_space(seg, len(x) + 0x1000, o2)
                if new is not None:
                    new = (new & ~0xfff) + (o & 0xfff) if (new & ~0xfff) + (o & 0xfff) >= new else (new & ~0xfff) + 0x1000 + (o & 0xfff)
                    assert T[new:new + len(x)].count(0) == len(x)
                    shift_cache[o] = new - o
                    log(f"cave 0x{o:x} ({len(x)} bytes): mapped place 0x{o2:x} is used in {tgt}; moved to free 0x{new:x} ({seg})")
                else:
                    log(f"cave 0x{o:x}: NO free space found")

    for o, x in runs:
        sh = fshift(o)
        kind_run = "cave" if len(x) >= 16 and S[o:o + len(x)].count(0) >= 0.9 * len(x) else "patch"
        if sh is None:
            problems.append((o, len(x), "run: no mapping")); stats["run-unmapped"] += 1; continue
        o2 = o + sh
        if kind_run == "cave" and T[o2:o2 + len(x)].count(0) < 0.9 * len(x):
            problems.append((o, len(x), "cave not free in target")); stats["cave-occupied"] += 1
        new = bytearray(T[o2:o2 + len(x)])
        a = o & ~3
        for wpos in range(a, o + len(x), 4):
            pw = struct.unpack_from("<I", P, wpos)[0]; sw = struct.unpack_from("<I", S, wpos)[0]
            lo, hi = max(wpos, o), min(wpos + 4, o + len(x))
            if pw == sw:
                continue   # unchanged word: target's own bytes (already copied) are right for the target
            stats["changed-words"] += 1
            pc = f2v(segS, wpos); pc2 = f2v(segT, wpos + sh)
            k, vt = decode(pw, pc)
            nw = pw
            is_code = seg_of(segS, wpos) in ("__TEXT_EXEC", "__PLK_TEXT_EXEC")
            if is_code and k:
                vt2, why = map_target(vt, True)
                if vt2 is None:
                    problems.append((wpos, 4, f"{k}: {why}")); stats["pcrel-fail"] += 1
                else:
                    if k == "adrp":
                        # find the paired imm12 user of the same register
                        rd = pw & 0x1f; full = None
                        for j in range(1, 6):
                            w2 = struct.unpack_from("<I", P, wpos + 4 * j)[0]
                            kk, sc = lo12(w2)
                            if kk and (w2 >> 5) & 0x1f == rd:
                                full = vt + ((w2 >> 10) & 0xfff) * sc; pairpos, pairw, pairsc = wpos + 4 * j, w2, sc; break
                        if full is not None:
                            vt2, why = map_target(full, True)
                            if vt2 is None:
                                problems.append((wpos, 4, f"adrp pair: {why}")); stats["pcrel-fail"] += 1; continue
                            if why != "ok": stats["pcrel-suspect"] += 1; problems.append((wpos, 4, f"adrp pair: {why}"))
                            if (vt2 & 0xfff) % pairsc:
                                problems.append((wpos, 4, "adrp pair: misaligned imm12")); stats["pcrel-fail"] += 1; continue
                            pair_new = (pairw & ~(0xfff << 10)) | ((((vt2 & 0xfff) // pairsc) & 0xfff) << 10)
                            if o <= pairpos and pairpos + 4 <= o + len(x):
                                struct.pack_into("<I", new, pairpos - o, pair_new)
                                P[pairpos:pairpos + 4] = struct.pack("<I", pair_new)  # don't redo it
                            elif pair_new != pairw:
                                problems.append((wpos, 4, "adrp pair imm12 lies outside the run")); stats["pcrel-fail"] += 1
                            stats["adrp-pair"] += 1
                        else:
                            stats["adrp-alone"] += 1
                    try:
                        nw = encode(pw, k, pc2, vt2)
                    except AssertionError:
                        problems.append((wpos, 4, f"{k}: out of range")); stats["pcrel-fail"] += 1; continue
                    stats["pcrel-" + ("ok" if why == "ok" else "suspect")] += 1
                    if why != "ok": problems.append((wpos, 4, f"{k}: {why}"))
            # write the (partial) word
            b = struct.pack("<I", nw)
            for q in range(lo, hi):
                new[q - o] = b[q - wpos]
        # 64-bit kernel pointers inside the patched bytes
        for q in range((o + 7) & ~7, o + len(x) - 7, 8):
            v = struct.unpack_from("<Q", P, q)[0]
            if v >> 32 == 0xfffffff0 and P[q:q + 8] != S[q:q + 8] or (v >> 32 == 0xfffffff0 and seg_of(segS, q) not in ("__TEXT_EXEC", "__PLK_TEXT_EXEC")):
                vt2, why = map_target(v, True)
                if vt2 is None: problems.append((q, 8, f"ptr: {why}")); stats["ptr-fail"] += 1; continue
                struct.pack_into("<Q", new, q - o, vt2); stats["ptr-" + ("ok" if why == "ok" else "suspect")] += 1
        out_runs.append((o2, bytes(new)))

    blob = b"SKR1" + b"".join(struct.pack("<QI", oo, len(xx)) + xx for oo, xx in out_runs)
    log(f"\n{tgt}: wrote {len(out_runs)}/{len(runs)} runs")
    log("stats:", dict(stats))
    log(f"problems ({len(problems)}):")
    pc = collections.Counter(p[2].split(" ")[0] + " " + p[2].split(":")[1].strip().split(" ")[0] if ":" in p[2] else p[2] for p in problems)
    for k, v in pc.most_common(): log(f"  {v:5d}  {k}")
    for p in problems[:25]: log(f"  0x{p[0]:x} {p[1]} {p[2]}")
    return blob


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stock-n69", required=True, help="raw kernelcache.release.n69 (iPhone SE, iOS 10.2.1)")
    ap.add_argument("--stock-target", required=True, help="raw kernelcache.release.n71 or .n71m (iPhone 6s, iOS 10.2.1)")
    ap.add_argument("--delta", required=True, help="the release's skeuse-kernel.delta (n69)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--target", default="target", help="name used in the report, e.g. n71")
    a = ap.parse_args()
    S = open(a.stock_n69, "rb").read()
    T = open(a.stock_target, "rb").read()
    blob = port(S, T, runs(open(a.delta, "rb").read()), a.target)
    with open(a.out, "wb") as f:
        f.write(blob)


if __name__ == "__main__":
    main()
