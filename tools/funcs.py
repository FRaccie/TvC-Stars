"""Function discovery: entry + bl targets + code pointers in data; ends via next start."""
import sys,struct; sys.path.insert(0,sys.argv[2])
from dol import Dol
d=Dol(sys.argv[1]); S={d.entry}
for a,w in d.text_words():
    if w>>26==18 and w&1:  # bl
        t=((w&0x3fffffc)^0x2000000)-0x2000000; t=(t if w&2 else a+t)&0xffffffff
        if d.is_code(t): S.add(t)
for s in d.sections:
    if not s.is_text:
        for i in range(0,s.size-3,4):
            v=struct.unpack('>I',d.data[s.off+i:s.off+i+4])[0]
            if v&3==0 and d.is_code(v): S.add(v)
S=sorted(S); print('functions:',len(S))
open(sys.argv[3],'w').write('\n'.join('%08X'%x for x in S))
