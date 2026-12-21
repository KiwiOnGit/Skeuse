#!/usr/bin/env python3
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

"""iPhone 6s Plus (N66AP / N66mAP, iPhone8,2) hardware step for a staged Skeuse rootfs.

Same steps and options as tools/port_rootfs_6s.py, which holds the shared code; this selects the 6s Plus
profile (N66 capabilities, mtprops, board name and Bluetooth ids, 360x640pt panel):

  tools/port_rootfs_6splus.py --stage DIR --ios10 DIR [--owners owners.json] [--dry-run]

--ios10 is the 6s Plus's own iOS 10.2.1 system (058-66993-028.dmg of iPhone_5.5_10.2.1_14D27_Restore.ipsw).
Booted on N66AP: see docs/kernel_6s.md.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from port_rootfs_6s import main  # noqa: E402

if __name__ == "__main__":
    main("6splus")
