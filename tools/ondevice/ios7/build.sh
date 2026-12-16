#!/bin/bash
# Build the iOS 7-only on-device tools into ./out (armv7s, iOS 6.0 deployment target as the stub tbd set expects).
set -euo pipefail
cd "$(dirname "$0")"; T=../tbd; mkdir -p out
build() {  # name entitlements-or-"" [ld flags...]
  local n=$1 ent=$2; shift 2
  xcrun clang -fblocks -target armv7s-apple-ios6.0 -O1 -marm -fno-builtin -fno-stack-protector -D_FORTIFY_SOURCE=0 -c "$n.c" -o "out/$n.o"
  xcrun ld -arch armv7s -platform_version ios 6.0 6.0 "$@" -o "out/$n$SUF" "out/$n.o" $T/*.tbd
  codesign -f -s - ${ent:+--entitlements $ent} "out/$n$SUF"
}
SUF=""; build skeuse_seploader7 skeuse_seploader7.ent.plist -bind_at_load -e _main
build skeuse_rsh "" -undefined dynamic_lookup -e _main
build skeuse_rx "" -undefined dynamic_lookup -e _main
build skeuse_sepdiag "" -bind_at_load -undefined dynamic_lookup -e _main
SUF=.dylib; build skeuse_akoff "" -dylib -undefined dynamic_lookup
build skeuse_aklog "" -dylib -undefined dynamic_lookup
build skeuse_ca_flush7 "" -dylib -undefined dynamic_lookup
build skeuse_netd7 "" -dylib -undefined dynamic_lookup
build skeuse_appsync7 "" -dylib -undefined dynamic_lookup
SUF=""; build skeuse_tstack skeuse_tstack.ent.plist -undefined dynamic_lookup -e _main
SUF=""; build skeuse_pidsr "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_kctest skeuse_kctest.ent.plist -undefined dynamic_lookup -e _main
SUF=""; build skeuse_snd "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_getvol "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_lu "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_lsp "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_fbshot "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_fc "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_ci "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_plr "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_np "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_open "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_touch "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_avcap "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_audprobe "" -undefined dynamic_lookup -e _main
SUF=.dylib; build skeuse_cvmfix "" -dylib -undefined dynamic_lookup
SUF=.dylib; build skeuse_camfix "" -dylib -undefined dynamic_lookup
SUF=""; build skeuse_cvtest "" -undefined dynamic_lookup -e _main
SUF=""; build skeuse_pooltest "" -undefined dynamic_lookup -e _main
xcrun clang -target armv7s-apple-ios6.0 -O2 -marm -fno-stack-protector -c h6isp_mediacapture7.c -o out/h6isp_mediacapture7.o 2>&1 | grep -v incompatible-sysroot || true
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 -install_name /System/Library/MediaCapture/H6ISP.mediacapture -exported_symbol _H6ISPCaptureDeviceCreate -undefined dynamic_lookup -o out/H6ISP.mediacapture out/h6isp_mediacapture7.o $T/libSystem.tbd
codesign -f -s - out/H6ISP.mediacapture
for f in ../../skeuse_weather ../../skeuse_stocks skeuse_maps7; do
  b=$(basename "$f")
  xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fblocks -fno-stack-protector -c "$f.c" -o "out/$b.o" 2>&1 | grep -v incompatible-sysroot || true
done
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 -install_name /usr/lib/skeuse_services7.dylib -compatibility_version 1.0 -current_version 1.0 -undefined dynamic_lookup -o out/skeuse_services7.dylib out/skeuse_weather.o out/skeuse_stocks.o out/skeuse_maps7.o ../../compat_tbd/*.tbd
codesign -f -s - out/skeuse_services7.dylib
for f in ../../skeuse_veteris ../../skeuse_tweaks ../../libSkeuSESafari skeuse_mshook7; do
  b=$(basename "$f")
  extra=""; [ "$b" = "skeuse_veteris" ] && extra="-DSKEUSE_EXT_MSHOOK"
  xcrun clang -target armv7s-apple-ios6.0 -O1 -marm -fblocks -fno-stack-protector $extra -c "$f.c" -o "out/$b.o" 2>&1 | grep -v incompatible-sysroot || true
done
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 -install_name /usr/lib/skeuse_jb7.dylib -compatibility_version 1.0 -current_version 1.0 -undefined dynamic_lookup -o out/skeuse_jb7.dylib out/skeuse_veteris.o out/skeuse_tweaks.o out/skeuse_mshook7.o ../../compat_tbd/*.tbd
codesign -f -s - out/skeuse_jb7.dylib
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 -install_name /usr/lib/skeuse_safari7.dylib -compatibility_version 1.0 -current_version 1.0 -undefined dynamic_lookup -o out/skeuse_safari7.dylib out/libSkeuSESafari.o ../../compat_tbd/*.tbd
codesign -f -s - out/skeuse_safari7.dylib
