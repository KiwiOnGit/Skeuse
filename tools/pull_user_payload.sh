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

# Re-snapshot the packages installed on the live phone (via Cydia/Veteris) into deploy/user_payload/ so the next
# image keeps them. Needs the SSH master from tools/boot_skeuse_se.sh (socket /tmp/skeuse_phone.sock).
# Edit PK to add packages. build_jb_bootstrap.py merges the result into root.tar / data.tar.
set -e
cd "$(dirname "$0")/.."
SSH="ssh -o ControlPath=/tmp/skeuse_phone.sock -p 2222 root@localhost"
SCP="scp -q -o ControlPath=/tmp/skeuse_phone.sock -P2222"
PK="ai.akemi.appsyncunified com.aaronash.barrel com.victorlobe.veteris com.victorlobe.veterishelper eu.heinelt.ifile preferenceloader gsc.nike-ipod"
$SSH "cd /; : > /private/var/tmp/up.list; for p in $PK; do grep -v '^/\.\$' /var/lib/dpkg/info/\$p.list >> /private/var/tmp/up.list; ls /var/lib/dpkg/info/\$p.* | sed 's#^/##' >> /private/var/tmp/up.list; done; echo Applications/TrustMe.app >> /private/var/tmp/up.list; sed -i 's#^/##' /private/var/tmp/up.list; sort -u /private/var/tmp/up.list > /private/var/tmp/up.sorted; tar --no-recursion --ignore-failed-read -cf /private/var/tmp/userpayload.tar -T /private/var/tmp/up.sorted"
mkdir -p deploy/user_payload
$SCP root@localhost:/private/var/tmp/userpayload.tar deploy/user_payload/userpayload.tar
$SCP root@localhost:/private/var/tmp/up.sorted deploy/user_payload/files.list
$SSH 'cat /var/lib/dpkg/status' > /tmp/dpkg_status.txt
python3 - "$PK" <<'PY'
import sys
want = sys.argv[1].split(); out = []
for st in open('/tmp/dpkg_status.txt').read().split('\n\n'):
    p = [l[9:] for l in st.split('\n') if l.startswith('Package: ')]
    if p and p[0] in want: out.append(st.strip())
open('deploy/user_payload/dpkg_status_fragment', 'w').write('\n\n'.join(out) + '\n')
print(len(out), 'status stanzas')
PY
