"""Hand patches applied to the generated code after emit.py. usage: postpatch.py gendir
Addresses are PAL (STKP08); for other regions they are translated through tools/region.py (region read from gen/game.h)."""
import sys,os,re,glob
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import region
G=sys.argv[1]
RG=region.by_id(re.search(r'TVC_GAME_ID "(\w+)"',open(os.path.join(G,'game.h')).read()).group(1))
A=lambda a:'%08X'%region.addr(RG,int(a,16))
STUB=[A(a) for a in ['801C4DC0','801CF244','80242440','80242608']]           # hardware init / busy-wait loops not needed on PC
HLE={A(a):h for a,h in {'80242FC0':'hle_OSSaveContext','80243040':'hle_OSLoadContext'}.items()}
IDLE=A('8024A520')                                                             # OS idle loop (no runnable thread)
def body_re(a):return re.compile(r'void f_%s\(Ctx\*RC_RESTRICT c\)\{MEMBASE;g_lastfn=0x%su;\n.*?\nrt_fallthrough\(c,0x[0-9A-F]+u\);return;\n\}'%(a,a),re.S)
done=set()
for fn in sorted(glob.glob(os.path.join(G,'rc_*.c'))):
    s=open(fn).read();o=s
    for a in STUB:s=body_re(a).sub('void f_%s(Ctx*c){}'%a,s)
    for a,h in HLE.items():s=body_re(a).sub('void %s(Ctx*c);\nvoid f_%s(Ctx*c){%s(c);}'%(h,a,h),s)
    k='if(c->cr[2]){POLL;goto L_%s;}'%IDLE
    if k in s:done.add(IDLE);s='void rt_idle(void);\n'+s.replace(k,'if(c->cr[2]){if(!g_irq)rt_idle();POLL;goto L_%s;}'%IDLE)
    done|={a for a in STUB+list(HLE) if re.search(r'void f_%s\(Ctx\*c\)\{(?!g_lastfn)'%a,s)}   # patched here or already HLE'd by hle.txt
    if s!=o:open(fn,'w').write(s);print('patched',os.path.basename(fn))
miss=sorted((set(STUB)|set(HLE)|{IDLE})-done)
if miss:print('postpatch: patch site not found:',' '.join(miss));sys.exit(1)
