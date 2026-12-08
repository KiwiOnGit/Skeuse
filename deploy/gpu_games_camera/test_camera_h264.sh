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

# On-device verification script for Area F.3: Camera Video & H264H2 HW Codec
# (arm64 gpu_games_camera_vtd -> AppleAVEDriver + AppleD5500, H264H2.videoencoder, Camera.app)
set -euo pipefail

REPO="/Users/elywright/SkeuSE"
DEPLOY="$REPO/deploy/gpu_games_camera"
OUT="${SKEUSE_CAM_OUT:-$REPO/work/team/r21b_gpu_games_camera/run_camera_$(date +%Y%m%d_%H%M%S)}"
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

cmd_preflight() {
  echo "=== [CAMERA / H264H2 PREFLIGHT] -> $OUT ==="
  R "/bin/ls -la /System/Library/MediaCapture/H6ISP.mediacapture /System/Library/VideoEncoders/H264H2.videoencoder /usr/lib/dyld64 /System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64 /System/Library/Frameworks/MediaToolbox.framework/N69/AVCaptureSession.plist 2>&1 || true" \
    | tee "$OUT/files.txt"
  R "/bin/launchctl list" > "$OUT/launchctl.txt"
  grep -E "mediaserverd|skeuse\.vtd|skeuse\.mtlcd" "$OUT/launchctl.txt" | tee "$OUT/daemons.txt" || true
  R "if [ -x /usr/sbin/ioreg ]; then /usr/sbin/ioreg -l -w0; else echo 'no ioreg'; fi" > "$OUT/ioreg_all.txt"
  grep -E "AppleAVEDriver|AppleD5500|AppleJPEGDriver|AppleM2ScalerCSCDriver|H6ISP" "$OUT/ioreg_all.txt" \
    | head -n 40 | tee "$OUT/ioreg_video.txt" || true
}

cmd_vtd_selftest() {
  echo "=== [VTD ARM64 SELFTEST: AppleAVEDriver HW Encode + AppleD5500 HW Decode] ==="
  /bin/cat "$DEPLOY/gpu_games_camera_vtd" | R "/bin/cat > /private/var/tmp/gpu_games_camera_vtd && /bin/chmod 755 /private/var/tmp/gpu_games_camera_vtd"
  R "/bin/su mobile -c '/private/var/tmp/gpu_games_camera_vtd --selftest'" | tee "$OUT/vtd_selftest.txt"
}

cmd_vte_compare() {
  echo "=== [H264H2 ENCODER: HW (AppleAVEH8) vs SW (I_PCM) SIZE COMPARISON] ==="
  echo ">>> Precondition: deploy/gpu_games_camera/H264H2.videoencoder staged & skeuse_vte_test present."
  if [ -f "$REPO/tools/ondevice/out/skeuse_vte_test" ]; then
    /bin/cat "$REPO/tools/ondevice/out/skeuse_vte_test" | R "/bin/cat > /private/var/tmp/skeuse_vte_test && /bin/chmod 755 /private/var/tmp/skeuse_vte_test"
  fi
  # 1. SW fallback baseline (off-switch present)
  R "/bin/touch /private/var/tmp/skeuse_no_hwenc && /bin/chmod 644 /private/var/tmp/skeuse_no_hwenc"
  R "/private/var/tmp/skeuse_vte_test" | tee "$OUT/vte_sw.txt"
  R "/bin/ls -la /tmp/skeuse_vte_test.h264" | tee "$OUT/vte_sw_size.txt"
  R "/bin/cat /tmp/skeuse_vte_test.h264" > "$OUT/vte_sw.h264"
  # 2. HW encode (remove off-switch; requires gpu_games_camera_vtd running as mobile)
  R "/bin/rm -f /private/var/tmp/skeuse_no_hwenc"
  R "/bin/ls -la /private/var/mobile/Library/Caches/skeuse_vtd.sock 2>&1 || true" | tee "$OUT/vtd_sock.txt"
  R "/private/var/tmp/skeuse_vte_test" | tee "$OUT/vte_hw.txt"
  R "/bin/ls -la /tmp/skeuse_vte_test.h264" | tee "$OUT/vte_hw_size.txt"
  R "/bin/cat /tmp/skeuse_vte_test.h264" > "$OUT/vte_hw.h264"
  echo "SW bytes: $(wc -c < "$OUT/vte_sw.h264") | HW bytes: $(wc -c < "$OUT/vte_hw.h264")" | tee "$OUT/size_compare.txt"
}

cmd_camera_app() {
  echo "=== [CAMERA.APP LIVE IRIS + PHOTO + VIDEO RECORDING] ==="
  echo ">>> ACTION ON PHONE:"
  echo ">>>   1. Open Camera.app -> confirm iris opens & live viewfinder renders."
  echo ">>>   2. Take 1 still photo (rear), switch to Video mode, record 5s video, stop."
  echo ">>>   3. Open Photos.app -> play back recorded video."
  echo ">>> Press ENTER here when done to capture logs..."
  read -r _
  R "/bin/cat /var/log/skeuse_h264enc.log 2>/dev/null | /usr/bin/tail -n 60" | tee "$OUT/h264enc_log.txt" || true
  R "/usr/bin/tail -n 250 /var/log/system.log /var/log/syslog 2>/dev/null || true" \
    | grep -E "mediaserverd|H6ISP|H264H2|IOSurfaceAccelerator|AppleJPEG|Camera|VideoToolbox" \
    | tee "$OUT/camera_syslog.txt" || true
  R "/sbin/dmesg 2>&1 || true" | grep -E "AVE|D5500|JPEG|ISP|M2Scaler" | tee "$OUT/camera_dmesg.txt" || true
}

cmd_cleanup() {
  R "/bin/rm -f /private/var/tmp/gpu_games_camera_vtd /private/var/tmp/skeuse_vte_test /private/var/tmp/skeuse_no_hwenc /tmp/skeuse_vte_test.h264"
}

case "${1:-}" in
  preflight)    cmd_preflight ;;
  vtd-selftest) cmd_vtd_selftest ;;
  vte-compare)  cmd_vte_compare ;;
  camera-app)   cmd_camera_app ;;
  cleanup)      cmd_cleanup ;;
  *) echo "Usage: $0 {preflight|vtd-selftest|vte-compare|camera-app|cleanup}" >&2; exit 2 ;;
esac
