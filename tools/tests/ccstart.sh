#!/bin/sh
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.

# Run the launcher in a shell with fake launchd, service readiness and signals.
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed 's|^waiter=.*|waiter=probe|;s|^    sms=.*|    sms=$tmp/SMS|' \
    ../ondevice/skeuse_ccstart.sh > "$tmp/start"

run() (
    scenario=$1
    tick=0
    loaded=no
    echo library > "$tmp/SMS.dylib"
    echo filter > "$tmp/SMS.plist"
    case "$scenario" in
        disabled) : > "$tmp/SMS.plist" ;;
        existing) loaded=yes ;;
    esac
    launchctl() {
        case "$1:$2" in
            load:*) loaded=yes ;;
            list:com.apple.CommCenter)
                [ "$loaded" = yes ] || return 1
                echo '"PID" = 224;' ;;
            list:com.apple.imagent)
                if [ "$scenario" = late ] || [ "$scenario" = late_fallback ]; then
                    [ "$tick" -lt 29 ] || echo '"PID" = 56;'
                elif [ "$scenario" = after ] && [ "$tick" -le 30 ]; then
                    return 1
                elif [ "$scenario" = replaced ] && [ "$tick" -gt 0 ]; then
                    echo '"PID" = 668;'
                elif [ "$scenario" != absent ]; then
                    echo '"PID" = 56;'
                fi ;;
            *) exit 2 ;;
        esac
    }
    sleep() { tick=$((tick+1)); }
    probe() {
        case "${1:-}" in
            --sms-ready) [ "$scenario" != timeout ] && [ "$tick" -ge 30 ] ;;
            --unlocked) return 0 ;;
            *) [ "$scenario" != fallback ] && [ "$scenario" != late_fallback ] ;;
        esac
    }
    kill() {
        case "$1" in
            -0) return 0 ;;
            *) echo "$tick $*" >> "$tmp/signals" ;;
        esac
    }
    set +e
    . "$tmp/start"
)
for scenario in delayed fallback late late_fallback after disabled existing timeout replaced absent; do
    : > "$tmp/signals"
    run "$scenario" >/dev/null
    case "$scenario" in
        delayed|fallback|late|late_fallback) test "$(cat "$tmp/signals")" = "30 -TERM 56" ;;
        *) test ! -s "$tmp/signals" ;;
    esac
    echo "$scenario passed"
done
