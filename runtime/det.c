/* Deterministic mode (TVC_DET=1). See det.h.
   Virtual time: guest-visible time (mftb, decrementer) comes from g_vt (os.c), a counter that only moves on the CPU thread:
   +VT_K ticks per POLL (back-edge, inline in the POLL macro, ppc.h), +1 per mftb (TBL) read, and a jump to the next event
   when the OS idles. Events (VI retrace at 60 Hz, 1 ms AI/DSP tick, decrementer) are due when g_vt reaches g_vt_evt; POLL
   then calls rt_poll, which runs them here (det_poll) on the CPU thread, so interrupts are raised and delivered at the same
   guest instruction on every run. The GX FIFO is parsed on the CPU thread (gx.c split GX; TVC_DETSYNCGX=1 or TVC_SYNCGX=1:
   also render there), so PE finish/token interrupts are raised at the FIFO write that causes them. */
#include "ppc.h"
#include "det.h"
#include "quickvs.h"
#include "hrtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
int g_resim;   /* rollback resimulation frame: skip draw/present, no pacing, no host audio (see rt_draw_begin) */
int g_det_script_direct=1;                /* 0: TVC_DETINPUT is the netplay local input, not applied to the pads directly */
static int fast,nolive,hashon;
static DWORD cpu_tid;static void parse_script(int p,const char*s);
#define VI_TICKS (60750000ull/60)
#define MS_TICKS 60750ull
static uint64_t next_vi=2*VI_TICKS,next_ms=VI_TICKS+MS_TICKS;
extern volatile int g_irq;extern volatile uint64_t g_vi_tb;extern volatile uint32_t g_vi_cnt;
uint64_t rt_tb(void);void hw_vi_tick(void);void hw_tick_ms_det(void);int os_dec_next(uint64_t*);
int np_wanted(void);
/* draw sections freeze the clock (see rt_draw_begin below): POLLs inside keep adding to g_vt, but g_vt_evt is pushed out of
   reach and g_vt is put back to vt_frz when the section ends; guest-visible time inside is vt_frz */
static int frozen;static uint64_t vt_frz;static uint32_t idle_frozen;
void det_init(void){const char*e=getenv("TVC_DET");g_det=(e&&*e&&*e!='0')||np_wanted();if(!g_det)return;
 cpu_tid=GetCurrentThreadId();fast=getenv("TVC_DETFAST")!=0;nolive=getenv("TVC_DETNOLIVE")!=0||getenv("TVC_NOPADS")!=0;   /* TVC_NOPADS: upstream name */
 hashon=getenv("TVC_DETHASH")!=0;g_vt=VI_TICKS;
 {const char*s=getenv("TVC_DETINPUT");if(s)parse_script(0,s);s=getenv("TVC_DETINPUT2");if(s)parse_script(1,s);}
 fprintf(stderr,"[det] deterministic mode: vt/poll=%d fast=%d nolive=%d hash=%d\n",VT_K,fast,nolive,hashon);}
int det_nolive(void){return nolive;}
uint64_t det_now(void){return frozen?vt_frz:g_vt;}
static inline uint64_t next_event(void){return next_ms<next_vi?next_ms:next_vi;}
void det_resched(void){uint64_t e=next_event(),d;if(os_dec_next(&d)&&d<e)e=d;g_vt_evt=frozen?~0ull:e;}
uint64_t det_mftb(void){if(frozen)return vt_frz;if(GetCurrentThreadId()==cpu_tid)g_vt++;return g_vt;}
static double pbase;static int pinit;static uint32_t pn;
void det_pace_reset(void){pinit=0;}
void det_pace_slow(double ms){if(pinit)pbase+=ms;}   /* netplay time sync: push every later frame target back by ms */    /* rebase the 60 Hz pacer (after a netplay wait/stall: do not sprint to catch up) */
/* ---- frame-time stats (TVC_FTSTAT=1 -> ftstat.txt, one line per 600 live VIs + a running total):
   interval = wall time between consecutive live (non-resim) VIs, work = interval minus the time pace() waited,
   late = how far past its target pace() returned, gx/swap = sync GX parse+render time and present time per VI ---- */
static int fton=-1;static FILE*ftf;static double ftq,ft_last,ft_wait;
typedef struct{uint32_t h[1001];double sum,max,wsum,wmax,lsum,lmax;uint64_t n;}FtWin;static FtWin ftw[3];   /* [0] window, [1] whole run, [2] fight (scene mode 2) only */
extern uint64_t g_gx_tb,g_swap_tb,g_gx_drain_tb,g_gxb;static uint64_t ft_rb0;static double ft_rt;extern uint32_t g_gx_drains;static uint64_t ft_gx0,ft_sw0,ft_dr0;static uint32_t ft_dn0;
static double ft_now(void){LARGE_INTEGER q;QueryPerformanceCounter(&q);if(!ftq){LARGE_INTEGER f;QueryPerformanceFrequency(&f);ftq=1000.0/f.QuadPart;}return q.QuadPart*ftq;}
static int ft_pct(const FtWin*w,int p){uint64_t a=0;for(int i=0;i<=1000;i++){a+=w->h[i];if(a*100>=w->n*(uint64_t)p)return i;}return 1000;}
static double ft_dr,ft_dn;static void ft_line(const char*tag,const FtWin*w,double gx,double sw){if(!w->n)return;
 fprintf(ftf,"%s n=%llu avg %.2f p50 %.1f p95 %.1f p99 %.1f max %.1f ms fps %.2f | work avg %.2f max %.1f | late avg %.2f max %.2f | gx %.2f swap %.2f drain %.2f (%.1fx) render %.2f ms/vi\n",tag,(unsigned long long)w->n,
  w->sum/w->n,ft_pct(w,50)/10.0,ft_pct(w,95)/10.0,ft_pct(w,99)/10.0,w->max,1000.0*w->n/w->sum,w->wsum/w->n,w->wmax,w->lsum/w->n,w->lmax,gx,sw,gx?ft_dr:0,gx?ft_dn:0,gx?ft_rt:0);}
static void ft_vi(void){if(fton<0){fton=getenv("TVC_FTSTAT")!=0;if(fton)ftf=fopen("ftstat.txt","w");if(!ftf)fton=0;}if(!fton)return;
 double t=ft_now();if(ft_last>0){double d=t-ft_last,wk=d-ft_wait;int b=(int)(d*10);if(b>1000)b=1000;if(b<0)b=0;
  for(int k=0;k<3;k++){if(k==2&&ld32(0x80478594u)!=2)break;FtWin*w=&ftw[k];w->h[b]++;w->n++;w->sum+=d;if(d>w->max)w->max=d;w->wsum+=wk;if(wk>w->wmax)w->wmax=wk;}
  if(ftw[0].n>=600){double gx=(g_gx_tb-ft_gx0)/60750.0/ftw[0].n,sw=(g_swap_tb-ft_sw0)/60750.0/ftw[0].n;ft_rt=(g_gxb-ft_rb0)/60750.0/ftw[0].n;ft_rb0=g_gxb;ft_dr=(g_gx_drain_tb-ft_dr0)/60750.0/ftw[0].n;ft_dn=(double)(g_gx_drains-ft_dn0)/ftw[0].n;ft_gx0=g_gx_tb;ft_sw0=g_swap_tb;ft_dr0=g_gx_drain_tb;ft_dn0=g_gx_drains;
   ft_line("win",&ftw[0],gx,sw);ft_line("all",&ftw[1],0,0);ft_line("fight",&ftw[2],0,0);fflush(ftf);memset(&ftw[0],0,sizeof ftw[0]);}}
 else{ft_gx0=g_gx_tb;ft_sw0=g_swap_tb;}
 ft_last=t;ft_wait=0;}
FILE*det_ftstat_file(void){return fton>0?ftf:0;}   /* render.c present stats (render thread; stdio locks the stream) */
static void ft_late(double late){if(fton<=0)return;for(int k=0;k<3;k++){if(k==2&&ld32(0x80478594u)!=2)break;ftw[k].lsum+=late;if(late>ftw[k].lmax)ftw[k].lmax=late;}}
static void pace(void){double now=hr_now_ms(),tw0=now;
 if(!pinit){pinit=1;pbase=now;pn=0;return;}pn++;
 double tgt=pbase+pn*(1000.0/60.0);
 if(now>tgt+1000.0/15){pbase=now;pn=0;return;}            /* fell >4 frames behind: rebase, don't sprint */
 hr_wait_until(tgt);                                      /* high-resolution timer + spin: no 15.6 ms oversleep in the background */
 if(fton>0){now=hr_now_ms();ft_wait+=now-tw0;ft_late(now-tgt);}}
/* ---- scripted input as a pure function of the virtual VI number (rollback-safe): TVC_DETINPUT / TVC_DETINPUT2,
   same syntax as si.c TVC_INPUT ("frames:keys,..." keys LRDUZ AXYBS, '*' = pulse 5 of every 20 frames) but counted in VIs ---- */
static uint64_t vi_no;                                 /* virtual VI counter (part of det state) */
typedef struct{uint64_t start;uint32_t keys;}Seg;static Seg seg[2][512];static int nseg[2],scripted[2];
static void parse_script(int p,const char*s){uint64_t at=0;while(s&&*s&&nseg[p]<512){int n=atoi(s);while(*s&&*s!=':')s++;if(*s)s++;uint32_t k=0;
 while(*s&&*s!=','){const char*m="LRDUZ..*ABXYS",*f=strchr(m,*s);if(f&&*f!='.')k|=1u<<(f-m);s++;}if(*s)s++;seg[p][nseg[p]].start=at;seg[p][nseg[p]++].keys=k;at+=(uint64_t)(n>0?n:0);}
 seg[p][nseg[p]<512?nseg[p]:511].start=at;seg[p][nseg[p]<512?nseg[p]:511].keys=0;if(nseg[p]<512)nseg[p]++;scripted[p]=1;}
static uint8_t s8_(int v){v=128+v/256;return (uint8_t)(v<0?0:v>255?255:v);}
int det_script_hi(int p,uint32_t*hi){if(p<0||p>1||!scripted[p])return 0;uint32_t k=0;for(int i=nseg[p]-1;i>=0;i--)if(vi_no>=seg[p][i].start){k=seg[p][i].keys;break;}
 if((k&0x80)&&(vi_no%20)>=5)k&=0x80;k&=~0x80u;int lx=0,ly=0;if(k&1)lx=-32000;if(k&2)lx=32000;if(k&8)ly=32000;if(k&4)ly=-32000;
 *hi=(k<<16)|0x00800000u|((uint32_t)s8_(lx)<<8)|s8_(ly);return 1;}
static void script_input(void){if(!g_det_script_direct)return;for(int p=0;p<2;p++){uint32_t hi;if(det_script_hi(p,&hi))det_set_input(p,hi,0);}}
static void events(void){uint64_t vt=det_now();
 while(vt>=next_ms){next_ms+=MS_TICKS;hw_tick_ms_det();}
 while(vt>=next_vi){next_vi+=VI_TICKS;vi_no++;g_vi_cnt++;g_vi_tb=vt;if(!fast&&!g_resim)pace();   /* g_vi_tb is saved with the state: virtual, not host time (the render pacer is off in det mode) */if(!g_resim)ft_vi();script_input();hw_vi_tick();}
 g_irq=1;det_resched();}   /* an event may have raised an interrupt: rt_poll checks */
void det_poll(void){if(frozen)return;if(g_vt>=next_event())events();else det_resched();}   /* from rt_poll (os.c) */
void det_idle(void){uint64_t vt=det_now(),t=next_event(),d;if(frozen)idle_frozen++;if(os_dec_next(&d)&&d>vt&&d<t)t=d;if(t>vt){if(frozen)vt_frz=t;else g_vt=t;}events();}
/* ---- det clock state for save/load (rollback must restore this together with RAM) ---- */
uint32_t hw_det_ms_acc(int set,uint32_t v);
void det_state_get(DetState*s){s->vt=det_now();s->next_vi=next_vi;s->next_ms=next_ms;s->vi_no=vi_no;s->irq=(uint32_t)g_irq;s->ms_acc=hw_det_ms_acc(0,0);}
static uint64_t st_vi=~0ull;static uint32_t st_k;
/* det mode EFB-copy stamp (render.c writes it into the copy destination so its texture cache can recognise the copy):
   a pure function of (virtual VI, copy index within that VI) instead of a running counter, so skipping the draws of
   resim frames leaves no lasting difference in guest RAM. */
uint32_t det_efb_stamp(void){if(vi_no!=st_vi){st_vi=vi_no;st_k=0;}return 0xE0000000u|((uint32_t)(vi_no&0xFFFFF)<<8)|(st_k++&0xFF);}
void det_state_set(const DetState*s){st_vi=~0ull;frozen=0;g_vt=s->vt;next_vi=s->next_vi;next_ms=s->next_ms;vi_no=s->vi_no;g_irq=(int)s->irq;hw_det_ms_acc(1,s->ms_acc);g_vt_evt=0;}   /* g_vt_evt=0: the next POLL reschedules (the decrementer is restored separately) */
/* ---- netplay input override ---- */
static volatile int ovr[4];static volatile uint32_t ovh[4],ovl[4];
void det_set_input(int p,uint32_t hi,uint32_t lo){if(p<0||p>3)return;ovh[p]=hi;ovl[p]=lo;ovr[p]=1;}
void det_clear_input(int p){if(p>=0&&p<4)ovr[p]=0;}
int det_get_input(int p,uint32_t*hi,uint32_t*lo){if(p<0||p>3||!ovr[p])return 0;*hi=ovh[p];*lo=ovl[p];return 1;}
/* ---- per-frame RAM hash (TVC_DETHASH=1) -> dethash.txt: one line per frame, 88 x 1 MB chunk hashes ---- */
static uint64_t hchunk(const uint8_t*p,size_t n){uint64_t a=0x9E3779B97F4A7C15ull,b=0xC2B2AE3D27D4EB4Full,c=0x165667B19E3779F9ull,d=0x27D4EB2F165667C5ull;
 const uint64_t*w=(const uint64_t*)p;for(size_t i=0;i+4<=n/8;i+=4){a=(a^w[i])*0x100000001B3ull;b=(b^w[i+1])*0x100000001B3ull;c=(c^w[i+2])*0x100000001B3ull;d=(d^w[i+3])*0x100000001B3ull;}
 return a^(b*31)^(c*1031)^(d*65537);}
static FILE*hf;static uint32_t frame;static uint64_t frame_vt;
void state_frame_top(Ctx*c);
void np_frame_top(void);extern int g_np;
void rt_frame_top(struct Ctx*c){frame++;
 if(g_np)np_frame_top();                 /* netplay test session (netplay.c): input exchange, rollback, pacing */
 state_frame_top(c);
 quickvs_frame_top(c);                   /* TVC_QUICKVS / TVC_SKIPINTRO (quickvs.c) */
 {static long long dumpvi=-2;if(dumpvi==-2){const char*e=getenv("TVC_DUMPVI");dumpvi=e?atoll(e):-1;}   /* RE aid: dump MEM1 once at virtual VI >= TVC_DUMPVI */
  if(dumpvi>=0&&vi_no>=(uint64_t)dumpvi){FILE*f=fopen("mem1.bin","wb");if(f){fwrite(MP(0x80000000u),1,0x01800000,f);fclose(f);}dumpvi=-1;}}
 if(!hashon)return;if(!hf){hf=fopen("dethash.txt","w");if(!hf){hashon=0;return;}}
 uint64_t tot=0,ch[88];for(int i=0;i<88;i++){uint32_t base=i<24?0x80000000u+i*0x100000u:0x90000000u+(i-24)*0x100000u;ch[i]=hchunk(MP(base),0x100000);tot=tot*0x100000001B3ull^ch[i];}
 fprintf(hf,"f=%u vi=%u vt=%llu dvt=%llu mode=%d sub=%d h=%016llx |",frame,g_vi_cnt,(unsigned long long)det_now(),(unsigned long long)(det_now()-frame_vt),
  (int32_t)ld32(0x80478594u),(int32_t)ld32(0x80478598u),(unsigned long long)tot);frame_vt=det_now();
 for(int i=0;i<88;i++)fprintf(hf," %08x",(uint32_t)(ch[i]^(ch[i]>>32)));fputc('\n',hf);if((frame&63)==0)fflush(hf);}

/* ---- draw sections (rollback "skip draw") ----
   postpatch.py brackets the draw/present-submit parts of the scene runner's frame loop (f_80074524):
     80074F40..80074F5C  Draw3D block at the loop top   (80149048, 800A08D8, 800BAA64 Draw3D, 80083C3C, 80156928(16/64))
     80075180..8007519C  same block at the loop bottom  (~4% of frames)
     800751A0..800751CC  800B9060 fade, 801A2024 Draw2D/HUD, 8014B17C, 8014911C (GXCopyDisp + draw done)
   80149228 (VISetNextFrameBuffer + VI wait) and 8014C60C (reset/power handling) always run, so every frame still ends at
   a VI boundary through the same guest code path.
   In det mode a draw section is "outside" game time, in normal and resim frames alike:
    - the virtual clock is frozen (POLL and mftb don't advance vt, so no VI/ms/decrementer event can fire inside a draw):
      the update code therefore runs at exactly the same virtual times whether or not the draw ran;
    - the ANSI rand seed (805604B8) and the sound RNG seed (80561510) are restored when the section ends: Draw3D
      consumes rand() (8009BF4C->80099CF4->8008C380), so without this the gameplay rand sequence would depend on drawing.
      The draw still sees the real seed (its random values are a pure function of the game state).
   When g_resim is set rt_draw_begin returns 1 and the generated code jumps over the section. Outside det mode both
   functions do nothing (rt_draw_begin returns 0).
   Verified with TVC_STATETEST=2 (state.c): gameplay identical; the only lasting differences after resim are render
   resource bookkeeping (LRU order / use stamps of display-list/texture buffers, e.g. 80A7E8E4.., 804E850C, 8053DA2C,
   805614C0) and sometimes the 802Dxxxx cloth/secondary-motion solver (fed by draw-computed matrices), which converge or
   stay confined. TVC_RESIMDRAW=1: resim frames still run the guest draw code (frozen clock, seed restore) but the
   renderer is a no-op (render.c r_draw/r_flush/r_copy; split GX forwards nothing): guest RAM is then bit-identical to normal
   frames. This is the default in netplay (TVC_RESIMDRAW=0 turns it off): the skipped draws leave lasting RAM differences that
   show up as netplay checksum mismatches after the first rollback (also with the old fully synchronous GX). With split GX a
   resim frame with draws costs ~5 ms on the test PC (vs ~3.4 ms skipping them). */
#define SEED_RAND 0x805604B8u
#define SEED_SND  0x80561510u
static uint32_t seed_sv[2];uint32_t g_draw_rand_used;   /* stats: sections in which the draw changed the rand seed */
static int resimdraw=-1;
int rt_draw_begin(void){if(!g_det)return 0;if(resimdraw<0){const char*e=getenv("TVC_RESIMDRAW");resimdraw=e?*e&&*e!='0':g_np;}   /* netplay: draw in resim (bit-identical RAM) */if(g_resim&&!resimdraw)return 1;
 if(!frozen){vt_frz=g_vt;frozen=1;g_vt_evt=~0ull;seed_sv[0]=ld32(SEED_RAND);seed_sv[1]=ld32(SEED_SND);}return 0;}   /* freeze: no event can come due inside */
void rt_draw_end(void){if(!frozen)return;frozen=0;g_vt=vt_frz;det_resched();
 if(ld32(SEED_RAND)!=seed_sv[0]){g_draw_rand_used++;st32(SEED_RAND,seed_sv[0]);}
 if(ld32(SEED_SND)!=seed_sv[1])st32(SEED_SND,seed_sv[1]);}
uint32_t det_idle_frozen(void){return idle_frozen;}
