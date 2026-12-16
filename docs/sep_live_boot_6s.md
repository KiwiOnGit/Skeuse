# Live-SEP tethered boot on iPhone 6s (N71AP) — research

iOS 6.1.4 boots on the 6s and reaches userland (USB + sshd), but with no UI: every AppleKeyStore
call hangs until the live 10.2.1 SEP is loaded (same stall the SE had). `skeuse_seploader` sends the
10.2.1 sepOS, and the SEP ROM only accepts it after turdus's **SEPROM exploit**. So a full boot needs
the SEPROM exploit, which runs inside PongoOS. The question is how to get PongoOS up and drive it.

## What works vs hangs on this phone (N71AP, SecureROM iBoot-2234.0.0.3.3)

| Path | checkm8 | Loads Pongo | SEP exploit | Boots our kernel | On this 6s |
|------|---------|-------------|-------------|------------------|------------|
| `turdusra1n -D` | pf flag 0x1 | no | no | no (pwned DFU only) | **works** |
| gaster `pwn` | own impl | no | no | no | **works** (ramdisk, iBSS/iBEC boot) |
| gaster + our iBSS/iBEC (tools/boot_skeuse_6s.sh) | via gaster | no | no | yes, **no live SEP** | **works** → SEP ROM boot panic if loader on; boots to USB/ssh if loader off |
| `turdusra1n -g` / `-T` | pf flag 0x3 | yes (ROM→Pongo) | yes | `-T` boots | **HANGS at "Checkmate?"**, USB drops (5×) |
| turdus_merula (after `-D`) | uses -D's | **yes (iBSS→iBEC→Pongo)** | **yes** | no — reboots | **works** for block capture |

Key point: the **iBEC→Pongo** path (turdus_merula, after `turdusra1n -D`) loads Pongo and runs the
SEPROM exploit successfully here, every time. Only turdusra1n's **ROM→Pongo** checkm8 variant
(pf flag 0x3, used by `-g`/`-T`) hangs — it bricks USB at re-enumeration after "Checkmate?".
`-D`'s checkm8 (flag 0x1) and gaster's checkm8 both survive, so the chip's checkm8 is fine; the 0x3
shellcode/handoff is what this SecureROM doesn't survive.

## Why the packaged tools don't give a live-SEP boot directly
- `turdusra1n -T -P pteblock` is the intended one-shot boot, but its checkm8 (flag 0x3) hangs here.
- `turdusra1n` **refuses a gaster-pwned DFU** ("Detected pwned DFU mode device, please enter normal
  DFU mode", ERROR_CODE 25), so gaster-pwn + turdusra1n is out.
- `turdus_merula` loads Pongo the working way and does the SEP exploit, but it is a restore/block
  tool: after "Successfully obtained SEPROM code execution" it fetches the block and **reboots**
  (~10 s window). No "boot kernel / leave Pongo up" mode.
- gaster can only `pwn`/`reset`/`decrypt`; it can't boot Pongo.

## PongoOS command set (from turdusra1n/turdus_merula strings)
Shell verbs: `modload`, `ramdisk`, `xargs <args>`, `bootx`, `xfb`, `reset`.
SEP (sep_racer module): `sep payload`, `sep sepfw`, `sep pte` / `sep pte_get` / `sep pwn_pte`
(pteblock, boot_tz0 race), `sep shcload` / `sep shc_get` (shcblock, fwload race), `sep pwn`,
`sep sep_flag 0x8|0x12` (turdus_merula uses `7`/`e`), `sep hash`, `sep manifest`, `sep xargsadd`.

Embedded modules (zstd in the binary; `--show-hash`): Pongo.bin 238128 B, sep_racer 1211568 B,
kpf_tethered 92296 B (our `kpf_noop.bin` base), checkra1n_kpf 92152 B. All overridable:
`--override-pongo/-k`, `--override-sep-racer/-R`, `--override-kpf/-K`, `--override-cpf`.
turdus is a checkra1n derivative; PongoOS + pongoterm are public (checkra1n/pongoOS on GitHub).

## Candidate paths to a live-SEP boot
- **A — own iBEC→Pongo→pongoterm loader (recommended).** `turdusra1n -D` (works) installs the boot
  hook; replicate turdus_merula's iBSS→iBEC→"Pongo data" handoff to boot Pongo, then drive it with a
  pongoterm (built from public PongoOS): `modload sep_racer`; load pteblock + sep im4p; `sep pwn_pte`;
  `sep pwn`; `sep sep_flag`; then DeviceTree + Skeuse kernel + `xargs <bootargs>` + `bootx`.
  Blocker to solve: turdus_merula's exact "Sending Pongo data (131590 B, LZ4)" command over the
  pwned-DFU USB is not plain `irecovery -f`. Self-contained, mostly Mac-side; iterative.
- **B — race turdus_merula's ~10 s live window.** Pongo is up with sep_racer loaded + SEP exploited
  for ~10 s before it aborts. But turdus_merula owns the USB; attaching a second client mid-run is
  fragile. Low confidence.
- **C — custom Pongo / sep_racer via `--override-*`.** Supply a module that, after the exploit, boots
  our DT+kernel instead of dumping the block + rebooting. Most robust result, deepest PongoOS work.
- **D — retry the 0x3 checkm8 differently (cheap first try).** `-b <boot-nonce>`, USB_TIMEOUT /
  RA1N_ABORT_TIMEOUT, a direct USB port vs hub/adapter. Low confidence (SE notes: timeout tuning did
  not fix `-g`); module overrides won't help a pre-Pongo hang.

## State / artifacts
- pteblock + shcblock captured: `turdus/.../block/2811318769324-iPhone8,1-10.2.1-restore-{pte,shc}block2.bin`.
- SEP images: `turdus/.../image4/…-10.2.1-SEP.im4p`, `…-signed-SEP.img4`.
- gaster boot (no live SEP): `tools/boot_skeuse_6s.sh` (keys/make/boot), images in `work/boot_6s/`.
- SEP loader toggle over the SSH ramdisk: `tools/ramdisk_seploader_toggle.sh status|off|on`
  (currently **off** on the phone — turn `on` before a live-SEP boot).

## Display / letterbox (2026-12-16)
Booted to the home screen. Screenshots (via DCIM, measured on the Mac):
- Framebuffer: native **750x1334**. SpringBoard uses it fully (home screen is native, looks right).
- Apps (e.g. Settings, which ships 4" assets): letterboxed to **640x960** (3.5"/480pt), centered —
  55px side bars, 187px top/bottom bars in the 750x1334 frame. NOT the 640x1136 goal.

Root cause: the 6s panel is 375x667pt. iOS 6 UIKit knows only 3.5" (480pt) and 4" (568pt). It does not
recognize 667pt as a 4" screen, so it falls back to the 3.5" base app canvas (640x960) for *all* apps
(even 568h-capable ones) and the window server letterboxes that into the native frame. SpringBoard is
special and draws at the real bounds.

What does NOT move it (tested): SpringBoard per-device plists (N71AP/N69AP/N41AP are identical, no
screen-size keys) and the "640x1136 from N41AP" capability copy are folder-layout only. Skeuse's screen
size comes purely from the display; on the SE the panel physically is 1136 so it "just works".

Why a real 1136 framebuffer is not the route: the 6s has no UI display scaler (unlike 6 Plus), and the
panel timing is fixed 1334, so iBoot/DeviceTree can't present a 1136 framebuffer letterboxed in hardware.

Only viable software route to 640x1136: make UIKit choose the 568pt app canvas; the window server then
letterboxes 640x1136 into the native 1334 frame (same path that already letterboxes the 960 canvas).
That means forcing iOS 6's 4"-mode gate. Open question that decides feasibility: does iOS 6 derive the
app screen size from MobileGestalt (then spoofable by extending libSkeuSECompat's MGCopyAnswer hook with
main-screen-height=1136/width=640/scale=2/class, which only spoofs ProductType+HWModelStr today) or from
GraphicsServices/the framebuffer directly (then per-process spoofing cannot change it). Needs: confirm
the gate, extend+rebuild the armv7s/iOS6 libSkeuSECompat (xcrun can target armv7s-ios6 here, link
untested), inject into apps, retest. Build-and-test cycle, uncertain payoff.

Current practical state: fully usable — native SpringBoard + 640x960 letterboxed apps.
