#!/bin/bash
# Installs deploy/commcenter10 on a booted phone over an SSH control socket: tools/ondevice/cc10_install.sh /tmp/skeuse_phone.sock
# Carrier bundles iOS 10 also ships are replaced whole: leftover iOS 6 override files fail its signature check.
set -euo pipefail
S="${1:?ssh control socket}"; ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; SRC="$ROOT/deploy/commcenter10"
CB="System/Library/Carrier Bundles/iPhone"
ph() { ssh -S "$S" -p2222 root@localhost "$@"; }
ph "[ -f /var/root/carrierbundles_ios6.tar ] || (cd '/$CB/..' && tar -cf /var/root/carrierbundles_ios6.tar iPhone)"
(cd "$SRC/$CB" && ls -d *.bundle) | ph "cd '/$CB' && while read -r b; do rm -rf \"\$b\"; done"
(cd "$SRC" && COPYFILE_DISABLE=1 tar --no-xattrs -cf - usr System) | ph 'cd / && tar -xf - 2>/dev/null; chown -R root:wheel "/System/Library/Carrier Bundles/iPhone" /System/Library/PrivateFrameworks/Symptoms.framework /System/Library/Extensions/IOUSBHostFamily.kext; chmod 755 /usr/libexec/skeuse_commcenter10 /usr/libexec/skeuse_cfprefsd10 /usr/libexec/skeuse_nfcd10 /usr/libexec/skeuse_securityd10 /usr/libexec/skeuse_fairplayd10 /usr/libexec/skeuse_mghelper10; mkdir -p /private/var/skeuse/securityd10/Library/Keychains'
ph "ls '/$CB/Rogers_ca.bundle' | grep -c N41 || true; df -h / | tail -1"
