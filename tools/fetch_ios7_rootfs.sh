#!/bin/bash
# Skeuse - GPL-2.0-or-later. iPhone5,1 7.1.2 (11D257): IPSW -> decrypted rootfs dmg -> extracted tree (no root).
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"; W="$REPO/work/ios7"; PY="$REPO/tools/venv/bin/python"
IPSW="$REPO/ipsw/iPhone5,1_7.1.2_11D257_Restore.ipsw"
URL="https://secure-appldnld.apple.com/iOS7.1/031-4773.20140627.undN4/iPhone5,1_7.1.2_11D257_Restore.ipsw"
KEY=8c30eed8dd8eadf2176503e7572dfb2e224cde1a23a592fc2494809c31a06c8b2e072738   # RootFS 058-4435-009 (theiphonewiki Sochi 11D257 iPhone5,1)
[ -f "$IPSW" ] || curl -L -f -o "$IPSW" "$URL"
mkdir -p "$W/ipsw" "$W/rootfs"
unzip -o -q "$IPSW" -d "$W/ipsw"
$PY "$REPO/tools/vfdecrypt.py" "$W/ipsw/058-4435-009.dmg" "$W/rootfs_decrypted.dmg" "$KEY"
$PY "$REPO/tools/hfsx.py" extract "$W/rootfs_decrypted.dmg" "$W/rootfs" "$W/owners.json"
