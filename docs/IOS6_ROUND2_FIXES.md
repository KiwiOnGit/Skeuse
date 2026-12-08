# iOS 6 on iPhone SE: round-2 fixes and how they were found

This page covers the boot blockers found after the "logs scroll, then the LCD turns off" fixes:
- what each blocker was
- the evidence for it
- the fix and where it lives
- the debugging tools and method used to find it

docs/ has the full blocker list. This page is the reference for patches 16–20, the software-render setup, and the tooling.

Kernel addresses are for the 14D27 kernelcaches. n69 and n69u have identical words at every patched site. The prelinked kexts (`__PLK_TEXT_EXEC`) sit at different addresses in the two builds, so patch 19 has per-model addresses.
`fileoff = VA − 0xfffffff007004000` for `__TEXT`/`__TEXT_EXEC`. For `__PLK_TEXT_EXEC`: `fileoff = VA − 0xfffffff0063e4000 + 0x900000`.

---

## 1. Where each fix lives

| Fix | Device | Emulator |
|---|---|---|
| Kernel patches 1–20 | `tools/patch_kernelcache_se.py` → `deploy/kernelcache.skeuse.n69{,u}.raw` | `emu/Inferno/hw/arm/apple-silicon/kernel_patches.c` (applied at load) |
| What the phone actually boots | `work/se_boot/kernelcache.skeuse.n69.img4` = stock n69 + `work/se_boot/kc.norenames.bpatch`, packed `rkrn`, LZSS, `extra.n69.bin` as IM4P extra, signed with `IM4M` | — |
| Diagnostic kernel (backlight/chestnut/pinot renamed so the panel stays lit) | `work/se_boot/kernelcache.skeuse.n69.diag-renames.img4` = stock + `kc.bpatch` | — |
| GPU parked, software rendering | `tools/prepare_se_rootfs.sh` step 3b (already applied on the phone) | already applied in `work/emu_disk/skeuse_hybrid.img` |

### Rebuilding the device img4

```bash
PY=tools/venv/bin/python
python3 tools/patch_kernelcache_se.py work/extracted/kernelcache.n69.raw deploy/kernelcache.skeuse.n69.raw
```

The `.bpatch` files are `offset orig new` lines against stock `work/extracted/kernelcache.n69.raw`. They also hold the device-only `haltRestart`/APFS bytes that the patcher doesn't produce.

1. Apply the `.bpatch` file to stock to get the device raw.
2. Strip the trailing `extra.n69.bin` bytes from that raw.
3. Pack and sign:

```bash
$PY -m pyimg4 im4p create -i body.raw -o kc.im4p -f rkrn -d KernelCacheBuilder-1162.30.1 --lzss --extra work/se_boot/extra.n69.bin
$PY -m pyimg4 img4 create -p kc.im4p -m work/se_boot/IM4M -o work/se_boot/kernelcache.skeuse.n69.img4
```

4. Verify by extracting the payload again and comparing it byte-for-byte with the raw.

Previous kernels are kept in `work/se_boot/backup_pre_fix/`, `work/se_boot/backup_pre_p17p18/`, `work/se_boot/backup_pre_p19/` and `work/se_boot/backup_pre_p20/`.

Shortcut for a single new patch: run the patcher on stock for the old and the new patch set, and copy only the bytes that differ between those two outputs onto the current device raw. That keeps the device-only bytes. Then regenerate the `.bpatch` as a stock→device diff.

---

## 2. Patch 16: allow a read-write remount of `/`

- **Symptom:** the LCD goes off right after launchd starts.
  - iOS 6 `launchctl` runs `mount -vat nonfs` to upgrade `/` to read-write.
  - The iOS 10 `mount_common` refuses `MNT_UPDATE` on the root mount, so the mount fails.
  - `launchctl` then writes `auto-boot=false` and calls `reboot()`.
  - The IOKit shutdown powers the panel off, and the patched `haltRestart` spins forever.
- **Fix:** at `0xfffffff0071bd518`, `ldrb w8,[x8,#0x71]` → `mov x8,xzr`. The emulator applies the same patch ("allow remounting rootfs").

## 3. Patch 17: mmap "fourk" for sub-16KB file segments

- **Symptom:** many iOS 6 plug-ins and bundles crash in their first page with SIGBUS/SIGSEGV. Affected: configd plug-ins, UserEventAgent agents, mstreamd plug-ins.
- **Cause:**
  - iOS 6 binaries are laid out for 4KB pages. 290 dylibs/bundles outside the shared cache have segments that start 4KB-aligned but not 16KB-aligned (`tools/debug/scan16k.py`).
  - dyld maps each segment with `mmap(addr, len, prot, MAP_FIXED|MAP_PRIVATE, fd, off)`.
  - iOS 10's mmap (sysent 197, `0xfffffff007394f74`) truncates `addr` and `off` to 16KB for `MAP_FIXED` and adds `VM_FLAGS_OVERWRITE`.
  - So the segment gets the wrong file bytes, or overwrites the neighbouring segment's page.
- **Fix:**
  - hook A at `0xfffffff007394fc4` saves the untruncated length
  - hook B at `0xfffffff007395624` replaces the `bl vm_map_enter_mem_object_control`
  - both jump into a 136-instruction cave at `0xfffffff0074fb480`
- The cave runs only for file mappings with `MAP_FIXED` whose range is 4KB- but not 16KB-aligned. It splits the range:
  - **head** `[a, min(round16(a), e))`: mapped with VM flag 4, the kernel's 4KB ("fourk") pager that `load_machfile`'s `map_segment` already uses for the same layout
  - **middle** `[round16(a), trunc16(e))`: mapped normally, `VM_FLAGS_OVERWRITE` kept
  - **tail** `[trunc16(e), e)`: fourk-mapped, only if `trunc16(e) >= round16(a)`
  - For each fourk piece, `VM_FLAGS_OVERWRITE` is cleared. On `KERN_NO_SPACE` the cave runs `vm_map_remove(map, trunc16(addr), +16KB)` once and retries.
- **Verified (emulator):** UserEventAgent is crash-free, configd loads every plug-in, and mstreamd runs.
- **Two bugs fixed while writing the cave:**
  - Mapping the whole range as one fourk entry breaks bundles whose last TEXT page is shared.
  - A tail test of `trunc16(e) > a` skipped the only page of a small aligned image, which left the Mach-O header unmapped. dyld's `markLINKEDIT` then dereferenced NULL.

## 4. Patch 18: code-signature check of <16KB Mach-O headers

- **Symptom:** launchd logs `(com.apple.lsd) Exited: Killed: 9` (and the same for `com.apple.FileCoordination`) every 10 s. The syscall tracer shows no syscall at all from the child.
- **How it was found:**
  1. A conditional lldb breakpoint after `load_machfile` in `exec_mach_imgact` (`0xfffffff007387050`, the `badtoolate` path) showed `lret = 4` (`LOAD_FAILURE`).
  2. Turning every literal `LOAD_FAILURE` site into `brk` (`SKEUSE_LOADFAIL_BRK=1`) didn't fire, and neither did conditional breakpoints after every call in the loader.
  3. So the 4 was set inside the loader, in its `w2` return variable. A breakpoint at the loader's common exit `0xfffffff0073fd664` with `$w2 == 4` gave `x30 = 0xfffffff0073fc8ec`.
- **Cause:**
  - The code returning to `0xfffffff0073fc8ec` is `parse_machfile`'s header code-signature check. It validates the in-kernel copy of the header region, which is read at `round_page(header + sizeofcmds)` = 16KB, against the code directory.
  - If validation fails (`cbz w0`) or reports tainted (`tbnz w8,#0`), it clears CS_VALID and returns `LOAD_FAILURE`.
  - iOS 6 code directories hash 4KB pages up to `codeLimit`. In an executable whose whole file is smaller than 16KB (`lsd` 9504 B, `filecoordinationd` 9504 B), the last sub-pages of that 16KB window have no hash slot, so the check always fails.
  - Larger executables have signed bytes across the whole first 16KB and pass.
- **Fix:**
  - NOP `0xfffffff0073fc8ec` (`cbz w0`, word `0x340000a0`) and `0xfffffff0073fc8f4` (`tbnz w8,#0`, word `0x37000068`).
  - Signature enforcement is already relaxed by patches 2/4/13 and the boot-args `amfi_get_out_of_my_way=1 cs_enforcement_disable=1`.
- **Verified (emulator):** lsd made 282 syscalls in a 5-min trace (previously 0) and is no longer killed.
- **Why it matters:** lsd is LaunchServices, which SpringBoard needs to register and launch apps.

## 4b. Patch 19: `pthread_t` at stack top (PTHREAD_T_OFFSET 0)

- **Symptom:**
  - mediaserverd segfaults at `pthread_create+0x2a2` (`ldr r0,[r6,#0x858]` on the new `pthread_t`) right after a short-lived `NSThread` exits.
  - ubd segfaults in `pthread_detach` → `_pthread_find_thread`.
- **How it was found:**
  1. `SKEUSE_SYSTRACE=mediaserverd` showed the child thread calling `__bsdthread_terminate(0x1918f000, 0x84000)`, then the creator faulting on its own `pthread_t`.
  2. The pthread kext's function table was read from the live global `0xfffffff0075aff00` through lldb: `+80` create `0x6bac068`, `+88` register `0x6bac900`, `+96` terminate `0x6bac6fc` (n69u).
  3. Disassembling `_bsdthread_create` showed the `PTHREAD_T_OFFSET` (0x3000) additions.
- **Cause:**
  - iOS 10 allocates `guard(16K) + stack + round16(pthsize + 0x3000)` and places `th_pthread` at `base + guard + stack + 0x3000`.
  - iOS 6 libc assumes `pthread_t` sits exactly at stack top. On exit it frees `[pthread − stack − 16K, +stack + 16K)`, which is `base + 0x3000` onward.
  - `mach_vm_deallocate` rounds that range out to 16KB pages, so it also unmaps the page holding `pthread_t`, which the creator is still using.
- **Fix:**
  - The two offset sites in `_bsdthread_create` become `add …, #0`: `0x11400c08` → `0x11000008` (`add w8, w0, #0`), and `0x91400f1a` → `0x9100031a` (`add x26, x24, #0`).
  - n69u: VA `0xfffffff006bac1dc` / `0xfffffff006bac340`.
  - n69: VA `0xfffffff006ba71dc` / `0xfffffff006ba7340`, file `0x10c31dc` / `0x10c3340`. The kext is 0x5000 lower; the function matches 385/421 words at that shift.
  - The workqueue thread paths (`0x6baedb0`, `0x6bafb1c`, `0x6bae4ac`) are left alone: the kernel allocates and frees those itself, so they are consistent.
  - Both the patcher and `kernel_patches.c` check the original words before writing.
- **Verified (emulator):** mediaserverd runs `bsdthread_create` / `bsdthread_terminate` cleanly, loads its HAL plug-ins and starts AVConferenceServer. In a 7-minute boot neither mediaserverd nor ubd crashes.
- **Side effect seen in the emulator only:** ubd then busy-loops in a CFNetwork synchronous wait (`CFNetwork+0x53612`). That loop calls `CFRunLoopRunInMode(deadline − now)` until done and never checks whether the deadline has passed. It happens because configd crashes in the emulator (`SCNetworkReachability server failure`), so it should not happen on the device.

## 4c. Patch 20: misphased `MAP_FIXED` file mappings

- **Symptom:** `mmap() error 22 at address=…, segment=__LINKEDIT in Segment::map()` for `VirtualAudio.plugin` (mediaserverd), `USBEthernetSharing` and `com.apple.spd` (UserEventAgent). configd hit a `Trace/BPT trap` every 60 s.
- **Cause:**
  - In each of these, `__LINKEDIT`'s vmaddr − fileoff isn't a multiple of 16KB, because `__DATA` vmsize > filesize. Example: USBEthernetSharing maps file `0x6000` at address `…b000`.
  - iOS 10 mmap rejects such a `MAP_FIXED` mapping twice:
    - `0xfffffff007395090`: `(addr − (pos & 0x3fff)) & 0x3fff` → EINVAL
    - `0xfffffff007395394`: `addr & ~0x3fff != addr` → EINVAL
  - A 4KB kernel only needs 4KB phase agreement.
- **How it was found:**
  1. Relaxing only the first check left the error in place.
  2. lldb breakpoints on the new cave and on caveB showed misphased requests passing 0x74fb7e4 but never reaching caveB.
  3. That led to the second check.
- **Fix** (requires patch 17):
  - `0x7395090` → `b mm_ext` (`0x74fb7d8`). It keeps EINVAL for `MAP_ANON` or a non-4KB-aligned `addr − pageoff`; anything else continues.
  - `0x7395394` → `and x12, x28, #~0xfff`.
  - caveB `0x74fb4c0` → `b gate_ext` (`0x74fb780`): also take the fourk path when the truncated address isn't 16KB-aligned.
  - caveB `0x74fb55c` → `b mid_ext` (`0x74fb794`): if `(a − off0) & 0x3fff`, map each middle 16KB page with `fk`, the fourk pager, so no unaligned file offset reaches the normal pager.
  - The new words are generated by checking each branch target against the existing cave labels (`orig_tail 0x74fb5fc`, `tail 0x74fb598`, `done 0x74fb5d8`, `fk 0x74fb600`).
- **Verified (emulator):**
  - No `mmap() error` remains.
  - The three bundles load.
  - configd runs for the whole boot; its 60 s crash loop and the `SCNetworkReachability server failure` messages are gone.

## 4d. ubd busy loop (not a kernel issue)

- ubd calls `CFURLConnectionSendSynchronousRequest(…, timeout 60 s)` at `0x9521e`. Its runtime slide (0xdb000 in one boot) was recovered by brute-force matching of return addresses against Thumb `bl`/`blx` sites.
- CFNetwork's synchronous wait (`CFNetwork+0x53612`) loops `CFRunLoopRunInMode(deadline − now, true)` until done, with no exit once the deadline has passed.
- With no network route, the loader thread only makes `sysctl` route queries. It opens no socket and arms no timer, so the request never finishes and the caller spins.
- `mk_timer_arm` (trap −93) was ruled out: iOS 6 passes the 64-bit deadline in r1:r2, and SpringBoard's timers advance about 24M ticks (1 s) per arm.
- **Status: ubd is DISABLED for now.** `tools/prepare_se_rootfs.sh` step 3c parks `com.apple.ubd.plist` in `/.skeuse_backup/disabled_daemons/`. The emulator image has the same change; after it, ubd makes no syscalls and nothing else logs errors.
- **To re-enable later** (the goal is working iCloud): move the plist back to `/System/Library/LaunchDaemons/`.
  - Bring up networking first: Wi-Fi/baseband, a working route, SCNetworkReachability.
  - Then check whether the synchronous request completes or still spins.
  - If it still spins offline, fix the wait instead of disabling the daemon: patch the CFNetwork loop at `CFNetwork+0x53612` to exit once `deadline − now <= 0`.

## 4e. Round 3 (first real-device UI boot): CoreData allocator and CommCenter

### CoreData accessor-trampoline allocator (dyld cache)
- **Symptom:** accountsd and assetsd crash at `CoreData+0x2a2a0` (`0x30f202a0`) with SIGBUS `KERN_PROTECTION_FAILURE` at `<page>+0x300c`.
- **What the code does:** helper `0x30f202b0` (called from `0x30f20224`) builds trampolines.
  1. `vm_allocate(&a, 0x2000)`
  2. `vm_deallocate(a+0x1000, 0x1000)`
  3. `vm_remap(&(a+0x1000), 0x1000, FIXED, task, 0x30fe0000, copy=1)`, a COW RX copy of the code template.

  Each 8-byte stub `mov r1,pc; mov r12,lr; bl common` returns the word at `stub_4K_page − 0x1000` (index = `(pc & 0xfff) >> 1`). The value slot is computed by the helper as `((r1>>1)&0x7fc) | ((r1−0x1000)&~0xfff)`.
- **Why it breaks:** 32-bit tasks on the iOS 10 kernel have 4 KB-granular maps over 16 KB hardware pages. The RW data page and the RX code page land in one hardware page with a single protection.
- **v1 (superseded):** copying the template into RW memory leaves the stubs non-executable (SIGBUS instruction fetch at `<page>+0x1018`, seen on device).
- **v2:** keeps CoreData's own vm_remap, aligned to 16 KB:
  - `helper+0x3a` (`0x30f202ea`): `mov.w r2,#0x2000` → `#0xc000`.
  - `helper+0x54..+0xa3` (`0x30f20304`, file `0xf20304`):
    ```
    a16 = (a+0x3fff)&~0x3fff; code = a16+0x4000; [sp+0x28] = code
    vm_deallocate(task, code, 0x4000)             -> fail: [sp+0x28]=0
    vm_remap(task, &[sp+0x28], 0x4000, 0, FIXED, task, 0x30fe0000, 1, &cur, &max, 0)
    b.w helper+0xa4
    ```
    The stubs (first 4 KB of the remapped page) read `a16+0x3000`, inside the RW hardware page at `a16`.
- **Where it lives:** in `tools/patch_dyld_cache_16k.py`, which upgrades both stock and v1.
- **Status:** applied on the phone; waiting for a boot.

### CommCenter never launched on iPhone8,4
- **Cause:** all three variants (`CommCenter`, `CommCenterClassic`, `CommCenterLite`) use `LimitLoadToHardware.machine`, and none of the lists includes `iPhone8,4`.
- **Effect:** CoreTelephony returns `(2,5)` everywhere, and Setup.app crashes on a released CT object.
- **Fix:** add `iPhone8,4` to `CommCenterLite` (`CommCenterClassic -L`, the modem-less mode). This is `tools/prepare_se_rootfs.sh` step 3d, and it's already applied on the phone.

## 5. GPU parked, software rendering

- The iOS 10 A9 GPU userland can't run under iOS 6:
  - the shared cache's IOAccelerator shadows the overlaid one
  - the GLD plug-in ABI and the IOAccelerator user-client ABI differ (FINDINGS §2.3–2.6)
- What `prepare_se_rootfs.sh` step 3b does:
  - moves `AGXMetalA9.bundle`, `AppleMetalGLRenderer.bundle`, `Metal.framework` and `GPUCompiler.framework` into `/.skeuse_backup/gpu_overlay`
  - sets `EnvironmentVariables` `CA_NO_ACCEL=1` and `CA_ENABLE_OGL=0` in `com.apple.backboardd.plist`
- With that, iOS 6 QuartzCore renders in software and presents through IOMobileFramebuffer swaps, which kernel patches 11/12/15 shim.

## 6. SEP

- iBEC always creates the `SEPFW` memory-map entry (iBEC code at `0xeddc`), so the kernel's SEP-firmware assert can't fire even though the tethered boot sends no sepOS.
- Without a running SEP, AppleKeyStore fails some selectors. The emulator logs `AppleKeyStore: operation failed (sel 17, e00002c2)` and continues; keybagd runs.
- This still needs checking on the device.

---

## 7. Debugging tools

### `SKEUSE_SYSTRACE` (in `emu/Inferno/target/arm/helper.c`)

```bash
SKEUSE_SYSTRACE=lsd,backboardd,SpringBoard tools/run_emu.sh > trace.log 2>&1
```

- Prints every AArch32 `svc` from the named processes (name matched by substring against `p_comm`):
  `[SYS comm] t=<thread> sc=<r12> r0= r1= r2= r3= pc= lr= bt: <r7 frame chain>`
- `sc > 0` is a BSD syscall, `sc < 0` a Mach trap (−31 `mach_msg`, −26 `mach_reply_port`, …), and `0x80000000` the TLS-set fast trap.
- The trace shows entry arguments only, not return values.
- Find which shared-cache image an address in the backtrace belongs to with `tools/debug/whichlib.py <cache> <addr>…`. Symbolicate with `tools/debug/syms.py <cache> <install-name> ""`.

### Kernel traps (in `kernel_patches.c`)

- `SKEUSE_LOADFAIL_BRK=1`: replaces the literal `LOAD_FAILURE` sites in the Mach-O loader with `brk #0x400+i`.
- `SKEUSE_SIGKILL_BRK=1`: hooks `psignal_internal` (`0xfffffff0073a19d8`). When signum == 9 it spins at `0xfffffff0074fb708`. Attach gdb and break there, then read `x0` (proc), `x30`, and the frame chain.
- Panic text never reaches the serial console after launchd starts. Prefer spin loops plus gdb over `brk`.

### lldb on the emulator's gdb stub

- Add `-gdb tcp:127.0.0.1:1234` to the QEMU command line, then:

```
lldb -b -s script.txt
# script.txt:
settings set plugin.process.gdb-remote.target-definition-file ""
gdb-remote 127.0.0.1:1234
breakpoint set -a 0xfffffff0073fd664 -c '$w2 == 4'
continue
register read
```

- Kernel struct offsets: `thread->task +800`, `task->bsd_info +864`, `proc->p_comm +620`, `thread->map +808`. Current process name:
  `memory read -fc -c16 '*(unsigned long*)(*(unsigned long*)($tpidr_el1+800)+864)+620'`
- Breakpoints slow the guest a lot (about 5×). Unconditional breakpoints on rarely hit addresses are cheap. Conditional breakpoints on hot paths can stop the guest from ever reaching late-boot daemons.
- lsd and FileCoordination start **on demand** (MachServices). To exercise them early, temporarily add `RunAtLoad` to their plists in the emulator image. Remove it afterwards; it was removed after this investigation.

### Disassembly

- `tools/debug/dis2.py <kernel> <va_start> <va_end>` gives exact-address arm64 disassembly via Homebrew `llvm-mc`. It keeps placeholders for invalid words, so addresses never drift.
- Plain `llvm-mc` output silently drops invalid words and shifts every following address.

### Reading the guest syslog

```bash
python3 tools/gpt_mode.py 512 work/emu_disk/skeuse_hybrid.img
hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount work/emu_disk/skeuse_hybrid.img
mount_hfs -o rdonly /dev/diskNs3 /some/dir     # Data volume; log is /some/dir/log/system.log
# ...
umount /some/dir; hdiutil detach diskN
python3 tools/gpt_mode.py 4k work/emu_disk/skeuse_hybrid.img
```

- The syslog is appended across boots. Split it at `*** launchd[1] has started up. ***`.
- For read-write edits, mount with `diskutil mount -mountPoint`.

### Helper files in `tools/debug/`
- `run_emu_gdb.sh`: the emulator command line with `-gdb tcp:127.0.0.1:1234`. `T=<seconds>` sets the timeout.
- `dis2.py`, `dis64.sh`: arm64 kernel disassembly.
- `whichlib.py`, `syms.py`: shared-cache address → image, and image symbol tables.
- `scan16k.py`: finds dylibs/bundles with 4KB-aligned, non-16KB-aligned segments.
- `mmap_fourk_cave.s`: source of the patch-17 cave. External branch targets are placeholder labels fixed up after assembling; `patch_kernelcache_se.py` holds the final words.
