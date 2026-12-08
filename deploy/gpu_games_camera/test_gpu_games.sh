#!/usr/bin/env bash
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

# On-device verification script for Area F.1: GPU & 3D Games
# (SpringBoard 60fps VSync grace, Snes9x EX+, Angry Birds Go!, Quake 3 Arena HD)
set -euo pipefail

REPO="/Users/elywright/SkeuSE"
DEPLOY="$REPO/deploy/gpu_games_camera"
OUT="${SKEUSE_GPU_OUT:-$REPO/work/gpu_m4_prof/r21b_gpu_$(date +%Y%m%d_%H%M%S)}"
mkdir -p "$OUT"

SSH_CMD=(
  ssh
  -o "UserKnownHostsFile=$HOME/.ssh/known_hosts_skeuse_ios6"
  -o "StrictHostKeyChecking=accept-new"
  -o "ControlMaster=auto"
  -o "ControlPath=/tmp/skeuse_ios6_%C"
  -o "ControlPersist=15m"
  -o "HostKeyAlgorithms=+ssh-rsa"
  -o "PubkeyAcceptedAlgorithms=+ssh-rsa"
  -p 2222
  root@localhost
)
R() { "${SSH_CMD[@]}" "$@"; }
sha_mac() { shasum -a 256 | cut -d' ' -f1; }

cmd_preflight() {
  echo "=== [GPU PREFLIGHT] -> $OUT ==="
  R "/bin/uname -a; /usr/sbin/sysctl hw.machine hw.model hw.memsize" | tee "$OUT/env.txt"
  R "/bin/ls -la /usr/lib/libSkeuSECompat.dylib /usr/libexec/skeuse_mtlcd /private/var/mobile/Library/Caches/skeuse_mtlcd.sock 2>&1 || true" | tee "$OUT/bins.txt"
  local psha lsha
  psha="$(R "/bin/cat /usr/lib/libSkeuSECompat.dylib" | sha_mac)"
  lsha="$(sha_mac < "$REPO/deploy/se_hardware/usr/lib/libSkeuSECompat.dylib")"
  echo "libSkeuSECompat phone=$psha local=$lsha" | tee -a "$OUT/bins.txt"
  R "/bin/launchctl list" > "$OUT/launchctl.txt"
  grep -E "backboardd|SpringBoard|skeuse\.mtlcd" "$OUT/launchctl.txt" || true
  R "/sbin/dmesg 2>&1 || true" > "$OUT/dmesg.txt"
  echo "dmesg IOFence timeouts: $(grep -c 'IOFence: blocking wait timed out' "$OUT/dmesg.txt" || true)"
}

cmd_probe() {
  echo "=== [GPU PROBE: H3 RGB565 1136x640, H4 shader compile, Depth FBO, ES 1.1] ==="
  /bin/cat "$DEPLOY/gpu_games_camera_gles_probe" | R "/bin/cat > /private/var/tmp/gpu_games_camera_gles_probe && /bin/chmod 755 /private/var/tmp/gpu_games_camera_gles_probe"
  R "/bin/su mobile -c /private/var/tmp/gpu_games_camera_gles_probe" | tee "$OUT/gles_probe.txt"
  R "/bin/rm -f /private/var/tmp/gpu_games_camera_gles_probe"
}

cmd_p0_vsync() {
  echo "=== [P0: SpringBoard 60fps VSync Grace + Sleep/Wake] ==="
  R "/bin/rm -f /private/var/tmp/skeuse_no_caflush /private/var/tmp/skeuse_no_vsyncgrace /private/var/tmp/skeuse_vsyncfill /private/var/tmp/skeuse_swaptrace.dump /private/var/tmp/skeuse_swaptrace.*.bin"
  R "/bin/touch /private/var/tmp/skeuse_swaptrace && /bin/chmod 644 /private/var/tmp/skeuse_swaptrace && /bin/launchctl stop com.apple.backboardd"
  sleep 6
  R "/bin/rm -f /private/var/tmp/skeuse_swaptrace"
  R "/usr/bin/tail -n 150 /var/log/system.log /var/log/syslog 2>/dev/null || true" \
    | grep -E "skeuse_ca_flush|skeuse_gl_rowbytes|skeuse_swaptrace" | tee "$OUT/p0_init.txt" || true
  echo ">>> Scroll SpringBoard/Settings for 20s, then press ENTER..."
  read -r _
  R "/bin/touch /private/var/tmp/skeuse_swaptrace.dump && /bin/chmod 644 /private/var/tmp/skeuse_swaptrace.dump"
  sleep 3
  local bin_name
  bin_name="$(R "/bin/ls -1t /private/var/tmp/" | grep '^skeuse_swaptrace\..*\.bin$' | head -n 1 || true)"
  if [ -n "$bin_name" ]; then
    R "/bin/cat '/private/var/tmp/$bin_name'" > "$OUT/p0_vsync.bin"
    R "/bin/rm -f /private/var/tmp/skeuse_swaptrace.dump /private/var/tmp/skeuse_swaptrace.*.bin"
    python3 "$REPO/tools/decode_swaptrace.py" "$OUT/p0_vsync.bin" 60 | tee "$OUT/p0_decoded.txt"
  else
    echo "ERROR: no swaptrace bin produced" >&2; exit 1
  fi
  echo ">>> Press Power (LCD off 10s), wake, scroll 5s, then press ENTER..."
  read -r _
  R "/bin/launchctl list" | grep -E "backboardd|SpringBoard|skeuse\.mtlcd" | tee "$OUT/p0_wake.txt" || true
}

cmd_games() {
  echo "=== [P1-P3: Games Check (Snes9x EX+, Angry Birds Go!, Quake 3)] ==="
  R "/bin/ls -la /Applications/Snes9xEXPlus.app /Applications/Quake3Arena.app 2>&1 || true" | tee "$OUT/games_apps.txt"
  echo ">>> Launch Snes9x EX+ (Portrait + Landscape + Scale2x/hq2x), Angry Birds Go!, or Quake 3."
  echo ">>> Press ENTER to snapshot syslog, iostat, and CrashReporter..."
  read -r _
  R "/usr/sbin/iostat -c 2 -w 1 2>&1 || true" > "$OUT/games_iostat.txt"
  R "/usr/bin/tail -n 250 /var/log/system.log /var/log/syslog 2>/dev/null || true" \
    | grep -E "EAGL|OpenGL|Metal|skeuse_mtlc|rendering error|IOFence|Jetsam|ReportCrash" \
    | tee "$OUT/games_syslog.txt" || true
  R "/bin/ls -1t /private/var/mobile/Library/Logs/CrashReporter 2>/dev/null | /usr/bin/head -n 20" | tee "$OUT/crashes_recent.txt" || true
}

cmd_cleanup() {
  R "/bin/rm -f /private/var/tmp/gpu_games_camera_gles_probe /private/var/tmp/skeuse_swaptrace /private/var/tmp/skeuse_swaptrace.dump /private/var/tmp/skeuse_swaptrace.*.bin && /bin/launchctl stop com.apple.backboardd"
}

case "${1:-}" in
  preflight) cmd_preflight ;;
  probe)     cmd_probe ;;
  p0-vsync)  cmd_p0_vsync ;;
  games)     cmd_games ;;
  cleanup)   cmd_cleanup ;;
  *) echo "Usage: $0 {preflight|probe|p0-vsync|games|cleanup}" >&2; exit 2 ;;
esac
