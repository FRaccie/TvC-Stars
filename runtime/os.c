void rt_wake(void);
/* OS-level HLE: guest threads as Win32 fibers, interrupt/decrementer delivery, timers. */
#include "ppc.h"
#include "region.h"
#include <stdio.h>
#include <windows.h>
volatile int g_irq;
uint32_t hw_pending(void);             /* hw.c: PI INTSR & mask */
void hw_vi_tick(void);
typedef struct{uint32_t ctx;void*fiber;Ctx*c;}Th;
static Th th[64];static int nth;static int cur=-1;
static struct{uint32_t ctx;int fi;}mp[512];static int nmp;
static int find(uint32_t ctx){for(int i=0;i<nmp;i++)if(mp[i].ctx==ctx)return mp[i].fi;return -1;}
static void unbind(uint32_t ctx){for(int i=0;i<nmp;i++)if(mp[i].ctx==ctx){mp[i]=mp[--nmp];return;}}
static void ctxbind(uint32_t ctx,int fi){for(int i=0;i<nmp;i++)if(mp[i].ctx==ctx){mp[i].fi=fi;return;}if(nmp<512){mp[nmp].ctx=ctx;mp[nmp++].fi=fi;}}
static void bind_cur(uint32_t ctx){ctxbind(ctx,cur);}
static void load_ctx(Ctx*c,uint32_t x){for(int i=0;i<32;i++){c->r[i]=ld32(x+4*i);c->f[i].ps0=ldf64(x+0x90+8*i);c->f[i].ps1=ldf64(x+0x1C8+8*i);}
 cr_set(c,ld32(x+0x80),0xFF);c->lr=ld32(x+0x84);c->ctr=ld32(x+0x88);xer_set(c,ld32(x+0x8C));c->fpscr=ld32(x+0x194);c->msr=ld32(x+0x19C);
 for(int i=0;i<8;i++)c->gqr[i]=ld32(x+0x1A4+4*i);}
static void WINAPI fiber_main(void*p){Th*t=p;uint32_t pc=ld32(t->ctx+0x198);rt_call(t->c,pc);rt_call(t->c,t->c->lr);
 fprintf(stderr,"thread fiber returned past exit\n");ExitProcess(3);}
Ctx*g_curc;int g_curfi;
static void switch_to(int i){if(i==cur)return;cur=i;g_curc=th[i].c;g_curfi=i;SwitchToFiber(th[i].fiber);}
/* ---- HLE entry points ---- */
void hle_OSSaveContext(Ctx*c){uint32_t x=c->r[3];bind_cur(x);st32(x+4,c->r[1]);st32(x+8,c->r[2]);st32(x+0x34,c->r[13]);st32(x+0x84,c->lr);c->r[3]=0;}
static int in_irq_[64];static int nlive=1;
void hle_OSLoadContext(Ctx*c){uint32_t x=c->r[3];st16(x+0x1A2,ld16(x+0x1A2)&~2u);int i=find(x);
 if(i==cur)return;
 if(i<0){for(i=1;i<nth&&th[i].fiber;i++);   /* first free slot (released by hook_OSCreateThread), else a new one */
  if(i==nth){if(nth==64){fprintf(stderr,"too many threads\n");ExitProcess(4);}nth++;}nlive++;
  fprintf(stderr,"[os] new fiber %d (%d live) ctx=%08X pc=%08X sp=%08X cur=%d curctx=%08X\n",i,nlive,x,ld32(x+0x198),ld32(x+4),cur,th[cur].ctx);th[i].ctx=x;ctxbind(x,i);th[i].c=_aligned_malloc(sizeof(Ctx),64);memset(th[i].c,0,sizeof(Ctx));load_ctx(th[i].c,x);
  in_irq_[i]=0;th[i].fiber=CreateFiberEx(64<<10,8<<20,0,fiber_main,&th[i]);}
 switch_to(i);}
/* OSCreateThread (hle.txt hook, runs before the original): the OSThread at r3 is being (re)initialised. If an older
   thread with the same OSThread struct still has a fiber (it finished or was cancelled; e.g. the THP player's static
   threads on every movie), that fiber is dead: free it, so the next OSLoadContext starts the new thread on a fresh
   fiber at its entry point instead of resuming the old one where it stopped. */
void hook_OSCreateThread(Ctx*c){uint32_t x=c->r[3];int i=find(x);if(i<0||i==cur)return;
 if(i==0){unbind(x);return;}   /* the main thread's fiber is never freed */
 fprintf(stderr,"[os] free fiber %d ctx=%08X (thread re-created)\n",i,x);
 DeleteFiber(th[i].fiber);_aligned_free(th[i].c);th[i].fiber=0;th[i].c=0;th[i].ctx=0;in_irq_[i]=0;nlive--;
 for(int k=0;k<nmp;)if(mp[k].fi==i)mp[k]=mp[--nmp];else k++;}
/* ---- interrupts ---- */
static uint64_t dec_deadline;static int dec_armed;
#define in_irq in_irq_[cur]
uint64_t rt_tb(void){LARGE_INTEGER q,f;QueryPerformanceCounter(&q);QueryPerformanceFrequency(&f);return (uint64_t)((double)q.QuadPart*(60750000.0/f.QuadPart));}
uint32_t g_dec_sets,g_dec_fires;
/* deterministic mode (TVC_DET): guest time is a virtual clock advanced by the CPU thread (POLL sites, idle skips);
   VI, 1 ms hardware ticks and the decrementer fire from rt_poll at deterministic points; VIs are paced to real time. */
volatile int g_det;uint64_t g_vt,g_vt_evt=~0ull;static uint64_t vt_vi,vt_ms,rt0;static uint32_t vt_nvi;
uint64_t rt_gtb(void){return g_det?g_vt:rt_tb();}
static void vt_resched(void){uint64_t e=vt_vi<vt_ms?vt_vi:vt_ms;if(dec_armed&&dec_deadline<e)e=dec_deadline;g_vt_evt=e;}
void os_set_dec(uint32_t v){g_dec_sets++;dec_deadline=rt_gtb()+(int32_t)v;dec_armed=1;if(g_det)vt_resched();}
void os_dec_dump(void){{Ctx*c=g_curc;uint32_t sp=c->r[1];fprintf(stderr,"[bt] lr=%08X",c->lr);for(int k=0;k<14&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}
 for(int i=0;i<nth;i++){uint32_t x=th[i].ctx;if(!x)continue;uint32_t sp=ld32(x+4);fprintf(stderr,"[bt%d]",i);for(int k=0;k<14&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}for(int i=0;i<nth;i++){uint32_t x=th[i].ctx;if(x)fprintf(stderr,"[th] %d ctx=%08X pc=%08X lr=%08X state=%u\n",i,x,ld32(x+0x198),ld32(x+0x84),ld16(x+0x2C8));}fprintf(stderr,"[dec] armed=%d left=%.1fms sets=%u fires=%u\n",dec_armed,((double)(int64_t)(dec_deadline-rt_tb()))/60750.0,g_dec_sets,g_dec_fires);}
uint32_t os_get_dec(void){return (uint32_t)(int32_t)(dec_deadline-rt_gtb());}
static void deliver(Ctx*c,int type){uint32_t x=ld32(0x800000D4);bind_cur(x);Ctx*save=_alloca(sizeof(Ctx));*save=*c;
 for(int i=0;i<32;i++)st32(x+4*i,c->r[i]);st32(x+0x84,c->lr);st32(x+0x198,0);st32(x+0x19C,c->msr);st16(x+0x1A2,ld16(x+0x1A2)|2);
 uint32_t h=ld32(0x80003000u+type*4);in_irq++;c->msr&=~0x8000u;c->r[3]=type;c->r[4]=x;c->r[1]-=0x200;
 if(h)rt_call(c,h);in_irq--;*c=*save;st16(x+0x1A2,ld16(x+0x1A2)&~2u);}
uint64_t g_irq_tb,g_irq_max;
void hw_tick_ms(void);void hw_vi_tick(void);extern volatile uint64_t g_vi_period;extern volatile uint64_t g_vi_tb;extern volatile uint32_t g_vi_cnt;
/* 1 ms waits on a high-resolution waitable timer (Windows 10 1803+). Sleep(1) only sleeps ~1 ms while timeBeginPeriod(1) is
   honoured, and Windows 11 can stop honouring it for a minimized or fully covered window (power throttling): the 1 ms tick and
   the VI then drift towards the 15.6 ms system tick. TVC_OLDPACE: plain Sleep(1) as before. */
void rt_sleep1(void){static int old=-1;static __thread HANDLE tm;static __thread int ok;if(old<0)old=getenv("TVC_OLDPACE")!=0;
 if(!ok){tm=old?0:CreateWaitableTimerExW(0,0,0x2/*HIGH_RESOLUTION*/,0x1F0003);ok=tm?1:-1;}
 if(ok>0){LARGE_INTEGER d;d.QuadPart=-10000;if(SetWaitableTimer(tm,&d,0,0,0,0)){WaitForSingleObject(tm,INFINITE);return;}}Sleep(1);}
static void det_events(void){if(!rt0){rt0=rt_tb();vt_vi=g_vt+g_vi_period;vt_ms=g_vt+60750;}
 while(g_vt>=vt_ms){vt_ms+=60750;hw_tick_ms();}
 if(g_vt>=vt_vi){vt_vi+=g_vi_period;vt_nvi++;uint64_t due=rt0+(uint64_t)vt_nvi*g_vi_period,t=rt_tb();   /* pace: one VI per real 1/60 s */
  if(t+2*g_vi_period<due)due=t;while((t=rt_tb())<due){if(due-t>121500)rt_sleep1();else YieldProcessor();}if(t>due+6*g_vi_period)rt0+=t-due;   /* fell far behind (load): don't race to catch up */
  g_vi_tb=t;g_vi_cnt++;hw_vi_tick();}
 vt_resched();}
void rt_det_idle(void){if(g_vt<g_vt_evt)g_vt=g_vt_evt;g_irq=1;}
void rt_poll(Ctx*c){if(g_det)det_events();if(in_irq||!(c->msr&0x8000u))return;g_irq=0;
 if(dec_armed&&rt_gtb()>=dec_deadline){dec_armed=0;g_dec_fires++;deliver(c,8);}
 if(hw_pending()){uint64_t t0=rt_tb();deliver(c,4);uint64_t d=rt_tb()-t0;g_irq_tb+=d;if(d>g_irq_max)g_irq_max=d;}}
void hw_tick_ms(void);volatile uint64_t g_vi_period=60750000/60;volatile LONG g_vi_req;volatile uint64_t g_vi_tb;volatile uint32_t g_vi_cnt;volatile int g_vi_ext;
volatile uint32_t g_busy_s,g_all_s;static int is_idle(uint32_t f){for(int i=0;i<9;i++)if(f==g_region->idle[i])return 1;return 0;}
static DWORD WINAPI timer_thread(LPVOID p){(void)p;timeBeginPeriod(1);uint64_t next=rt_tb(),ms=rt_tb();for(;;){rt_sleep1();{uint64_t t=rt_tb();while(t-ms>=60750){ms+=60750;if(!g_det)hw_tick_ms();}}{extern volatile uint32_t g_lastfn;g_all_s++;if(!is_idle(g_lastfn))g_busy_s++;}if(!g_det){g_irq=1;rt_wake();}
 uint64_t t=rt_tb();if(g_det){}else if(g_vi_ext){if(InterlockedExchange(&g_vi_req,0)){g_vi_tb=t;g_vi_cnt++;hw_vi_tick();}next=t+g_vi_period;}else if(t>=next){g_vi_tb=next;g_vi_cnt++;next+=g_vi_period;if(t>next+g_vi_period)next=t;hw_vi_tick();}}}
void os_init(void){g_det=getenv("TVC_DET")!=0;if(g_det)fprintf(stderr,"[det] deterministic mode\n");th[0].fiber=ConvertThreadToFiber(0);th[0].c=0;nth=1;cur=0;CreateThread(0,0,timer_thread,0,0,0);}
void os_set_main_ctx(Ctx*c){th[0].c=c;g_curc=c;}
/* DSP: no microcode execution; report tasks as booted immediately (audio is replaced natively later). */
void hle_DSPAddTask(Ctx*c){uint32_t t=c->r[3],cb=ld32(t+0x28);fprintf(stderr,"[dsp] AddTask %08X init_cb=%08X\n",t,cb);
 if(cb){Ctx s=*c;c->r[3]=t;rt_call(c,cb);*c=s;}c->r[3]=t;}
void os_dump(void){for(int i=0;i<nth;i++){Ctx*c=th[i].c;if(!c)continue;fprintf(stderr,"[os] fiber %d%s sp=%08X lr=%08X stack:",i,i==cur?"*":"",c->r[1],c->lr);
 uint32_t sp=c->r[1];for(int k=0;k<10&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}}
