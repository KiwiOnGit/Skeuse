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

# kxref.py raw target_va... : ADRP+ADD/LDR xrefs in __TEXT_EXEC and __PLK_TEXT_EXEC
import struct,sys
k=open(sys.argv[1],'rb').read(); tg=set(int(x,16) for x in sys.argv[2:])
for base,fo,sz in [(0xfffffff007080000,0x7c000,0x47c000),(0xfffffff0063e4000,0x900000,0xa70000)]:
  w=struct.unpack_from('<%dI'%(sz//4),k,fo)
  for i in range(len(w)-1):
    x=w[i]
    if x&0x9f000000!=0x90000000: continue
    rd=x&31; imm=((x>>29)&3)|(((x>>5)&0x7ffff)<<2)
    if imm&(1<<20): imm-=1<<21
    pc=base+i*4; page=(pc&~0xfff)+(imm<<12)
    for j in range(1,4):
      y=w[i+j]
      if y&0xffc00000==0x91000000 and (y>>5)&31==rd:
        a=page+((y>>10)&0xfff)
        if a in tg: print(hex(pc),'->',hex(a))
        break
