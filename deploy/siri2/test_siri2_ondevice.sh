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

# test_siri2_ondevice.sh — Staged on-device bring-up & verification for siri2
# Project SkeuSE — Round 21 Delegation 2, Area A (siri2)

BRIDGE="/usr/libexec/skeuse_siribridge2"
AUDIO32="/usr/libexec/skeuse_siri_audio32_2"
ASSISTANTD10="/usr/libexec/skeuse_assistantd10"
SIRICLI="/usr/libexec/skeuse_siri_cli"
OFFSWITCH="/private/var/tmp/skeuse_no_siri"
PLIST_IOS6="/System/Library/LaunchDaemons/com.apple.assistantd.plist"
PLIST_AD10="/System/Library/LaunchDaemons/com.apple.assistantd10.plist"
PLIST_BRIDGE="/System/Library/LaunchDaemons/com.skeuse.siribridge2.plist"
TEST_CAF="/private/var/tmp/siri2_mic_test.caf"

MODE="$1"
if [ -z "$MODE" ]; then
    MODE="safe"
fi

say() {
    /bin/echo "[siri2-test] $1"
}

check_exec() {
    if [ -x "$1" ]; then
        say "OK   executable: $1"
        return 0
    else
        say "MISS executable: $1"
        return 1
    fi
}

run_stage0() {
    say "=== Stage 0: Pre-flight binary & off-switch check ==="
    FAIL=0
    check_exec "$BRIDGE" || FAIL=1
    check_exec "$AUDIO32" || FAIL=1
    check_exec "$ASSISTANTD10" || say "NOTE Stage 1 assistantd10 not installed yet"
    check_exec "$SIRICLI" || say "NOTE Stage 1 skeuse_siri_cli not installed yet"
    if [ -e "$OFFSWITCH" ]; then
        say "INFO off-switch ACTIVE ($OFFSWITCH)"
    else
        say "INFO off-switch inactive ($OFFSWITCH)"
    fi
    return $FAIL
}

run_stage1() {
    say "=== Stage 1: Offline self-tests (safe with off-switch) ==="
    "$BRIDGE" --self-test
    RC1=$?
    say "skeuse_siribridge2 --self-test rc=$RC1"

    "$AUDIO32" --self-test
    RC2=$?
    say "skeuse_siri_audio32_2 --self-test rc=$RC2"

    if [ "$RC1" -ne 0 ] || [ "$RC2" -ne 0 ]; then
        say "FAIL Stage 1 self-tests failed"
        return 1
    fi
    say "PASS Stage 1 offline self-tests"
    return 0
}

run_stage2() {
    say "=== Stage 2: assistantd10 NSXPC ping ==="
    if [ ! -x "$SIRICLI" ]; then
        say "SKIP $SIRICLI not installed"
        return 1
    fi
    "$SIRICLI" --ping --timeout 15
    RC=$?
    say "skeuse_siri_cli --ping rc=$RC"
    return $RC
}

run_stage3() {
    say "=== Stage 3: Live 3s armv7s AudioQueue mic capture test ==="
    if [ -e "$OFFSWITCH" ]; then
        say "BLOCKED off-switch $OFFSWITCH is present; remove it first"
        return 1
    fi
    /bin/rm -f "$TEST_CAF"
    "$AUDIO32" --mode siri --max-sec 3 --no-endpoint --out "$TEST_CAF"
    RC=$?
    say "skeuse_siri_audio32_2 rc=$RC"
    if [ "$RC" -ne 0 ] || [ ! -s "$TEST_CAF" ]; then
        say "FAIL mic capture did not produce non-empty CAF at $TEST_CAF"
        /bin/rm -f "$TEST_CAF"
        return 1
    fi
    /bin/ls -la "$TEST_CAF"
    if [ -x "$SIRICLI" ]; then
        say "Submitting captured CAF to assistantd10 via skeuse_siri_cli..."
        "$SIRICLI" --audio "$TEST_CAF" --timeout 25
        say "skeuse_siri_cli --audio rc=$?"
    fi
    /bin/rm -f "$TEST_CAF"
    say "PASS Stage 3 live mic capture test"
    return 0
}

run_stage4() {
    say "=== Stage 4: Enable skeuse_siribridge2 LaunchDaemon ==="
    if [ -e "$OFFSWITCH" ]; then
        say "BLOCKED off-switch $OFFSWITCH is present; remove it first"
        return 1
    fi
    if [ -f "$PLIST_IOS6" ]; then
        say "Unloading iOS 6 assistantd to prevent Mach service collision..."
        /bin/launchctl unload "$PLIST_IOS6"
    fi
    if [ -f "$PLIST_AD10" ]; then
        say "Ensuring assistantd10 is loaded..."
        /bin/launchctl load -w "$PLIST_AD10"
    fi
    if [ -f "$PLIST_BRIDGE" ]; then
        say "Loading com.skeuse.siribridge2..."
        /bin/launchctl load -w "$PLIST_BRIDGE"
        /bin/sleep 2
        if [ -f /private/var/tmp/siribridge2.log ]; then
            say "Log tail (/private/var/tmp/siribridge2.log):"
            while IFS= read -r line; do
                /bin/echo "  $line"
            done < /private/var/tmp/siribridge2.log
        fi
    else
        say "FAIL missing $PLIST_BRIDGE"
        return 1
    fi
    say "Stage 4 active. Hold Home button for Siri or tap keyboard mic for Dictation."
    return 0
}

run_rollback() {
    say "=== Rollback: Re-enable off-switch & unload skeuse_siribridge2 ==="
    : > "$OFFSWITCH"
    if [ -f "$PLIST_BRIDGE" ]; then
        /bin/launchctl unload "$PLIST_BRIDGE"
    fi
    say "Rollback complete ($OFFSWITCH created)."
    return 0
}

case "$MODE" in
    safe)
        run_stage0 && run_stage1
        ;;
    stage0)
        run_stage0
        ;;
    stage1)
        run_stage1
        ;;
    stage2)
        run_stage2
        ;;
    stage3)
        run_stage3
        ;;
    stage4)
        run_stage4
        ;;
    rollback)
        run_rollback
        ;;
    *)
        say "Usage: /bin/sh $0 [safe|stage0|stage1|stage2|stage3|stage4|rollback]"
        exit 2
        ;;
esac
