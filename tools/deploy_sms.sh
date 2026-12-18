#!/bin/sh
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.

# Usage: tools/deploy_sms.sh [-p 2222] root@host
# Update an enabled cellular installation. No service restart.
set -eu
[ "$#" -gt 0 ] || { echo "Supply SSH options and destination" >&2; exit 1; }
cd "$(dirname "$0")/ondevice/out/commcenter"
for f in SkeuseCTSMS.dylib SkeuseCTSMS.plist; do
    [ -f "$f" ] && [ -s "$f" ] && [ ! -L "$f" ] || exit 1
done

# Cydia moves /usr/share into its stash. Extracting an archive with a
# usr/share directory entry over / can replace the link and hide ICU.
COPYFILE_DISABLE=1 tar cf - SkeuseCTSMS.dylib SkeuseCTSMS.plist | ssh -T "$@" '
set -eu
src=/usr/share/skeuse/cellular
dst=/Library/MobileSubstrate/DynamicLibraries
lib=SkeuseCTSMS.dylib
plist=SkeuseCTSMS.plist
[ "$(id -u)" = 0 ] && [ -s /usr/share/icu/icudt49l.dat ] &&
    [ -s "$src/SkeuseCTShared.dylib" ] && [ -d "$dst" ] ||
    { echo "Check /usr/share and the cellular installation" >&2; exit 1; }
for file in "$src/$lib" "$src/$plist" "$dst/$lib"; do
    [ ! -L "$file" ] && { [ ! -e "$file" ] || [ -f "$file" ]; } || exit 1
done
if [ -L "$dst/$plist" ]; then
    [ "$(readlink "$dst/$plist")" = "$src/$plist" ] || exit 1
elif [ -e "$dst/$plist" ]; then
    echo "Unexpected SMS filter in $dst" >&2
    exit 1
fi
lock=/var/run/skeuse-cellular.lock
mkdir "$lock"
cleanup() {
    if [ -n "${stage:-}" ]; then rm -rf "$stage"; fi
    if [ -n "${live:-}" ]; then rm -rf "$live"; fi
    rmdir "$lock"
}
stage=
live=
trap cleanup EXIT
# Match skeuse-cellular status while holding its lock. Staged files also
# exist on a disabled installation, and status itself takes the same lock.
jobs=/System/Library/LaunchDaemons
lite=$jobs/com.apple.CommCenterLite.plist
[ -f /.skeuse_backup/CommCenterLite.before-cc10 ] &&
    [ ! -e "$lite" ] && [ ! -L "$lite" ] &&
    cmp -s "$jobs/com.skeuse.commcenter10.plist" /usr/libexec/skeuse_ccstart.plist ||
    { echo "Cellular is disabled or inconsistent" >&2; exit 1; }
stage=$(mktemp -d "$src/.sms.XXXXXX")
live=$(mktemp -d "$dst/.sms.XXXXXX")
tar -C "$stage" -xf - "$lib" "$plist"
[ -s "$stage/$lib" ] && [ -s "$stage/$plist" ] || exit 1
chown root:wheel "$stage/$lib" "$stage/$plist"
chmod 755 "$stage/$lib"
chmod 644 "$stage/$plist"
cp -p "$stage/$lib" "$live/$lib"
ln -s "$src/$plist" "$live/$plist"
mv -f "$stage/$plist" "$src/$plist"
mv -f "$stage/$lib" "$src/$lib"
mv -f "$live/$plist" "$dst/$plist"
mv -f "$live/$lib" "$dst/$lib"
cmp -s "$src/$lib" "$dst/$lib"
'
