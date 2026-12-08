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

# dis64.sh file fileoff_hex len_hex
f=$1; off=$(($2)); len=$(($3)); base=$((0xfffffff007004000))
python3 -I - "$f" $off $len <<'P' | /opt/homebrew/opt/llvm/bin/llvm-mc --disassemble -triple=arm64 2>/dev/null | grep -v "^\s*\.text" | awk -v o=$off -v b=$base 'BEGIN{i=0}{printf "%x  %s\n", b+o+i*4, $0; i++}'
import sys
f,o,l=sys.argv[1],int(sys.argv[2]),int(sys.argv[3])
d=open(f,'rb').read()[o:o+l]
print(' '.join('0x%02x'%c for c in d))
P
