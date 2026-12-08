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

# tdis.sh <file> <fileoff_hex> <len_hex> <vma_hex> : Thumb-2 disassembly of a raw slice (dyld cache / Mach-O)
f=$1; o=$((16#${2#0x})); n=$((16#${3#0x})); v=$4; t=$(mktemp -d)
dd if="$f" of=$t/b bs=1 skip=$o count=$n 2>/dev/null
L=/opt/homebrew/opt/llvm/bin
$L/llvm-objcopy -I binary -O elf32-littlearm --rename-section .data=.text,code $t/b $t/e.o
$L/llvm-objdump -d --triple=thumbv7s-apple-ios --adjust-vma=$v $t/e.o | tail -n +7 | sed -E "s/<_binary[^>]*>//" | python3 -c "import sys,re
v=int(\"$v\",16)
for l in sys.stdin:
  m=re.match(r\"\\s*([0-9a-f]+):(.*)\",l)
  if m: print(\"%x:%s\"%(int(m.group(1),16)+v,re.sub(r\"(\\tb[a-z.]*\\s+|\\tcbn?z\\s+r\\d+, )0x([0-9a-f]+)\",lambda q:q.group(1)+\"0x%x\"%((int(q.group(2),16)+v)&0xffffffff),m.group(2))))"
rm -rf $t
