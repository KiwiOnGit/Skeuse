# SkeuSE IPSW (one-command restore with turdus_merula)

`tools/build_skeuse_ipsw.py` turns the stock iPhone SE 10.2.1 (14D27) IPSW into `work/ipsw/SkeuSE_iPhoneSE_iOS6_14D27.ipsw`.
Everything stays stock (10.2.1 SEP, restore ramdisk, restore kernel, iBoot/LLB, baseband) except:

| Component | Replaced by |
|---|---|
| `OS` `058-67114-028.dmg` | iOS 6 root: GPT [EFI 409600 s, HFSX 6689520 s] (Apple's exact map, `MinimumSystemPartition` 3266 MB), UDZO + `asr imagescan`. `private/var` seeded from `data.tar` (the restore copies the root's `/private/var` onto the data slice). `fstab` = `/dev/disk0s1s1 /`, `/dev/disk0s1s2 /private/var`. |
| `KernelCache` | `kernelcache.skeuse.n69` (krnl IM4P, LZSS + 49 KB extra, from `work/se_boot/raw/p31_livesep.raw`). `RestoreKernelCache` stays stock. |

BuildManifest keeps ProductVersion 10.2.1 / 14D27 (turdus_merula matches on them); only the Digest of `OS` and `KernelCache` is updated in the n69ap identities.
Modeled on how Legacy iOS Kit builds IPSWs: unzip stock, swap components, patch manifest digests, re-zip stored.

## Build (macOS, no root)
    tools/build_flash_image.py          # work/flash/{root,data}.tar
    # kernel IM4P: body = p31_livesep.raw minus extra.n69.bin
    tools/venv/bin/pyimg4 im4p create -i body.raw -o work/ipsw_build/kernelcache.skeuse.n69 -f krnl -d KernelCacheBuilder-1162.30.1 --lzss --extra work/se_boot/extra.n69.bin
    tools/build_skeuse_ipsw.py
Ownership without root: extract as the user onto an HFSX volume, then `patch_owners` rewrites uid/gid/mode in every catalog record (and hard-link inodes) from the tars; `verify_owners` re-reads the image and compares all 56k records. Linux builders can use xpwn's `hfsplus` (`chown`/`chmod`/`addall`) for that step; the finished IPSW is usable on Linux and macOS.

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

## Linux build path (not written, not tested)
Same IPSW layout, different image step: create the GPT/EFI+HFSX image (the GPT writer in build_skeuse_ipsw.py is pure Python), format the HFSX partition with `mkfs.hfsplus -s` or xpwn `hfsplus`, populate with xpwn `hfsplus <img> addall/chown/chmod/symlink` from root.tar + data.tar (ownership comes from the tar, no root needed), convert to UDZO with xpwn `dmg build`, and add ASR checksums (Apple `asr imagescan` has no Linux equivalent; Legacy iOS Kit passes Apple's already-scanned dmg through, so a Linux path needs an ASR-compatible dmg writer or the IPSW built on a Mac). Open question before porting: whether the restore's ASR needs the scan metadata at all for a tethered `-o` restore.
