#!/bin/bash
# Stages the iOS 10.2.1 CommCenter as skeuse_commcenter10 (dyld64 + libSkeuSECC10Shim) into deploy/commcenter10.
set -euo pipefail
D="$(cd "$(dirname "$0")" && pwd)"; ROOT="$(cd "$D/../.." && pwd)"
OUT="$ROOT/deploy/commcenter10"; SRC="$ROOT/work/mnt_ios10/System/Library/Frameworks/CoreTelephony.framework/Support/CommCenter"
SHIM_CFLAGS=""; T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
mkdir -p "$OUT/usr/lib" "$OUT/usr/libexec"
# build_shim <src.c> <install name> [flat-lookup symbols...]: arm64 dylib against a generated libSystem tbd
build_shim() {
    local src="$1" name="$2"; shift 2
    local o="$T/$(basename "$name" .dylib).o"
    xcrun clang -target arm64-apple-ios10.0 $SHIM_CFLAGS -O1 -fno-stack-protector -Wall -Wextra -Werror -Wno-incompatible-sysroot -c "$src" -o "$o"
    local syms
    syms=$( (nm -u "$o" | sed 's/^ *//' | grep -v -x -F -f <(printf '%s\n' "$@" _none_); echo dyld_stub_binder) | sort -u | paste -sd, - | sed 's/,/, /g')
    printf -- '--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\ninstall-name: /usr/lib/libSystem.B.dylib\nexports:\n  - targets: [ arm64-ios ]\n    symbols: [ %s ]\n...\n' "$syms" > "$T/libSystem.tbd"
    xcrun ld -arch arm64 -platform_version ios 10.0 10.0 -dylib -not_for_dyld_shared_cache -no_warn_inits \
        -install_name "$name" -compatibility_version 1.0.0 -current_version 1.0.0 -bind_at_load \
        $(for f in "$@"; do printf -- '-U %s ' "$f"; done) -o "$OUT$name" "$o" "$T/libSystem.tbd"
    codesign -f -s - "$OUT$name"
}
# symbols from outside libSystem resolve by flat lookup (-U)
build_shim "$D/cc10_shim.c" /usr/lib/libSkeuSECC10Shim.dylib __ZN19CBSignUtilityLogger14setLogFunctionEPFvPKcE _SecKeyRawVerify
SHIM_CFLAGS=-DLOG_ONLY build_shim "$D/cc10_shim.c" /usr/lib/libSkeuSELog10.dylib
build_shim "$D/container10_shim.c" /usr/lib/libSkeuSEContainer10.dylib
build_shim "$D/fairplay10_shim.c" /usr/lib/libSkeuSEFairPlay10.dylib
cp "$SRC" "$OUT/usr/libexec/skeuse_commcenter10"
codesign -d --entitlements :- "$SRC" 2>/dev/null > "$OUT/commcenter10.entitlements.plist"
python3 -I "$D/macho64_relink.py" "$OUT/usr/libexec/skeuse_commcenter10" /usr/lib/libSkeuSECC10Shim.dylib
python3 -I "$D/commcenter/prepare_radio.py" "$OUT/usr/libexec/skeuse_commcenter10"
codesign -f -s - --entitlements "$OUT/commcenter10.entitlements.plist" "$OUT/usr/libexec/skeuse_commcenter10"
# iOS 10 daemons, run under skeuse_xpc6launch: <source>:<name>[:container shim]
#   cfprefsd (iOS 6 has none; CommCenter's preferences, postponement ticket included); nfcd (mobileactivationd's
#   PCRT collection reads the secure element through it); securityd, fairplayd.H2 (iOS 10 protocols; beside the
#   iOS 6 ones under names skeuse_xpc6launch remaps; securityd's keychain under CFFIXED_USER_HOME);
#   MobileGestaltHelper (com.apple.mobilegestalt.xpc)
for e in usr/sbin/cfprefsd:skeuse_cfprefsd10 usr/libexec/nfcd:skeuse_nfcd10 usr/libexec/securityd:skeuse_securityd10 \
         usr/sbin/fairplayd.H2:skeuse_fairplayd10:f usr/libexec/MobileGestaltHelper:skeuse_mghelper10:c; do
    IFS=: read -r src name shim <<< "$e"
    dst="$OUT/usr/libexec/$name"
    rm -f "$dst"; cp "$ROOT/work/mnt_ios10/$src" "$dst"; chmod 755 "$dst"
    codesign -d --entitlements :- "$ROOT/work/mnt_ios10/$src" 2>/dev/null > "$T/ent.plist"
    python3 -I "$D/macho64_relink.py" "$dst" ${shim:+/usr/lib/libSkeuSE$([ "$shim" = f ] && echo FairPlay10 || echo Container10).dylib}
    codesign -f -s - --entitlements "$T/ent.plist" "$dst"
done
# iOS 10 carrier bundles (iOS 6 ones fail its signature check), overlaid on iOS 6's; same-named bundles become iOS 10's
mkdir -p "$OUT/System/Library/Carrier Bundles"
rsync -a --delete "$ROOT/work/mnt_ios10/System/Library/Carrier Bundles/iPhone/" "$OUT/System/Library/Carrier Bundles/iPhone/"
# iOS 10-only bundles CommCenter loads from disk: CoreData model; IOUSBLib (QMI over USB)
for fw in PrivateFrameworks/Symptoms.framework Extensions/IOUSBHostFamily.kext; do
    mkdir -p "$OUT/System/Library/$(dirname "$fw")"
    rsync -a --delete --exclude '*.appex' "$ROOT/work/mnt_ios10/System/Library/$fw/" "$OUT/System/Library/$fw/"
done
ls -l "$OUT/usr/lib" "$OUT/usr/libexec"
