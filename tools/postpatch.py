"""Hand patches applied to the generated code after emit.py. usage: postpatch.py gendir
Addresses are PAL (STKP08); for other regions they are translated through tools/region.py (region read from gen/game.h).
The rollback / det hooks (frame top, draw sections, scene apply) are PAL only for now: other regions build without them."""
import sys,os,re,glob
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import region
G=sys.argv[1]
RG=region.by_id(re.search(r'TVC_GAME_ID "(\w+)"',open(os.path.join(G,'game.h')).read()).group(1))
PAL=RG is None or RG['id']=='STKP08'
A=lambda a:'%08X'%region.addr(RG,int(a,16))
STUB=[A(a) for a in ['801C4DC0','801CF244','80242440','80242608']]           # hardware init / busy-wait loops not needed on PC
HLE={A(a):h for a,h in {'80242FC0':'hle_OSSaveContext','80243040':'hle_OSLoadContext'}.items()}
IDLE=A('8024A520')                                                             # OS idle loop (no runnable thread)
HDR='void f_%s(Ctx*RC_RESTRICT c){MEMBASE;g_lastfn=0x%su;\n'   # function header written by emit.py
def body_re(a):return re.compile(r'void f_%s\(Ctx\*RC_RESTRICT c\)\{MEMBASE;g_lastfn=0x%su;\n.*?\nrt_fallthrough\(c,0x[0-9A-F]+u\);return;\n\}'%(a,a),re.S)
done=set()
for fn in sorted(glob.glob(os.path.join(G,'rc_*.c'))):
    s=open(fn).read();o=s
    for a in STUB:s=body_re(a).sub('void f_%s(Ctx*c){}'%a,s)
    for a,h in HLE.items():s=body_re(a).sub('void %s(Ctx*c);\nvoid f_%s(Ctx*c){%s(c);}'%(h,a,h),s)
    k='if(c->cr[2]){POLL;goto L_%s;}'%IDLE
    idle_old='if(c->cr[2]){if(!g_irq)rt_idle();POLL;goto L_%s;}'%IDLE
    idle_new='if(c->cr[2]){if(!g_irq||g_det)rt_idle();POLL;goto L_%s;}'%IDLE   # det mode: always idle (jump to the next event), even with an interrupt check pending
    if k in s:done.add(IDLE);s='void rt_idle(void);extern volatile int g_det;\n'+s.replace(k,idle_new)
    elif idle_old in s:done.add(IDLE);s=s.replace(idle_old,idle_new).replace('void rt_idle(void);\n','void rt_idle(void);extern volatile int g_det;\n',1)
    elif idle_new in s:done.add(IDLE)
    # frame hook at the top of the scene runner's per-frame loop (f_80074524, PAL 80074EE0): det.c rt_frame_top
    if PAL and HDR%('80074524','80074524') in s and 'L_80074EE0:\nrt_frame_top(c);' not in s:
        s=s.replace('L_80074EE0:\n','L_80074EE0:\nrt_frame_top(c);\n',1).replace('#include "ppc.h"\n','#include "ppc.h"\nvoid rt_frame_top(Ctx*);\n',1)
        # draw sections (det.c rt_draw_begin/rt_draw_end): frozen virtual clock + rand seed restore in det mode, skipped when g_resim.
        # top Draw3D block 80074F40..80074F5C, bottom Draw3D block 80075180..8007519C, fade/Draw2D/present-submit 800751A0..800751CC
        for lab,new in (('L_80074F40:\n','L_80074F40:\nif(rt_draw_begin())goto L_80074F60;\n'),
                        ('L_80074F60:\n','L_80074F60:\nrt_draw_end();\n'),
                        ('L_80075180:\n','L_80075180:\nif(rt_draw_begin())goto L_800751A0;\n'),
                        ('L_800751A0:\n','L_800751A0:\nif(rt_draw_begin())goto L_800751D0;\n'),
                        ('L_800751D0:\n','L_800751D0:\nrt_draw_end();\n')):
            # NOT skippable (tested): 800B5464 (802Dxxxx physics step) and 800BAA04 in the update phase issue no GX but
            # skipping them in resim leaves lasting state differences.
            assert s.count(lab)==1,lab
            s=s.replace(lab,new,1)
        s=s.replace('#include "ppc.h"\n','#include "ppc.h"\nint rt_draw_begin(void);void rt_draw_end(void);\n',1)
    # scene transition hook (quickvs.c rt_scene_apply): entry of tvc_SceneApply (PAL 8006C9C0), which copies the
    # requested scene (803EFF58/803EFF5C) into the current mode/submode. Lets TVC_QUICKVS / TVC_SKIPINTRO redirect it.
    k=HDR%('8006C9C0','8006C9C0')
    if PAL and k in s and 'rt_scene_apply(c);' not in s:
        s=s.replace(k,'void rt_scene_apply(Ctx*);\n'+k+'rt_scene_apply(c);\n',1)
    if PAL and os.environ.get('TVC_FRAMEPROF_BUILD'):  # RE aid: wrap direct calls in the scene runner's per-frame loop (80074EE0..800751E0)
        def wrap(m):
            lr,f=m.group(1),m.group(2)
            if not 0x80074EE0<=int(lr,16)-4<0x800751E0:return m.group(0)
            return 'c->lr=0x%su;rt_prof_call(c,0x%08Xu,0x%su,f_%s);'%(lr,int(lr,16)-4,f,f)
        def body(m):return re.sub(r'c->lr=0x([0-9A-F]+)u;f_([0-9A-F]+)\(c\);',wrap,m.group(0))
        s2=body_re('80074524').sub(body,s)
        if s2!=s:s=s2.replace('#include "ppc.h"\n','#include "ppc.h"\nvoid rt_prof_call(Ctx*,uint32_t,uint32_t,Fn);\n',1)
    done|={a for a in STUB+list(HLE) if re.search(r'void f_%s\(Ctx\*c\)\{(?!g_lastfn)'%a,s)}   # patched here or already HLE'd by hle.txt
    if s!=o:open(fn,'w').write(s);print('patched',os.path.basename(fn))
miss=sorted((set(STUB)|set(HLE)|{IDLE})-done)
if miss:print('postpatch: patch site not found:',' '.join(miss));sys.exit(1)
if not PAL:print('postpatch: %s build without the rollback/det hooks (PAL only for now)'%RG['id'])
