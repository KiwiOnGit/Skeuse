#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

# Touch ID for iOS 6 on the SE (needs the live 10.2.1 SEP that skeuse_seploader loads). Output: tools/touchid/out/
#  - skeuse_biometrickitd10 + AppleMesaLib.plugin: iOS 10.2.1 biometrickitd and its sensor plugin, taken from the
#    iOS 10 root (work/mnt_ios10), relinked for skeuse_xpc6launch and re-signed with their own entitlements.
#  - skeuse_touchidd: arm64 BiometricKit bridge, unix socket /var/run/skeuse_touchid.sock; tidctl: its CLI.
#  - touchid_ridges.txt: the enrollment fingerprint drawing, converted from BiometricKitUI's TwoSteps.fpenroll SVGs.
#  - SkeuseTouchIDSB.dylib / SkeuseTouchIDPasscode.dylib (iOS 6, armv7): needs Theos ($THEOS) and an iOS 9.3 SDK.
# Nothing from Apple is stored in the repo; it all comes from the iOS 10 root you already extract.
set -e
cd "$(dirname "$0")"
REPO=$(cd ../.. && pwd); IOS10=${IOS10:-$REPO/work/mnt_ios10}; OUT=$PWD/out; mkdir -p "$OUT"
RELINK="python3 -I $REPO/tools/ondevice/macho64_relink.py"

# arm64 bridge daemon + CLI (stub .tbd files keep them independent of an SDK)
( cd daemon
  xcrun clang -target arm64-apple-ios10.0 -O1 -Wall -Wno-unused-function -c skeuse_touchidd.c -o "$OUT/skeuse_touchidd.o"
  xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -e _main -o "$OUT/skeuse_touchidd" "$OUT/skeuse_touchidd.o" libSystem.tbd libobjc.tbd CoreFoundation.tbd
  $RELINK "$OUT/skeuse_touchidd" /usr/lib/libSkeuSELog10.dylib
  codesign -f -s - --entitlements touchidd.ents "$OUT/skeuse_touchidd"
  xcrun clang -target arm64-apple-ios10.0 -O1 -c tidctl.c -o "$OUT/tidctl.o"
  xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -e _main -o "$OUT/tidctl" "$OUT/tidctl.o" libSystem_ctl.tbd
  $RELINK "$OUT/tidctl"
  codesign -f -s - "$OUT/tidctl" )

# iOS 10.2.1 biometrickitd + AppleMesaLib.plugin from the iOS 10 root
if [ -f "$IOS10/usr/libexec/biometrickitd" ]; then
  codesign -d --entitlements :- "$IOS10/usr/libexec/biometrickitd" > "$OUT/biometrickitd.ents" 2>/dev/null
  cp "$IOS10/usr/libexec/biometrickitd" "$OUT/skeuse_biometrickitd10"
  $RELINK "$OUT/skeuse_biometrickitd10" /usr/lib/libSkeuSELog10.dylib
  codesign -f -s - --entitlements "$OUT/biometrickitd.ents" "$OUT/skeuse_biometrickitd10"
  rm -rf "$OUT/AppleMesaLib.plugin"
  cp -R "$IOS10/System/Library/Extensions/AppleBiometricSensor.kext/PlugIns/AppleMesaLib.plugin" "$OUT/"
  F=$IOS10/System/Library/PrivateFrameworks/BiometricKitUI.framework/Bundles/TwoSteps.fpenroll
  python3 -I tools/svg2ridges.py "$F/drawing.svg" "$F/extended.svg" > "$OUT/ridges.raw"
  python3 -I tools/ridges_for_bundle.py "$OUT/ridges.raw" > "$OUT/touchid_ridges.txt"
else
  echo "warning: $IOS10/usr/libexec/biometrickitd missing (mount the iOS 10.2.1 root): skipping biometrickitd/Mesa/ridges" >&2
fi

# iOS 6 tweaks
if [ -n "$THEOS" ]; then
  make -C ios6 THEOS="$THEOS" TARGET_CODESIGN="${TARGET_CODESIGN:-codesign}" \
    TARGET_CODESIGN_FLAGS="${TARGET_CODESIGN_FLAGS:---force -s -}"
  cp ios6/.theos/obj/debug/SkeuseTouchIDSB.dylib ios6/.theos/obj/debug/SkeuseTouchIDPasscode.dylib "$OUT/"
  cp ios6/springboard/SkeuseTouchIDSB.plist ios6/prefs/SkeuseTouchIDPasscode.plist "$OUT/"
else
  echo "warning: THEOS not set: skipping the iOS 6 tweaks" >&2
fi
ls -la "$OUT"
