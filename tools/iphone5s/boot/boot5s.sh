#!/bin/bash
# boot5s.sh : full tethered boot of the 5s. Phone must be in pwned DFU.
# boots the kernel, gets a SEP ticket for this boot's nonce, starts the SEP over USB, reports state.
set -uo pipefail; cd ~/skeuse5s; L=$HOME/skeuse5s/restore/sep-live.img4; rm -f last_snon "$L"
( for i in $(seq 1 80); do [ -s last_snon ] && { ./septicket.sh "$(cat last_snon)" "$L"; exit; }; sleep 1; done; echo "no SNON seen" ) & T=$!
timeout 100 port/tools/boot_skeuse_5s.sh "${BOOTDIR:-$HOME/skeuse5s/skeuse_boot_sep}" 2>&1 | grep -E "SNON|left|ERR|still"
wait $T; [ -s "$L" ] || { echo "STOP: no SEP ticket"; exit 1; }
R="timeout 30 $HOME/ip.sh"
for i in $(seq 1 25); do timeout 5 ~/ip.sh "echo up" 2>/dev/null | grep -q up && break; sleep 2; done
H=$(sha1sum "$L" | cut -d' ' -f1)
$R "cat > /private/var/root/sep-live.img4; sync; openssl sha1 /private/var/root/sep-live.img4" < "$L" | grep -q "$H" || { echo "STOP: copy to phone failed"; exit 1; }
$R "cd /private/var/root; (./septool restore /private/var/root/sep-live.img4 > sepload.log 2>&1 &); sleep 8; cat sepload.log; dmesg | grep -E 'accepted IMG4|OS is alive'" | tee /tmp/sepload.out
grep -q 'OS is alive' /tmp/sepload.out || { echo "STOP: SEP did not start"; exit 1; }
# system keybag: iOS hangs on the passcode check until one is loaded. A new bag is made each boot (old one kept as
# systembag.prev), so keychain items protected by the old bag are lost. KEEPBAG=1 loads the existing bag through keybagd
# instead: untested across boots, and keybagd reboots the phone if it cannot load the bag.
[ "${KEEPBAG:-0}" = 1 ] || $R "cd /private/var/root; [ -f /private/var/keybags/systembag.kb ] && mv /private/var/keybags/systembag.kb systembag.prev; ./septool bag; ls -l /private/var/keybags"
$R "launchctl load /System/Library/SkeuSELaunchDaemons/com.apple.mobile.keybagd.plist; sleep 4; launchctl list | egrep 'keybagd|SpringBoard'"
