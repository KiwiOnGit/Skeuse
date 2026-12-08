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

# Round 7 on-phone fixes. Run on the Mac while the phone is in
# the iOS 14.8 SSH ramdisk with a control socket open:
set -euo pipefail
SOCK="${1:?usage: $0 <control-socket> [--audio] [--no-reboot]}"
AUDIO=0; REBOOT=1
for a in "${@:2}"; do case "$a" in --audio) AUDIO=1;; --no-reboot) REBOOT=0;; *) echo "unknown option $a"; exit 1;; esac; done
REPO="$(cd "$(dirname "$0")/.." && pwd)"
ST="$REPO/work/se_staging_rootfs"
R() { ssh -S "$SOCK" -p2222 root@localhost "$@"; }
PUT() { R "/bin/cat > '$2'" < "$1"; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT

R '[ -c /dev/rdisk0 ] && /usr/bin/sw_vers -productVersion' | grep -q '^14\.' || { echo "not the iOS 14 SSH ramdisk"; exit 1; }

# Cache byte runs: pre-round-7 staging -> current staging.
python3 - "$REPO/work/backup_pre_round7/dyld_shared_cache_armv7s" \
  "$ST/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s" "$T" <<'EOF'
import sys
a, b, out = open(sys.argv[1], "rb").read(), open(sys.argv[2], "rb").read(), sys.argv[3]
assert len(a) == len(b)
runs, i, n = [], 0, len(a)
step = 1 << 20
for base in range(0, n, step):           # coarse compare first, the cache is 245 MB
    if a[base:base + step] == b[base:base + step]:
        continue
    i = base
    end = min(base + step, n)
    while i < end:
        if a[i] != b[i]:
            j = i
            while j < n and (a[j] != b[j] or (j + 1 < n and a[j + 1] != b[j + 1])):
                j += 1
            runs.append((i, j - i)); i = j
        else:
            i += 1
blob = bytearray(); lines = []
for off, ln in runs:
    lines.append(f"{off} {ln} {len(blob)} {a[off:off+ln].hex()} {b[off:off+ln].hex()}")
    blob += b[off:off + ln]
open(f"{out}/sites.txt", "w").write("\n".join(lines) + "\n")
open(f"{out}/blob.bin", "wb").write(blob)
print(f"{len(runs)} cache runs, {len(blob)} bytes")
EOF

DEV=$(R /bin/sh -s <<'EOF'
/sbin/umount /mnt1 2>/dev/null; /sbin/umount /mnt2 2>/dev/null
/sbin/mount_hfs -o rdonly /dev/disk0s2 /mnt1 || exit 1
/usr/bin/sed -n 's#^\(/dev/disk0s[0-9]*\)[[:space:]]*/private/var.*#\1#p' /mnt1/private/etc/fstab
/sbin/umount /mnt1
EOF
)
case "$DEV" in /dev/disk0s1|/dev/disk0s3) ;; *) echo "unexpected /private/var device '$DEV'"; exit 1;; esac
echo "Data partition: $DEV"

R /bin/sh -s "$DEV" <<'EOF'
set -e
/sbin/fsck_hfs -fy /dev/rdisk0s2 >/dev/null 2>&1 || true
/sbin/fsck_hfs -fy "/dev/r${1#/dev/}" >/dev/null 2>&1 || true
/sbin/mount_hfs /dev/disk0s2 /mnt1
/sbin/mount_hfs "$1" /mnt2
/bin/mkdir -p /mnt1/.skeuse_backup/round7 /mnt2/.skeuse_backup_round7
B=/mnt1/.skeuse_backup/round7
[ -f $B/locationd ] || /bin/cp -p /mnt1/usr/libexec/locationd $B/
VA=/mnt1/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio
[ -f $B/VirtualAudio ] || /bin/cp -p $VA $B/
P=/mnt2/mobile/Library/Preferences
for f in com.apple.springboard.plist com.apple.purplebuddy.plist; do
  [ -f $P/$f ] && { [ -f /mnt2/.skeuse_backup_round7/$f ] || /bin/cp -p $P/$f /mnt2/.skeuse_backup_round7/; }
done
echo "mounted; backups in place"
EOF

PUT "$T/sites.txt" /mnt1/.skeuse_backup/round7/cache_sites.txt
PUT "$T/blob.bin" /mnt1/.skeuse_backup/round7/cache_blob.bin
R /bin/sh -s <<'EOF'
set -e
C=/mnt1/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s
S=/mnt1/.skeuse_backup/round7/cache_sites.txt; BL=/mnt1/.skeuse_backup/round7/cache_blob.bin
# pass 1: every run must be stock or already patched, else change nothing
while read off len boff old new; do
  cur=$(/usr/bin/xxd -s $off -l $len -p $C | /usr/bin/sed -n '1h;1!H;${g;s/\n//g;p;}')
  [ "$cur" = "$old" ] || [ "$cur" = "$new" ] || { echo "UNEXPECTED cache bytes at $off: $cur"; exit 1; }
done < $S
# pass 2: write
while read off len boff old new; do
  /bin/dd if=$BL of=$C bs=1 skip=$boff seek=$off count=$len conv=notrunc 2>/dev/null
  cur=$(/usr/bin/xxd -s $off -l $len -p $C | /usr/bin/sed -n '1h;1!H;${g;s/\n//g;p;}')
  [ "$cur" = "$new" ] || { echo "WRITE FAILED at $off"; exit 1; }
done < $S
echo "cache: all runs written and read back"
EOF

PUT "$ST/usr/libexec/locationd" /mnt1/usr/libexec/locationd
R '/usr/sbin/chown 0:0 /mnt1/usr/libexec/locationd && /bin/chmod 755 /mnt1/usr/libexec/locationd && /usr/bin/xxd -s 0x38a07d -l 3 -p /mnt1/usr/libexec/locationd'
# USB: stdMuxPTPEthValIDA = mux only (PTP kept D+ low, no enumeration on the Mac).
U=/mnt1/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist
R "[ -f /mnt1/.skeuse_backup/round7/USBDeviceConfiguration.plist ] || /bin/cp -p $U /mnt1/.skeuse_backup/round7/"
PUT "$ST/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist" $U
R "/usr/sbin/chown 0:0 $U; /bin/chmod 644 $U; /usr/bin/grep -c AppleUSBMux $U"
if [ $AUDIO = 1 ]; then
  PUT "$REPO/work/flash_audio_r7/VirtualAudio.r7" /mnt1/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio
  R 'VA=/mnt1/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio; /usr/sbin/chown 0:0 $VA; /bin/chmod 755 $VA; echo "VirtualAudio r7: $(/usr/bin/xxd -s 0x16d12 -l 4 -p $VA) $(/usr/bin/xxd -s 0x17e9e8 -l 2 -p $VA) (want 00f04fbd 14e0)"'
fi

# Data prefs: edit on the Mac, keep owner and mode.
for f in com.apple.springboard.plist com.apple.purplebuddy.plist; do
  if R "[ -f /mnt2/mobile/Library/Preferences/$f ]"; then
    R "/bin/cat /mnt2/mobile/Library/Preferences/$f" > "$T/$f"
  else
    : > "$T/$f"
  fi
done
python3 - "$T" <<'EOF'
import plistlib, sys, os
t = sys.argv[1]
def edit(name, fn):
    p = f"{t}/{name}"; raw = open(p, "rb").read()
    d = plistlib.loads(raw) if raw else {}
    fmt = plistlib.FMT_BINARY if raw.startswith(b"bplist") else plistlib.FMT_XML
    fn(d); plistlib.dump(d, open(p, "wb"), fmt=fmt); print(name, {k: d[k] for k in sorted(d)})
edit("com.apple.springboard.plist", lambda d: d.pop("SBDontLockAfterCrash", None))
def pb(d):
    d["SetupVersion"] = 3; d["AssistantPresented"] = True
    d.setdefault("SetupDone", True); d.setdefault("SetupFinishedAllSteps", True)
edit("com.apple.purplebuddy.plist", pb)
EOF
for f in com.apple.springboard.plist com.apple.purplebuddy.plist; do
  PUT "$T/$f" "/mnt2/mobile/Library/Preferences/$f.new"
  R "P=/mnt2/mobile/Library/Preferences; /bin/mv -f \$P/$f.new \$P/$f; /usr/sbin/chown 501:501 \$P/$f; M=600; [ -f /mnt2/.skeuse_backup_round7/$f ] && M=\$(/usr/bin/stat -f %Lp /mnt2/.skeuse_backup_round7/$f); /bin/chmod \$M \$P/$f; /usr/bin/stat -f '%N %Su:%Sg %Sp %z' \$P/$f"
done

R '/bin/sync; /sbin/umount /mnt2 && /sbin/umount /mnt1 && echo unmounted; /bin/sync'
if [ $REBOOT = 1 ]; then
  echo "Rebooting the ramdisk cleanly (writes persist). Then: tools/boot_skeuse_se.sh p28z_stacksnap"
  R /sbin/reboot || true
else
  echo "Volumes unmounted; NOT rebooted. Run /sbin/reboot over ssh before entering DFU or the writes are lost."
fi
