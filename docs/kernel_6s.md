# iPhone 6s kernel patch (experimental)

The iPhone 6s (iPhone8,1) runs the same Skeuse kernel patch as the iPhone SE, ported from the SE's n69 kernelcache to
the 6s's two boards with `tools/port_kernel_n71.py`. The tool and the SE patch are all you need: the 6s patches are
made from the SE's `skeuse-kernel.delta`, so they are release files like `skeuse-kernel-n69u.delta`, not files in git.

The iPhone 6s Plus (iPhone8,2) uses the same two release files (see [iPhone 6s Plus](#iphone-6s-plus) below).

| Release file | release.json key | Applies to (from `iPhone_4.7_10.2.1_14D27_Restore.ipsw`) |
|---|---|---|
| `skeuse-kernel-n71.delta` | `kernel_n71` | `kernelcache.release.n71` (Samsung A9, N71AP) and `kernelcache.release.n66` (Samsung A9, N66AP, 6s Plus) |
| `skeuse-kernel-n71m.delta` | `kernel_n71m` | `kernelcache.release.n71m` (TSMC A9, N71mAP) and `kernelcache.release.n66m` (TSMC A9, N66mAP, 6s Plus) |

Skeuse Manager downloads them with the rest of the release when release.json lists them (same `name`, `sha256`,
`size` entries as `kernel_n69u`). Releases without them still work for the SE.

## Making the release files

Needs Python 3 with `numpy` and `pyimg4`.

    unzip -p iPhoneSE_10.2.1_14D27_Restore.ipsw kernelcache.release.n69 > n69.im4p
    unzip -p iPhone_4.7_10.2.1_14D27_Restore.ipsw kernelcache.release.n71 > n71.im4p
    unzip -p iPhone_4.7_10.2.1_14D27_Restore.ipsw kernelcache.release.n71m > n71m.im4p
    for k in n69 n71 n71m; do pyimg4 im4p extract -i $k.im4p -o $k.raw; done
    for t in n71 n71m; do
      python3 tools/port_kernel_n71.py --stock-n69 n69.raw --stock-target $t.raw \
        --delta skeuse-kernel.delta --out skeuse-kernel-$t.delta --target $t
    done

The output depends only on its inputs. From the v1.1.2 to v1.2.8 `skeuse-kernel.delta` (sha256 `e33ef2f6…76fc`) it is:

| File | Size | sha256 |
|---|---|---|
| `skeuse-kernel-n71.delta` | 220459 | `69ec12de55ff0b8f72a352845867938c0e4943e585a545d0c70e220e410a3966` |
| `skeuse-kernel-n71m.delta` | 220459 | `243ebfb806d519742fd4b076a17bed5860afa9dd4c3ca70d2c00bec8c102e693` |

When `skeuse-kernel.delta` changes, run the tool again and read its report. With the current patch it counts 26
words whose target it could not map (2 adrp, 24 pointers; the 25 it lists all say `target outside segments`).
Those words keep the SE's values. The n71 kernel boots with them as they are.

A `skeuse-kernel.delta` built with the `mapexec` group of `patch_kernelcache_p28.py` has one more run than those: a single
`f9` at n69 `0x81dfe4` (Sandbox System Policy, `file-map-executable`). In the output it must land on a byte that is `ee`,
followed by `00 ed 00`, in the target's stock kernelcache.

## How the port works

The 6s kernelcache is laid out differently from the SE's throughout (unlike n69u, where one region moves). The tool
maps every patched region from n69 to the target by matching code with the PC-relative address fields masked out. It
re-encodes the PC-relative instructions in the patch bytes (b/bl, b.cond/cbz/tbz, ldr literal, adr, adrp plus its
add/ldr) and the 64-bit kernel pointers, so each still points at the same code or data. Code caves whose place is
used in the target are split where no branch crosses and moved into free gaps. On the 6s this happens to one cave
(0x136e8c0, 5524 bytes, split over 0xc46040 and 0xac90c0).

## Tested

On an iPhone 6s (N71AP, Samsung A9) with the n71 patch: iOS 6.1.4 boots with a live SEP (see
`sep_live_boot_6s.md`), reaches Setup and the home screen, and touch, Wi-Fi, both cameras, Bluetooth audio and Voice Memos work. Cellular
does not work yet.

The n71m patch (TSMC A9, N71mAP) was made the same way and has now also been booted, on a separate unit:
iOS 6.1.4 reaches the home screen, and touch, Wi-Fi and both cameras work. The rear camera is
right-way-up, which confirms `rear_needs_rotate180()` reads N71mAP correctly (see `sep_live_boot_6s.md`).
Cellular does not work (same as N71AP). Booted with hacktivation via Skeuse Manager; a real activation,
Bluetooth and audio were not separately checked on this unit. (User report, not the maintainer's own TSMC
hardware.)

## iPhone 6s Plus

The 6s Plus kernelcaches are in Apple's `iPhone_5.5_10.2.1_14D27_Restore.ipsw`: `kernelcache.release.n66` (N66AP,
Samsung A9) and `kernelcache.release.n66m` (N66mAP, TSMC A9). They are the same kernel as the 6s's: the stock n66 and
n71 files have the same size and are byte-identical except for `__PRELINK_INFO` (the kext prelink metadata, 199426
bytes in 5725 runs; the first difference is at 0x16213e2). Running the porter on n66 / n66m produces the same files
as n71 / n71m, byte for byte (same sha256s as the table above), so no extra release files are needed:

    unzip -p iPhone_5.5_10.2.1_14D27_Restore.ipsw kernelcache.release.n66 > n66.im4p    # and .n66m
    for k in n66 n66m; do pyimg4 im4p extract -i $k.im4p -o $k.raw; done
    for t in n66 n66m; do
      python3 tools/port_kernel_n71.py --stock-n69 n69.raw --stock-target $t.raw \
        --delta skeuse-kernel.delta --out skeuse-kernel-$t.delta --target $t
    done

Booted on N66AP (Samsung A9): iOS 6.1.4 reaches Setup and the home screen, and touch, the display, Wi-Fi, Bluetooth, the
speaker and microphone, artwork, Settings, Photos, the keyboard, the battery and charging indicator, the compass and both
cameras work; the LED flash fires for photos and as a video light while recording (tools/skeuse_torchfix.c supplies the
thermal level Celestial's torch gate asks for). Vibration does not work and the gyroscope is untested.
Cellular does not work yet. The n66m patch was made the same way but
has not been booted: I have no TSMC 6s Plus. The board ids are 0x8000/0x06 (n66ap) and 0x8003/0x06 (n66map) from the
10.2.1 BuildManifest.
