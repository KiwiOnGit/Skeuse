#!/bin/sh
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
PATH=/bin:/usr/bin:/sbin:/usr/sbin
export PATH
job=/usr/libexec/skeuse_cc_service.plist
label=com.apple.CommCenter
waiter=/usr/libexec/skeuse_ccwait
fallback() {
    "$waiter" --unlocked || exit 1
    if launchctl list "$label" >/dev/null 2>&1; then exit 0; fi
    exec launchctl load "$job"
}
getpid() {
    launchctl list "$label" 2>/dev/null | sed -n 's/.*"PID" = \([0-9][0-9]*\);.*/\1/p'
}
# Never touch a job already owned by another launcher.
if launchctl list "$label" >/dev/null 2>&1; then exit 0; fi
"$waiter" || fallback
if launchctl list "$label" >/dev/null 2>&1; then exit 0; fi
echo "SpringBoard ready, loading CommCenter"
launchctl load "$job" || fallback
pid=$(getpid)
# Observe the initial startup window. No worker inside the modem job waits
# for unlock. A failed job must disappear before the fallback may wait.
i=0
while [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; do
    if [ "$i" -ge 60 ]; then echo "Startup survived, pid=$pid"; exit 0; fi
    sleep 1
    i=$((i+1))
done
echo "Initial launch exited, checking launchd"
current=$(getpid)
if [ -n "$current" ] && kill -0 "$current" 2>/dev/null; then exit 0; fi
launchctl unload "$job" 2>/dev/null
if launchctl list "$label" >/dev/null 2>&1; then echo "Unload failed"; exit 1; fi
echo "Job absent, reverting to first-unlock launcher"
fallback
