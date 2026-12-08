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

# Switch backboardd's QuartzCore rendering mode on the live phone.
# tools/set_ca_accel.sh status   show CA_NO_ACCEL / CA_ENABLE_OGL in the live plist
set -euo pipefail
SSH=${SKEUSE_SSH:-"ssh -o UserKnownHostsFile=$HOME/.ssh/known_hosts_skeuse_ios6 -o StrictHostKeyChecking=accept-new -o ControlMaster=auto -o ControlPath=/tmp/skeuse_ios6_%C -o ControlPersist=15m -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa -p 2222 root@localhost"}
R() { $SSH "$@"; }
P=/System/Library/LaunchDaemons/com.apple.backboardd.plist
BK=/private/var/.skeuse_backup_ca
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
sha() { shasum -a 256 | cut -d' ' -f1; }

show() {
  R "/bin/cat $P" > "$T/now.plist"
  for k in CA_NO_ACCEL CA_ENABLE_OGL; do
    printf "  %s = %s\n" $k "$(plutil -extract EnvironmentVariables.$k raw -o - "$T/now.plist" 2>/dev/null || echo '(unset)')"
  done
}
respring() {
  echo "restarting backboardd (screen goes black for a few seconds)..."
  R "/bin/launchctl unload $P; /bin/sleep 1; /bin/launchctl load $P"
}
upload() {   # upload, read back, then replace
  R "/bin/cat > $P.skeuse_tmp" < "$1"
  [ "$(R "/bin/cat $P.skeuse_tmp" | sha)" = "$(sha < "$1")" ] || { R "/bin/rm -f $P.skeuse_tmp"; echo "upload mismatch; nothing changed"; exit 1; }
  R "/bin/chmod 644 $P.skeuse_tmp && /bin/mv -f $P.skeuse_tmp $P"
}

case "${1:-}" in
status) show ;;
soft)
  R "/bin/cat $P" > "$T/orig.plist"
  plutil -lint "$T/orig.plist" >/dev/null
  R "/bin/mkdir -p $BK && ([ -f $BK/com.apple.backboardd.plist ] || /bin/cp -p $P $BK/)"
  cp "$T/orig.plist" "$T/new.plist"
  plutil -replace EnvironmentVariables.CA_NO_ACCEL -string 1 "$T/new.plist"
  plutil -replace EnvironmentVariables.CA_ENABLE_OGL -string 0 "$T/new.plist"
  plutil -convert binary1 "$T/new.plist"; plutil -lint "$T/new.plist" >/dev/null
  upload "$T/new.plist"; show; respring ;;
restore)
  R "/bin/cat $BK/com.apple.backboardd.plist" > "$T/bk.plist"
  plutil -lint "$T/bk.plist" >/dev/null
  upload "$T/bk.plist"; show; respring ;;
*) sed -n 2,6p "$0"; exit 1 ;;
esac
