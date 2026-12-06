"""Checks that main.dol is a supported build (Tatsunoko vs. Capcom: Ultimate All-Stars, PAL STKP08, NTSC-U STKE08 or NTSC-J STKJ08)."""
import sys,os,hashlib
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from region import REGIONS
h=hashlib.sha1(open(sys.argv[1],'rb').read()).hexdigest()
if h in REGIONS:print('main.dol OK: %s (%s)'%(REGIONS[h]['id'],REGIONS[h]['name']));sys.exit(0)
print('main.dol no soportado (sha1 %s). Solo funcionan las versiones PAL STKP08, NTSC-U STKE08 y NTSC-J STKJ08.'%h);sys.exit(1)
