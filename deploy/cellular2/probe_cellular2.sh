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

# probe_cellular2.sh — On-device probe for Project SkeuSE cellular2 (iPhone SE N69AP).
# Uses ONLY full binary paths; zero grep/sed/awk calls.
# Status: Built, not verified on device.

/bin/echo "================================================================"
/bin/echo " SkeuSE cellular2 On-Device Probe (HSIC / Baseband / PDP / CT)"
/bin/echo "================================================================"

/bin/echo "[1/5] Baseline IORegistry + BSD interface inspection (cellular2_probe)"
if [ -x /usr/libexec/cellular2_probe ]; then
    /usr/libexec/cellular2_probe
else
    /bin/echo "  MISSING: /usr/libexec/cellular2_probe"
fi

/bin/echo "[2/5] Verify off-switch safety on cellular_bbd2"
if [ -x /usr/libexec/cellular_bbd2 ]; then
    /usr/bin/touch /private/var/tmp/skeuse_no_bbd
    /usr/libexec/cellular_bbd2 --probe
    /bin/echo "  off-switch probe rc=$?"
    /bin/rm -f /private/var/tmp/skeuse_no_bbd
else
    /bin/echo "  MISSING: /usr/libexec/cellular_bbd2"
fi

/bin/echo "[3/5] Live baseband power-on & HSIC/QMI probe (cellular_bbd2 --probe)"
if [ -x /usr/libexec/cellular_bbd2 ]; then
    /usr/libexec/cellular_bbd2 --probe
    /bin/echo "  live probe rc=$?"
fi

/bin/echo "[4/5] Post-probe IORegistry + bbd socket check (cellular2_probe --bbd)"
if [ -x /usr/libexec/cellular2_probe ]; then
    /usr/libexec/cellular2_probe --bbd
fi

/bin/echo "[5/5] CoreTelephony shim honest-state & status checks (cellular2_ccbridge)"
if [ -x /usr/libexec/cellular2_ccbridge ]; then
    /bin/echo "  --status (live or honest Modem Absent):"
    /usr/libexec/cellular2_ccbridge --status
    /bin/echo "  --honest-state=nosim:"
    /usr/libexec/cellular2_ccbridge --honest-state=nosim --status
    /bin/echo "  --honest-state=searching:"
    /usr/libexec/cellular2_ccbridge --honest-state=searching --status
    /bin/echo "  --honest-state=airplane:"
    /usr/libexec/cellular2_ccbridge --honest-state=airplane --status
else
    /bin/echo "  MISSING: /usr/libexec/cellular2_ccbridge"
fi

/bin/echo "=== BSD ifconfig -a ==="
if [ -x /sbin/ifconfig ]; then
    /sbin/ifconfig -a
fi

/bin/echo "=== Done ==="
