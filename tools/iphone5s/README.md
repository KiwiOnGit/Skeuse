# iPhone 5s (iPhone6,1, N51AP, A7) port: working files

Skeuse on the iOS 10.2.1 kernel, tethered. State on 2026-12-23: Setup, touch, Wi-Fi, audio, microphone and the GPU work on the
one phone tested. Not working: camera, Touch ID, cellular, motion. These scripts are as used and expect the layout of the machine they
were written on (`~/skeuse5s`, Legacy iOS Kit in `~/Legacy-iOS-Kit`); no Apple files, tickets or keys are included.

- `kernel/`: `port_kernel_n51.py` moves the SE kernel patches to n51, minus those that only suit 16K pages or the A9. `sepkern.py`
  adds the SEP restore-load change.
- `boot/`: `boot5s.sh` boots a phone in pwned DFU. It gets a SEP ticket for this boot's nonce, loads the SEP firmware tagged `rsep`
  and makes a new system keybag, so keychain items do not survive a reboot yet.
- `gpu/`: the A7 has no OpenGL on Metal, so this uses iOS 10's `AGXGLDriver`. `skeuse_glcd` (arm64) compiles shaders for it and
  `libSkeuSEGLC` connects the two and flushes frames before a swap. `skeuse_gpu` switches the UI between GPU and software drawing.
- `diag/`: small on-device probes.

The 5s kernel gives 32-bit apps 4K pages. SE patches that assume 16K (in `patch_dyld_cache_16k.py`: JavaScriptCore getpagesize and
QuartzCore Shmem) must be left at their stock bytes, or apps crash and the screen stays black below the status bar.
