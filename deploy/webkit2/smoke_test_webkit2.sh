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

# On-device smoke test for Round 21B WebKit2 (built, not verified on device).
# Uses full binary paths only; NO grep, sed, or awk.

WEBD="/usr/libexec/webkit2_webd"
SMOKE="/usr/bin/webkit2_smoke"
SOCK="/private/var/mobile/Library/Caches/skeuse_webkit2d_smoke.sock"
LOG="/private/var/mobile/Library/Caches/webkit2_smoke.log"

if [ ! -x "$WEBD" ]; then
    echo "FAIL: missing $WEBD"
    exit 1
fi
if [ ! -x "$SMOKE" ]; then
    echo "FAIL: missing $SMOKE"
    exit 1
fi

/bin/rm -f "$SOCK" "$LOG"

echo "=== Phase A: --mode=smoke end-to-end IPC + IOSurface + bounds check ==="
"$WEBD" --mode=smoke --socket="$SOCK" >"$LOG" 2>&1 &
PID_A=$!
/bin/sleep 1
"$SMOKE" --socket="$SOCK"
RC_A=$?
/bin/kill -TERM "$PID_A" 2>/dev/null
/bin/sleep 1
/bin/kill -KILL "$PID_A" 2>/dev/null
/bin/rm -f "$SOCK"
if [ "$RC_A" -ne 0 ]; then
    echo "FAIL: Phase A (--mode=smoke) exited $RC_A"
    /bin/cat "$LOG"
    exit "$RC_A"
fi
echo "PASS: Phase A (--mode=smoke)"

echo "=== Phase B: --mode=webkit10 end-to-end WebKitLegacy + WAKWindow check ==="
"$WEBD" --mode=webkit10 --render=wakview --socket="$SOCK" >"$LOG" 2>&1 &
PID_B=$!
/bin/sleep 2
"$SMOKE" --socket="$SOCK" --url="https://example.com/"
RC_B=$?
/bin/kill -TERM "$PID_B" 2>/dev/null
/bin/sleep 1
/bin/kill -KILL "$PID_B" 2>/dev/null
/bin/rm -f "$SOCK"
if [ "$RC_B" -ne 0 ]; then
    echo "FAIL: Phase B (--mode=webkit10) exited $RC_B"
    /bin/cat "$LOG"
    exit "$RC_B"
fi
echo "PASS: Phase B (--mode=webkit10)"

echo "=== ALL ON-DEVICE SMOKE TESTS PASSED ==="
exit 0
