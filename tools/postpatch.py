"""Hand patches applied to the generated code after emit.py. usage: postpatch.py gendir"""
import sys,os,re,glob
G=sys.argv[1]
STUB=['801C4DC0','801CF244','80242440','80242608']           # hardware init / busy-wait loops not needed on PC
HLE={'80242FC0':'hle_OSSaveContext','80243040':'hle_OSLoadContext'}
def body_re(a):return re.compile(r'void f_%s\(Ctx\*RC_RESTRICT c\)\{MEMBASE;g_lastfn=0x%su;\n.*?\nrt_fallthrough\(c,0x[0-9A-F]+u\);return;\n\}'%(a,a),re.S)
for fn in sorted(glob.glob(os.path.join(G,'rc_*.c'))):
    s=open(fn).read();o=s
    for a in STUB:s=body_re(a).sub('void f_%s(Ctx*c){}'%a,s)
    for a,h in HLE.items():s=body_re(a).sub('void %s(Ctx*c);\nvoid f_%s(Ctx*c){%s(c);}'%(h,a,h),s)
    k='if(c->cr[2]){POLL;goto L_8024A520;}'
    if k in s:s='void rt_idle(void);\n'+s.replace(k,'if(c->cr[2]){if(!g_irq)rt_idle();POLL;goto L_8024A520;}')
    if s!=o:open(fn,'w').write(s);print('patched',os.path.basename(fn))
