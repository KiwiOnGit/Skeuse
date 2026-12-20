# Touch ID on iOS 6 (iPhone SE and iPhone 6s)

Needs the live 10.2.1 SEP (`skeuse_seploader`). Build with `tools/touchid/build_touchid.sh` (iOS 10 root mounted at
`work/mnt_ios10`, `THEOS` set for the iOS 6 tweaks); `tools/prepare_se_rootfs.sh` installs `tools/touchid/out/`.

| Piece | Where | What |
|---|---|---|
| `skeuse_biometrickitd10` | `/usr/libexec`, job `com.skeuse.biometrickitd10` | iOS 10.2.1 `biometrickitd` from the iOS 10 root, relinked (`macho64_relink.py`, `libSkeuSELog10`) and run by `skeuse_xpc6launch`; MachService `com.apple.biometrickitd`. Sensor plugin `AppleMesaLib.plugin` goes to `AppleBiometricSensor.kext/PlugIns`. Log `/var/tmp/biometrickitd10.log`. |
| `skeuse_touchidd` | `/usr/libexec`, job `com.skeuse.touchidd` | arm64 BiometricKit bridge for iOS 6. Unix socket `/var/run/skeuse_touchid.sock`, text lines. Commands `STATE`, `LIST`, `ENROLL`, `CANCEL`, `RENAME <uuid> <name>`, `DELETE <uuid>`, `MATCH_START`, `MATCH_STOP`; events `FINGER_ON/OFF`, `ENROLL_STATUS <code>`, `ENROLL_PROGRESS <0..255> <msg>`, `ENROLL_DONE <uuid>`, `MATCH_OK <uuid>`, `MATCH_FAIL`. Only root, Preferences and SpringBoard may connect. CLI: `tidctl CMD [secs]`. |
| `SkeuseTouchIDSB.dylib` | SpringBoard | Matches while the Lock screen is on; unlocks on a match. Provides the Skeuse software passcode on the Lock screen (below). Pref `com.skeuse.touchid` `unlockEnabled`. |
| `SkeuseTouchIDPasscode.dylib` | Preferences | General > Passcode Lock becomes "Touch ID & Passcode" with the Touch ID section (unlock switch, fingerprints, Add a Fingerprint) above the stock passcode rows; enrollment screen with the iOS 7+ fingerprint drawing (`/usr/share/skeuse/touchid_ridges.txt`, converted at build time from BiometricKitUI's `TwoSteps.fpenroll` SVGs). |

## iPhone 6s

`tools/port_rootfs_6s.py` now builds and installs these components as part of the 6s hardware step. It uses the
6s's own iOS 10.2.1 root passed through `--ios10` when building `skeuse_biometrickitd10`, `AppleMesaLib.plugin`
and the enrollment drawing. The iOS 6 tweaks remain armv7 and are built with `THEOS` set. `Skeuse6sLayoutFix`
is a separate 6s-only Substrate tweak for the Lock screen camera button, passcode keypad, Spotlight keyboard,
Camera preview and shutter iris. Its source is `tools/Skeuse6sLayoutFix.m` and its build script is
`tools/build_6s_layout_fix.sh`.

The 6s deployment was exercised on an N71AP running iOS 6.1.4. N71mAP and iOS 6 on the SE were not covered by
that 6s-specific hardware validation. No firmware-derived Apple files or built dylibs are stored in the repo.

## Software passcode

The real passcode can't work yet: Skeuse runs the keybag without one, and with a passcode set the iOS 6 unlock is
locked again right away (and the keybag no longer matches what the boot path expects). So the passcode is kept by
Skeuse instead: a salted PBKDF2-SHA256 hash in `/var/mobile/Library/SkeuseTouchID/passcode.plist` (0600, mobile).
It guards the Lock screen and Settings only; it does not encrypt data.

- Settings: `MCProfileConnection isPasscodeSet / changePasscodeFrom:to:outError: / unlockScreenType` and
  `DevicePINController validatePIN:` (not `RestrictionsPINController`) use the store, so the stock Turn Passcode
  On/Off, Change Passcode and Simple Passcode rows work unchanged. The keybag is never touched.
- SpringBoard: `SBDeviceLockController isPasswordProtected / isDeviceLocked / isDeviceLockedOrBlocked /
  attemptDeviceUnlockWithPassword:appRequested:` and `MCProfileConnection
  unlockScreenType` answer from the store (re-applied every 0.4 s because libSkeuSECompat hooks some of them too;
  with no Skeuse passcode set they fall through). Locked again on `com.apple.springboard.lockcomplete` (ignored for 2 s after an unlock, since the previous lock's
  notification can arrive late) or when the Lock screen goes dark.
- Like iOS 7, Touch ID needs the passcode once after SpringBoard starts.
- Not done yet: Require Passcode grace periods (always immediately), failed-attempt lockout.
- Locked out: remove `/var/mobile/Library/SkeuseTouchID/passcode.plist` over SSH and respring.

## Known issues

- `skeuse_touchidd` trips a libsystem_trace assertion when an enrollment completes; launchd restarts it and the
  fingerprint is kept.
