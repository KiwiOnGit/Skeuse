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
c=open(sys.argv[1],'rb').read(); addrs=[int(x,16) for x in sys.argv[2:]]
mo,mc,io,ic=struct.unpack_from('<IIII',c,16)
maps=[struct.unpack_from('<QQQII',c,mo+i*32) for i in range(mc)]
def a2o(a):
    for addr,size,fo,mp,ip in maps:
        if addr<=a<addr+size: return a-addr+fo
for i in range(ic):
    addr,mt,ino,po,pad=struct.unpack_from('<QQQII',c,io+i*32)
    p=c[po:c.index(b'\0',po)].decode()
    o=a2o(addr)
    if o is None: continue
    ncmds=struct.unpack_from('<I',c,o+16)[0]; off=o+28
    for _ in range(ncmds):
        cmd,cs=struct.unpack_from('<II',c,off)
        if cmd==1:
            name=c[off+8:off+24].rstrip(b'\0'); vm,vs=struct.unpack_from('<II',c,off+24)
            if name==b'__TEXT':
                for a in addrs:
                    if vm<=a<vm+vs: print(hex(a),p,hex(a-vm))
        off+=cs
