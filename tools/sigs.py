"""Match functions against Dolphin totaldb.dsy -> ../symbols.txt (addr size name)."""
import sys,struct,os
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from dol import Dol
d=Dol(sys.argv[1]); db=open(sys.argv[2],'rb').read()
n=struct.unpack('<I',db[:4])[0]; DB={}
for i in range(n):
    cs,sz=struct.unpack('<II',db[4+i*136:12+i*136]); nm=db[12+i*136:140+i*136].split(b'\0')[0].decode('latin1')
    DB.setdefault((cs,sz),[]).append(nm)
def h(w):
    op=w&0xFC000000;a=op>>26;o2=o3=0
    if a==4:
        o2=w&0x3F
        if o2 in(0,8,16,21,22): o3=w&0x7C0
    elif a in(7,8,10,11,12,13,14,15): o2=w&0x03FF0000
    elif a in(19,31,63): o2=w&0x7FF
    elif a==59:
        o2=w&0x3F
        if o2<16: o3=w&0x7C0
    elif 32<=a<56: o2=w&0x03FF0000
    return op|o2|o3
S=[int(l,16) for l in open(sys.argv[3])]; W={a:w for a,w in d.text_words()}
out=[];amb=0
for i,s in enumerate(S):
    e=S[i+1] if i+1<len(S) else s+0x4000
    sm=0;best=None
    for a in range(s,min(e,s+0x8000),4):
        if a not in W: break
        sm=((sm<<17)&0xFFFE0000)|((sm>>15)&0x1FFFF); sm^=h(W[a])
        k=(sm,a+4-s)
        if k in DB and W[a]==0x4E800020: best=(a+4-s,DB[k])
    if best:
        nm=best[1]
        if len(set(nm))>1: amb+=1
        out.append(f'{s:08X} {best[0]:X} {"|".join(sorted(set(nm)))}')
open(sys.argv[4],'w').write('\n'.join(out)+'\n')
print('db',n,'matched',len(out),'ambiguous',amb)
