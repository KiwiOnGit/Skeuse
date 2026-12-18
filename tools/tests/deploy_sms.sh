#!/bin/sh
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.

# Exercise the SSH payload against a disposable Cydia-style stash.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export ROOT="$tmp/device"
src="$ROOT/stash/share/skeuse/cellular"
dst="$ROOT/Library/MobileSubstrate/DynamicLibraries"
out="$tmp/ondevice/out/commcenter"
mkdir -p "$out" "$src" "$dst" "$ROOT/usr" "$ROOT/var/run" "$ROOT/stash/share/icu"
ln -s ../stash/share "$ROOT/usr/share"
echo data > "$ROOT/usr/share/icu/icudt49l.dat"
echo shared > "$src/SkeuseCTShared.dylib"
cp deploy_sms.sh "$tmp/"
cat > "$tmp/ssh" <<'MOCK'
#!/bin/sh
set -eu
[ "$1" = -T ] && [ "$2" = mock ] || exit 1
payload=$(printf "%s" "$3" | sed 's|/usr/share|$ROOT/usr/share|g; s|/Library/MobileSubstrate|$ROOT/Library/MobileSubstrate|g; s|/var/run|$ROOT/var/run|g; s|/System/Library|$ROOT/System/Library|g; s|/usr/libexec|$ROOT/usr/libexec|g; s|/\.skeuse_backup|$ROOT/.skeuse_backup|g')
sh -c 'id() { echo 0; }; chown() { :; }; '"$payload"
MOCK
chmod +x "$tmp/ssh"
export PATH="$tmp:$PATH"
jobs="$ROOT/System/Library/LaunchDaemons"
lite="$jobs/com.apple.CommCenterLite.plist"
job="$jobs/com.skeuse.commcenter10.plist"
mkdir -p "$jobs" "$ROOT/.skeuse_backup" "$ROOT/usr/libexec"
echo start > "$ROOT/usr/libexec/skeuse_ccstart.plist"
echo lite > "$lite"
echo library > "$out/SkeuseCTSMS.dylib"
echo filter > "$out/SkeuseCTSMS.plist"
reject() {
    if sh "$tmp/deploy_sms.sh" mock 2>"$tmp/error"; then exit 1; fi
    grep -q "disabled or inconsistent" "$tmp/error"
    test ! -e "$ROOT/var/run/skeuse-cellular.lock"
    for f in "$src"/SkeuseCTSMS.* "$dst"/SkeuseCTSMS.*; do
        test ! -e "$f" && test ! -L "$f" || exit 1
    done
}
reject
mv "$lite" "$ROOT/.skeuse_backup/CommCenterLite.before-cc10"
echo unexpected > "$job"
reject
echo start > "$job"
ln -s missing "$lite"
reject
unlink "$lite"
for version in first second; do
    echo "$version" > "$out/SkeuseCTSMS.dylib"
    echo filter > "$out/SkeuseCTSMS.plist"
    sh "$tmp/deploy_sms.sh" mock
    [ "$(readlink "$ROOT/usr/share")" = ../stash/share ]
    [ "$(cat "$ROOT/usr/share/icu/icudt49l.dat")" = data ]
    [ "$(cat "$src/SkeuseCTShared.dylib")" = shared ]
    [ -L "$dst/SkeuseCTSMS.plist" ] && [ ! -L "$dst/SkeuseCTSMS.dylib" ] || exit 1
    for ext in dylib plist; do
        cmp "$out/SkeuseCTSMS.$ext" "$src/SkeuseCTSMS.$ext"
        cmp "$out/SkeuseCTSMS.$ext" "$dst/SkeuseCTSMS.$ext"
    done
done
mv "$ROOT/usr/share" "$ROOT/usr/share.saved"
mkdir -p "$ROOT/usr/share/skeuse/cellular"
echo shared > "$ROOT/usr/share/skeuse/cellular/SkeuseCTShared.dylib"
echo rejected > "$out/SkeuseCTSMS.dylib"
if sh "$tmp/deploy_sms.sh" mock 2>"$tmp/error"; then exit 1; fi
grep -q "and the cellular installation" "$tmp/error"
[ "$(cat "$dst/SkeuseCTSMS.dylib")" = second ]
echo "SMS deployment tests passed"
