#!/bin/bash
# septicket.sh <SNON> <out.img4>: Apple-signed 10.3.3 SEP image for this phone, tied to the SEP boot-ROM nonce of the current boot
set -euo pipefail; cd ~/skeuse5s; . ./env.sh; N=$1; [[ $N =~ ^[0-9a-fA-F]{40}$ ]] || { echo "bad nonce"; exit 1; }
D=$(mktemp -d ~/skeuse5s/restore/septk.XXXX)
( cd $D; timeout 50 env -u LD_LIBRARY_PATH ~/Legacy-iOS-Kit/bin/linux/x86_64/tsschecker -d iPhone6,1 -B n51ap -i 10.3.3 -o -b -s -e $(cat ~/skeuse5s/ecid.txt) -m ~/skeuse5s/restore/BuildManifest.plist -g 0x1111111111111111 --sepnonce $N 2>&1 | tail -4 )
venv/bin/python mksep2.py "$(ls $D/*.shsh* | head -1)" $N $2 2>&1 | grep -v Warn
