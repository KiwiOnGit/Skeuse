#!/bin/sh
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

# On-device verification script for SkeuSE YouTube v2 (youtube2_protocol.c).
# Uses full binary paths only; no grep, sed, or awk required on the phone.
# Status: built, not verified on device.

OFF="/private/var/tmp/skeuse_no_youtube"
PREFS="/var/mobile/Library/Preferences/com.skeuse.youtube.plist"
DYLIB="/usr/lib/libSkeuSECompat.dylib"
LOG="/var/log/syslog"

echo "=== SkeuSE youtube2 on-device preflight ==="

if [ -f "$DYLIB" ]; then
  /bin/ls -la "$DYLIB"
else
  echo "FAIL: missing $DYLIB"
  exit 1
fi

if [ -f "$OFF" ]; then
  echo "INFO: removing off-switch $OFF"
  /bin/rm -f "$OFF"
fi

if [ -f "$PREFS" ]; then
  echo "OK: prefs present at $PREFS"
  /bin/cat "$PREFS"
else
  echo "INFO: no prefs at $PREFS (will use built-in defaults: inv.nadeko.net + fallback pool)"
fi

echo "=== Checking for classic YouTube.app ==="
if [ -d "/Applications/YouTube.app" ]; then
  /bin/ls -la /Applications/YouTube.app
else
  echo "WARN: /Applications/YouTube.app not installed (iOS 6.1.4 stock rootfs omits YouTube.app)"
fi

echo "=== Recent syslog tail (check for 'skeuse_youtube2: SkeuSEYouTubeProtocol registered') ==="
if [ -f "$LOG" ]; then
  /usr/bin/tail -n 40 "$LOG"
else
  echo "INFO: $LOG not present"
fi

echo "=== Manual UI checklist (launch YouTube.app) ==="
echo "1. Featured / Most Viewed / Top Rated feeds populate with JPEG thumbnails"
echo "2. Categories tab loads 12 categories; tapping Music/Gaming/Sports loads videos"
echo "3. Search returns results; typing shows autocomplete suggestions"
echo "4. Tapping a video plays H.264/AAC MP4 (or HLS for live) with audio"
echo "5. Related videos and Comments tabs populate without error alerts"
echo "6. Off-switch test: /usr/bin/touch $OFF then relaunch YouTube.app -> protocol stays inert"
