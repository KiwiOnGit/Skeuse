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

# GPU Milestone 4: stop iOS 6 QuartzCore drawing into the surface the display is showing.
# Cause: for single-shape updates ([shape+4] == 5) the iOS 6
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
SSH=${SKEUSE_SSH:-"ssh -o UserKnownHostsFile=$HOME/.ssh/known_hosts_skeuse_ios6 -o StrictHostKeyChecking=accept-new -o ControlMaster=auto -o ControlPath=/tmp/skeuse_ios6_%C -o ControlPersist=15m -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa -p 2222 root@localhost"}
R() { $SSH "$@"; }
C=/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s
NEW=$C.skeuse_new
SITES="0x2df87d6:33d1:33e0 0x2df8852:0529:0121"     # offset:stock:patched

DD=""
find_dd() { DD=$(R 'for d in /bin/dd /usr/bin/dd; do [ -x $d ] && echo $d && break; done'); [ -n "$DD" ] || { echo "no dd on the phone"; exit 1; }; }
rd() { R "$DD if=$1 bs=1 skip=$(($2)) count=2 2>/dev/null" | xxd -p; }   # rd <file> <offset>
check_phone() {
  R '/bin/cat /System/Library/CoreServices/SystemVersion.plist' | grep -A1 ProductVersion | grep -q '<string>6\.1' \
    || { echo "not the live iOS 6 SE"; exit 1; }
}
status() { for s in $SITES; do IFS=: read -r off stock pat <<<"$s"; echo "  $off: $(rd $C $off)  (stock $stock, patched $pat)"; done; }

apply() {   # apply <field: 2=stock 3=patched> <field of the bytes expected now>
  local want=$1 from=$2 all_done=1
  for s in $SITES; do
    IFS=: read -r off stock pat <<<"$s"; local cur; cur=$(rd $C $off)
    local exp; exp=$([ $from = 2 ] && echo $stock || echo $pat); local tgt; tgt=$([ $want = 2 ] && echo $stock || echo $pat)
    [ "$cur" = "$tgt" ] && continue
    [ "$cur" = "$exp" ] || { echo "UNEXPECTED bytes at $off: $cur (want $exp or $tgt); nothing changed"; exit 1; }
    all_done=0
  done
  [ $all_done = 1 ] && { echo "already in that state; nothing to do"; exit 0; }
  local size; size=$(R "/bin/ls -l $C" | awk '{print $5}')
  echo "copying the ${size}-byte cache on the phone (takes a while)..."
  R "/bin/rm -f $NEW; /bin/cp -p $C $NEW || { /bin/rm -f $NEW; echo 'copy failed (disk full?); nothing changed'; exit 1; }"
  [ "$(R "/bin/ls -l $NEW" | awk '{print $5}')" = "$size" ] || { R "/bin/rm -f $NEW"; echo "copy size mismatch; nothing changed"; exit 1; }
  for s in $SITES; do
    IFS=: read -r off stock pat <<<"$s"; local tgt; tgt=$([ $want = 2 ] && echo $stock || echo $pat)
    echo "$tgt" | xxd -r -p | R "/bin/cat > /private/var/tmp/skeuse_fb.bin && $DD if=/private/var/tmp/skeuse_fb.bin of=$NEW bs=1 seek=$(($off)) count=2 conv=notrunc 2>/dev/null"
    [ "$(rd $NEW $off)" = "$tgt" ] || { R "/bin/rm -f $NEW"; echo "write check failed at $off; nothing changed"; exit 1; }
    echo "  $off -> $tgt ok (in the copy)"
  done
  [ "$(R "/bin/ls -l $NEW" | awk '{print $5}')" = "$size" ] || { R "/bin/rm -f $NEW"; echo "size changed; nothing changed"; exit 1; }
  R "/bin/rm -f /private/var/tmp/skeuse_fb.bin; /bin/mv -f $NEW $C && { sync 2>/dev/null; true; }"
  echo "cache replaced:"; status
  echo "rebooting the phone; boot it the usual way. The new cache takes effect on this boot."
  R "sync 2>/dev/null; /sbin/reboot" || true
}

case "${1:-}" in
status) check_phone; find_dd; status ;;
push)   check_phone; find_dd; apply 3 2 ;;
revert) check_phone; find_dd; apply 2 3 ;;
*) sed -n 18,20p "$0"; exit 1 ;;
esac
