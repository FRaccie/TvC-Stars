void rt_wake(void);
/* OS-level HLE: guest threads as Win32 fibers, interrupt/decrementer delivery, timers. */
#include "ppc.h"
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
/* fiber generation: bumped on every fiber create and free. A snapshot holds th[] (host fiber/Ctx pointers) and per-fiber
   contexts/stacks for the fibers alive at the save, so state.c refuses a load when this differs from the save's value */
static uint32_t fib_gen;uint32_t os_fiber_gen(void){return fib_gen;}
void hle_OSLoadContext(Ctx*c){uint32_t x=c->r[3];st16(x+0x1A2,ld16(x+0x1A2)&~2u);int i=find(x);
 if(i==cur)return;
 if(i<0){for(i=1;i<nth&&th[i].fiber;i++);   /* first free slot (released by hook_OSCreateThread), else a new one */
  if(i==nth){if(nth==64){fprintf(stderr,"too many threads\n");ExitProcess(4);}nth++;}nlive++;
  fprintf(stderr,"[os] new fiber %d (%d live) ctx=%08X pc=%08X sp=%08X cur=%d curctx=%08X\n",i,nlive,x,ld32(x+0x198),ld32(x+4),cur,th[cur].ctx);th[i].ctx=x;ctxbind(x,i);th[i].c=_aligned_malloc(sizeof(Ctx),64);memset(th[i].c,0,sizeof(Ctx));load_ctx(th[i].c,x);
  in_irq_[i]=0;th[i].fiber=CreateFiberEx(64<<10,8<<20,0,fiber_main,&th[i]);fib_gen++;}
 switch_to(i);}
/* OSCreateThread (hle.txt hook, runs before the original): the OSThread at r3 is being (re)initialised. If an older
   thread with the same OSThread struct still has a fiber (it finished or was cancelled; e.g. the THP player's static
   threads on every movie), that fiber is dead: free it, so the next OSLoadContext starts the new thread on a fresh
   fiber at its entry point instead of resuming the old one where it stopped. */
void hook_OSCreateThread(Ctx*c){uint32_t x=c->r[3];int i=find(x);if(i<0||i==cur)return;
 if(i==0){unbind(x);return;}   /* the main thread's fiber is never freed */
 fprintf(stderr,"[os] free fiber %d ctx=%08X (thread re-created)\n",i,x);
 DeleteFiber(th[i].fiber);_aligned_free(th[i].c);th[i].fiber=0;th[i].c=0;th[i].ctx=0;in_irq_[i]=0;nlive--;fib_gen++;
 for(int k=0;k<nmp;)if(mp[k].fi==i)mp[k]=mp[--nmp];else k++;}
/* ---- interrupts ---- */
static uint64_t dec_deadline;static int dec_armed;
#define in_irq in_irq_[cur]
/* host time in timebase ticks (60.75 MHz): QPC scaled by a 32.32 fixed-point factor computed once (QPF is constant
   since boot) instead of a QPF call + double multiply per read */
static uint64_t tb_mul;
uint64_t rt_tb(void){LARGE_INTEGER q;QueryPerformanceCounter(&q);uint64_t m=tb_mul;
 if(__builtin_expect(!m,0)){LARGE_INTEGER f;QueryPerformanceFrequency(&f);m=(uint64_t)(((unsigned __int128)60750000u<<32)/(uint64_t)f.QuadPart);tb_mul=m;}
 return (uint64_t)(((unsigned __int128)(uint64_t)q.QuadPart*m)>>32);}
uint32_t g_dec_sets,g_dec_fires;
/* deterministic mode (TVC_DET, det.c): guest time is a virtual clock g_vt advanced by the CPU thread. The POLL macro (ppc.h)
   adds VT_K per back-edge inline and only calls rt_poll when g_irq is set or g_vt reaches g_vt_evt (next VI / 1 ms tick /
   decrementer, computed by det_resched); det.c owns the events, pacing and draw-section clock freeze. */
#include "det.h"
volatile int g_det;uint64_t g_vt,g_vt_evt=~0ull;
uint64_t rt_gtb(void){return g_det?det_now():rt_tb();}   /* guest-visible time */
int os_dec_next(uint64_t*d){*d=dec_deadline;return dec_armed;}
void os_set_dec(uint32_t v){g_dec_sets++;dec_deadline=rt_gtb()+(int32_t)v;dec_armed=1;if(g_det)det_resched();}
void os_dec_dump(void){{Ctx*c=g_curc;uint32_t sp=c->r[1];fprintf(stderr,"[bt] lr=%08X",c->lr);for(int k=0;k<14&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}
 for(int i=0;i<nth;i++){uint32_t x=th[i].ctx;if(!x)continue;uint32_t sp=ld32(x+4);fprintf(stderr,"[bt%d]",i);for(int k=0;k<14&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}for(int i=0;i<nth;i++){uint32_t x=th[i].ctx;if(x)fprintf(stderr,"[th] %d ctx=%08X pc=%08X lr=%08X state=%u\n",i,x,ld32(x+0x198),ld32(x+0x84),ld16(x+0x2C8));}fprintf(stderr,"[dec] armed=%d left=%.1fms sets=%u fires=%u\n",dec_armed,((double)(int64_t)(dec_deadline-rt_tb()))/60750.0,g_dec_sets,g_dec_fires);}
uint32_t os_get_dec(void){return (uint32_t)(int32_t)(dec_deadline-rt_gtb());}
static void deliver(Ctx*c,int type){uint32_t x=ld32(0x800000D4);bind_cur(x);Ctx*save=_alloca(sizeof(Ctx));*save=*c;
 for(int i=0;i<32;i++)st32(x+4*i,c->r[i]);st32(x+0x84,c->lr);st32(x+0x198,0);st32(x+0x19C,c->msr);st16(x+0x1A2,ld16(x+0x1A2)|2);
 uint32_t h=ld32(0x80003000u+type*4);in_irq++;c->msr&=~0x8000u;c->r[3]=type;c->r[4]=x;c->r[1]-=0x200;
 if(h)rt_call(c,h);in_irq--;*c=*save;st16(x+0x1A2,ld16(x+0x1A2)&~2u);}
uint64_t g_irq_tb,g_irq_max;
/* det mode: rt_poll runs when a hardware source raised g_irq or virtual time reached the next event. Events fire first
   (det_poll), then the interrupt check runs only when something was raised or the decrementer is due; with interrupts
   disabled g_irq stays set so every POLL checks again until they are enabled. */
static void rt_poll_det(Ctx*c){int d=g_irq;g_irq=0;det_poll();d|=g_irq;int dec_due=dec_armed&&det_now()>=dec_deadline;g_irq=0;
 if(!d&&!dec_due)return;if(in_irq||!(c->msr&0x8000u)){g_irq=1;return;}
 if(dec_due){dec_armed=0;g_dec_fires++;deliver(c,8);det_resched();}
 if(hw_pending()){deliver(c,4);g_irq=1;}}
void rt_poll(Ctx*c){if(g_det){rt_poll_det(c);return;}if(in_irq||!(c->msr&0x8000u))return;g_irq=0;
 if(dec_armed&&rt_tb()>=dec_deadline){dec_armed=0;g_dec_fires++;deliver(c,8);}
 if(hw_pending()){uint64_t t0=rt_tb();deliver(c,4);uint64_t d=rt_tb()-t0;g_irq_tb+=d;if(d>g_irq_max)g_irq_max=d;}}
void hw_tick_ms(void);volatile uint64_t g_vi_period=60750000/60;volatile LONG g_vi_req;volatile uint64_t g_vi_tb;volatile uint32_t g_vi_cnt;volatile int g_vi_ext;
volatile uint32_t g_busy_s,g_all_s;static int is_idle(uint32_t f){return f==0x80247330u||f==0x80242FB4u||f==0x80247328u||f==0x8024B3FCu||f==0x801F97E0u||f==0x80242F58u||f==0x80247344u||f==0x80242714u||f==0x802426E8u;}
void hr_sleep(double);
/* 1 ms tick on a high-resolution timer (hrtime.c): keeps its rate when the window is in the background */
static DWORD WINAPI timer_thread(LPVOID p){(void)p;uint64_t next=rt_tb(),ms=rt_tb();for(;;){hr_sleep(1.0);{uint64_t t=rt_tb();while(t-ms>=60750){ms+=60750;hw_tick_ms();}}{extern volatile uint32_t g_lastfn;g_all_s++;if(!is_idle(g_lastfn))g_busy_s++;}g_irq=1;rt_wake();
 uint64_t t=rt_tb();if(g_vi_ext){if(InterlockedExchange(&g_vi_req,0)){g_vi_tb=t;g_vi_cnt++;hw_vi_tick();}next=t+g_vi_period;}else if(t>=next){g_vi_tb=next;g_vi_cnt++;next+=g_vi_period;if(t>next+g_vi_period)next=t;hw_vi_tick();}}}
void os_init(void){th[0].fiber=ConvertThreadToFiber(0);th[0].c=0;nth=1;cur=0;if(g_det){det_resched();return;}CreateThread(0,0,timer_thread,0,0,0);}   /* det: no timer thread, events run on the CPU thread (det.c) */
void os_set_main_ctx(Ctx*c){th[0].c=c;g_curc=c;}
/* DSP: no microcode execution; report tasks as booted immediately (audio is replaced natively later). */
void hle_DSPAddTask(Ctx*c){uint32_t t=c->r[3],cb=ld32(t+0x28);fprintf(stderr,"[dsp] AddTask %08X init_cb=%08X\n",t,cb);
 if(cb){Ctx s=*c;c->r[3]=t;rt_call(c,cb);*c=s;}c->r[3]=t;}
void os_dump(void){for(int i=0;i<nth;i++){Ctx*c=th[i].c;if(!c)continue;fprintf(stderr,"[os] fiber %d%s sp=%08X lr=%08X stack:",i,i==cur?"*":"",c->r[1],c->lr);
 uint32_t sp=c->r[1];for(int k=0;k<10&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}}
/* rollback (state.c) accessors */
int os_nth(void){return nth;}int os_cur(void){return cur;}void*os_fiber(int i){return th[i].fiber;}Ctx*os_fiber_ctx(int i){return th[i].c;}
void os_state_blobs(void(*cb)(void*,size_t)){cb(th,sizeof th);cb(&nth,sizeof nth);cb(&cur,sizeof cur);cb(mp,sizeof mp);cb(&nmp,sizeof nmp);cb(in_irq_,sizeof in_irq_);cb(&nlive,sizeof nlive);cb(&dec_deadline,sizeof dec_deadline);cb(&dec_armed,sizeof dec_armed);}
