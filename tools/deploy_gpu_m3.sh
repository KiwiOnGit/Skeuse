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

# GPU Milestone 3 (OpenGL ES 2.0 -> AppleMetalGLRenderer -> Metal -> AGXMetalA9)
# Safe side-by-side deploy & standalone offscreen test (does NOT touch iOS 6 OpenGLES.framework or CA_NO_ACCEL=1).
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
SSHPASS="$REPO/work/se_tools/SSHRD_Script/Darwin/sshpass"
SSH_OPTS="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa"
R() { "$SSHPASS" -p alpine ssh $SSH_OPTS -p 2222 root@127.0.0.1 "$@"; }
PUT() {
  local src="$1" dst="$2" mode="${3:-755}"
  "$SSHPASS" -p alpine scp -O $SSH_OPTS -P 2222 "$src" "root@127.0.0.1:${dst}.new"
  R "chmod $mode '${dst}.new' && chown root:wheel '${dst}.new' && mv '${dst}.new' '$dst'"
}

HW="$REPO/deploy/se_hardware"
OD="$REPO/tools/ondevice/out"

echo "[1/4] Creating directories on SE..."
R "mkdir -p /System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle /System/Library/Extensions/AppleMetalGLRenderer.bundle"

echo "[2/4] Pushing libSkeuSECompat + OpenGLE1/GLEngin1/libGFXShar10/libGLProgrammabilit1..."
PUT "$HW/usr/lib/libSkeuSECompat.dylib" /usr/lib/libSkeuSECompat.dylib 755
PUT "$HW/System/Library/Frameworks/OpenGLE1.framework/OpenGLE1" /System/Library/Frameworks/OpenGLE1.framework/OpenGLE1 755
PUT "$HW/System/Library/Frameworks/OpenGLE1.framework/Info.plist" /System/Library/Frameworks/OpenGLE1.framework/Info.plist 644
PUT "$HW/System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle/GLEngin1" /System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle/GLEngin1 755
PUT "$HW/System/Library/Frameworks/OpenGLE1.framework/libGFXShar10.dylib" /System/Library/Frameworks/OpenGLE1.framework/libGFXShar10.dylib 755
PUT "$HW/System/Library/Frameworks/OpenGLE1.framework/libGLProgrammabilit1.dylib" /System/Library/Frameworks/OpenGLE1.framework/libGLProgrammabilit1.dylib 755

echo "[3/4] Pushing AppleMetalGLRenderer.bundle + skeuse_glestest..."
PUT "$HW/System/Library/Extensions/AppleMetalGLRenderer.bundle/AppleMetalGLRenderer" /System/Library/Extensions/AppleMetalGLRenderer.bundle/AppleMetalGLRenderer 755
PUT "$HW/System/Library/Extensions/AppleMetalGLRenderer.bundle/default.metallib" /System/Library/Extensions/AppleMetalGLRenderer.bundle/default.metallib 644
if [ -f "$REPO/work/mnt_ios10/System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist" ]; then
  PUT "$REPO/work/mnt_ios10/System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist" /System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist 644
fi
PUT "$OD/skeuse_glestest" /private/var/root/skeuse_glestest 755
R "sync"

echo "[4/4] Running skeuse_glestest (OpenGL ES 2.0 on Apple A9 Metal)..."
R "/private/var/root/skeuse_glestest"
