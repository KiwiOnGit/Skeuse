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

# Builds deploy/se_hardware/usr/lib/libSkeuSECompat.dylib (armv7s): iOS 10 symbol shims, Metal/GL glue, and the per-process
# modules (skeuse_*.c, libSkeuSE*.c; each gates itself by getprogname() and has an off-switch file in /private/var/tmp).
set -e
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
for f in skeuse_enhancements skeuse_ios7api skeuse_sbfix skeuse_mtpower skeuse_appstore skeuse_ca_flush skeuse_weather skeuse_stocks skeuse_veteris skeuse_tweaks skeuse_camtrace skeuse_maps skeuse_facetime skeuse_model5 skeuse_music libSkeuSE2FA libSkeuSESafari skeuse_webport ondevice/ios7/skeuse_mshook7 skeuse_compat skeuse_mtlc_client skeuse_gl_rowbytes skeuse_eagl_queue skeuse_iosurface_align skeuse_prof skeuse_swaptrace skeuse_akslock; do
  xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fblocks -fno-stack-protector -Wall ${SKEUSE_SIGNIN_TRACE:+-DSKEUSE_SIGNIN_TRACE=1} -c $f.c -o $T/$(basename $f).o 2>&1 | grep -v "incompatible-sysroot\|using sysroot" || true
done
OUT=${1:-../deploy/se_hardware/usr/lib/libSkeuSECompat.dylib}
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 -install_name /usr/lib/libSkeuSECompat.dylib \
  -compatibility_version 1.0 -current_version 1.0 -U _LBGetApplicationDocumentUsageInformation -U _objc_exception_throw \
  ${SKEUSE_SIGNIN_TRACE:+-U _SSLWrite -U _SSLRead} -o "$OUT" $T/*.o compat_tbd/*.tbd
codesign -f -s - "$OUT"
nm -gU "$OUT" | awk '{print $3}'
