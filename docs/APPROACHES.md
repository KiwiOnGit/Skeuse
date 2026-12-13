# Skeuse — Approaches per feature

Every route we know of for each goal, so a blocked route doesn't stall the feature. Goal: iOS 6.1.4 on the iPhone SE (n69), modernised the way OS X "Sorbet Leopard" modernised Leopard. Original look and apps; services restored; security hardened.

Living document. When a route is chosen, tried, blocked or replaced, update its **Status** and leave the old routes in place.

## How to read this

- **★** marks the currently preferred route. **⛔** marks a route ruled out, with the reason.
- **Status** values: `done` (in the tree), `built` (built, not yet tested on the phone), `planned`, `research`, `blocked`, `rejected`.
- Sources are reports in `work/team/` (e.g. r18_d = `work/team/r18_d_setup_activation.md`).

**Project rules that limit every route.** These come from the user and are not up for trade-off:

- **Identity:** never forge activation, device or FairPlay certificates, and never use another device's identifiers.
- **Security:** patches that weaken security stay opt-in.
- **Activation requests:** nothing is sent to Apple for activation until the user has reviewed the exact request.
- **Physical steps:** any DFU boot, flash or restore is the user's call, done with their own hands.

---

## 1. Security hardening (top priority)

| | Approach | How | Pros | Cons / risks | Depends on | Status |
|---|---|---|---|---|---|---|
| ★ A | **Binary backports into the iOS 6 shared cache** | Port each remotely reachable fix from Apple's security notes (6.1.6 → 10.3.4, 12.5.x where it maps) as byte patches in `tools/patch_dyld_cache_16k.py`, like goto fail / FREAK / POODLE | Keeps Apple's own code; small, reviewable patches | Slow, one CVE at a time; needs disassembly for each | — | TLS three built (r18 F); full list in r19 B |
| B | **Hook-level mitigations in libSkeuSECompat** | Refuse dangerous inputs before they reach the vulnerable code (e.g. block a malformed font table) | Fast to write; no shared-cache surgery | A filter, not a fix; can miss variants | Compat lib (loads in every UI process) | planned |
| C | **Replace whole components** | Swap a vulnerable library for a newer build (e.g. libxml2, a newer WebKit; see §12) | Fixes many CVEs at once | ABI risk, big testing effort | Per component | research |
| D | **TLS policy tightening** | Remove SSLv3 / RC4 / 3DES, reject SHA-1 certificates, ship a current root store (tlsroot already baked in) | Closes whole classes of attack cheaply | Some old servers break | A | planned |
| E | **Kernel hardening** | Backport fixes for publicly known iOS 10.2.1 kernel bugs (yalu-era) into our kernel patcher | The kernel is our largest known exposure | Large; each needs kernel reverse engineering | Kernel patcher (p28) | research |
| F | **Recurring independent audits** | Multiple AI agents audit every patch and the image, repeated until clean | Catches our own mistakes | Only as good as the scope given | — | ongoing (r17–r19) |
| G | **Audit our own patches** | Re-review kernel p26–p29, the aes_0x835 / aks_wrap / aes_bb8 opt-ins, arm64ul, the sandbox change, libSkeuSECompat | Our additions are new attack surface | — | — | r19 B |

**Will never match a supported iPhone.** There are no Apple updates from here on, and a built-in jailbreak means relaxed code signing by design.

---

## 2. SEP / Secure Enclave

**The problem:** our boot runs iOS 15 sepOS, which doesn't match the iOS 10.2.1 kernel's ABI. Anything that needs a live SEP is blocked.

| | Approach | How | Pros | Cons / risks | Status |
|---|---|---|---|---|---|
| ★ A | **Blackbird / Turdus Merula** | checkm8 → PongoOS + Blackbird (sep_racer, one-time captured shcblock + pteblock) → boot iOS 10.2.1 `sep-firmware.n69.RELEASE.im4p` (already in our 10.2.1 IPSW; no KBAG, SEPROM decrypts with the fused GID key) → our DeviceTree + kernel. iBSS/iBEC patches alone can't do it (SEPROM checks signature/anti-rollback itself) | Matching SEP unblocks activation Path 2, a real keychain, FairPlay, genuine anisette | Brick risk near-zero (RAM-only exploits; DFU restore recovers). No iOS 15 keybags left to lose (disk is already HFS+). **Never run turdus merula's restore engine on Skeuse's disk (wipes it)**; block capture needs the user's hands | plan (r19 A) |
| B | **AKS bridge** | Translate iOS 10.2.1 AppleKeyStore calls to what the iOS 15 sepOS understands | No SEP swap | Possibly impossible (crypto ABI, not just a message format) | research |
| C | **Software stand-ins (current)** | Opt-in `aes_0x835` fixed key and `aks_wrap` shim so the keychain works without the SEP | Works today | **Security-weakening:** anyone with disk access can decrypt keychain items. Opt-in only | built (opt-in) |
| D | **Avoid the SEP** | Pick feature routes that don't need it (e.g. activation Path 1) | Unblocks things now | Doesn't fix the keychain | in use |

---

## 3. Activation (Setup.app activates like a real iPhone)

The user approved reporting a supported iOS (10.2.1) together with the SE's real identity.

| | Approach | How | Pros | Cons / risks | Depends on | Status |
|---|---|---|---|---|---|---|
| ★ 1 | **Restore stock iOS 15, export the record** | Activate on stock iOS 15; with palera1n, export this SE's own activation_record + software RSA device key + IC-Info.sisv; **verify the key matches the cert modulus before wiping**; reflash Skeuse; 3 non-weakening lockdownd fixes | 100% genuine; the key is software RSA, not SEP-bound (r18b_2) | One restore/reflash cycle (user's hands); the record may need refreshing someday | User decision | planned, awaiting user |
| 2 | **Run iOS 10.2.1 mobileactivationd natively** | Unmodified 10.2.1 activation client + fairplayd.H2 + modem on our arm64 userland; hand the result to iOS 6 lockdownd | Fully in-OS, repeatable | Needs a matching SEP (§2) and the modem (§13) | §2 A, §13 | blocked |
| 3 | **FairPlay-only request without SEP** | Genuine baseband + fairplayd.H2, no Tunnel1/UIK | No SEP needed | Apple very likely rejects it in 2026 | Modem | unlikely; test only after the user reviews the request |
| ⛔ 4 | Hacktivation / forged records | — | — | Breaks the "never forge" rule; the existing hacktivation patch is to be removed | — | rejected |
| ⛔ 5 | Report as an iPhone 5 | — | — | Uses another device's identity; per-app iPhone 5 identity is a separate P3 TODO for app compatibility only | — | rejected for activation |

---

## 4. Untethered boot

| | Approach | How | Pros | Cons | Status |
|---|---|---|---|---|---|
| ★ A | **Pocket booter** | Pi Zero 2 W (or Android OTG phone) runs gaster + irecovery on plug-in; ~20 s boot | Cheap, reliable, no device changes | Still tethered: needs the dongle at each cold boot | planned (r18 E rank 2) |
| B | **Signed iOS 15 + kloader-style dual boot** | Boot signed iOS 15, jailbreak, then load our kernel | No computer at boot | Fragile; needs a kernel exploit and a kloader for A9; SEP issues | research |
| C | **iBoot exploit for the SE's iBoot versions** | A persistent bootchain bug | Real untether | None public for A9 | blocked (none public) |
| D | **RP2040 bare-metal dongle** | Custom USB host | Small | Strictly worse than A | rejected |
| E | **Avoid reboots** | Halt/restart fix (kernel f2qh), stable power management | Reboots become rare | Not an untether | built (f2qh) |

---

## 5. Two-factor sign-in (native dialog)

User spec: talk to Apple, verify the password, trigger the code to the user's trusted devices, show an iOS 6 code box only if a code was sent, otherwise show the normal failure message.

| | Approach | How | Pros | Cons | Status |
|---|---|---|---|---|---|
| ★ A | **GrandSlam with genuine anisette** | `skeuse_gsad` (arm64) does SRP-6a against gsa.apple.com, with anisette from iOS 10.2.1's own adid; trusted-device push; PET token used as the password for the legacy endpoints; one shared iOS 6 dialog hooked into AppleAccount, itunesstored and IMDAppleIDRegistrationCenter | Exactly the user's spec; how real devices do it | adid may need activation / SEP; Apple can change GSA | planned (r18 A) |
| B | **Anisette from the user's own Mac (AOSKit)** | Borrow anisette from the user's Mac | Works without the SEP | That is the Mac's identity, not the phone's; borderline under the identity rule. Fallback only, with the user's explicit OK | research |
| C | **App-specific passwords** | The user makes one at appleid.apple.com and enters it | Zero code | Not native; fails the spec | fallback |
| D | **Code-in-password** | Password + 6-digit code appended (legacy behaviour) | Tiny change | Apple's support for it on legacy endpoints is unverified; not the spec's dialog | research |

---

## 6. App Store

| | Approach | How | Status |
|---|---|---|---|
| ★ A | **Native hooks in libSkeuSECompat** | `tools/skeuse_appstore.c`: hosts, bag keys, storefront ,22→,16, buy Content-Type, EV → normal trust, capability check, dv6→dv7 JS, **bag-signature pin kept on** | built; r18d READY |
| B | Community tweaks (AppStoreFix, BagFix, Checkmate) | Install from Cydia | rejected: the user wants no tweaks (used as reference only) |
| C | Local proxy that rewrites store traffic | Mac or on-device proxy | rejected: needs TLS interception, which weakens security |
| D | Turn off the bag-signature check | Accept any plist | rejected: replaced by the cert pin (r18b_1) |

**FairPlay for purchases (key handle 0xbb8):**

| | Approach | Status |
|---|---|---|
| ★ A | Kernel gate: allowed only for uid 501 running `/usr/sbin/fairplayd.N41` (vnode path), opt-in `aes_bb8` | built (f2qhf, r18d READY) |
| B | Gate on uid + process name only | rejected: any uid 501 process can fake a process name |
| C | Userland broker daemon that owns the key handle | research (more code, no kernel change) |
| D | iOS 10 fairplayd.H2 instead of iOS 6's | research (needs the SEP?) |

---

## 7. iMessage and FaceTime

| | Approach | How | Pros | Cons | Status |
|---|---|---|---|---|---|
| ★ A | **Native iOS 6 IDS after activation + cert port** | Genuine activation (§3) → push token → iMessage. For FaceTime, port the 6.1.6 changes (the three iPhone Device CA certs that expired in 2014, in SimpleKeyExchange / AVConference) | Uses the legacy servers, which still answer | Calls to modern iOS drop after ~5 s, possibly server- or peer-side | §3 | planned (r18 C) |
| B | **Protocol upgrade from iOS 10.2.1** | Study the FaceTime/IDS protocol changes up to 10.2.1 and backport client changes into iOS 6's stack | Could fix modern interop | Large; parts may be server-enforced | §3 | research (user request) |
| C | **Bridge to iOS 10's IDS daemons** | Run iOS 10 identityservicesd / FaceTime pieces (arm64) and translate for iOS 6's apps | Modern protocol for free | Needs activation and the SEP; big translation layer | §2, §3 | research |

---

## 8. Siri

The user confirmed iOS 10.3.3 Siri works on this same SE (and thinks 10.2.1 did too), so Apple still answers iOS 10 Siri.

| | Approach | How | Pros | Cons | Status |
|---|---|---|---|---|---|
| ★ A | **iOS 10 Siri client + translator** | Run iOS 10.2.1's own assistantd (arm64, via arm64ul) with the SE's genuine identity; `skeuse_siribridge` translates iOS 6's C-XPC ADClientConnection ⇄ iOS 10's NSXPC one (methods nearly 1:1) and down-maps the few newer SAObjects (~90% are identical) | Apple's real Siri; no forging. r19 D: assistantd needs no anisette and no APNs; its NAC signing is built in (uses IOAESAccelerator + keychain) | Translator work; whether Apple also requires activation is still to be confirmed live | plan, build next (r19 D) |
| B | **Same, with the 10.3.3 client** | If 10.2.1's client is refused, use 10.3.3's assistantd | Confirmed working version | Compatibility with the 10.2.1 userland | fallback |
| C | **Self-hosted Siri server** | iOS 6 assistantd + `com.apple.assistant.plist` override + ACE server on the user's Mac/VPS (whisper.cpp + intent router / LLM); pinned cert for that host only | Independent of Apple | Less capable than Apple's Siri | fallback |
| ⛔ D | Patch iOS 6's client to speak Apple's new protocol directly | — | — | Would require reproducing device auth by hand, too close to forging | rejected |

---

## 9. Weather and Stocks

| | Approach | How | Status |
|---|---|---|---|
| ★ A | **Native data-source swap** | In-process NSURLProtocol (`SkeuSEWeatherProtocol`) in libSkeuSECompat answers the dead Yahoo YQL calls by fetching Open-Meteo (free, no key, live) and translating to the exact YQL XML WeatherUpdater / WeatherValidator parse; covers the Weather app and the Notification Center widget | plan, build next (r19 E) |
| B | User-selectable source: wttr.in, or a self-hosted YQL-compatible proxy | Same hook, different backend | plan |
| B2 | Port a community Weather tweak's logic | Reference implementation | reference |
| ⛔ C | Stocks: leave alone | **Correction (r19 E live probe):** iOS 6's `iphone-wu.apple.com` drops TCP on 80 and 443, so stock Stocks is dead on iOS 6 (modern iOS uses Yahoo directly) | rejected |
| ★ D | **Stocks: native swap** | NSURLProtocol (`tools/skeuse_stocks.c`, Stocks + SpringBoard widget) translates the 4 DGW XML calls (getquotes / getsymbol / getchart / getnews) to Yahoo Finance's public v8 chart / v1 search JSON (live, no key). Response layouts read from Stocks.framework's SAX callbacks; mode switch dropped (off-switch file instead) | **built**, Mac-tested against live Yahoo; not yet on device |

---

## 10. YouTube

| | Approach | How | Status |
|---|---|---|---|
| note | **iOS 6.1.4 has no YouTube app** (Apple removed it in 6.0); YouTube.framework is still in the DSC | — | fact (r19 E) |
| ★ A | **Classic YouTube app + redirect** | Sideload a 32-bit classic YouTube app (Google's iOS 6-era IPA or the ported iOS 5 app) + ~90-line libSkeuSECompat redirect to a user-chosen TubeRepair / Invidious / Piped backend | plan (r19 E) |
| B | Invidious / Piped web frontend in Safari (progressive H.264 MP4) | — | works with §12 TLS |
| ⛔ C | Native playback against YouTube's modern youtubei / bot-guard / ciphered DASH with no translator | Impossible on iOS 6 (r19 E) | rejected |

---

## 11. Maps

| | Approach | How | Status |
|---|---|---|---|
| ★ A | **Native fixes to iOS 6 Apple Maps** | **Apple's own iOS 6 tile servers are still live** (r19 E, verified HTTP 200): rewrite dead `gspa*.ls.apple.com` → `gspe*-ssl`, fetch the manifest `prod-resources-hidpi-20` for its authToken, sign tile URLs with it. `geod` doesn't load the compat lib on its own, so its LaunchDaemon plist needs DYLD_INSERT_LIBRARIES (Maps.app already loads it) | plan (r19 E) |
| B | Alternative tile source behind Apple Maps' UI | If Apple's iOS 6 tile API is dead | research |
| C | Google Maps iOS 6 app (last compatible version) | Via the App Store | depends on §6 |

---

## 12. Safari / WebKit

| | Approach | How | Pros | Cons | Status |
|---|---|---|---|---|---|
| ★ A | **TLS first** | SecureTransport: TLS 1.2, ECDHE / AES-GCM, ECDSA chains, SNI | Many sites start loading | Not enough on its own for the modern web | research (r19 F step 1) |
| ★ B | **Newer WebKit inside MobileSafari (out of process)** | arm64 helper `skeuse_webd` renders each tab into an IOSurface; `libSkeuSESafari.dylib` in 32-bit MobileSafari shows it zero-copy in `TabDocument` and forwards touch / scroll / keyboard / URL / history / cookies over local IPC. Stage 1: iOS 10.2.1 WebKitLegacy already in the arm64 cache (TLS 1.2 GCM, ES6, JIT) to prove the bridge. Stage 2: same IPC, modern WPE WebKit 2.46+ (TLS 1.3, ES2025, Wasm, AVIF…) | The user's goal: real Safari UI, modern web; reuses the proven arm64ul / skeuse_mtlcd pattern; crash isolation | Large build; IPC surface must be audited | plan (r19 F) |
| B2 | Newer WebKit in-process (armv7s side-by-side) | Can't replace system WebKit 536 (UIKit uses it); ~1.2–1.5 GB 32-bit address limit, no 32-bit FTL/B3 JIT, no crash isolation | — | — | rejected (r19 F) |
| C | Separate modern-engine browser app | Community sideloaded modern-WebKit apps | Exists today | Not Safari | fallback |
| ⛔ D | Remote rendering / TLS proxy on another machine | — | — | Weakens security, and pages pass through a third party | rejected |
| E | On-device arm64 TLS helper for legacy iOS 6 apps (r19 F) | Gives old apps TLS 1.3 / GCM | — | **Must keep end-to-end certificate validation; no local CA trusted by iOS 6.** Audit before adopting | research |

---

## 13. Cellular / LTE

The user can test with a real SIM; it worked on 10.3.3 on this SE.

| | Approach | How | Pros | Cons | Status |
|---|---|---|---|---|---|
| ★ A | **iOS 10 baseband stack, bridged** | iOS 10.2.1 CommCenter (arm64) drives the Mav10 modem (all kernel drivers already in our kernel; modem firmware is on its own NOR flash). iOS 6 CoreTelephony ⇄ iOS 10 CommCenter: same service names and 96% identical keys (r19 C) | Matches the hardware; protocol nearly free | Real obstacle: iOS 10 CommCenter expects launchd v2 / iOS 10 daemons (50+ frameworks) while our PID 1 is iOS 6 launchd | works (Dec 10): CommCenter10 owns the modem; iOS 6 lockdownd reads baseband info/IMEI/postponement through it (launchd v2 translator `skeuse_xpc6launch`, libxpc pid-1 and wire-version patches, cfprefsd10). See commcenter10.md |
| ⛔ B | **Adapt iOS 6 CommCenter** | iOS 6 CommCenter / libTelephonyIOKitDynamic only know Mav4/Mav5 and iOS 6-era USB/PDP drivers that iOS 10 removed (r19 C) | — | Dead on arrival | rejected |
| C | Staged bring-up | 1. power + IMEI (activation fields) → 2. SIM / LTE registration → 3a. SMS (SMS-over-SGs, most carriers) → 4. LTE data (easier than voice). Voice: 2G/3G CSFB is impossible where 2G/3G are shut down (US, AU, JP) and medium-hard elsewhere; VoLTE on iOS 6 is near-impossible (IMS / SIP / AKA stack + carrier bundles) | — | — | plan (r19 C) |

---

## 14. GPU and 3D games

| | Approach | How | Status |
|---|---|---|---|
| ★ A | **Vsync grace in the compat lib** | `tools/skeuse_ca_flush.c` r16c: covers the missing countdown reload when DisplayTimer passes +INF during client-driven animation | built; r17 READY; needs a live trace |
| B | Kernel vsync notify on every vblank | `patch_kernelcache_vsync.py` | withdrawn (wrong function) |
| C | IOFence timeout (2 ms, quiet) | `--fence-ms 2 --fence-quiet` | built (f2qh / f2qhf) |
| D | Live measurement plan, in order | P0 SpringBoard 60 fps + vsync grace + sleep/wake → P1 Snes9x EX+ (GL ES 2.0, built-in FPS counter) → P2 Angry Birds Go! (commercial 3D, IPA on the Mac; install needs the user's OK) → P3 Quake 3 HD (GL ES 1.1; needs pak0.pk3, iPad-only) | planned (r19 G) |

---

## 15. Jailbreaks and tweaks

| | Approach | How | Status |
|---|---|---|---|
| ★ A | Built-in Cydia + Substrate | In the image | done |
| ★ B | Substrate env injection | RunAtLoad daemon `launchctl setenv DYLD_INSERT_LIBRARIES` + `launchctl load /Library/LaunchDaemons` (r19 H gap 1) | done in generator, needs reboot test |
| C | Substrate env via `/etc/launchd.conf` | Synchronous, no boot race; but a stale line after uninstalling Substrate bootloops every process | ⛔ for now (needs a postrm guard) |
| ⛔ D | evasi0n / p0sixspwn untethers, amfid patches | 32-bit iOS 6 kernel exploits; meaningless (and boot-hanging) on the iOS 10 arm64 kernel | never |
| B | Compat layer for old tweaks | Fix iOS 10 kernel / arm64 differences that break iOS 6 tweaks, case by case in libSkeuSECompat or the kernel patcher | research (r19 H) |
| C | iOS 6 jailbreak tools' payloads (evasi0n / p0sixspwn parts) | Make their userland pieces run; their exploits target a 32-bit iOS 6 kernel and won't apply as-is | research (r19 H) |

---

## 16. Keychain / data protection

| | Approach | Status |
|---|---|---|
| A | Opt-in `aes_0x835` fixed key + `aks_wrap` shim | built (opt-in; security-weakening) |
| ★ B | Real AKS via a matching SEP (§2 A) | blocked on §2 |
| C | Per-device key derived from the hardware UID key | research (if the SEP route fails) |

---

## 17. Not reachable on iOS 6 (new implementation only)

These have no iOS 6 software at all. Each would be a brand-new feature, built only after the rest works:

- **Touch ID:** needs a working SEP plus a new iOS 6 unlock UI.
- **Apple Pay / NFC / Wallet.**
- **Modern App Store apps** (iOS 12+). They can never run; only iOS 6-compatible versions can.
- **DRM video** (Netflix etc.).
- **iCloud Photo Stream** (shut down 2023). Backup, Find My iPhone and Game Center for iOS 6 are unverified.
