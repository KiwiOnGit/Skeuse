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

# Builds the on-device iOS 6 armv7s tools against stub .tbd files and ad-hoc signs them.
set -e
cd "$(dirname "$0")"; mkdir -p out
for t in skeuse_usbprobe skeuse_wifiloader skeuse_mtprobe skeuse_hidkey skeuse_launch skeuse_mtstate skeuse_seploader skeuse_sahara skeuse_mkbstate skeuse_aksstate skeuse_xpc6launch skeuse_ccwait skeuse_ldval skeuse_ctping skeuse_mtwatch; do
  if [ "$t" = skeuse_ccwait ] && [ "${CELLULAR:-0}" != 1 ]; then continue; fi
  xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fno-builtin -fno-stack-protector -D_FORTIFY_SOURCE=0 -c $t.c -o out/$t.o 2>&1 | grep -v incompatible-sysroot || true
  xcrun ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -e _main -o out/$t out/$t.o tbd/*.tbd
  if [ -f $t.ent.plist ]; then codesign -f -s - --entitlements $t.ent.plist out/$t; else codesign -f -s - out/$t; fi
done
xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector -Wall -Wextra -c h6isp_mediacapture.c -o out/h6isp_mediacapture.o 2>&1 | grep -v incompatible-sysroot || true
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
  -install_name /System/Library/MediaCapture/H6ISP.mediacapture \
  -exported_symbol _H6ISPCaptureDeviceCreate \
  -o out/H6ISP.mediacapture out/h6isp_mediacapture.o tbd/libSystem.tbd
codesign -f -s - out/H6ISP.mediacapture
xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector -D_FORTIFY_SOURCE=0 -Wall -Wextra -c h264h2_videoencoder.c -o out/h264h2_videoencoder.o 2>&1 | grep -v incompatible-sysroot || true
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 \
  -install_name /System/Library/VideoEncoders/H264H2.videoencoder \
  -exported_symbol _H264H2EncoderRegister \
  -o out/H264H2.videoencoder out/h264h2_videoencoder.o tbd/libSystem.tbd
codesign -f -s - out/H264H2.videoencoder
ls -la out
