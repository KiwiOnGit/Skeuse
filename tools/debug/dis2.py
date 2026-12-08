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

# dis2.py file va_start va_end  -> exact-address arm64 disassembly (kernel TEXT_EXEC mapping)
import sys,subprocess,re
f,a,b=sys.argv[1],int(sys.argv[2],16),int(sys.argv[3],16)
base=0xfffffff007004000
if 0xfffffff0063e4000<=a<0xfffffff006e54000: base=0xfffffff0063e4000-0x900000  # __PLK_TEXT_EXEC
d=open(f,'rb').read()[a-base:b-base]
lines=['0x%02x 0x%02x 0x%02x 0x%02x'%tuple(d[i:i+4]) for i in range(0,len(d)-3,4)]
p=subprocess.run(['/opt/homebrew/opt/llvm/bin/llvm-mc','--disassemble','-triple=arm64'],input='\n'.join(lines)+'\n',capture_output=True,text=True)
bad=set(int(m)-1 for m in re.findall(r'<stdin>:(\d+):\d+: warning: invalid',p.stderr))
out=[l for l in p.stdout.splitlines() if l.strip() and not l.strip().startswith('.text')]
j=0
for i in range(len(lines)):
    if i in bad: ins='<invalid> '+lines[i]
    else: ins=out[j].strip(); j+=1
    print('%x  %s'%(a+i*4,ins))
