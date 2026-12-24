# iPhone 5s camera (A7, IMX164 rear, OV9762 front)

State on 2026-12-24, tested on one 5s: the rear preview shows, but it is laggy and a few seconds behind. Still capture, video
and the front camera are untested.

- Plug-in: build `tools/ondevice/h6isp_mediacapture.c` with `-DSKEUSE_5S`.
- Files to take from your own 5s's iOS 10.2.1 and put in `/System/Library/MediaCapture/H6ISP/`: `adc-athena.bin` (firmware) and
  the IMX164 setfiles 8121/8122, which sit inside Apple's `H6ISP.mediacapture` at 0x6e000 and 0x72000 (0x3438 bytes each).
- `camfix6.c`: the kernel refuses the preview resize (e00002c2), so this does it on the CPU. Likely the cause of the lag.
- `camprobe.c`: loads the firmware and prints the sensors and their modes.
