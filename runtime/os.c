void rt_wake(void);
/* OS-level HLE: guest threads as Win32 fibers, interrupt/decrementer delivery, timers. */
#include "ppc.h"
#include <stdio.h>
#include <windows.h>
volatile int g_irq;
uint32_t hw_pending(void);             /* hw.c: PI INTSR & mask */
void hw_vi_tick(void);
/* guest threads run on our own stack switching (not Win32 fibers) so their stacks can be saved and restored (rollback) */
typedef struct{uint32_t ctx;void*sp;uint8_t*lo,*hi;Ctx*c;void(*entry)(void*);}Th;
static Th th[64];static int nth;static int cur=-1;
static struct{uint32_t ctx;int fi;}mp[512];static int nmp;
static int find(uint32_t ctx){for(int i=0;i<nmp;i++)if(mp[i].ctx==ctx)return mp[i].fi;return -1;}
static void unbind(uint32_t ctx){for(int i=0;i<nmp;i++)if(mp[i].ctx==ctx){mp[i]=mp[--nmp];return;}}
static void ctxbind(uint32_t ctx,int fi){for(int i=0;i<nmp;i++)if(mp[i].ctx==ctx){mp[i].fi=fi;return;}if(nmp<512){mp[nmp].ctx=ctx;mp[nmp++].fi=fi;}}
static void bind_cur(uint32_t ctx){ctxbind(ctx,cur);}
static void load_ctx(Ctx*c,uint32_t x){for(int i=0;i<32;i++){c->r[i]=ld32(x+4*i);c->f[i].ps0=ldf64(x+0x90+8*i);c->f[i].ps1=ldf64(x+0x1C8+8*i);}
 cr_set(c,ld32(x+0x80),0xFF);c->lr=ld32(x+0x84);c->ctr=ld32(x+0x88);xer_set(c,ld32(x+0x8C));c->fpscr=ld32(x+0x194);c->msr=ld32(x+0x19C);
 for(int i=0;i<8;i++)c->gqr[i]=ld32(x+0x1A4+4*i);}
/* fib_switch(save,new): saves callee-saved GPRs + xmm6-15 on this stack, *save=rsp, rsp=new, restores, ret (Win64 ABI) */
__asm__(".globl fib_switch\nfib_switch:\n push %rbx\n push %rbp\n push %rdi\n push %rsi\n push %r12\n push %r13\n push %r14\n push %r15\n sub $168,%rsp\n"
 " movups %xmm6,0(%rsp)\n movups %xmm7,16(%rsp)\n movups %xmm8,32(%rsp)\n movups %xmm9,48(%rsp)\n movups %xmm10,64(%rsp)\n movups %xmm11,80(%rsp)\n movups %xmm12,96(%rsp)\n movups %xmm13,112(%rsp)\n movups %xmm14,128(%rsp)\n movups %xmm15,144(%rsp)\n"
 " mov %rsp,(%rcx)\n mov %rdx,%rsp\n"
 " movups 0(%rsp),%xmm6\n movups 16(%rsp),%xmm7\n movups 32(%rsp),%xmm8\n movups 48(%rsp),%xmm9\n movups 64(%rsp),%xmm10\n movups 80(%rsp),%xmm11\n movups 96(%rsp),%xmm12\n movups 112(%rsp),%xmm13\n movups 128(%rsp),%xmm14\n movups 144(%rsp),%xmm15\n"
 " add $168,%rsp\n pop %r15\n pop %r14\n pop %r13\n pop %r12\n pop %rsi\n pop %rdi\n pop %rbp\n pop %rbx\n ret\n"
 ".globl fib_start\nfib_start:\n mov %rbx,%rcx\n sub $32,%rsp\n call *%rbp\n ud2\n");
void fib_switch(void**save,void*sp);void fib_start(void);
static void teb_stack(uint8_t*lo,uint8_t*hi){NT_TIB*t=(NT_TIB*)NtCurrentTeb();t->StackBase=hi;t->StackLimit=lo;}
static void fib_new(Th*t,size_t size){uint8_t*m=VirtualAlloc(0,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);if(!m){fprintf(stderr,"fiber stack\n");ExitProcess(4);}
 t->lo=m;t->hi=m+size;uint64_t*sp=(uint64_t*)(t->hi-256);memset(sp,0,256);sp[232/8]=(uint64_t)(void*)fib_start;sp[224/8]=(uint64_t)t;sp[216/8]=(uint64_t)(void*)t->entry;t->sp=sp;}
static void fib_reset(Th*t){uint64_t*sp=(uint64_t*)(t->hi-256);memset(sp,0,256);sp[232/8]=(uint64_t)(void*)fib_start;sp[224/8]=(uint64_t)t;sp[216/8]=(uint64_t)(void*)t->entry;t->sp=sp;}
void fiber_main(void*p);
void fiber_main(void*p){Th*t=p;uint32_t pc=ld32(t->ctx+0x198);rt_call(t->c,pc);rt_call(t->c,t->c->lr);
 fprintf(stderr,"thread fiber returned past exit\n");ExitProcess(3);}
Ctx*g_curc;int g_curfi;
static void switch_to(int i){if(i==cur)return;int o=cur;cur=i;g_curc=th[i].c;g_curfi=i;teb_stack(th[i].lo,th[i].hi);fib_switch(&th[o].sp,th[i].sp);}
/* ---- HLE entry points ---- */
void hle_OSSaveContext(Ctx*c){uint32_t x=c->r[3];bind_cur(x);st32(x+4,c->r[1]);st32(x+8,c->r[2]);st32(x+0x34,c->r[13]);st32(x+0x84,c->lr);c->r[3]=0;}
void hle_OSLoadContext(Ctx*c){uint32_t x=c->r[3];st16(x+0x1A2,ld16(x+0x1A2)&~2u);int i=find(x);
 if(i==cur)return;
 if(i<0){int re=-1;for(int k=1;k<nth;k++)if(!th[k].ctx&&th[k].lo&&k!=cur){re=k;break;}   /* reuse the stack of a thread the game re-created */
  if(re>0){i=re;th[i].ctx=x;ctxbind(x,i);memset(th[i].c,0,sizeof(Ctx));load_ctx(th[i].c,x);th[i].entry=fiber_main;fib_reset(&th[i]);fprintf(stderr,"[os] restart thread ctx=%08X pc=%08X in slot %d\n",x,ld32(x+0x198),i);switch_to(i);return;}
  if(nth==64){fprintf(stderr,"too many threads\n");ExitProcess(4);}
  fprintf(stderr,"[os] new fiber ctx=%08X pc=%08X sp=%08X cur=%d curctx=%08X\n",x,ld32(x+0x198),ld32(x+4),cur,th[cur].ctx);i=nth++;th[i].ctx=x;ctxbind(x,i);th[i].c=_aligned_malloc(sizeof(Ctx),64);memset(th[i].c,0,sizeof(Ctx));load_ctx(th[i].c,x);
  th[i].entry=fiber_main;fib_new(&th[i],2u<<20);}
 switch_to(i);}
/* OSCreateThread on a context that already ran (the THP player re-creates its threads for every movie): forget the old
   native thread, so the next OSLoadContext starts it from its new entry point instead of resuming the old one */
void hook_OSCreateThread(Ctx*c){int fi=find(c->r[3]);if(fi<0||fi==cur)return;unbind(c->r[3]);if(fi>0)th[fi].ctx=0;}
/* ---- interrupts ---- */
static int in_irq_[64];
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
static void det_events(void){if(!rt0){rt0=rt_tb();vt_vi=g_vt+g_vi_period;vt_ms=g_vt+60750;}
 while(g_vt>=vt_ms){vt_ms+=60750;hw_tick_ms();}
 if(g_vt>=vt_vi){vt_vi+=g_vi_period;vt_nvi++;uint64_t due=rt0+(uint64_t)vt_nvi*g_vi_period,t=rt_tb();   /* pace: one VI per real 1/60 s */
  if(t+10*g_vi_period<due){rt0-=due-(t+10*g_vi_period);due=t+10*g_vi_period;}   /* a netplay slow-down (os_pace_delay) of a few frames is honoured; a huge one is capped */while((t=rt_tb())<due){if(due-t>121500)Sleep(1);else YieldProcessor();}if(t>due+6*g_vi_period)rt0+=t-due;   /* fell far behind (load): don't race to catch up */
  g_vi_tb=t;g_vi_cnt++;hw_vi_tick();}
 vt_resched();}
void rt_det_idle(void){if(g_vt<g_vt_evt)g_vt=g_vt_evt;g_irq=1;}
void rt_poll(Ctx*c){if(g_det)det_events();if(in_irq||!(c->msr&0x8000u))return;g_irq=0;
 if(dec_armed&&rt_gtb()>=dec_deadline){dec_armed=0;g_dec_fires++;deliver(c,8);}
 if(hw_pending()){uint64_t t0=rt_tb();deliver(c,4);uint64_t d=rt_tb()-t0;g_irq_tb+=d;if(d>g_irq_max)g_irq_max=d;}}
void hw_tick_ms(void);volatile uint64_t g_vi_period=60750000/60;volatile LONG g_vi_req;volatile uint64_t g_vi_tb;volatile uint32_t g_vi_cnt;volatile int g_vi_ext;
volatile uint32_t g_busy_s,g_all_s;static int is_idle(uint32_t f){return f==0x80247330u||f==0x80242FB4u||f==0x80247328u||f==0x8024B3FCu||f==0x801F97E0u||f==0x80242F58u||f==0x80247344u||f==0x80242714u||f==0x802426E8u;}
static void tick_sleep(void){static HANDLE tm;static int init;if(!init){init=1;tm=CreateWaitableTimerExW(0,0,0x2/*HIGH_RESOLUTION*/,0x1F0003);SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_TIME_CRITICAL);}
 if(tm){LARGE_INTEGER d;d.QuadPart=-10000;if(SetWaitableTimer(tm,&d,0,0,0,0)){WaitForSingleObject(tm,INFINITE);return;}}Sleep(1);}
static DWORD WINAPI timer_thread(LPVOID p){(void)p;timeBeginPeriod(1);uint64_t next=rt_tb(),ms=rt_tb();for(;;){tick_sleep();{uint64_t t=rt_tb();while(t-ms>=60750){ms+=60750;if(!g_det)hw_tick_ms();}}{extern volatile uint32_t g_lastfn;g_all_s++;if(!is_idle(g_lastfn))g_busy_s++;}if(!g_det){g_irq=1;rt_wake();}
 uint64_t t=rt_tb();if(g_det){}else if(g_vi_ext){if(InterlockedExchange(&g_vi_req,0)){g_vi_tb=t;g_vi_cnt++;hw_vi_tick();}next=t+g_vi_period;}else if(t>=next){g_vi_tb=next;g_vi_cnt++;next+=g_vi_period;if(t>next+g_vi_period)next=t;hw_vi_tick();}}}
void os_init(void){g_det=getenv("TVC_DET")!=0;if(g_det)fprintf(stderr,"[det] deterministic mode\n");{NT_TIB*t=(NT_TIB*)NtCurrentTeb();th[0].lo=t->StackLimit;th[0].hi=t->StackBase;}th[0].c=0;nth=1;cur=0;CreateThread(0,0,timer_thread,0,0,0);}
void os_set_main_ctx(Ctx*c){th[0].c=c;g_curc=c;}
/* DSP: no microcode execution; report tasks as booted immediately (audio is replaced natively later). */
void hle_DSPAddTask(Ctx*c){uint32_t t=c->r[3],cb=ld32(t+0x28);fprintf(stderr,"[dsp] AddTask %08X init_cb=%08X\n",t,cb);
 if(cb){Ctx s=*c;c->r[3]=t;rt_call(c,cb);*c=s;}c->r[3]=t;}
void os_dump(void){for(int i=0;i<nth;i++){Ctx*c=th[i].c;if(!c)continue;fprintf(stderr,"[os] fiber %d%s sp=%08X lr=%08X stack:",i,i==cur?"*":"",c->r[1],c->lr);
 uint32_t sp=c->r[1];for(int k=0;k<10&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}}

/* ---- snapshots (rollback) ----
   MEM1/MEM2 are write-protected after each snapshot; the first write to a page (any thread) marks it dirty (st_veh).
   A snapshot stores, for every page dirtied since the previous one, its previous contents (undo log) plus the small state:
   HLE modules, HW registers, CPU contexts and guest thread stacks (restored from a helper stack). Ring of NS frames. */
typedef void(*STF)(void*,size_t);void hw_state(STF);void si_state(STF);void ax_state(STF);void gx_state(STF);void gx_drain(void);
#define NS 12
#define NPG (6144+16384)
typedef struct{uint32_t frame;int valid;uint8_t*sm;size_t slen,scap;uint32_t*pg;uint8_t*pd;int np,pcap;}SN;
static SN sn[NS];static int sn_new=-1;static Th helper;static volatile int st_op,st_resumed;static SN*cur_sn;static size_t spos;
static uint8_t*shadow;static volatile int st_track;static uint8_t dirty[NPG];static uint32_t dlist[NPG];static volatile LONG nd;static SRWLOCK dl=SRWLOCK_INIT;
uint64_t g_st_save_tb,g_st_load_tb;uint32_t g_st_pages;
static uint8_t*pg_ptr(int p){return p<6144?MP(0x80000000u+((uint32_t)p<<12)):MP(0x90000000u+((uint32_t)(p-6144)<<12));}
static void pg_prot(int p,DWORD pr){DWORD o;if(p<6144){uint32_t off=(uint32_t)p<<12;VirtualProtect(MP(0x80000000u+off),4096,pr,&o);VirtualProtect(MP(0xC0000000u+off),4096,pr,&o);VirtualProtect(MP(off),4096,pr,&o);}
 else{uint32_t off=(uint32_t)(p-6144)<<12;VirtualProtect(MP(0x90000000u+off),4096,pr,&o);VirtualProtect(MP(0xD0000000u+off),4096,pr,&o);}}
static void prot_all(DWORD pr){DWORD o;VirtualProtect(MP(0x80000000u),24u<<20,pr,&o);VirtualProtect(MP(0xC0000000u),24u<<20,pr,&o);VirtualProtect(MP(0),24u<<20,pr,&o);
 VirtualProtect(MP(0x90000000u),64u<<20,pr,&o);VirtualProtect(MP(0xD0000000u),64u<<20,pr,&o);}
static int pg_of(uint32_t g){if(g>=0x80000000u&&g<0x81800000u)return (int)((g-0x80000000u)>>12);if(g>=0xC0000000u&&g<0xC1800000u)return (int)((g-0xC0000000u)>>12);if(g<0x01800000u)return (int)(g>>12);
 if(g>=0x90000000u&&g<0x94000000u)return 6144+(int)((g-0x90000000u)>>12);if(g>=0xD0000000u&&g<0xD4000000u)return 6144+(int)((g-0xD0000000u)>>12);return -1;}
static void mark(int p){AcquireSRWLockExclusive(&dl);if(!dirty[p]){dirty[p]=1;dlist[nd++]=(uint32_t)p;pg_prot(p,PAGE_READWRITE);}ReleaseSRWLockExclusive(&dl);}
static LONG WINAPI st_veh(EXCEPTION_POINTERS*e){EXCEPTION_RECORD*r=e->ExceptionRecord;if(!st_track||r->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION||r->ExceptionInformation[0]!=1)return EXCEPTION_CONTINUE_SEARCH;
 uint64_t a=r->ExceptionInformation[1];if(a<(uint64_t)g_mem||a>=(uint64_t)g_mem+0x100000000ull)return EXCEPTION_CONTINUE_SEARCH;int p=pg_of((uint32_t)(a-(uint64_t)g_mem));if(p<0)return EXCEPTION_CONTINUE_SEARCH;
 mark(p);return EXCEPTION_CONTINUE_EXECUTION;}
/* host code about to write guest memory with the kernel (fread): make the pages writable and dirty first */
void st_touch(uint32_t g,uint32_t n){if(!st_track||!n)return;for(uint32_t a=g&~4095u;a<g+n;a+=4096){int p=pg_of(a);if(p>=0&&!dirty[p])mark(p);}}
static void put(void*p,size_t n){SN*e=cur_sn;if(e->slen+n>e->scap){e->scap=(e->slen+n)*5/4+(64<<10);e->sm=realloc(e->sm,e->scap);}memcpy(e->sm+e->slen,p,n);e->slen+=n;}
static void get(void*p,size_t n){memcpy(p,cur_sn->sm+spos,n);spos+=n;}
static void os_state(STF f){f(th,sizeof th);f(&nth,sizeof nth);f(&cur,sizeof cur);f(mp,sizeof mp);f(&nmp,sizeof nmp);f(in_irq_,sizeof in_irq_);f(&dec_deadline,8);f(&dec_armed,4);
 f((void*)&g_irq,4);f(&g_vt,8);f(&g_vt_evt,8);f(&vt_vi,8);f(&vt_ms,8);f(&vt_nvi,4);}   /* rt0 (real-time pacing origin) is not game state: after a load the VIs run unpaced until caught up */
static void st_small(STF f){os_state(f);hw_state(f);si_state(f);ax_state(f);gx_state(f);f(MP(0xCC000000u),0x10000);f(MP(0xCD000000u),0x10000);f(MP(0xE0000000u),0x4000);
 for(int i=0;i<nth;i++){if(th[i].c)f(th[i].c,sizeof(Ctx));if(th[i].sp)f(th[i].sp,(size_t)(th[i].hi-(uint8_t*)th[i].sp));}}
static void st_helper(void*a){(void)a;for(;;){if(st_op==1){cur_sn->slen=0;st_small(put);}else{spos=0;st_small(get);st_resumed=1;g_curc=th[cur].c;g_curfi=cur;}
  teb_stack(th[cur].lo,th[cur].hi);fib_switch(&helper.sp,th[cur].sp);}}
static void st_enter(void){if(!helper.sp){helper.entry=st_helper;fib_new(&helper,1u<<20);}teb_stack(helper.lo,helper.hi);fib_switch(&th[cur].sp,helper.sp);}
/* snapshot of the state at this point, labelled 'frame'; returns 1 when execution comes back here through st_load */
int st_save(uint32_t frame){uint64_t t0=rt_tb();gx_drain();
 if(!st_track){shadow=malloc((size_t)NPG<<12);if(!shadow){fprintf(stderr,"[st] no memory\n");ExitProcess(5);}memcpy(shadow,MP(0x80000000u),24u<<20);memcpy(shadow+(24u<<20),MP(0x90000000u),64u<<20);
  AddVectoredExceptionHandler(1,st_veh);nd=0;memset(dirty,0,sizeof dirty);prot_all(PAGE_READONLY);st_track=1;}
 int k=(sn_new+1)%NS;SN*e=&sn[k];e->np=0;
 AcquireSRWLockExclusive(&dl);int n=nd;
 if(e->pcap<n){e->pcap=n+256;e->pg=realloc(e->pg,e->pcap*4);e->pd=realloc(e->pd,(size_t)e->pcap<<12);}
 for(int i=0;i<n;i++){uint32_t p=dlist[i];e->pg[i]=p;memcpy(e->pd+((size_t)i<<12),shadow+((size_t)p<<12),4096);memcpy(shadow+((size_t)p<<12),pg_ptr((int)p),4096);dirty[p]=0;}
 for(int i=0;i<n;i++)pg_prot((int)dlist[i],PAGE_READONLY);e->np=n;nd=0;ReleaseSRWLockExclusive(&dl);
 e->frame=frame;e->valid=1;sn_new=k;cur_sn=e;st_op=1;g_st_pages=(uint32_t)n;g_st_save_tb+=rt_tb()-t0;st_enter();int r=st_resumed;st_resumed=0;return r;}
/* back to the snapshot labelled 'frame' (must be one of the last NS); does not return */
int st_have(uint32_t frame){for(int i=0;i<NS;i++)if(sn[i].valid&&sn[i].frame==frame)return 1;return 0;}
void st_load(uint32_t frame){uint64_t t0=rt_tb();int g=-1;for(int i=0;i<NS;i++)if(sn[i].valid&&sn[i].frame==frame)g=i;if(g<0||!st_track)return;gx_drain();
 AcquireSRWLockExclusive(&dl);
 for(int i=0;i<nd;i++){uint32_t p=dlist[i];memcpy(pg_ptr((int)p),shadow+((size_t)p<<12),4096);pg_prot((int)p,PAGE_READONLY);dirty[p]=0;}nd=0;     /* back to the newest snapshot */
 for(int k=sn_new;k!=g;k=(k+NS-1)%NS){SN*e=&sn[k];for(int i=e->np-1;i>=0;i--){uint32_t p=e->pg[i];pg_prot((int)p,PAGE_READWRITE);memcpy(pg_ptr((int)p),e->pd+((size_t)i<<12),4096);pg_prot((int)p,PAGE_READONLY);memcpy(shadow+((size_t)p<<12),e->pd+((size_t)i<<12),4096);}e->valid=0;}
 ReleaseSRWLockExclusive(&dl);sn_new=g;cur_sn=&sn[g];st_op=2;g_st_load_tb+=rt_tb()-t0;st_enter();}
volatile int g_noshow;
void os_pace_delay(uint64_t tb){rt0+=tb;}   /* netplay time sync: slow down this side */
