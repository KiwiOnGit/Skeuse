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

import struct,sys
c=open(sys.argv[1],'rb').read(); want=sys.argv[2]; pat=sys.argv[3]
mo,mc,io,ic=struct.unpack_from('<IIII',c,16)
maps=[struct.unpack_from('<QQQII',c,mo+i*32) for i in range(mc)]
def a2o(a):
    for addr,size,fo,mp,ip in maps:
        if addr<=a<addr+size: return a-addr+fo
for i in range(ic):
    addr,mt,ino,po,pad=struct.unpack_from('<QQQII',c,io+i*32)
    p=c[po:c.index(b'\0',po)].decode()
    if p==want: break
o=a2o(addr); ncmds=struct.unpack_from('<I',c,o+16)[0]; off=o+28
for _ in range(ncmds):
    cmd,cs=struct.unpack_from('<II',c,off)
    if cmd==2:
        symoff,nsyms,stroff,strsize=struct.unpack_from('<IIII',c,off+8)
        for k in range(nsyms):
            sx,ty,se,de,va=struct.unpack_from('<IBBhI',c,symoff+k*12)
            n=c[stroff+sx:c.index(b'\0',stroff+sx)].decode()
            if pat in n and (ty&0xe)==0xe: print(hex(va),hex(a2o(va&~1)),n, 'thumb' if de&8 else '')
    off+=cs
