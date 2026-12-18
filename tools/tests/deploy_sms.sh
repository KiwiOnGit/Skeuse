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
payload=$(printf "%s" "$3" | sed 's|/usr/share|$ROOT/usr/share|g; s|/Library/MobileSubstrate|$ROOT/Library/MobileSubstrate|g; s|/var/run|$ROOT/var/run|g')
sh -c 'id() { echo 0; }; chown() { :; }; '"$payload"
MOCK
chmod +x "$tmp/ssh"
export PATH="$tmp:$PATH"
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
