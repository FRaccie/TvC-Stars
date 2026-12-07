"""Maps PAL (reference) guest addresses to another region's main.dol.

usage: regionmap.py pal_main.dol pal_funcs.txt other_main.dol other_funcs.txt [ADDR ...]
       regionmap.py -s pal_symbols.txt out_symbols.txt pal_main.dol pal_funcs.txt other_main.dol other_funcs.txt

Both function lists come from emit.py (same discovery algorithm). TvC's regional builds have the same function count
and order, so functions are paired by index and each pair is checked with a relocation-insensitive signature
(branch displacements and 16-bit immediates masked). Code addresses map through their containing function; data
addresses map through the lis/addi (or lis/load-store) pairs that reference them in paired functions.
Without ADDR arguments prints the pairing statistics and the functions that differ between regions."""
import sys,os,bisect,collections
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from dol import Dol

def sig(w):
    op=w>>26
    if op==18: return w&0xFC000003                  # b/bl: displacement
    if op==16: return w&0xFFFF0003                  # bc: displacement
    if op in(14,15,24,25) or 32<=op<=57: return w&0xFFFF0000  # addi/addis/ori/oris, loads/stores: immediate
    return w

class Image:
    def __init__(s,dol,funcs):
        s.d=Dol(dol);s.W=dict(s.d.text_words());s.F=[int(x,16) for x in open(funcs).read().split()]
    def end(s,i):
        a=s.F[i];sec=s.d.section_at(a);e=sec.addr+sec.size
        return min(e,s.F[i+1]) if i+1<len(s.F) and s.F[i+1]<e else e
    def body(s,i): return [s.W[a] for a in range(s.F[i],s.end(i),4)]
    def index(s,a):
        i=bisect.bisect_right(s.F,a)-1
        return i if i>=0 and a<s.end(i) else None

class Map:
    def __init__(s,pal,other):
        s.p,s.o=pal,other;s.same=set();s.diff=[]
        if len(pal.F)!=len(other.F): raise SystemExit('function counts differ (%d vs %d): index pairing impossible'%(len(pal.F),len(other.F)))
        for i in range(len(pal.F)):
            a,b=pal.body(i),other.body(i)
            if len(a)==len(b) and all(sig(x)==sig(y) for x,y in zip(a,b)): s.same.add(i)
            else: s.diff.append(i)
    def code(s,a):
        i=s.p.index(a)
        if i is None: return None,'not in a PAL function'
        if i not in s.same: return None,'function %08X differs between regions'%s.p.F[i]
        b=s.o.F[i]+(a-s.p.F[i])
        return b,'code (function %08X -> %08X +%X)'%(s.p.F[i],s.o.F[i],a-s.p.F[i])
    def data(s,a):
        """collect (hi,lo) references to a in paired functions, return the values the other image computes there"""
        votes=collections.Counter()
        for img,role in ((s.p,0),):
            hi={}
            for x in sorted(img.W):
                w=img.W[x];op=w>>26;rd=(w>>21)&31;ra=(w>>16)&31
                if op==15 and ra==0: hi[rd]=(x,(w&0xffff)<<16);continue
                if (op==14 or 32<=op<=55) and ra in hi and x-hi[ra][0]<256:
                    lo=w&0xffff;lo=lo-0x10000 if lo&0x8000 else lo
                    if (hi[ra][1]+lo)&0xffffffff==a:
                        hx=hi[ra][0];i=img.index(x)
                        if i in s.same and img.index(hx)==i:
                            d=s.o.F[i]-s.p.F[i];wh=s.o.W[hx+d];wl=s.o.W[x+d];l2=wl&0xffff;l2=l2-0x10000 if l2&0x8000 else l2
                            votes[(((wh&0xffff)<<16)+l2)&0xffffffff]+=1
                if op==18 or (op==19 and ((w>>1)&0x3ff) in(16,528)): hi={}
        if not votes: return None,'no lis/lo references found'
        v,n=votes.most_common(1)[0]
        return v,'data (%d of %d references agree)'%(n,sum(votes.values()))

def symbols(m,src,dst):
    """translate a PAL symbols.txt (addr size name) to the other region; functions that differ are dropped"""
    out=[];drop=0
    for l in open(src):
        p=l.rstrip('\n').split(' ',2)
        b,_=m.code(int(p[0],16))
        if b is None or m.p.index(int(p[0],16)) is None or m.p.F[m.p.index(int(p[0],16))]!=int(p[0],16): drop+=1;continue
        out.append('%08X %s %s'%(b,p[1],p[2]))
    open(dst,'w').write('\n'.join(out)+'\n');print('symbols: %d translated, %d dropped'%(len(out),drop))

if __name__=='__main__':
    args=sys.argv[1:];sym=None
    if args[:1]==['-s']: sym=args[1:3];args=args[3:]
    sys.argv=[sys.argv[0]]+args
    p=Image(sys.argv[1],sys.argv[2]);o=Image(sys.argv[3],sys.argv[4]);m=Map(p,o)
    if sym: symbols(m,*sym)
    elif len(sys.argv)<=5:
        print('functions %d, identical by signature %d, different %d'%(len(p.F),len(m.same),len(m.diff)))
        for i in m.diff: print('  #%d %08X(%X) -> %08X(%X)'%(i,p.F[i],p.end(i)-p.F[i],o.F[i],o.end(i)-o.F[i]))
    for x in sys.argv[5:]:
        a=int(x,16)
        b,why=m.code(a) if p.d.is_code(a) else m.data(a)
        print('%08X -> %s  %s'%(a,'%08X'%b if b is not None else '????????',why))
