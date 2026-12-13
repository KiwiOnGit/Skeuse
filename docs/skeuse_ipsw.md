# Skeuse IPSW (one-command restore with turdus_merula)

`tools/build_skeuse_ipsw.py` turns the stock iPhone SE 10.2.1 (14D27) IPSW into `work/ipsw/SkeuSE_iPhoneSE_iOS6_14D27.ipsw`.
Everything stays stock (10.2.1 SEP, restore ramdisk, restore kernel, iBoot/LLB, baseband) except:

| Component | Replaced by |
|---|---|
| `OS` `058-67114-028.dmg` | iOS 6 root: GPT [EFI 409600 s, HFSX 6689520 s] (Apple's exact map, `MinimumSystemPartition` 3266 MB), UDZO + `asr imagescan`. `private/var` seeded from `data.tar` (the restore copies the root's `/private/var` onto the data slice). `fstab` = `/dev/disk0s1s1 /`, `/dev/disk0s1s2 /private/var`. |
| `KernelCache` | `kernelcache.skeuse.n69` (krnl IM4P, LZSS + 49 KB extra, from `work/se_boot/raw/p34_amfi.raw`, the confirmed-booting live-SEP kernel). `RestoreKernelCache` stays stock. |

BuildManifest keeps ProductVersion 10.2.1 / 14D27 (turdus_merula matches on them); only the Digest of `OS` and `KernelCache` is updated in the n69ap identities.
Modeled on how Legacy iOS Kit builds IPSWs: unzip stock, swap components, patch manifest digests, re-zip stored.

## Build (no root)
    tools/build_flash_image.py          # work/flash/{root,data}.tar
    # kernel IM4P: body = <kernel>.raw MINUS its last 49152 bytes (the raw already ends with extra.n69.bin); pyimg4 re-appends it via --extra
    head -c $(( $(stat -f%z work/se_boot/raw/p34_amfi.raw) - 49152 )) work/se_boot/raw/p34_amfi.raw > body.raw
    tools/venv/bin/pyimg4 im4p create -i body.raw -o work/ipsw_build/kernelcache.skeuse.n69 -f krnl -d KernelCacheBuilder-1162.30.1 --lzss --extra work/se_boot/extra.n69.bin
    tools/build_skeuse_ipsw.py
Ownership without root: extract as the user onto an HFSX volume, then `patch_owners` rewrites uid/gid/mode in every catalog record (and hard-link inodes) from the tars; `verify_owners` re-reads the image and compares all 56k records.

## Restore + boot (user steps, per ios.cfw.guide turdus_merula flow; ECID-specific blocks)
    turdusra1n -D;  turdus_merula --get-shcblock <ipsw>
    turdusra1n -D;  turdus_merula -o --load-shcblock <shc> <ipsw>      # ERASE restore, type YES
    turdusra1n -g                                                       # post-restore shcblock
    turdusra1n -g -i image4/<ecid>-iPhone8,4-signed-SEP.img4 -C <shc>   # pteblock
    turdusra1n -TP <pteblock>                                           # boot

## Unverified
- A full restore of this IPSW (ASR validation, "Fixing up /var" copying our seeded var, key bag step) has not been run on a phone.
- `-TP` runs checkra1n's kpf on the installed kernel. It reports "Missing patch: ..." for tfp0/mach_traps/mac_mount/AMFI when its patterns are missing; our kernel is already patched, so kpf may refuse it. Fallback: `-X` + pongo handoff of the kernel, or swap `/System/Library/Caches/com.apple.kernelcaches/kernelcache` from the ramdisk (`tools/flash_skeuse_lwvm.sh` flow still works on a restored phone).

## No-op kpf (avoid kpf vs our pre-patched kernel)
`turdusra1n -T` loads `kpf_tethered` (checkra1n-style patchfinder, 92296 B, stripped; `command_register("kpf-tethered", ..., 0x7134)`); on a missing patch it panics. Our kernel is already patched, so:

    tools/make_kpf_variants.py          # -> work/tm_mods/kpf_noop.bin (handler 0x7134 = `ret`, 4 bytes changed), from the user's own turdusra1n
    ./bin/turdusra1n -TP <pteblock> -K work/tm_mods/kpf_noop.bin

turdusra1n validates `-K` at startup (bogus file: "kpf_flag not found"); kpf_noop.bin is accepted. Whether `bootux` boots without kpf having run is unverified.

Restore facts (from restored_external in the restore ramdisk): the kernel is written to `/System/Library/Caches/com.apple.kernelcaches/kernelcache` on the root (installation is skipped if that dir is missing; our root image has it), and `modify_fstab`/`fixup_var` run, so fstab is rewritten by the restore. A ramdisk-flashed phone (flash_skeuse_lwvm.sh) has no kernelcache file there until one is copied in.

## Linux build path (plain Python, no root)
`tools/build_skeuse_ipsw.py` uses it on anything but macOS (or with `SKEUSE_PURE=1`). Same GPT, same tars, same IPSW:
- `tools/hfsx.py extract DMG DEST [owners.json]` reads an Apple firmware dmg directly (UDIF in `tools/dmgio.py`; HFS+ catalog, extents-overflow and attributes trees; decmpfs types 3/4/7/8) and unpacks it as the current user. uid/gid/mode go to the JSON sidecar, which `build_flash_image.py --stock-owners` and `overlay.py` use in place of `-owners on`.
- `tools/hfswriter.py` writes the HFSX volume (catalog B-tree, bitmap, volume headers) straight from root.tar and data.tar; `tools/linux_image.py` feeds it. Hard links in the tar become separate files.
- `dmgio.write_udzo` compresses the raw disk to UDZO with the same chunking, CRC32s, ignore-chunks and `nsiz`/`cSum`/`size`/`plst` resources that `hdiutil convert` + `asr imagescan` produce. Checked against macOS: `fsck_hfs`, `hdiutil verify`, attach, and a file-by-file compare with the Mac-built dmg (tree, owners, modes, contents) all pass. The one field not reproduced is asr's `block-checksum-2` (left 0, like the EFI partition's); its SHA-256 digest, byte count and date are exact. Not yet restored to a phone from a Linux-built image.

## First boot result (Dec 8)
Restore passed (ASR, kernel install, fixup_var). `-TP -K kpf_noop` booted the kernel, mounted SkeuSE_Root, then panicked:
`AMFI: code signature validation failed` -> `unexpected SIGKILL of init (namespace 9 code 0x1)`. The noop kpf leaves AMFI on;
`-TP` passed no AMFI boot-args. Fix: `-e "amfi_get_out_of_my_way=1 cs_enforcement_disable=1"` (now in restore_and_boot.sh).

Second/third boot (with -e args, wdt=-1 confirmed reaching the kernel via the AOP "Boot args override" line): still `AMFI ... SIGKILL of init`.
The old iBEC carried the same args and worked, so the difference is likely DT `debug-enabled`: the old patched iBEC forced it,
stock iBoot under -TP leaves 0 (kernel then ignores amfi_get_out_of_my_way). Candidate: Pongo handoff with
work/se_boot/DeviceTree.n69ap.dbg.img4 (debug-enabled=1): `DEVICETREE=... deploy/sep/boot_skeuse_se_sep.sh p31_livesep`. Unverified.

Pongo handoff + dbg DeviceTree + xfb (IMG_0477): the same AMFI/SIGKILL-of-init panic, so the debug-enabled theory is wrong, and the -TP/Pongo
path is not the cause (kernel is p31_cam + 4 AKS-region runs only). Cross-check: old known-good path (patched iBEC, no live SEP, p31_cam) with
rd=disk0s1s1: `IBEC=work/se_boot/iBEC.n69.lwvm.img4 tools/boot_skeuse_se.sh p31_cam`. If it panics the same way, the restored root is the cause.

Cross-check result (IMG_0482): old iBEC path + p31_livesep (no live SEP) does NOT panic at AMFI; launchd starts, mounts root/var/baseband_data, then stalls
(protected /var, no SEP). So kernel + restored root are fine; AMFI kill only under Pongo/live-SEP boots, where PE_i_can_has_debugger evidently is 0
(old iBEC forces debug-enabled; the console there shows "debug enabled; skipping power handshake"). The DT debug-enabled=1 resend did not change it.
`PE_i_can_has_debugger` patch (forcing its return value to 1) also did not fix it: untested theory, since the function reads a cached global
(`_debug_enabled`) rather than recomputing, so patching the read site is not the same as setting the global itself.

## AMFI panic FIXED (p34_amfi, confirmed booting — IMG_0487)
Root cause (full writeup: work/gemini_handoff_amfi/RESULT.md): XNU copies DeviceTree `/chosen/debug-enabled` into a global, `_debug_enabled`
(`0xfffffff00701f4a4`), once at early init. `PE_i_can_has_debugger()` and AMFI's own boot-arg gate and runtime `vnode_check_signature` check all
read that global, not the DT property live. Stock iBoot under `-TP`/Pongo leaves the DT property (and so the global) at 0; the old patched iBEC
forced the DT property *and* separately forced this global via one of its own binary patches (offset 0xd6ec), which Pongo-handoff boots never run.
`tools/patch_kernelcache_p34.py` (4 instructions, 16 B, no code cave) makes the kernel set `_debug_enabled = 1` unconditionally at the same init
site, independent of DeviceTree, plus one LwVM patch to allow `disk0s1s1` write access. Built as `p34_amfi` (on `p31_livesep`), packed into the
IPSW, and `restore_and_boot.sh all` was run: **IMG_0487 shows a clean boot past root/var/baseband_data mount, no AMFI panic.**

`p34_amfi` was built on `p31_livesep`, before the camera fix (below) landed on `p32_livesep`. Combined kernel for both fixes:
`python3 tools/patch_kernelcache_p34.py work/se_boot/raw/p32_livesep.raw work/se_boot/raw/p34_amfi_cam.raw` (all 5 patches applied clean against
expected original bytes, confirming no byte-range conflict with the camera fix). Image: `work/se_boot/kernelcache.skeuse.n69.p34_amfi_cam.img4`;
this is now the IPSW's kernelcache. **Combined kernel is untested on device** — only `p34_amfi` alone (no camera fix) has a confirmed boot.

## Camera regression (black preview, iris stuck) — fixed, needs reboot to verify combined with AMFI fix
`p31_livesep` was derived from `p31_cam`, which lacks p32_cam's IOSurfaceAccelerator sel 0 (TransferSurface, 0x38 B) hook; VideoToolbox transfers return 0xe00002c7 and every preview frame is dropped. Fix: `tools/r27_livesep_kernel.py work/se_boot/raw/p32_cam.raw work/se_boot/raw/p32_livesep.raw` (differs from p31_livesep by 93 bytes, the sel 0 hook + cave). Image: `work/se_boot/kernelcache.skeuse.n69.p32_livesep.img4`. Superseded by `p34_amfi_cam` above, which carries both fixes.

## Build v2 (Dec 9): Setup.app activates itself, kernel p34_amfi, kpf_noop
- Kernel: `work/se_boot/raw/p34_amfi.raw` (live SEP, AMFI fix; confirmed booting). The camera fix is not in this build. Payload check: the IM4P decodes to p34_amfi.raw + extra.n69.bin.
- Hacktivation off: `usr/libexec/lockdownd` `0x1aeae` back to stock `02 46` (was `01 22`, which forced should_hactivate). `tools/prepare_se_rootfs.sh` step 5b2 now enforces this and fails if it is not stock.
- Setup done off: `com.apple.purplebuddy.plist` SetupDone / SetupFinishedAllSteps / AssistantPresented = false, so Setup.app runs and attempts activation itself (step 5b in prepare_se_rootfs.sh).
- Custom kpf: the boot uses `work/tm_mods/kpf_noop.bin` (`-K`, set by default in `deploy/sep/restore_and_boot.sh`), not turdusra1n's own kpf.
- Not in this build: the `use_raptor_certs` fix (lockdownd 0x1bc70) and the AccountTokenCertificate check (team doc §4.2). Both are needed for a genuine activation to validate and are still open.
- Staged lockdownd also differs from stock beyond 0x1aeae (bytes at 0x748 and 0xdf8, and an appended blob from 0x8e5b0). Those were not touched and are not explained in the repo yet.
- Output: `work/ipsw/SkeuSE_iPhoneSE_iOS6_14D27.ipsw` (1,538,082,370 B). `unzip -t` clean; KernelCache and OS digests in BuildManifest match the files.

Flash (phone in DFU for each stage; the erase restore wipes the phone):
    deploy/sep/restore_and_boot.sh restore   # type YES at the erase prompt
    deploy/sep/restore_and_boot.sh boot      # or `all` to run restore, blocks and boot

Kernel packing bug (Dec 9): the first v2 IPSW packed the full raw as the body and added `--extra` again, so the IM4P carried the 49152-byte extra twice and `-TP` stopped silently at `Booting...` (also with `-v` and fresh blocks). Fixed: body = raw minus the last 49152 bytes; `pyimg4 im4p extract` of the IPSW kernel now equals `p34_amfi.raw` exactly and matches Gemini's confirmed payload. Needs a new restore.

## Build v2 first boots (Dec 9-10): userland up
- Only pongo log on screen: turdusra1n needs `-V` (sends `xfb`); the `-v` boot-arg alone draws nothing. `restore_and_boot.sh` now passes `-V` by default.
- Stall after the `/private/var ... protect` mount: the restore makes `/var` data-protected. `tools/ramdisk_recreate_var.sh` (iOS 14 SSH ramdisk) recreates it as plain HFS from `data.tar`. Never mount the old protected volume in the ramdisk: reads hang it.
- Halt (backlight off, no USB, no panic) right after the `/var` mount: the fstab mountpoint `/private/var/wireless/baseband_data` was missing (the restore creates it, `data.tar` did not). Now created by `ramdisk_recreate_var.sh`, `tools/ramdisk_fix_var_mountpoints.sh`, and staged in `work/se_staging_rootfs`.
- Empty boot logs: turdusra1n output piped to `tee` was buffered and lost when a run was stopped. Stages now run under `script -q <log>`.
- IMG_0535 (Dec 10): boot passes all mounts, USBMux enumerates, Wi-Fi firmware loads, baseband `radioOn`, iOS 6 sshd answers over USB. The console stops on tristar lines; that is userland taking over, not a hang.
- Kernel warns `hfs: set VeryLowDisk: vol:SkeuSE_Root, freeblks:31084, dangerlimit:35130`: the root volume is almost full.
- UI never appeared (console stays up): the live SEP has no sepOS until userland loads it (stock 10.2.1 runs `seputil`). Every AppleKeyStore call hung in the kernel, so securityd blocked, then lockdownd (`SecItemCopyMatching`), backboardd (liblockdown), SpringBoard (BackBoardServices). Found with `kill -ABRT` stacks; stuck processes ignore the signal. Fix: `skeuse_seploader` (loads `/usr/standalone/firmware/sep-firmware.img4` via AppleSEPManager sel 7, creates/sets its own AKS bag, now `/var/keybags/skeuse_sepbag.kb`) as `com.skeuse.seploader`. Run live: `loadSEP -> 0x0`, keybag created, Setup.app appeared. Installed on the phone and staged in `work/se_staging_rootfs`; `keybagd` stays enabled.
- Passcode prompt on "slide to set up": iOS 6 MobileKeyBag asks the lock state as AppleKeyStore sel 17 (no input, 1 scalar out); the kernel bridge (`r21c_aks_bridge.py`) forwards that to iOS 10 sel 14, which returns 0 = "passcode set". The SEP's real state comes from sel 17 the iOS 10 way (handle 0 in, DER out): `sls = 3` = no passcode. `tools/skeuse_akslock.c` (`skeuse_sep_lock_state()`) reads it; the SpringBoard hooks in `skeuse_sbfix.c` (MKBGetDeviceLockState import, `isPasscodeSet`, `isPasswordProtected`, `isPasscodeLocked`...) now return the SEP's answer instead of a hard-coded "no passcode". `MSHookFunction` cannot patch shared-cache code on this kernel and `__interpose` does not reach calls inside the cache. Diagnostics: `skeuse_mkbstate`, `skeuse_aksstate` (tools/ondevice).
- Repo state for the next build (Dec 10): `deploy/se_hardware/usr/lib/libSkeuSECompat.dylib` and the staging rootfs carry the new compat lib; `skeuse_seploader` + `com.skeuse.seploader.plist` and `wireless/baseband_data` are staged; `keybagd` enabled. `work/flash/{root,data}.tar` and the IPSW were rebuilt from it. Unverified: whether a fresh IPSW restore (data-protected `/var`) now boots with the SEP loaded; if it stalls at `/var`, recreate `/var` with `tools/ramdisk_recreate_var.sh`.
- Root is 96% full: the 830 MB `dyld_shared_cache_arm64` sits on the root volume.
- Reboot loop on the first cold boot with the loader (Dec 10): keybagd `KBLoadKeyBag: Unable to load keybag ... FATAL KEYBAG ERROR: kb_load ... Rebooting...` (phone ends in recovery). skeuse_seploader had saved its raw AKS blob (`DATA/VERS 4/UUID/HMCK...`) as `systembag.kb`, which is keybagd's own plist container; keybagd reboots when it can't parse it at startup (in the live session it only failed in `getpasscodeblob`). The old note that keybagd reboots on kb_load was right. Fix: the loader uses `skeuse_sepbag.kb`; on the phone the existing blob was renamed to it from the ramdisk, so the same bag (and anything protected under it) loads again. Next boot: with no `systembag.kb` keybagd still dies (`Can't load the keybag ... Rebooting`). iOS 6 keybagd never creates the system bag; the restore does (`MKBKeyBagCreateSystem(secret, root)` writes `<root>/keybags/systembag.kb` with its key in effaceable storage and sets it as the system bag), and our `/var` came from data.tar. keybagd also starts in parallel with the SEP loader. Now: skeuse_seploader loads the SEP, calls `MKBKeyBagCreateSystem(NULL, "/private/var")` if the bag is missing, then `launchctl load /System/Library/SkeuSELaunchDaemons/com.apple.mobile.keybagd.plist` (moved out of LaunchDaemons by prepare_se_rootfs, staging and phone). The loader no longer keeps its own raw bag; `skeuse_sepbag.kb` on the phone is unused (keychain items made under it last session are lost, fresh install).

## First activation attempt (Dec 10)
"Could not Activate iPhone ... activation server is temporarily unavailable". lockdownd never sent a request: Setup polled `copyBasebandStatusKey` every 2 s (`_CTServerConnectionCopyPostponementStatus() error: 1.45`) and gave up. Nothing reached Apple.

Modem (fixed, live + repo): the Mav10 (MDM9625) sat in Sahara download mode (`05c6:9008`) because `skeuse_sahara --boot` was never installed. Running it loads all images and the modem comes up as `05c6:9011`: QMI answers with IMEI, MEID, rev 13.00.00 and SIM present (`card_state=1`). Firmware and `bbticket.der` are in `/usr/local/standalone/firmware/Baseband/Mav10`, EFS in `/var/wireless/baseband_data/bbfs`. The loader answers the erase query with erase=0 and writes nothing to modem flash.
Boot race: the modem drops back to `9008` when the process holding AppleBaseband's exclusive client (sel 5) exits, and on a `radioOn` pass after loading. Now `skeuse_bbd` skips power/HSIC when `9011` is already up, and `skeuse_sahara --boot` waits for `/var/run/skeuse_bbd.sock` (bbd's power-on done) before loading. bbd keeps the client open for its lifetime: if bbd dies, the modem resets and must be reloaded (`skeuse_sahara --boot`). Do not `launchctl stop com.skeuse.bbd` on a live phone. `com.skeuse.sahara.plist` (prepare_se_rootfs 3j3), new `skeuse_sahara` and `skeuse_bbd` are staged; `skeuse_bbd --probe` reads the IMEI from the loaded modem.

Remaining blocker: iOS 6 runs `CommCenterLite` (modem-less, IOS6_ROUND2_FIXES.md 4e) because iOS 6 CommCenter only knows Mav4/Mav5. It never talks to the modem, so lockdownd's baseband query keeps failing with 1.45 even with the modem up. Route: APPROACHES.md section 13 A, iOS 10.2.1 CommCenter (arm64, dyld64) bridged to iOS 6 CoreTelephony; also what `mobileactivationd10` needs.
Also open in lockdownd: `using Raptor Certs` (cert_type 1, the 0x1bc70 fix) and `extract_cesm_certificate: Could not get certificate chain from vault: -42052`.

Dec 10, cold boot with the keybag fix: boots to UI. Loader log: `MKBKeyBagCreateSystem(no passcode) -> 0`, keybagd started via launchctl, `systembag.kb` (1511 B plist) written, `MKBGetDeviceLockState = 0`. Modem: skeuse_sahara started loading before bbd's power-on finished (stale `/var/run/skeuse_bbd.sock` from the previous boot passed its `access()` check) and the firmware got reset away; it now waits until the socket accepts a connection (verified live: "skeuse_bbd ready after 16s", modem `9011`).

Dec 10, later: iOS 10 CommCenter now replaces CommCenterLite and boots the modem itself; bbd and sahara are parked (prepare_se_rootfs 5b4). lockdownd reports `BasebandStatus = BBInfoAvailable` and postponement `Ready` (commcenter10.md). The next image needs the rebuilt arm64 and armv7s caches (XPC wire-version patches).
