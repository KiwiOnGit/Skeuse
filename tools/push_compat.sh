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

# Push a freshly-built deploy/se_hardware/usr/lib/libSkeuSECompat.dylib to the live phone over SSH
# and reload the processes that have it mapped, without a reboot.
#   tools/push_compat.sh push     upload (sha256-verified, atomic mv), then reload
#   tools/push_compat.sh reload   just reload (file already on the phone)
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
SSH=${SKEUSE_SSH:-"ssh -o UserKnownHostsFile=$HOME/.ssh/known_hosts_skeuse_ios6 -o StrictHostKeyChecking=accept-new -o ControlMaster=auto -o ControlPath=/tmp/skeuse_ios6_%C -o ControlPersist=15m -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa -p 2222 root@localhost"}
R() { $SSH "$@"; }
LIB="$REPO/deploy/se_hardware/usr/lib/libSkeuSECompat.dylib"
DEST=/usr/lib/libSkeuSECompat.dylib
sha() { shasum -a 256 | cut -d' ' -f1; }

push() {
  [ -f "$LIB" ] || { echo "missing $LIB (run tools/build_compat.sh)"; exit 1; }
  file "$LIB" | grep -q "arm_v7s" || { echo "$LIB is not an armv7s dylib"; exit 1; }
  R "/bin/cat > $DEST.skeuse_tmp" < "$LIB"
  [ "$(R "/bin/cat $DEST.skeuse_tmp" | sha)" = "$(sha < "$LIB")" ] || {
    R "/bin/rm -f $DEST.skeuse_tmp"; echo "upload mismatch (disk full?); nothing changed"; exit 1; }
  R "/bin/chmod 755 $DEST.skeuse_tmp && /bin/mv -f $DEST.skeuse_tmp $DEST"
  echo "  $DEST ok ($(sha < "$LIB"))"
}

reload() {
  # DYLD_INSERT_LIBRARIES-based: only loaded fresh at process start, so a kill/respawn (or next
  # launch, for apps that aren't kept running) is enough -- no reboot needed.
  echo "restarting accountsd (persistent daemon; Preferences/Setup/absinthed/fairplayd.N41 load the"
  echo "new dylib on their own next launch -- they are not kept running)..."
  R "/bin/launchctl stop com.apple.accountsd || true; /bin/sleep 1; /bin/launchctl start com.apple.accountsd || true"
  # backboardd also has the dylib inserted (global DYLD_INSERT_LIBRARIES) and is where
  # skeuse_mtpower's DisablePowerForUILock interpose lives (TODO.md "Touch fix C"): restart it too
  # so touch doesn't go stale on a kept-running process. Screen goes black a few seconds;
  # SpringBoard restarts with it. See TODO.md:343 for why the upload itself (write-new + mv, done
  # above) doesn't need this -- it's the already-running processes that still need a kick.
  echo "restarting backboardd (screen goes black a few seconds; SpringBoard restarts with it)..."
  R "/bin/launchctl stop com.apple.backboardd || true"
  sleep 8
  echo "if the screen was mid-sign-in, back out of Setup's Apple ID pane and re-enter it before retrying."
}

case "${1:-}" in
  push) push; reload ;;
  reload) reload ;;
  *) sed -n 2,6p "$0"; exit 1 ;;
esac
