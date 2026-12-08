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

"""Decode /private/var/tmp/skeuse_swaptrace.<pid>.bin (tools/skeuse_swaptrace.c).

usage: decode_swaptrace.py <file.bin> [frames-to-list] [raw]
With "raw", the listed frames are printed as an event timeline instead of one line each.
Prints frame pacing (interval between SwapEnds), surfaces per swap, how often a swap re-submits the surface
of the swap before it (QuartzCore rendered into a surface the display still held), and SwapWait results.
"""
import struct
import sys
from collections import Counter

NOT_READY = 0xe00002d5
GLD = ['FlushContext', 'FlushObject', 'PresentFramebufferData', 'FinishContext', 'WaitForContext', 'TestObject',
       'FinishObject', 'WaitForObject', 'UpdateDrawFramebuffer', 'ClearFramebufferData', 'DiscardFramebuffer']
GLD_SHORT = ['F', 'Fo', 'P', 'Fin', 'Wc', 'To', 'Fino', 'Wo', 'U', 'C', 'D']
KIND = {1: 'BEGIN', 2: 'LAYER', 3: 'END', 4: 'WAIT', 5: 'SUBMIT', 7: 'SWAPWAIT', 8: 'VSYNC'}


def gld_name(a, short=False):
    w = a & 0xff
    return (GLD_SHORT if short else GLD)[w] if w < len(GLD) else f'gld{w}'


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    b = open(sys.argv[1], 'rb').read()
    magic, ver, numer, denom, nev, esz, slide, _ = struct.unpack_from('<8I', b, 0)
    if magic != 0x52545753 or esz != 24:
        sys.exit('not a swaptrace file')
    ms = numer / denom / 1e6
    evs = []
    for i in range(nev):
        tl, th, kind, a, b2, c = struct.unpack_from('<6I', b, 32 + i * 24)
        if not kind:
            break
        evs.append(((th << 32 | tl) * ms, kind, a, b2, c))
    t0 = evs[0][0] if evs else 0
    frames, waits, cur = [], [], None
    pend_sub, last_wait = [], None      # submits / last SwapWait since the previous SwapBegin
    pend_gld, pend_raw = [], []         # gld* calls and every event since the previous SwapBegin
    swaits, vsyncs = [], []
    for t, kind, a, b2, c in evs:
        k = kind & 0xff
        if k in (2, 3) and cur:             # SetLayer / SwapEnd belong to the swap they follow
            cur['raw'].append((t - t0, kind, a, b2, c * ms))
        else:
            pend_raw.append((t - t0, kind, a, b2, c * ms))
        if k == 5:
            pend_sub.append((t - t0, a, b2, c * ms))
            continue
        if k == 6:
            pend_gld.append((t - t0, a, b2, c * ms))
            continue
        if k == 7:
            swaits.append((t - t0, (kind >> 8) & 0xff, a, b2, c * ms))
            continue
        if k == 8:
            vsyncs.append((t - t0, a, b2))
            continue
        if k == 1:
            cur = {'t': t - t0, 'id': a, 'ret': b2, 'layers': [], 'end': None, 'end_ms': 0,
                   'subs': pend_sub, 'gld': pend_gld, 'raw': pend_raw,
                   'render': (t - t0 - last_wait) if last_wait is not None else None}
            pend_sub, last_wait, pend_gld, pend_raw = [], None, [], []
            frames.append(cur)
        elif k == 2 and cur:
            cur['layers'].append(((kind >> 8) & 0xff, a, b2))
        elif k == 3 and cur:
            cur['end'] = t - t0
            cur['end_ret'] = a
            cur['end_ms'] = c * ms
        elif k == 4:
            waits.append((t - t0, a, b2, c * ms, bool(kind & 0x10000)))
            last_wait = t - t0
    done = [f for f in frames if f['end'] is not None]
    print(f'{len(evs)} events, {len(done)} swaps over {(evs[-1][0] - t0) / 1000 if evs else 0:.1f} s, slide {slide:#x}')
    iv = [done[i + 1]['end'] - done[i]['end'] for i in range(len(done) - 1)]
    busy = [x for x in iv if x < 100]          # gaps >= 100 ms are idle (nothing animating)
    if busy:
        s = sorted(busy)
        print(f'intervals while animating (<100 ms): n={len(s)}  median {s[len(s) // 2]:.1f} ms  '
              f'p90 {s[int(len(s) * .9)]:.1f}  max {s[-1]:.1f}')
        buckets = Counter()
        for x in busy:
            buckets['<12' if x < 12 else '12-21 (1 vsync)' if x < 21 else '21-29' if x < 29
                    else '29-38 (2 vsync)' if x < 38 else '38-55 (3 vsync)' if x < 55 else '55-100'] += 1
        for k in ('<12', '12-21 (1 vsync)', '21-29', '29-38 (2 vsync)', '38-55 (3 vsync)', '55-100'):
            print(f'   {k:16s} {buckets[k]:5d}')
    surf = [tuple((l, s) for l, s, _ in f['layers'] if s) for f in done]
    same = sum(1 for i in range(1, len(surf)) if surf[i] and set(surf[i]) & set(surf[i - 1]))
    print(f'swaps re-using a surface of the previous swap: {same} of {len(surf) - 1}')
    print('surface use:', dict(Counter(s for f in surf for _, s in f)))
    print('layers used:', dict(Counter(l for f in done for l, _, _ in f['layers'])),
          ' null-surface SetLayer calls:', sum(1 for f in done for _, s, _ in f['layers'] if not s))
    print('SwapBegin/End errors:', sum(1 for f in frames if f['ret']), sum(1 for f in done if f.get('end_ret')))
    if done:
        e = sorted(f['end_ms'] for f in done)
        print(f'time inside SwapEnd: median {e[len(e) // 2]:.2f} ms  max {e[-1]:.2f} ms')
    wr = Counter('ok' if r == 0 else 'NotReady' if r == NOT_READY else hex(r) for _, _, r, _, _ in waits)
    print(f'SwapWait calls: {len(waits)}  results {dict(wr)}  nonblocking-flag {sum(1 for w in waits if w[4])}'
          f'  max {max((w[3] for w in waits), default=0):.2f} ms')
    subs = [x for f in done for x in f['subs']]
    if subs:
        print(f'\nGPU submits (IOAccelCommandQueueSubmitCommandBuffers): {len(subs)}  errors '
              f'{sum(1 for x in subs if x[2])}  >=1.5 ms: {sum(1 for x in subs if x[3] >= 1.5)}  '
              f'max {max(x[3] for x in subs):.2f} ms')
        for name, sel in (('slow frames (SwapWait->SwapBegin > 2 ms)', lambda f: f['render'] is not None and f['render'] > 2),
                          ('fast frames (<= 2 ms)', lambda f: f['render'] is not None and f['render'] <= 2)):
            fs = [f for f in done if sel(f)]
            if not fs:
                continue
            n = sorted(len(f['subs']) for f in fs)
            tot = sorted(sum(x[3] for x in f['subs']) for f in fs)
            rend = sorted(f['render'] for f in fs)
            print(f'  {name}: {len(fs)}  render median {rend[len(rend) // 2]:.2f} ms  submits/frame median '
                  f'{n[len(n) // 2]}  time in submits median {tot[len(tot) // 2]:.2f} ms  max {tot[-1]:.2f}')
    else:
        print('\nno GPU submit events (Metal hook not active)')
    if swaits:
        tm = sorted(x[4] for x in swaits)
        print(f'\nblocking SwapWait calls: {len(swaits)}  flags {dict(Counter(x[1] for x in swaits))}  '
              f'median {tm[len(tm) // 2]:.2f} ms  max {tm[-1]:.2f}  total {sum(tm):.0f} ms')
    if len(vsyncs) > 1:
        iv = sorted(vsyncs[i + 1][0] - vsyncs[i][0] for i in range(len(vsyncs) - 1))
        gaps = Counter(vsyncs[i + 1][1] - vsyncs[i][1] for i in range(len(vsyncs) - 1))
        print(f'vsync ticks to CA: {len(vsyncs)} ({sum(1 for v in vsyncs if v[2])} filled by skeuse_ca_flush)  '
              f'interval median {iv[len(iv) // 2]:.2f} ms  p10 {iv[len(iv) // 10]:.2f}  p90 {iv[int(len(iv) * .9)]:.2f}'
              f'  counter steps {dict(gaps)}')
    glds = [x for f in done for x in f['gld']]
    if glds:
        print(f'\nGL plugin calls (gld*): {len(glds)}')
        for w in sorted(set(x[1] & 0xff for x in glds)):
            xs = [x for x in glds if x[1] & 0xff == w]
            tm = sorted(x[3] for x in xs)
            extra = ''
            if w == 0:
                pc = Counter({0: 'no CB', 1: 'CB', 2: 'enc only', 3: 'CB+enc'}[(x[1] >> 16) & 3] for x in xs)
                extra = f'  pending at call: {dict(pc)}'
            elif w in (1, 5, 6, 7):
                extra = f'  object types: {dict(Counter((x[1] >> 8) & 0xff for x in xs))}'
            print(f'  {gld_name(w):24s} {len(xs):6d}  median {tm[len(tm) // 2]:.2f} ms  max {tm[-1]:.2f}  '
                  f'nonzero ret {sum(1 for x in xs if x[2])}{extra}')
        for name, sel in (('slow', lambda f: f['render'] is not None and f['render'] > 2),
                          ('fast', lambda f: f['render'] is not None and f['render'] <= 2)):
            fs = [f for f in done if sel(f)]
            if fs:
                c = Counter(gld_name(x[1], True) + ('+' if (x[1] & 0xff) == 0 and (x[1] >> 16) & 1 else '')
                            for f in fs for x in f['gld'])
                print(f'  per {name} frame (avg): ' + '  '.join(f'{k} {v / len(fs):.2f}' for k, v in sorted(c.items())))
    else:
        print('\nno gld* events (GL plugin hook not active)')
    nlist = int(sys.argv[2]) if len(sys.argv) > 2 else 120
    if len(sys.argv) > 3 and sys.argv[3] == 'raw':
        print(f'\nevent timeline for the first {nlist} swaps (ms since that swap\'s previous SwapBegin)')
        for f in done[:nlist]:
            base = f['raw'][0][0] if f['raw'] else f['t']
            print(f'--- swap {f["id"]} @ {f["t"]:.1f}')
            for t, kind, a, b2, c in f['raw']:
                k = kind & 0xff
                if k == 6:
                    pend = ' CB' if (a & 0xff) == 0 and (a >> 16) & 1 else ''
                    d = f'gld{gld_name(a)} arg1={(a >> 8) & 0xff:#x}{pend} ret={b2:#x} {c:.2f} ms'
                elif k == 5:
                    d = f'SUBMIT n={a} ret={b2:#x} {c:.2f} ms'
                elif k == 2:
                    d = f'LAYER {(kind >> 8) & 0xff} surf={a} flags={b2:#x}'
                elif k == 7:
                    d = f'SWAPWAIT(blocking) id={a} flags={(kind >> 8) & 0xff:#x} ret={b2:#x} {c:.2f} ms'
                elif k == 8:
                    d = f'VSYNC counter={a:#x}{" (filled)" if b2 else ""}'
                elif k == 4:
                    d = f'WAIT id={a} ret={"NotReady" if b2 == NOT_READY else hex(b2)} {c:.2f} ms'
                else:
                    d = f'{KIND.get(k, k)} {a} {b2:#x}'
                print(f'   {t - base:8.2f}  {d}')
        return
    print(f'\nfirst {nlist} swaps: t(ms)  +dt  swap_id  layer:surface[flags]  SwapEnd ms  render ms  submits(ms each)')
    prev = None
    for f in done[:nlist]:
        dt = f['end'] - prev if prev is not None else 0
        prev = f['end']
        ls = ' '.join(f'{l}:{s}[{fl:#x}]' for l, s, fl in f['layers'])
        rd = f'{f["render"]:.2f}' if f['render'] is not None else '-'
        sb = ' '.join(f'{x[3]:.1f}' for x in f['subs'])
        gl = ' '.join(gld_name(x[1], True) + ('+' if (x[1] & 0xff) == 0 and (x[1] >> 16) & 1 else '')
                      for x in f['gld'])
        print(f'{f["t"]:9.1f} {dt:+7.1f}  {f["id"]:6d}  {ls:30s} {f["end_ms"]:.2f}  {rd:>6}  [{sb}]  {gl}')


if __name__ == '__main__':
    main()
