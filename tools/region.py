"""Supported main.dol builds (PAL STKP08, NTSC-U STKE08, NTSC-J STKJ08). The PAL build is the reference: hand patches (postpatch.py) and raw addresses in hle.txt are
written with PAL addresses and translated for other regions through 'addr' (made with tools/regionmap.py)."""
import hashlib,os
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REGIONS={
 '7c357dc0213a4240cb40a08461085dd8752a35d0':dict(id='STKP08',name='PAL',dir='',addr=None),
 '8a24ef8a04786d650100b6ce811e040012a47715':dict(id='STKE08',name='NTSC-U',dir='regions/STKE08',addr={
  0x801C4DC0:0x801C4D84,0x801CF244:0x801CF208,0x80242440:0x80242404,0x80242608:0x802425CC,   # STUB (postpatch.py), BTEInitWait
  0x80242FC0:0x80242F84,0x80243040:0x80243004,                                                # OSSaveContext, OSLoadContext
  0x8024A520:0x8024A4E4,                                                                      # OS idle loop label
 }),
 '3b90922f32443fe4a6eb45847a596e103c1de9e2':dict(id='STKJ08',name='NTSC-J',dir='regions/STKJ08',addr={
  0x801C4DC0:0x801C4D2C,0x801CF244:0x801CF1B0,0x80242440:0x802423AC,0x80242608:0x80242574,   # STUB (postpatch.py), BTEInitWait
  0x80242FC0:0x80242F2C,0x80243040:0x80242FAC,                                                # OSSaveContext, OSLoadContext
  0x8024A520:0x8024A48C,                                                                      # OS idle loop label
 }),
}
def by_dol(path): return REGIONS.get(hashlib.sha1(open(path,'rb').read()).hexdigest())
def by_id(gid):
    for r in REGIONS.values():
        if r['id']==gid: return r
def path(r,name,base=ROOT): return os.path.join(base,r['dir'],name) if r and r['dir'] else os.path.join(base,name)
def addr(r,a):
    """PAL address -> region address"""
    if r is None or r['addr'] is None: return a
    if a not in r['addr']: raise SystemExit('region %s: no address for PAL %08X (add it with tools/regionmap.py)'%(r['id'],a))
    return r['addr'][a]
