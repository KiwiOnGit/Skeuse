#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone 5s (A7, N51AP).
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

# iPhone 5s port of tools/boot_skeuse_se.sh.  Same four-stage checkm8 chain
# (iBSS -> iBEC -> DeviceTree -> kernelcache -> bootx).  Differences from the
# SE original:
#   - binaries come from ~/skeuse5s/bin (gaster, irecovery) rather than
#     work/se_tools/SSHRD_Script/Darwin, and env.sh supplies their lib paths.
#   - the boot set is ~/skeuse5s/skeuse_boot_gpt, whose iBEC carries
#     "rd=disk0s2" for the clean-GPT layout tools/flash_skeuse_5s.sh writes.
#     Do NOT use a boot set built for the IPSW/LwVM layout (rd=disk0s1s1) -
#     the two partition schemes are not interchangeable.
#   - gaster is skipped when the device is already pwned, because on this
#     device the pwn is normally done by Legacy iOS Kit.
#   - iBSS/iBEC are retried until the device reaches pwned recovery; the SE
#     script assumes the first attempt takes.
# A7 has no separate trustcache stage in this chain, but one is sent if the
# boot set happens to contain Trustcache.img4.
set -uo pipefail

BOOT="${1:-$HOME/skeuse5s/skeuse_boot_gpt}"
[ -d "$BOOT" ] || { echo "no such boot set: $BOOT"; exit 1; }
cd "$HOME/skeuse5s"
# shellcheck source=/dev/null
[ -f ./env.sh ] && . ./env.sh

I=bin/irecovery
G=bin/gaster
for b in "$I" "$G"; do [ -x "$b" ] || { echo "missing or not executable: $HOME/skeuse5s/$b"; exit 1; }; done
for f in iBSS.img4 iBEC.img4 DeviceTree.img4 Kernelcache.img4; do
  [ -f "$BOOT/$f" ] || { echo "missing $BOOT/$f"; exit 1; }
done

t(){ timeout "$1" "${@:2}"; }
q(){ $I -q 2>/dev/null; }
mode(){ q | awk -F': ' '/^MODE:/{print $2}'; }
pwned(){ q | grep -q '^PWND:'; }

echo "=== Project Skeuse Tethered Boot (iPhone 5s n51ap) ==="
echo "boot set: $BOOT"
# Identity, minus ECID/serial so logs can be shared.
q | grep -E '^(PRODUCT|MODEL|MODE|CPID|BDID|PWND)' | sed 's/^/    /'

M0=$(mode)
[ "$M0" = DFU ] || { echo "ERR: device is not in DFU (mode=${M0:-none}). Put it in DFU first."; exit 1; }

if pwned; then
  echo "[0/4] already pwned, skipping gaster"
else
  echo "[0/4] gaster pwn (may ask for unplug/replug)"
  t 240 $G pwn 2>&1 | grep -aiE "pwn|untrusted|unplug|fail|error" | sed 's/^/    /' || true
  pwned || { echo "ERR: pwn failed"; exit 2; }
fi
t 20 $G reset >/dev/null 2>&1 || true
sleep 2

ok=0
for a in 1 2 3; do
  echo "[1/4] attempt $a: sending patched iOS 10.2.1 iBSS..."
  t 20 $I -f "$BOOT/iBSS.img4" >/dev/null 2>&1
  sleep 2
  echo "[2/4] attempt $a: sending patched iOS 10.2.1 iBEC (rd=disk0s2 -v)..."
  t 20 $I -f "$BOOT/iBEC.img4" >/dev/null 2>&1
  sleep 3
  for i in $(seq 1 12); do [ "$(mode)" = Recovery ] && { ok=1; break; }; sleep 1; done
  echo "      mode after iBEC: $(mode)"
  [ $ok = 1 ] && break
done
[ $ok = 1 ] || { echo "ERR: no pwned recovery after iBEC"; exit 3; }

# the SEP boot ROM nonce of this boot; the SEP firmware ticket has to match it
t 10 $I -q 2>/dev/null | awk "/^SNON/{print \$2}" > "$HOME/skeuse5s/last_snon"; echo "      SNON: $(cat $HOME/skeuse5s/last_snon)"
echo "[3/4] sending n51ap DeviceTree..."
t 30 $I -f "$BOOT/DeviceTree.img4" >/dev/null 2>&1
$I -c devicetree 2>&1 | sed 's/^/    /'
sleep 1

if [ -f "$BOOT/Trustcache.img4" ]; then
  echo "[3b/4] sending Trustcache..."
  t 30 $I -f "$BOOT/Trustcache.img4" >/dev/null 2>&1
  $I -c firmware 2>&1 | sed 's/^/    /'
  sleep 1
fi

echo "[4/4] sending $(basename "$BOOT/Kernelcache.img4") and executing bootx..."
t 120 $I -f "$BOOT/Kernelcache.img4" >/dev/null 2>&1
sleep 1
$I -c bootx 2>&1 | sed 's/^/    /'

echo "=== bootx sent!  Watch the iPhone 5s screen for the verbose boot. ==="
echo "[watch] 40s for the device to leave recovery"
for i in $(seq 1 40); do
  m=$(mode)
  if [ -z "$m" ]; then echo "    t${i}s: left recovery/DFU - the device is executing the kernel"; break; fi
  [ "$i" = 40 ] && echo "    t${i}s: still mode=$m (kernel did not take over)"
  sleep 1
done
MF=$(mode)
echo "[done] mode=${MF:-none}"
