"""Checks that main.dol is the supported build (Tatsunoko vs. Capcom: Ultimate All-Stars, PAL STKP08)."""
import sys,hashlib
OK={'7c357dc0213a4240cb40a08461085dd8752a35d0':'STKP08 (PAL)'}
h=hashlib.sha1(open(sys.argv[1],'rb').read()).hexdigest()
if h in OK:print('main.dol OK:',OK[h]);sys.exit(0)
print('main.dol no soportado (sha1 %s). Solo funciona la version PAL STKP08.'%h);sys.exit(1)
