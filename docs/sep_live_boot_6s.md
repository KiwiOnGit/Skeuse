# Live-SEP tethered boot on iPhone 6s (N71AP) — research

**iOS 6.1.4 boots to the home screen on N71AP** with a live SEP and working touch. See the [hardware test summary](kernel_6s.md#tested). The early results below document the issues encountered before the first successful boot.

## Initial boot tests

The first attempts reached userland (USB + sshd) without a UI. Every AppleKeyStore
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

### Mechanism RESOLVED (2026-12-16, live-device probe)
Built a tiny armv7s/iOS6 constructor dylib (dlopen libMobileGestalt + GraphicsServices, dlsym the
getters) and ran it on-device via DYLD_INSERT_LIBRARIES. Gotchas for future probes: binaries must sit on
the **root volume** (/private/var/tmp is noexec -> mmap EPERM on __TEXT), link against tools/compat_tbd
(SDK libSystem.tbd has no armv7s slice), and build with -fno-builtin (else printf->puts, not in stubs).
Live results:
- `GSMainScreenSize()` = **750 x 1334** (GraphicsServices reports the true framebuffer).
- MobileGestalt `main-screen-height` / `-width` / `-class` = **null**; only `main-screen-scale`=2 and
  `ProductType`=iPhone8,1 resolve.

So the MG route is a DEAD END: the keys are null and nothing reads them for layout; the author's own note
(port_rootfs_6s.py:117) says iOS 6 takes the screen size from the display. skeuse_mghelper10 is the stock
iOS 10 MobileGestaltHelper binary, not an editable source. The real lever is **GSMainScreenSize** (read by
UIKit *inside the dyld shared cache*): it returns 667pt, iOS 6's 4"-gate doesn't recognize 667 as a known
4" height, so every app (even 568h-capable) falls to the 480pt/640x960 canvas.

Why per-app injection can't fix it: UIKit's GSMainScreenSize call is intra-shared-cache (direct branch, no
stub), so model5-style symbol rebinding of the app/standalone binary cannot catch it. backboardd does NOT
import GSMainScreenSize (it drives the compositor via IOMobileFramebufferOpen + CADisplay = the physical
1334); SpringBoard DOES import GSMainScreenSize/GSMainScreenPointSize + the kGSMainScreen* keys.

Only clean route to 640x1136: **patch GSMainScreenSize in the dyld shared cache to report 640x1136.**
Because backboardd's compositor stays on the physical 1334 (it uses IOMFB/CADisplay, not GSMainScreenSize),
the panel still fills correctly and composites each UI surface centered with black bars -> apps become
640x1136 letterboxed (99px top/bottom, 55px sides). TRADEOFF: this is global, so SpringBoard's UIKit also
goes 1136 (home screen letterboxed too). Possible mitigation to preserve the native home: additionally
inject a SpringBoard-only shim that rebinds SpringBoard's own GSMainScreenSize import back to 1334 (may be
partial, since UIKit-in-cache inside SpringBoard would still see the patched 1136). Needs: locate+patch
GSMainScreenSize in the armv7s cache, re-deploy (cs_enforcement_disable lets a modified cache load),
on-device retest + bbox measure. Reboot-recoverable if the UI breaks.

### Cache patch APPLIED (2026-12-16) — awaiting reboot to test
Patched GraphicsServices in the armv7s dyld shared cache (device + the identical iPhone5 restore cache)
to report 640x1136. Both getters return their CGSize via an sret pointer in r0 (confirmed by disasm;
clang armv7s-ios6 uses sret for a 2-float struct return, not s0/s1 HFA). Two code patches, 22 bytes each,
each rewriting the function entry to a leaf that stores the constants and `bx lr`:

- helper@vm 0x34c97c88 (fileoff 0x4c97c88), tail-called by GSMainScreenSize -> store {640.0, 1136.0}:
  orig `90b5044647f2a610c0f2685001af784490ed0b0ab5ee`
  new  `40f20001c4f22041016040f20001c4f28e4141607047`
  (movw/movt r1=0x44200000=640f; str [r0]; movw/movt r1=0x448E0000=1136f; str [r0,#4]; bx lr)
- GSMainScreenPointSize@vm 0x34c97dfc (fileoff 0x4c97dfc) -> store {320.0, 568.0}:
  orig `b0b547f232050446c0f2685502af7d4495ed0b0ab5ee`
  new  `40f20001c4f2a031016040f20001c4f20e4141607047`

Left alone: GSMainScreenScaleFactor (=2.0, correct), Orientation, and the runtime-populated dims global
(lazyinit still runs via the ScaleFactor/PointSize init check, so scale is set). backboardd is untouched
and still drives the compositor off IOMobileFramebuffer/CADisplay = physical 1334, so surfaces composite
centered with black bars. Expected after reboot: apps (and SpringBoard) render 640x1136, letterboxed
99px top/bottom + 55px sides in the 750x1334 panel.

Must reboot (tethered) to load: the dyld shared region is built once at boot and shared physical pages
persist, so a respring will NOT pick up the on-disk change. Revert = write the orig bytes back at the two
fileoffsets (backups in scratchpad backup/*.bin). SSH survives even if the UI doesn't (sshd doesn't use
GraphicsServices), so a bad patch is recoverable: revert + reboot. Tooling: dyld2.py (cache parser),
mkpatch.py (patch builder+verifier) in the scratchpad.

Prior state (pre-patch): fully usable — native SpringBoard + 640x960 letterboxed apps.

### GSMainScreenSize patch was the WRONG layer (2026-12-16, tested live)
Applied the patch, tethered-rebooted. GraphicsServices did NOT crash; the UI came up and both home
screen and apps rendered at 1136. BUT two bugs proved the approach wrong:
- Home + apps letterboxed to 1136, but the 99px top/bottom bars showed flashing garbage (not cleared).
- Touch was offset / didn't line up with the UI.
Cause: changing GSMainScreenSize told the WHOLE system the screen is 320x568pt, but the panel AND the
touch digitizer are still 375x667pt. UIKit then draws a 568pt surface believing it's the full screen, so
it applies NO letterbox transform (bars uncleared) and interprets 667pt touch events in 568pt space
(offset). The pre-patch 960 letterbox works precisely because UIKit KNOWS the real screen is 667pt and
does a proper letterbox of a 480pt app into it (black bars + touch transform handled by UIKit/WindowServer).
Reverted the cache (originals restored on disk; next boot = stock 960 state).

Correct target: keep the real screen = 667pt (GSMainScreenSize untouched) and make UIKit pick a 568pt
APP CANVAS instead of 480pt. Then UIKit letterboxes 1136 the same proven way it letterboxes 960 today ->
black bars + working touch for free, and the native home screen is preserved. Next: locate UIKit's
canonical-canvas / "is 4-inch" gate in the cache (the 480-vs-568 decision) and patch that, NOT the screen
size. Open: does that gate key off GSMainScreenSize height, MobileGestalt main-screen-class/height, or a
Default-568h launch-image capability — determines the minimal patch.

## RESOLVED: full-screen via per-app UIScreen swizzle (2026-12-16)

The 1136-letterbox idea above was dropped. The user chose full-screen ("use as much screen as
possible"), not a 568pt-canvas letterbox. iOS 6 has no "568pt app letterboxed into a 667pt screen"
code path at all, so there is no canonical-canvas gate to patch; and forcing the screen to report 568pt
(the GSMainScreenSize cache patch) was tested and reverted — it garbled the compositor (uncleared bars)
and offset touch, because the panel and digitizer stay 375x667pt.

What works (verified on real hardware): a per-process ObjC method swizzle, installed in a constructor
before UIApplicationMain, of `-[UIScreen bounds]` -> {0,0,375,667} and `-[UIScreen applicationFrame]` ->
{0,20,375,647}. The window is then created genuinely full-screen, so UIKit applies no letterbox
transform and touch is correct (the real screen size is never changed). ObjC swizzling — not symbol
rebinding like skeuse_model5 — is required because UIKit's own `-[UIScreen bounds]` calls live inside the
dyld shared cache, and rebinding cannot catch intra-cache calls; a swizzled IMP is dispatched for all
callers. ABI note: on armv7s a CGRect return is sret (hidden pointer in r0, `vst1.32 {d16,d17},[r0]`),
not an s0-s3 HFA. Native SpringBoard is preserved automatically (its UIScreen bounds are already 375x667,
so the swizzle is a no-op there).

First proven on-device as a stand-alone CydiaSubstrate tweak
(`/Library/MobileSubstrate/DynamicLibraries/SkeuseFullScreen.dylib`, filter Bundles = com.apple.UIKit):
full-screen apps, native home preserved, correct touch, across a cold tethered boot (auto-loaded into
~12 apps).

**Settings → Skeuse → Full-Screen Apps** defaults to on. Turning it off restores the 320×480 pt
iOS 6 app layout with black borders. SpringBoard stays at 375×667 pt. Calculator and Notes keep
their 568 pt layouts in both modes so their artwork loads. Quit and reopen an app to apply the
change, or choose Respring and confirm. No reboot is needed.

The tweak reads the `fullscreen` boolean directly from
`/var/mobile/Library/Preferences/com.skeuse.enhancements.plist` at launch because sandboxed
apps look in their own container with CFPreferences. The Respring button restarts SpringBoard
from Settings after synchronizing preferences. On N71AP, turning the switch off and respringing
brought Settings back with black borders. Calculator and Notes worked in that mode. Switching
back on and respringing restored full-screen Settings. Neither change required a reboot.

Baked into the build as a stand-alone Substrate tweak: sources `tools/skeuse_fullscreen.c`,
`tools/skeuse_respring.m` and `tools/skeuse_weather_layout.m` -> built by
`tools/build_fullscreen.sh` into `deploy/fullscreen/SkeuseFullScreen.{dylib,plist}` -> installed into the
rootfs by `tools/port_rootfs_6s.py` (new `fullscreen()` step) at `/Library/MobileSubstrate/DynamicLibraries/`.
6s-only: the dylib hard-codes 375x667pt, so `port_rootfs_6s.py` (the 6s hardware step) is the only installer
and it never ships on the SE. Off switch: `/private/var/tmp/skeuse_no_fullscreen`; log:
`/private/var/tmp/skeuse_fullscreen.log`. **Verified** 2026-12-16 from a clean tethered cold boot with this
built tweak live: Settings and Stocks render full-screen on a real tap; the log shows it auto-loading into
SpringBoard (no-op), MobilePhone, MobileMail and UIKit daemons.

DO NOT fold this into libSkeuSECompat. That was tried and VERIFIED NOT TO WORK: libSkeuSECompat is injected
by `com.skeuse.substrate.plist`'s global `launchctl setenv DYLD_INSERT_LIBRARIES` plus a few apps'
`LSEnvironment`, which reaches daemons and a couple of named apps but NOT the apps SpringBoard launches
(Settings/Compass/Stocks got no module constructor at all). Substrate's own `com.apple.UIKit` bundle filter
injects every UIKit app, which is why the stand-alone tweak reaches them and a libSkeuSECompat module does
not. Also rejected: a MobileGestalt ProductType device gate inside the tweak -- `MGCopyAnswer` returns no
ProductType inside sandboxed apps, so the gate silently skipped full-screen for exactly those apps while
passing in unsandboxed CLI tools (`uiopen`); the 6s-only install is the guard instead. (Testing gotcha:
apps launched over SSH via `uiopen`/`sbdidlaunch` do NOT take SpringBoard's env/tweak path, so their log
absence is a test artifact -- only a real home-screen tap reproduces the launch faithfully.)

Blacklist (kept letterboxed): empty now. Calculator and MobileNotes were both here but are RESOLVED via
the 4" (568pt) shim (see below); the blacklist mechanism is kept for any future app that needs plain
letterboxing. Compass and Cydia function but don't expand (their own fixed layouts); that is cosmetic,
not a crash. The back camera being upside-down is also RESOLVED (see below).

## RESOLVED: back camera upside-down via per-device rear rotate180 (2026-12-16)

The back-camera preview (and SW-JPEG stills) came up rotated 180deg on the 6s. It is NOT a config issue:
tested live, rotating the rear `SensorOrientation`/`PreviewVideoRotationDegrees` in
`MediaToolbox.framework/N69/AVCaptureSession.plist` had no effect (mediaserverd reloaded, still upside
down), and the `n71ap` DeviceTree carries no rear-camera orientation property (only gyro/accel/compass/
display do). Apple's own `H6ISP.mediacapture` is arm64 and unusable from the 32-bit iOS 6 userland, so the
port drives the A9 ISP with its own 32-bit armv7s plugin, `tools/ondevice/h6isp_mediacapture.c`. That
plugin's `convert_nv12_to_bgra()` hardcoded the rear channel (0) to `rotate180=1` -- correct for the SE
(N69: rear IMX247 mounted 180deg vs the N41 IMX145 it was first ported from), wrong for the 6s (N71: rear
module mounted the other way).

Fix: `rear_needs_rotate180()` probes `sysctl hw.model` (N71AP/N71mAP) and `hw.machine` (iPhone8,1) at
runtime -- sysctl works in the unsandboxed mediaserverd, unlike the MobileGestalt gate that failed for the
display work -- and drops the rear rotation only on the 6s boards, defaulting to the proven N69 behaviour
everywhere else (so it is no-regression on the SE and self-correcting from one shared binary; the 6s
inherits the SE rootfs, so no `port_rootfs_6s.py` change is needed). Required adding `_sysctlbyname` to the
`tools/ondevice/tbd/libSystem.tbd` link stub. Front camera path is unchanged (`rotate180=0` already).
Verified live: device reported `N71AP` / `iPhone8,1`, user confirmed the back camera is right-way-up.
Also confirmed right-way-up on an `N71mAP` (TSMC) unit, so the per-device gate reads both 6s boards
correctly.

## RESOLVED: Compass white background via plain Background@2x.png (2026-12-17)

Compass opened full-screen with a working dial, heading and location, but the wood-grain background
rendered white. `Compass.app` ships only `Background-568h@2x.png` (640x1136, the 4" asset). UIKit
appends the `-568h` suffix only on 568pt-tall screens; the 6s is 667pt, so the lookup for
`Background@2x.png` found no file and the image came up nil -> white.

Fix: `prepare_se_rootfs.sh` step 5b1 copies the bundle's own `Background-568h@2x.png` to a plain
`Background@2x.png`. The SE (568h) still prefers its `-568h` variant so this is a no-op there, and the
6s now finds the plain asset. Verified live on the 6s: the 640x1136 asset autoresizes to fill the
750x1334 screen (nib image view fills), no white edges, background renders correctly.

## RESOLVED: Calculator "giant 0" via a per-app 4" (568pt) screen shim (2026-12-17)

Calculator rendered as a single giant display "0" on black -- no keypad, no buttons, no display
background. Root cause: iOS 6's Calculator is the iPhone-5-era 4" build. Its keypad/background art
(`basicKeypad-568h@2x.png`, `Default-568h@2x.png`, every `NBasicPressed-568h@2x.png`, the operator
glyphs, etc.) ships ONLY as `-568h@2x` -- there is no base `@2x` keypad art at all. The binary loads it
via UIKit's `_deviceSpecificImageNamed:` (same helper as Compass), which appends the `-568h` suffix only
when the screen is 568pt tall. Calculator was blacklisted from the full-screen hook, so it fell back to
the 480pt letterbox; UIKit then never appended `-568h`, every image came back nil, and only the display
label drew -- the "giant 0".

Three options considered: (a) base `@2x` art copies like Compass -- loads art but at the wrong geometry,
since the art is laid out for 568pt; (b) un-blacklist to the real 667pt panel -- art still nil (no base
names) and layout wrong; (c) report a 568pt screen to just this process so `_deviceSpecificImageNamed:`
appends `-568h`, the native art loads, AND the layout code positions the keypad at the exact 568pt
geometry the art was cut for. (c) is the faithful fix: Calculator renders as a pixel-perfect iPhone 5
Calculator in a 320x568pt window, centred/letterboxed on the 6s panel.

Implementation: `tools/skeuse_fullscreen.c` gains a `kFourInch` table (app path -> width,height)
parallel to the blacklist. A matched process gets `-[UIScreen bounds]`/`applicationFrame` swizzled to
that size (Calculator 320x568) instead of the generic 375x667; everyone else is unchanged. This is a
per-process UIScreen swizzle only -- the compositor and framebuffer are untouched -- unlike the global
`GSMainScreenSize` 568pt force that garbled the compositor and offset touch (reverted). Verified live on
the 6s from a real home-screen launch: full keypad + display render correctly, no compositor garble, and
touch maps to the buttons (7 x 8 = 56 confirmed by the user). Off switch and install path are unchanged
(6s-only via `port_rootfs_6s.py`).

## RESOLVED: MobileNotes crash-to-home via the same 4" (568pt) shim (2026-12-17)

MobileNotes crashed straight back to the home screen on launch. ReportCrash is itself broken on this port
(its own crash reports are the newest thing in /Library/Logs/CrashReporter, and app crashes leave no
report), so the reason was captured with a throwaway Notes-only Substrate tweak that set an
NSSetUncaughtExceptionHandler + signal handlers and redirected the app's stderr to a log. It was not an
ObjC exception but a C assert:

    Assertion failed: (ret != nil), function _imageForStyle,
    file /SourceCache/MobileNotes/MobileNotes-511/NotesBackgroundView.m, line 31

Same -568h family as Compass/Calculator. NotesBackgroundView loads its art via `_deviceSpecificImageNamed:`
and the list-style `LS*` backgrounds (LSbody, LSedgeTop, LSgrad*, LStop bar, LSSearchBar) ship ONLY as
`-568h@2x`. Blacklisted -> 480pt letterbox -> UIKit never appended `-568h` -> the lookup returned nil ->
`_imageForStyle` asserts `ret != nil` -> abort. (Unlike Calculator, which just drew blank, Notes hard-asserts.)

Fix: move MobileNotes from the blacklist into the `kFourInch` table at 375x568. UIKit then appends `-568h`,
the art resolves, the assert passes, and Notes renders. Verified live: list, "No Notes", opening/typing/
saving a note all work. Width choice (shipped 375pt): 375pt (full panel width) makes Notes fill the screen
like every other app -- in keeping with this port's full-screen-over-letterbox goal -- at the cost of a
black gap behind the list's + button, because Notes hardcodes its list content to 320pt wide. 320pt was
tried: it renders pixel-perfect with a complete title bar but is letterboxed with black margins all round,
which the user judged worse than the single + gap. The on-screen keyboard sits a little left of centre in
either width; full-width was chosen for the look, not to fix that. Flipping back to 320pt is a one-line
change to the `kFourInch` table. A user-selectable display app / .deb was considered and set aside (no
PreferenceLoader on the port; a from-scratch GUI app was disproportionate).

## RESOLVED: Bluetooth via the 6s's own firmware and BlueTool scripts (2026-12-18)

BTServer crashed in its `BT PowerMgr` thread (SIGSEGV) about every 12 seconds, and Settings could not switch
Bluetooth on. iOS 6 BlueTool runs `/etc/bluetool/<product-id>.{boot,init,deepsleep}.script`, where the name is
the device tree's `/product/product-id` in hex (the same key MobileGestalt's board table uses). The overlay
only has the SE's two ids (62374b79... N69AP, bd44635a... N69uAP) and the SE's BCM43452A2 ("Hans")
firmware, so on the 6s no script ran and the chip was never set up.

The 6s has a BCM4350C5 in an Albarossa module (its Wi-Fi firmware is `C-4350__s-C5/albarossa.trx`;
`skeuse_wifiloader` loads `P-albarossa_M-BLMA_V-m__m-5.5.txt` on the test phone, `V-m` = Murata). iOS 10.2.1's
BlueTool (the same file in the 6s and SE IPSWs) carries the HCDs for every board, back to back, each ending in
the `LAUNCH_RAM` command (`4e fc 04 ff ff ff ff`): Albarossa Murata at 0x2227cc (78093 bytes) and Albarossa
USI at 0x2358da (78094). Scanning for those chains finds the SE's three at exactly the offsets
prepare_se_rootfs.sh uses.

Fix, in `port_rootfs_6s.py` (step 8): both Albarossa HCDs, and the SE's scripts (iOS 10 BlueTool's own
template) with the Murata HCD, as `58d9c8f15fe9815df57e1e03ee6c1c54214bcbe2.*` (N71AP; read on the live phone
and from DeviceTree.n71ap) with `cf6ae0d725548493801a64450abffb4626a6dc34.*` (N71mAP, from DeviceTree.n71map)
linking to them. Like the SE's, the script always loads the Murata build: the module vendor is only known to
the running Wi-Fi driver.

On N71AP with the Murata module, Bluetooth worked in Settings and BTServer stopped crashing
after the files were copied over SSH and BlueTool and BTServer restarted. The device owner also
confirmed Bluetooth audio playback. The build step produced byte-identical files on a test tree.
N71mAP, the USI module and a full SkeuseManager build remain untested.

## RESOLVED: no linen in the app switcher, folders and Notification Center (2026-12-18)

The app switcher tray was black, open folders had no linen behind them, and Notification Center was
see-through. The iOS 6 base (the iPhone 5's 6.1.4) ships SpringBoard's full-screen art only as
`-568h@2x` (`FolderSwitcherBG`, `BulletinListLinen`, `BuddyLinen`, `DefaultCameraUI`, `logoFlareAnim_*`).
SpringBoard names it through `SBModifiedFullscreenImageNameForName`, which on the 6s asks for
`<name>-667h-375w@2x`, not `-568h` or the plain name. Plain `@2x` links (the Compass fix) changed nothing.
The cause was found with a throwaway ASL reader (asl_search for Sender=SpringBoard; the phone has no syslog
file), which showed `SBCreateResourceImageWithoutCaching ... Could not open image
"FolderSwitcherBG-667h-375w@2x" in the SpringBoard bundle`, then `Unable to create linen strip index`.

Step 9 of `port_rootfs_6s.py` links the 6s names to the stock artwork, with two exceptions.
The original links restored the linen, but the 640 px switcher left black bars on both sides
and Notification Center stretched its last row below 1136 px.

- `FolderSwitcherBG` grows from 640×834 to 750×834 px. Mirroring 55 px at each edge keeps the
  centre intact. Both 6s filenames use the same expanded resource.
- `BulletinListLinen` grows from 1136×1136 to 1334×1334 px. The extra 198 rows reuse the bottom
  weave with a brightness adjustment to continue the gradient.

The build generates these from the iOS 6.1.4 files in the staged rootfs. It checks the original
hashes before decoding the two CgBI resources. Unknown versions keep the original links.
The same step still adds the plain `Background@2x.png` alias for Compass.

On an existing installation, replacing the links and respringing alone left the old bitmaps
on screen. Move only `FolderSwitcherLinen.0.cpbitmap` through `FolderSwitcherLinen.4.cpbitmap`
and `BulletinListLinen-667h-375w.cpbitmap` out of
`/var/mobile/Library/Caches/com.apple.springboard.sharedimagecache/Persistent/` before
respringing. SpringBoard regenerates them on startup.

Verified on N71AP in portrait on 18 December 2026. After the cache refresh, screenshots showed
edge-to-edge switcher linen and uninterrupted texture down to the Notification Center grabber.
Folder views, landscape and a fresh install were not retested with these textures.

## Lock-screen camera grabber on the 6s

On the 375 pt lock bar, the unlock track spanned x=47–279 pt and the camera grabber
started at x=271 pt. The layout hook moves the existing grabber to x=298 pt, leaving
a 19 pt gap and matching the track's left margin. It runs after SpringBoard's layout
and applies to the observed 6s lock bar geometry. The Full-Screen Apps setting
applies to apps and has no effect on the lock bar.

Before and after measurements on N71AP confirmed the overlap and the corrected frame. Swiping up
from the new position opened Camera on the test phone.

## Weather layouts on the 6s

Weather uses fixed offsets for its text, forecast rows and buttons. In full-screen mode
`skeuse_weather_layout.m` lays out each `BeltCityView` at 320×512 pt and scales that card
uniformly to 375×600 pt inside the 375×611 pt page. The city pager and page indicators
keep their original 6s geometry. With Full-Screen Apps off, Weather uses the iPhone 5
layout at 320×568 pt because the 320×480 pt layout lacks the day and night glass artwork.
This is taller than the 320×480 pt layout used by most apps with Full-Screen Apps off.
The full-screen card transform only runs on the 375 pt page.

In Notification Center the host was already 375 pt wide, but the forecast and its background
remained 316 pt wide. When SpringBoard loads the Weather widget, the tweak lets both views
use 371 pt with the same 2 pt inset as Stocks. The widget lays out its own day and week views.
The change is independent of the app display setting. The weather data provider is unchanged.

On N71AP, screenshots confirmed the full-width weekly widget and the aligned full-screen
forecast. City swipes and the hourly forecast control worked. View measurements confirmed
the 320×568 pt Weather window and the unscaled 320×512 pt card in native mode.

## Microphone on N71AP

**Voice Memos recording and playback work on the iPhone 6s running iOS 6.1.4.** This was
verified on 18 December 2026. Rebuild the IPSW with the updated 6s tools on macOS to include
the fix. SkeuseManager can reuse an older cached image after a tools-only change.

The SE overlay's VirtualAudio.r10 uses the N42 slot in its product table to match the N69 prefix
and select the iPhone 5 audio routes. With no N71 match, the kernel exposed the CS42L71 input
stream but recording sessions failed to activate with `nohw`. Step 5 of `port_rootfs_6s.py` changes
the prefix at 0x20d3d9 to N71 and re-signs the plugin. It skips this change with a warning if
`codesign` is unavailable. The fourth microphone and the SE gain settings are unchanged.

The live test used the patched plugin after restarting mediaserverd.
A 44.1 kHz mono AudioQueue received varying samples with PlayAndRecord. A separate RecordAudio
probe activated but AudioQueueStart returned -50. The staged plugin matched the one tested on
the phone byte for byte. A fresh install and N71mAP remain untested.
