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

# On-device verification script for Area F.2: Native iOS 6 App Store (zero tweaks)
# STRICT RULES:
set -euo pipefail

REPO="/Users/elywright/SkeuSE"
DEPLOY="$REPO/deploy/gpu_games_camera"
OUT="${SKEUSE_APPSTORE_OUT:-$REPO/work/team/r21b_gpu_games_camera/run_appstore_$(date +%Y%m%d_%H%M%S)}"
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
  echo "=== [APP STORE PREFLIGHT] -> $OUT ==="
  R "/bin/ls -la /private/var/Keychains/TrustStore.sqlite3 /usr/sbin/fairplayd.N41 /var/mobile/Library/FairPlay /usr/lib/libSkeuSECompat.dylib /private/var/tmp/skeuse_no_appstore 2>&1 || true" \
    | tee "$OUT/files.txt"
  R "/bin/launchctl list" > "$OUT/launchctl.txt"
  grep -E "itunesstored|fairplayd|securityd|lockdownd" "$OUT/launchctl.txt" | tee "$OUT/daemons.txt" || true
  R "/sbin/dmesg 2>&1 || true" > "$OUT/dmesg.txt"
  grep -E "IOAESAccelerator|fairplay|0xbb8|e00002c" "$OUT/dmesg.txt" | tail -n 20 || true
}

cmd_probe() {
  echo "=== [APP STORE LOCAL PROBE (14 ObjC hooks + ISCertificate._trust + Security)] ==="
  /bin/cat "$DEPLOY/gpu_games_camera_appstore_probe" | R "/bin/cat > /private/var/tmp/gpu_games_camera_appstore_probe && /bin/chmod 755 /private/var/tmp/gpu_games_camera_appstore_probe"
  R "/bin/su mobile -c /private/var/tmp/gpu_games_camera_appstore_probe" | tee "$OUT/appstore_probe.txt"
  R "/bin/rm -f /private/var/tmp/gpu_games_camera_appstore_probe"
}

cmd_live_ui() {
  echo "=== [APP STORE LIVE UI TEST] ==="
  R "/bin/rm -f /private/var/tmp/skeuse_no_appstore"
  echo ">>> ACTION ON PHONE:"
  echo ">>>   1. Open App Store -> verify Featured, Top Charts, and Search render (non-empty)."
  echo ">>>   2. Open an app detail page -> verify Buy/Get button is clickable."
  echo ">>>   3. (Optional) Sign in and test downloading a free/owned app (last compatible version)."
  echo ">>> Press ENTER here when done to capture filtered syslog & dmesg..."
  read -r _
  R "/usr/bin/tail -n 400 /var/log/system.log /var/log/syslog 2>/dev/null || true" \
    | grep -E "skeuse_appstore|AppStore|itunesstored|ISURLBag|ISCertificate|fairplayd|SecTrust|Storefront" \
    | tee "$OUT/appstore_syslog.txt" || true
  R "/sbin/dmesg 2>&1 || true" | grep -E "IOAESAccelerator|fairplay|e00002c" | tee "$OUT/appstore_dmesg.txt" || true
  R "/bin/ls -1t /private/var/mobile/Library/Logs/CrashReporter 2>/dev/null | /usr/bin/head -n 15" | tee "$OUT/crashes_recent.txt" || true
}

cmd_killswitch_test() {
  echo "=== [KILL-SWITCH TEST (/private/var/tmp/skeuse_no_appstore)] ==="
  R "/bin/touch /private/var/tmp/skeuse_no_appstore && /bin/chmod 600 /private/var/tmp/skeuse_no_appstore"
  R "/bin/ls -la /private/var/tmp/skeuse_no_appstore"
  echo ">>> Re-enable with: $0 cleanup"
}

cmd_cleanup() {
  R "/bin/rm -f /private/var/tmp/gpu_games_camera_appstore_probe /private/var/tmp/skeuse_no_appstore"
}

case "${1:-}" in
  preflight)       cmd_preflight ;;
  probe)           cmd_probe ;;
  live-ui)         cmd_live_ui ;;
  killswitch-test) cmd_killswitch_test ;;
  cleanup)         cmd_cleanup ;;
  *) echo "Usage: $0 {preflight|probe|live-ui|killswitch-test|cleanup}" >&2; exit 2 ;;
esac
