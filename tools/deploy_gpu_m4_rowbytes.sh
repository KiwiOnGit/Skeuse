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

# GPU Milestone 4 fix: GL_APPLE_row_bytes wrapper (tools/skeuse_gl_rowbytes.c, inside libSkeuSECompat).
# Fixes the sheared icons/labels/status bar and "CoreAnimation: rendering error 500" with CA_ENABLE_OGL=1.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
SSH=${SKEUSE_SSH:-"ssh -o UserKnownHostsFile=$HOME/.ssh/known_hosts_skeuse_ios6 -o StrictHostKeyChecking=accept-new -o ControlMaster=auto -o ControlPath=/tmp/skeuse_ios6_%C -o ControlPersist=15m -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa -p 2222 root@localhost"}
R() { $SSH "$@"; }
HW="$REPO/deploy/se_hardware"
BK=/private/var/.skeuse_backup_gpu_m4
LIB=/usr/lib/libSkeuSECompat.dylib
GLE=/System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle/GLEngin1
sha() { shasum -a 256 | cut -d' ' -f1; }
put() {   # put <local> <remote>: upload, read back, replace
  R "/bin/cat > '$2.skeuse_tmp'" < "$1"
  [ "$(R "/bin/cat '$2.skeuse_tmp'" | sha)" = "$(sha < "$1")" ] || { R "/bin/rm -f '$2.skeuse_tmp'"; echo "upload of $2 failed; nothing replaced"; exit 1; }
  R "/bin/chmod 755 '$2.skeuse_tmp' && /bin/mv -f '$2.skeuse_tmp' '$2'"; echo "  $2 ok"
}
check_phone() {
  R '/bin/cat /System/Library/CoreServices/SystemVersion.plist' | grep -A1 ProductVersion | grep -q '<string>6\.1' \
    || { echo "not the live iOS 6 SE"; exit 1; }
}
restart_bbd() {
  echo "restarting backboardd (screen goes black for a few seconds; SpringBoard restarts with it)..."
  R "/bin/launchctl stop com.apple.backboardd"; sleep 8
}
check() {
  local log; log=$(R "/bin/cat /var/log/system.log")
  echo "== wrapper =="; printf '%s\n' "$log" | grep -a "skeuse_gl_rowbytes" | tail -3 || echo "  (no skeuse_gl_rowbytes line yet)"
  echo "== CoreAnimation errors in the last 400 log lines =="; printf '%s\n' "$log" | tail -400 | grep -a -c "rendering error" || true
  printf '%s\n' "$log" | tail -400 | grep -a "CoreAnimation" | tail -5 || true
}

crashes() {   # read-only: newest backboardd/SpringBoard crash reports + log tail -> work/gpu_m4_prof/crash_*
  OUTD="$REPO/work/gpu_m4_prof/crash_$(date +%Y%m%d_%H%M%S)"; mkdir -p "$OUTD"
  for d in /var/mobile/Library/Logs/CrashReporter /Library/Logs/CrashReporter /var/logs/CrashReporter; do
    for f in $(R "/bin/ls $d 2>/dev/null" | grep -E '^(backboardd|SpringBoard).*\.(plist|ips|crash)$' | tail -4); do
      R "/bin/cat $d/$f" > "$OUTD/$f" 2>/dev/null && echo "  saved $f"
    done
  done
  R "/bin/cat /var/log/system.log" | tail -2000 > "$OUTD/system_tail.log" || true
  R 'for d in /sbin/dmesg /usr/sbin/dmesg /bin/dmesg; do [ -x $d ] && exec $d; done; echo "no dmesg"' > "$OUTD/dmesg.txt" 2>&1 || true
  echo "kernel IOFence timeouts in dmesg: $(grep -c 'IOFence: blocking wait timed out' "$OUTD/dmesg.txt")"
  grep -o 'timed out for surface: [0-9]*' "$OUTD/dmesg.txt" | tail -12 | tr '\n' ' '; echo
  echo "crash info in $OUTD"
}

case "${1:-}" in
push)
  check_phone
  "$REPO/tools/build_compat.sh" >/dev/null
  nm -m "$HW$LIB" | grep -q "_skeuse_gl_rowbytes_init" || { echo "build lacks the row-bytes wrapper"; exit 1; }
  R "/bin/mkdir -p $BK && ([ -f $BK/libSkeuSECompat.dylib ] || /bin/cp -p $LIB $BK/) && ([ -f $BK/GLEngin1 ] || /bin/cp -p $GLE $BK/)"
  echo "backups in $BK (first push only)"
  if [ "$(R "/bin/cat $GLE" | sha)" != "$(sha < "$HW$GLE")" ]; then
    echo "phone's GLEngin1 differs from the overlay the wrapper was made for: uploading the overlay copy"
    put "$HW$GLE" "$GLE"
  else
    echo "  GLEngin1 already matches the overlay"
  fi
  put "$HW$LIB" "$LIB"
  R "sync 2>/dev/null; true"
  restart_bbd; check ;;
check) check_phone; check ;;
crashes) crashes ;;
prof)
  check_phone
  "$REPO/tools/build_compat.sh" >/dev/null
  nm -gU "$HW$LIB" | grep -q "_skeuse_prof_now" || { echo "build lacks the profiler"; exit 1; }
  R "/bin/mkdir -p $BK && ([ -f $BK/libSkeuSECompat.dylib ] || /bin/cp -p $LIB $BK/)"
  if [ "$(R "/bin/cat $LIB" | sha)" != "$(sha < "$HW$LIB")" ]; then put "$HW$LIB" "$LIB"; else echo "  $LIB already current"; fi
  R "/bin/rm -f /private/var/tmp/skeuse_prof.*.txt; echo 'backboardd SpringBoard' > /private/var/tmp/skeuse_prof; /bin/chmod 644 /private/var/tmp/skeuse_prof; sync 2>/dev/null; true"
  trap 'R "/bin/rm -f /private/var/tmp/skeuse_prof" || true' EXIT     # profiler off again whatever happens
  restart_bbd
  echo ">>> NOW: unlock the phone (slide to unlock) and open/close a folder or app. Sampling for ~75 s..."
  for i in 7 6 5 4 3 2 1; do sleep 10; echo "  ${i}0 s left"; done
  sleep 5
  OUTD="$REPO/work/gpu_m4_prof/$(date +%Y%m%d_%H%M%S)"; mkdir -p "$OUTD"
  for f in $(R "/bin/ls /private/var/tmp/" | grep '^skeuse_prof\..*\.txt$'); do R "/bin/cat /private/var/tmp/$f" > "$OUTD/$f"; echo "  pulled $f"; done
  R "/bin/rm -f /private/var/tmp/skeuse_prof"; echo "profiler flag removed (it stays off at the next restart)"
  ls "$OUTD"/*.txt >/dev/null 2>&1 || { echo "no reports written: the profiler did not start"; exit 1; }
  head -12 "$OUTD"/skeuse_prof.backboardd.*.txt 2>/dev/null; echo "reports in $OUTD" ;;
trace)
  check_phone
  "$REPO/tools/build_compat.sh" >/dev/null
  nm -m "$HW$LIB" | grep -q "_skeuse_swaptrace_init" || { echo "build lacks the swap trace"; exit 1; }
  R "/bin/mkdir -p $BK && ([ -f $BK/libSkeuSECompat.dylib ] || /bin/cp -p $LIB $BK/)"
  if [ "$(R "/bin/cat $LIB" | sha)" != "$(sha < "$HW$LIB")" ]; then put "$HW$LIB" "$LIB"; else echo "  $LIB already current"; fi
  R "/bin/rm -f /private/var/tmp/skeuse_swaptrace.*.bin /private/var/tmp/skeuse_swaptrace.dump; echo on > /private/var/tmp/skeuse_swaptrace; sync 2>/dev/null; true"
  trap 'R "/bin/rm -f /private/var/tmp/skeuse_swaptrace /private/var/tmp/skeuse_swaptrace.dump" || true' EXIT   # trace off again
  restart_bbd
  R "/bin/rm -f /private/var/tmp/skeuse_swaptrace"    # backboardd has read it; a crash-restart will not trace again
  echo ">>> NOW: wake + unlock, swipe between home pages, open/close a folder and an app, for up to ~150 s."
  echo "    (keep the screen on; the trace writes itself once ~1500 frames are drawn)"
  OUTD="$REPO/work/gpu_m4_prof/trace_$(date +%Y%m%d_%H%M%S)"; mkdir -p "$OUTD"
  f=
  for i in $(seq 1 30); do
    sleep 5
    f=$(R "/bin/ls /private/var/tmp/" | grep '^skeuse_swaptrace\..*\.bin$' | head -1 || true)
    [ -n "$f" ] && break
    [ $((i % 4)) = 0 ] && echo "  $((150 - i * 5)) s left"
    if [ $i = 30 ]; then    # not full: ask for what has been recorded (written at the next ~30 swaps)
      echo "  asking for a partial trace: touch the screen once more"
      R "echo dump > /private/var/tmp/skeuse_swaptrace.dump"
      for j in 1 2 3 4 5 6; do sleep 5; f=$(R "/bin/ls /private/var/tmp/" | grep '^skeuse_swaptrace\..*\.bin$' | head -1 || true); [ -n "$f" ] && break; done
    fi
  done
  [ -n "${f:-}" ] || { echo "no trace written (not enough frames, or the trace did not start); check system.log"; exit 1; }
  sleep 1; R "/bin/cat /private/var/tmp/$f" > "$OUTD/$f"; echo "  pulled $f"
  python3 "$REPO/tools/decode_swaptrace.py" "$OUTD/$f" 60 | tee "$OUTD/summary.txt" ;;
unprof)
  R "/bin/rm -f /private/var/tmp/skeuse_prof /private/var/tmp/skeuse_swaptrace; true"; echo "profiler/trace flags removed"
  put "$REPO/work/gpu_m4_backup/libSkeuSECompat.rowbytes_ok.dylib" "$LIB"
  R "sync 2>/dev/null; true"
  restart_bbd
  crashes ;;
revert)
  check_phone
  R "[ -f $BK/libSkeuSECompat.dylib ] && /bin/cp -p $BK/libSkeuSECompat.dylib $LIB; [ -f $BK/GLEngin1 ] && /bin/cp -p $BK/GLEngin1 $GLE; sync 2>/dev/null; echo restored"
  restart_bbd ;;
*) sed -n 2,19p "$0"; exit 1 ;;
esac
