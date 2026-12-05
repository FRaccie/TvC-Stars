import sys,collections; sys.path.insert(0,sys.argv[2])
from dol import Dol; from ppcdec import mnem
d=Dol(sys.argv[1]); c=collections.Counter(mnem(w) for a,w in d.text_words())
unk=[k for k in c if k.startswith('?')]
print(len(c),'mnemonics; unknown:',{k:c[k] for k in unk})
print(' '.join(f'{k}:{v}' for k,v in c.most_common()))
