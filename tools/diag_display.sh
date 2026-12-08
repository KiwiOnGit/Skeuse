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

# Read-only display diagnostic (sheared small layers + UI lagging ~1 min behind input).
# Changes nothing on the phone. Same SSH setup as deploy_gpu_m2.sh (password asked once).
set -uo pipefail
SSH=${SKEUSE_SSH:-"ssh -o UserKnownHostsFile=$HOME/.ssh/known_hosts_skeuse_ios6 -o StrictHostKeyChecking=accept-new -o ControlMaster=auto -o ControlPath=/tmp/skeuse_ios6_%C -o ControlPersist=15m -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa -p 2222 root@localhost"}
R() { $SSH "$@"; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CACHE=/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s

echo "== launchd env for the compositor (CA_NO_ACCEL etc.) =="
for p in com.apple.backboardd com.apple.SpringBoard; do
  R "/bin/cat /System/Library/LaunchDaemons/$p.plist" > "$T/$p.plist" 2>/dev/null
  echo "-- $p"; plutil -extract EnvironmentVariables xml1 -o - "$T/$p.plist" 2>/dev/null | grep -E "<key>|<string>" || echo "   (no EnvironmentVariables)"
done
R "/bin/launchctl getenv CA_NO_ACCEL; /bin/launchctl getenv DYLD_INSERT_LIBRARIES" 2>/dev/null | sed 's/^/   launchctl env: /'

echo "== files that changed recently (mtime) =="
R "/bin/ls -lT $CACHE /usr/lib/libSkeuSECompat.dylib /System/Library/Frameworks/OpenGLES.framework/OpenGLES /System/Library/Frameworks/OpenGLE1.framework/OpenGLE1 /System/Library/Frameworks/Metal.framework/Metal /System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10 2>&1"

echo "== DSC patch sites (IOSurface seed +8->+4, SystemConfiguration, Celestial) =="
DD=$(R 'for d in /bin/dd /usr/bin/dd; do [ -x $d ] && echo $d && break; done')
if [ -n "$DD" ]; then
  for s in 0x4fe5112:2 0x4fe522c:2 0x2f531fa:2 0x093abbea:2; do
    off=$((${s%%:*})); n=${s##*:}
    printf "   0x%x: " $off; R "$DD if=$CACHE bs=1 skip=$off count=$n 2>/dev/null" | xxd -p
  done
  echo "   (seed: 8068/8268 = stock iOS 6 reads +8, 4068/4268 = patched reads +4)"
else
  echo "   no dd on the phone; skipping"
fi

echo "== GPU/compiler daemons =="
R "/bin/launchctl list" | grep -i -E "skeuse|mtlcd|backboard|SpringBoard" || true

echo "== recent compositor log (filtered) =="
R "/bin/cat /var/log/system.log 2>/dev/null" | grep -a -i -E "backboardd|SpringBoard|CoreAnimation|fence|IOSurface|IOMobileFramebuffer|timed out|swap|vsync|OpenGL|EAGL|Metal|AGX" | tail -60 || true
