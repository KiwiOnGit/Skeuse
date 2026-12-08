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

# GPU Milestone 2 (arm64 Metal shader compiler bridge), live over SSH on the running iOS 6 phone.
# Needs kernel p29_r9_aes_a64 (or any p29 + tools/patch_kernelcache_arm64ul.py) booted for `test`/`daemon`.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
# One shared connection (password asked once). Own known_hosts file: the iOS 14 SSH ramdisk also answers on localhost:2222 with a different host key.
SSH=${SKEUSE_SSH:-"ssh -o UserKnownHostsFile=$HOME/.ssh/known_hosts_skeuse_ios6 -o StrictHostKeyChecking=accept-new -o ControlMaster=auto -o ControlPath=/tmp/skeuse_ios6_%C -o ControlPersist=15m -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa -p 2222 root@localhost"}
R() { $SSH "$@"; }
I10="$REPO/work/mnt_ios10"
HW="$REPO/deploy/se_hardware"
OD="$REPO/tools/ondevice/out"
BK=/private/var/.skeuse_backup_gpu_m2
CACHE_DATA=/private/var/skeuse64/dyld_shared_cache_arm64
CACHE_LINK=/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64
PLIST=/System/Library/LaunchDaemons/com.skeuse.mtlcd.plist
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT

sha() { shasum -a 256 | cut -d' ' -f1; }
# put <local> <remote> [mode]: upload, then read back and compare (the phone has no shasum)
put() {
  R "/bin/cat > '$2.skeuse_tmp'" < "$1"
  [ "$(R "/bin/cat '$2.skeuse_tmp'" | sha)" = "$(sha < "$1")" ] || {
    R "/bin/rm -f '$2.skeuse_tmp'"; echo "upload of $2 failed or corrupted (disk full?); removed the partial file"; exit 1; }
  R "/bin/chmod ${3:-644} '$2.skeuse_tmp' && /bin/mv -f '$2.skeuse_tmp' '$2'"
  echo "  $2 ok"
}

check_phone() {
  # Only /bin tools are assumed on the phone; all filtering happens on the Mac.
  R '/bin/cat /System/Library/CoreServices/SystemVersion.plist' | grep -A1 ProductVersion | grep -q '<string>6\.1' \
    && R '/bin/ls /System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s' >/dev/null \
    || { echo "not the live iOS 6 SE"; exit 1; }
  MISSING=$(R 'for t in cat chmod cp ln ls mkdir mv rm sleep launchctl; do [ -x /bin/$t ] || echo /bin/$t; done')
  [ -z "$MISSING" ] || { echo "phone lacks: $MISSING"; exit 1; }
}

case "${1:-}" in
push)
  check_phone
  for f in "$OD/skeuse_mtlcd" "$OD/skeuse_gputest" "$HW/usr/lib/libSkeuSECompat.dylib" "$HW/System/Library/Frameworks/Metal.framework/Metal"; do
    [ -f "$f" ] || { echo "missing $f (build first)"; exit 1; }
  done
  nm -m "$HW/System/Library/Frameworks/Metal.framework/Metal" | grep -q "_xpc_connection_create (from libSkeuSECompat)" \
    || { echo "Metal not rebound: run tools/link_se_mtlc.py on it"; exit 1; }
  nm -gU "$HW/usr/lib/libSkeuSECompat.dylib" | grep -q " _xpc_connection_send_message_with_reply$" \
    || { echo "libSkeuSECompat lacks the compiler bridge: run tools/build_compat.sh"; exit 1; }
  lipo "$I10/usr/lib/dyld" -thin arm64 -output "$T/dyld64"

  FREE=$(R "for d in /bin/df /usr/bin/df /usr/sbin/df; do [ -x \$d ] && exec \$d -k /private/var; done; true" | tail -1 | awk '{print $4}')
  if [ -n "$FREE" ]; then
    [ "$FREE" -gt 1100000 ] || { echo "only ${FREE} KB free on /private/var (need ~1.1 GB)"; exit 1; }
  else
    echo "(no df on the phone: can't pre-check free space; the 12 GB Data partition should have room, and every upload is read back)"
  fi
  R "/bin/mkdir -p $BK /private/var/skeuse64 && \
     ([ -f $BK/Metal ] || /bin/cp -p /System/Library/Frameworks/Metal.framework/Metal $BK/) && \
     ([ -f $BK/libSkeuSECompat.dylib ] || /bin/cp -p /usr/lib/libSkeuSECompat.dylib $BK/)"
  echo "backups in $BK"

  if [ "$(R "/bin/cat $CACHE_DATA 2>/dev/null" | sha)" != "$(sha < "$I10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64")" ]; then
    echo "uploading the 830 MB arm64 dyld cache (a few minutes)..."
    put "$I10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64" "$CACHE_DATA" 644
  else
    echo "  $CACHE_DATA already current"
  fi
  R "[ -L $CACHE_LINK ] || [ ! -e $CACHE_LINK ]" || { echo "$CACHE_LINK exists and is not a symlink"; exit 1; }
  R "/bin/ln -sf $CACHE_DATA $CACHE_LINK"
  put "$T/dyld64" /usr/lib/dyld64 755
  put "$OD/skeuse_mtlcd" /usr/libexec/skeuse_mtlcd 755
  put "$OD/skeuse_gputest" /private/var/root/skeuse_gputest 755
  (cd "$I10/System/Library/PrivateFrameworks" && find AGXCompilerCore.framework -type d) | while read -r d; do
    R "/bin/mkdir -p '/System/Library/PrivateFrameworks/$d'" </dev/null
  done
  (cd "$I10/System/Library/PrivateFrameworks" && find AGXCompilerCore.framework -type f) | while read -r f; do
    m=644; [ -x "$I10/System/Library/PrivateFrameworks/$f" ] && m=755
    put "$I10/System/Library/PrivateFrameworks/$f" "/System/Library/PrivateFrameworks/$f" $m </dev/null >/dev/null
  done
  echo "  AGXCompilerCore.framework ok"
  put "$HW/usr/lib/libSkeuSECompat.dylib" /usr/lib/libSkeuSECompat.dylib 755
  put "$HW/System/Library/Frameworks/Metal.framework/Metal" /System/Library/Frameworks/Metal.framework/Metal 755
  put "$HW/System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9" /System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9 755
  put "$HW/System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10" /System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10 755
  put "$HW/System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib" /System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib 755
  R "sync 2>/dev/null; true"
  echo "push done. Next: boot p29_r9_aes_a64 if not already, then: tools/deploy_gpu_m2.sh test"
  ;;
test)
  check_phone
  R "/bin/launchctl list" | grep -q com.skeuse.mtlcd && echo "(daemon already loaded; testing against it)" || {
    echo "== skeuse_mtlcd smoke test (as mobile) =="
    R "/bin/rm -f /private/var/tmp/skeuse_mtlcd.log /private/var/tmp/skeuse_mtlcd.pid; if [ -x /usr/bin/su ]; then /usr/bin/su mobile -c '/usr/libexec/skeuse_mtlcd 2>/private/var/tmp/skeuse_mtlcd.log & echo \$! > /private/var/tmp/skeuse_mtlcd.pid'; else echo '(no su: running as root)'; /usr/libexec/skeuse_mtlcd 2>/private/var/tmp/skeuse_mtlcd.log & echo \$! > /private/var/tmp/skeuse_mtlcd.pid; fi; /bin/sleep 4; /bin/cat /private/var/tmp/skeuse_mtlcd.log; /bin/ls -l /private/var/mobile/Library/Caches/skeuse_mtlcd.sock || { echo HELPER_DID_NOT_START; /bin/ls -t /var/mobile/Library/Logs/CrashReporter 2>/dev/null; }; true"
  }
  echo "== skeuse_gputest =="
  R "/private/var/root/skeuse_gputest 2>&1" | tail -60 || true
  echo "== skeuse_mtlcd log =="
  R "/bin/cat /private/var/tmp/skeuse_mtlcd.log 2>/dev/null" | tail -20 || true
  R "kill \$(/bin/cat /private/var/tmp/skeuse_mtlcd.pid 2>/dev/null) 2>/dev/null; true"
  ;;
diag)
  # Why the helper/gputest die: dyld64 progress, kernel log (syslogd keeps klog in system.log), crash reports.
  check_phone
  echo "== skeuse_mtlcd with dyld tracing =="
  R "DYLD_PRINT_SEGMENTS=1 DYLD_PRINT_LIBRARIES=1 DYLD_PRINT_INITIALIZERS=1 /usr/libexec/skeuse_mtlcd 2>&1 & p=\$!; /bin/sleep 4; kill \$p 2>/dev/null; true" | tail -40 || true
  echo "== kernel/system log (filtered) =="
  R "/bin/cat /var/log/system.log 2>/dev/null" | grep -a -i -E "skeuse|amfi|code sign|codesign|library valid|sandbox|dyld|cs_|killed|SIGSYS|bad system call|nosys" | tail -60 || true
  echo "== crash reports for skeuse_* =="
  for d in /var/mobile/Library/Logs/CrashReporter /Library/Logs/CrashReporter /var/root/Library/Logs/CrashReporter /private/var/logs/CrashReporter; do
    f=$(R "/bin/ls -t $d 2>/dev/null" | grep -m1 '^skeuse' || true)
    [ -n "$f" ] && { echo "--- $d/$f"; R "/bin/cat '$d/$f'" | head -80; }
  done
  true
  ;;
daemon)
  check_phone
  cat > "$T/plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key><string>com.skeuse.mtlcd</string>
	<key>ProgramArguments</key><array><string>/usr/libexec/skeuse_mtlcd</string></array>
	<key>UserName</key><string>mobile</string>
	<key>RunAtLoad</key><true/>
	<key>KeepAlive</key><true/>
	<key>ThrottleInterval</key><integer>30</integer>
	<key>StandardErrorPath</key><string>/private/var/mobile/Library/Logs/skeuse_mtlcd.log</string>
</dict>
</plist>
EOF
  plutil -lint "$T/plist" >/dev/null
  put "$T/plist" "$PLIST" 644
  R "/bin/launchctl load $PLIST && /bin/sleep 3 && /bin/launchctl list" | grep mtlcd || true
  R "/bin/cat /private/var/mobile/Library/Logs/skeuse_mtlcd.log" | tail -5 || true
  ;;
revert)
  check_phone
  R "/bin/launchctl unload $PLIST 2>/dev/null; /bin/rm -f $PLIST; \
     [ -f $BK/Metal ] && /bin/cp -p $BK/Metal /System/Library/Frameworks/Metal.framework/Metal; \
     [ -f $BK/libSkeuSECompat.dylib ] && /bin/cp -p $BK/libSkeuSECompat.dylib /usr/lib/libSkeuSECompat.dylib; sync 2>/dev/null; echo reverted"
  ;;
*)
  sed -n 2,14p "$0"; exit 1;;
esac
