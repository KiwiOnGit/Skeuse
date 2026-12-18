#!/bin/sh
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.

# Exercise next-boot data opt-in with no launchd calls or real rootfs writes.
set -eu
cd "$(dirname "$0")/../ondevice/commcenter"
ROOT=$(mktemp -d)
export ROOT
trap 'rm -rf "$ROOT"' EXIT
jobs=$ROOT/System/Library/LaunchDaemons
bin=$ROOT/usr/libexec
job=$jobs/com.skeuse.data.plist
mkdir -p "$jobs" "$bin" "$ROOT/.skeuse_backup" "$ROOT/var/run"
sed -e 's|/System/Library|$ROOT/System/Library|g' -e 's|/usr/libexec|$ROOT/usr/libexec|g' \
    -e 's|/Library/MobileSubstrate|$ROOT/Library/MobileSubstrate|g' -e 's|/usr/share|$ROOT/usr/share|g' \
    -e 's|/var/run|$ROOT/var/run|g' -e 's|/\.skeuse_backup|$ROOT/.skeuse_backup|g' \
    -e 's/$(id -u)/0/' -e 's/^sync$/:/' skeuse-cellular > "$ROOT/control"
control() { sh "$ROOT/control" "$@"; }
refuse() { if control "$@" >/dev/null 2>&1; then exit 1; fi; }
touch "$jobs/com.apple.CommCenterLite.plist"
[ "$(control data-status)" = disabled ]
[ ! -e "$job" ]
refuse data-enable
mv "$jobs/com.apple.CommCenterLite.plist" "$ROOT/.skeuse_backup/CommCenterLite.before-cc10"
echo boot > "$bin/skeuse_ccstart.plist"
cp "$bin/skeuse_ccstart.plist" "$jobs/com.skeuse.commcenter10.plist"
refuse data-enable
cp com.skeuse.data.plist "$bin/"
touch "$bin/skeuse_data"
chmod 755 "$bin/skeuse_data"
[ "$(control data-status)" = disabled ]
control data-enable
control data-enable
cmp "$job" "$bin/com.skeuse.data.plist"
[ "$(control data-status)" = enabled ]
control data-disable
[ ! -e "$job" ]
ln -s "$bin/com.skeuse.data.plist" "$job"
[ "$(control data-status)" = unknown ]
refuse data-enable
refuse data-disable
[ -L "$job" ]
unlink "$job"
echo unrelated > "$job"
refuse data-enable
refuse data-disable
refuse disable
[ "$(cat "$job")" = unrelated ]
mv "$job" "$ROOT/unrelated"
control data-enable
control disable
[ ! -e "$job" ] && [ -f "$jobs/com.apple.CommCenterLite.plist" ] || exit 1
echo "Cellular data lifecycle passed"

"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -I. ../../tests/data_retry.c -o "$ROOT/retry"
"$ROOT/retry"
echo "Cellular data backoff passed"
