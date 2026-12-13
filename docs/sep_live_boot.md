# Live iOS 10.2.1 SEP on the iPhone SE (A9): how the blocks were captured

Goal: run the iOS 10.2.1 sepOS (needed by the iOS 10.2.1 activation daemon) under the tethered Skeuse boot.
Nothing here writes to the phone's storage. Only RAM-side exploits and two 288-byte blocks are involved.

## Tools
- `turdus_merula` v1.3 (sep.lol), macOS build, `bin/turdusra1n` and `bin/turdus_merula`. Run from that folder in Terminal.app (`/usr/bin/xattr -cr ./bin` first).
- iOS 10.2.1 IPSW for iPhone8,4 (`ipsw/iPhoneSE_10.2.1_14D27_Restore.ipsw`).
- No SHSH blobs needed: the tool uses the latest signed ticket for the restore-side personalisation.

## Capture (Dec 8, worked on the first try)
Each step starts from a fresh hardware DFU (hold Power+Home, release Power, keep Home until the screen stays black).
1. `./bin/turdusra1n -D` (pwned DFU, "Detected pwned DFU mode device")
2. `./bin/turdus_merula --get-shcblock <ipsw>` -> `block/<ecid>-iPhone8,4-10.2.1-restore-shcblock2.bin`; the phone reboots to recovery.
3. DFU again, `./bin/turdusra1n -D`
4. `./bin/turdus_merula --load-shcblock <that shcblock file> --get-pteblock <ipsw>` -> `block/<ecid>-iPhone8,4-10.2.1-restore-pteblock2.bin` ("Successfully obtained SEPROM code execution").
5. Copy both into `work/se_boot/sep_blocks/` as `shcblock.n69.bin` and `pteblock.n69.bin`. They are specific to this device (ECID).

Do NOT add `-o/--tethered` or `-w/--downgrade` to `turdus_merula`: that starts an ERASE restore (the YES prompt). Capture needs neither.

## What failed first, and why it matters
- `turdusra1n -g` run from the agent shell failed 7 times with the same binary (checkm8 trigger ran, then the phone re-enumerated as plain DFU, "Please try to enter DFU mode again"). `RA1N_ABORT_TIMEOUT` did not change it (1000000 broke setup).
- The identical binary run as `-D` from Terminal.app worked. The difference is the invocation (`-D` applies pf flag 0x1, `-g` 0x3) or the shell it ran from; use `turdus_merula` for captures.
- After any failed run the phone sits in soft-DFU (ERROR_CODE 24) and needs a fresh hardware DFU. A pwned DFU (gaster) is refused by `turdusra1n` (ERROR_CODE 25).

## Boot with the live SEP
`deploy/sep/boot_skeuse_se_sep.sh p32_livesep`: stage 1 `turdusra1n -T -X -P pteblock -p sep.im4p` (SEPROM exploit, leaves PongoOS up), stage 2 `pongoterm` sends the Skeuse DeviceTree + kernel and `bootx`. Status: stage 1 flags untested on the phone.
Kernel: `tools/r27_livesep_kernel.py work/se_boot/raw/p32_cam.raw work/se_boot/raw/p32_livesep.raw` (stock AppleKeyStore body, keywrap shim and sel-17 bridge kept), packed to img4 like `tools/build_kernel_se.sh` step 3.
Fallback: `tools/boot_skeuse_se.sh p31_cam`.

## Dec 8 post-restore status

- Tethered 10.2.1 restore done; post-restore blocks captured (`block/<ecid>-iPhone8,4-current-{shc,pte}block2.bin`, copied to `work/se_boot/sep_blocks/`). `./bin/turdusra1n -TP <current-pteblock2>` boots stock 10.2.1 with the live SEP (user-verified, activated over Wi-Fi).
- The restore leaves LwVM, not GPT: `disk0s1s1` system (3.4 GiB), `disk0s1s2` data (11 GiB), `disk0s1s3` 10 MB. `tools/flash_skeuse_lwvm.sh` writes iOS 6 into those slices (fstab `/dev/disk0s1s1 /`, `/dev/disk0s1s2 /private/var`). Flashed and verified Dec 8; boot arg `rd=disk0s1s1`. `tools/flash_skeuse.sh` (GPT) does not apply.
- 10.2.1 data volume contents are class-key encrypted: the ramdisk mounts it but file reads hang, so activation records can't be pulled from there.
- Open: `turdusra1n -T -X -P` (exploit only, then pongoterm handoff of our kernel) sent Pongo but the phone came up in Recovery instead of PongoOS, so stage 2 of `deploy/sep/boot_skeuse_se_sep.sh` is still unverified. The known-good path is plain `-TP`, which boots the kernelcache found on the root volume via `bootux`. Next try: run from the tool folder (cwd with `block/` and `image4/`), plain `-TP`, with our kernelcache placed where `bootux` reads it.

## AMFI panic FIXED, live SEP boots clean (p34_amfi — IMG_0487)
Every plain-`-TP` live-SEP boot was panicking at AMFI immediately after root mount (see docs/skeuse_ipsw.md for the full root-cause chain:
XNU's `_debug_enabled` global, set from DeviceTree once at init, never gets forced to 1 under stock iBoot the way the old patched iBEC did it).
`tools/patch_kernelcache_p34.py` sets that global unconditionally in the kernel itself. `restore_and_boot.sh all` with the `p34_amfi` kernel
(IPSW rebuilt, blocks recaptured, plain `-TP`) booted clean past root/var/baseband_data mount with **no AMFI panic** — confirmed in IMG_0487
(`work/gemini_handoff_amfi/`). So: live SEP + this kernel boots. The Pongo-handoff path (`boot_skeuse_se_sep.sh`) was never the fix and is not
needed; plain `-TP` via `restore_and_boot.sh` is the working path.
Current combined kernel (AMFI fix + camera fix): `work/se_boot/raw/p34_amfi_cam.raw`, built from `p32_livesep.raw`, now in the IPSW build.
**Untested on device** — only the camera-less `p34_amfi` has a confirmed boot; `p34_amfi_cam` needs a fresh `restore_and_boot.sh all`.
