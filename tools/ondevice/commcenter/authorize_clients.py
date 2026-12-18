#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# Co-authored (this file): Pavel Bibichenko
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
"""Preserve stock iOS 6 client entitlements and add required CommCenter grants."""
import os
import plistlib
import subprocess
import sys
import tempfile
from pathlib import Path

CLIENTS = {
    "System/Library/CoreServices/SpringBoard.app/SpringBoard": ("spi",),
    "Applications/Preferences.app/Preferences": ("spi",),
    "Applications/MobileSMS.app/MobileSMS": ("spi",),
    "System/Library/PrivateFrameworks/IMCore.framework/imagent.app/imagent": (
        "spi",
        "notify-all",
    ),
    "System/Library/PrivateFrameworks/ApplePushService.framework/apsd": ("spi",),
    "System/Library/PrivateFrameworks/AssistantServices.framework/assistantd": ("spi",),
    "usr/libexec/locationd": ("spi",),
    "usr/libexec/UserEventAgent": ("spi",),
    "usr/libexec/networkd": ("spi",),
    "Applications/MobilePhone.app/MobilePhone": ("spi",),
    "Applications/MobileMail.app/MobileMail": ("spi",),
}
FINE_GRAINED = "com.apple.CommCenter.fine-grained"


def read_entitlements(path, ldid):
    result = subprocess.run(
        [ldid, "-e", str(path)], check=True, stdout=subprocess.PIPE
    )
    entitlements = plistlib.loads(result.stdout)
    if not isinstance(entitlements, dict):
        raise ValueError(f"Invalid entitlements in {path}")
    return entitlements


def authorize(path, ldid, required_grants=("spi",)):
    original = read_entitlements(path, ldid)
    grants = original.get(FINE_GRAINED, [])
    if not isinstance(grants, list) or any(not isinstance(x, str) for x in grants):
        raise ValueError(f"Unexpected {FINE_GRAINED} value in {path}")
    missing = [grant for grant in required_grants if grant not in grants]
    if not missing:
        return False

    updated = dict(original)
    updated[FINE_GRAINED] = grants + missing
    with tempfile.NamedTemporaryFile(suffix=".plist") as entitlements:
        plistlib.dump(updated, entitlements)
        entitlements.flush()
        subprocess.run([ldid, f"-S{entitlements.name}", str(path)], check=True)

    if read_entitlements(path, ldid) != updated:
        raise RuntimeError(f"Could not verify entitlements in {path}")
    return True


def main():
    if len(sys.argv) != 2:
        raise SystemExit(f"Usage: {sys.argv[0]} <rootfs_dir>")
    root = Path(sys.argv[1])
    ldid = os.environ.get("LDID", "ldid")
    for relative, grants in CLIENTS.items():
        changed = authorize(root / relative, ldid, grants)
        print(f"  {'authorized' if changed else 'already authorized'}: {relative}")


if __name__ == "__main__":
    main()
