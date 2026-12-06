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
void fiber_main(void*p);
void fiber_main(void*p){Th*t=p;uint32_t pc=ld32(t->ctx+0x198);rt_call(t->c,pc);rt_call(t->c,t->c->lr);
 fprintf(stderr,"thread fiber returned past exit\n");ExitProcess(3);}
Ctx*g_curc;int g_curfi;
static void switch_to(int i){if(i==cur)return;int o=cur;cur=i;g_curc=th[i].c;g_curfi=i;teb_stack(th[i].lo,th[i].hi);fib_switch(&th[o].sp,th[i].sp);}
/* ---- HLE entry points ---- */
void hle_OSSaveContext(Ctx*c){uint32_t x=c->r[3];bind_cur(x);st32(x+4,c->r[1]);st32(x+8,c->r[2]);st32(x+0x34,c->r[13]);st32(x+0x84,c->lr);c->r[3]=0;}
void hle_OSLoadContext(Ctx*c){uint32_t x=c->r[3];st16(x+0x1A2,ld16(x+0x1A2)&~2u);int i=find(x);
 if(i==cur)return;
 if(i<0){if(nth==64){fprintf(stderr,"too many threads\n");ExitProcess(4);}
  fprintf(stderr,"[os] new fiber ctx=%08X pc=%08X sp=%08X cur=%d curctx=%08X\n",x,ld32(x+0x198),ld32(x+4),cur,th[cur].ctx);i=nth++;th[i].ctx=x;ctxbind(x,i);th[i].c=_aligned_malloc(sizeof(Ctx),64);memset(th[i].c,0,sizeof(Ctx));load_ctx(th[i].c,x);
  th[i].entry=fiber_main;fib_new(&th[i],2u<<20);}
 switch_to(i);}
void hook_OSCreateThread(Ctx*c){if(find(c->r[3])!=cur)unbind(c->r[3]);}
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
  if(t+2*g_vi_period<due)due=t;while((t=rt_tb())<due){if(due-t>121500)Sleep(1);else YieldProcessor();}if(t>due+6*g_vi_period)rt0+=t-due;   /* fell far behind (load): don't race to catch up */
  g_vi_tb=t;g_vi_cnt++;hw_vi_tick();}
 vt_resched();}
void rt_det_idle(void){if(g_vt<g_vt_evt)g_vt=g_vt_evt;g_irq=1;}
void rt_poll(Ctx*c){if(g_det)det_events();if(in_irq||!(c->msr&0x8000u))return;g_irq=0;
 if(dec_armed&&rt_gtb()>=dec_deadline){dec_armed=0;g_dec_fires++;deliver(c,8);}
 if(hw_pending()){uint64_t t0=rt_tb();deliver(c,4);uint64_t d=rt_tb()-t0;g_irq_tb+=d;if(d>g_irq_max)g_irq_max=d;}}
void hw_tick_ms(void);volatile uint64_t g_vi_period=60750000/60;volatile LONG g_vi_req;volatile uint64_t g_vi_tb;volatile uint32_t g_vi_cnt;volatile int g_vi_ext;
volatile uint32_t g_busy_s,g_all_s;static int is_idle(uint32_t f){return f==0x80247330u||f==0x80242FB4u||f==0x80247328u||f==0x8024B3FCu||f==0x801F97E0u||f==0x80242F58u||f==0x80247344u||f==0x80242714u||f==0x802426E8u;}
static DWORD WINAPI timer_thread(LPVOID p){(void)p;timeBeginPeriod(1);uint64_t next=rt_tb(),ms=rt_tb();for(;;){Sleep(1);{uint64_t t=rt_tb();while(t-ms>=60750){ms+=60750;if(!g_det)hw_tick_ms();}}{extern volatile uint32_t g_lastfn;g_all_s++;if(!is_idle(g_lastfn))g_busy_s++;}if(!g_det){g_irq=1;rt_wake();}
 uint64_t t=rt_tb();if(g_det){}else if(g_vi_ext){if(InterlockedExchange(&g_vi_req,0)){g_vi_tb=t;g_vi_cnt++;hw_vi_tick();}next=t+g_vi_period;}else if(t>=next){g_vi_tb=next;g_vi_cnt++;next+=g_vi_period;if(t>next+g_vi_period)next=t;hw_vi_tick();}}}
void os_init(void){g_det=getenv("TVC_DET")!=0;if(g_det)fprintf(stderr,"[det] deterministic mode\n");{NT_TIB*t=(NT_TIB*)NtCurrentTeb();th[0].lo=t->StackLimit;th[0].hi=t->StackBase;}th[0].c=0;nth=1;cur=0;CreateThread(0,0,timer_thread,0,0,0);}
void os_set_main_ctx(Ctx*c){th[0].c=c;g_curc=c;}
/* DSP: no microcode execution; report tasks as booted immediately (audio is replaced natively later). */
void hle_DSPAddTask(Ctx*c){uint32_t t=c->r[3],cb=ld32(t+0x28);fprintf(stderr,"[dsp] AddTask %08X init_cb=%08X\n",t,cb);
 if(cb){Ctx s=*c;c->r[3]=t;rt_call(c,cb);*c=s;}c->r[3]=t;}
void os_dump(void){for(int i=0;i<nth;i++){Ctx*c=th[i].c;if(!c)continue;fprintf(stderr,"[os] fiber %d%s sp=%08X lr=%08X stack:",i,i==cur?"*":"",c->r[1],c->lr);
 uint32_t sp=c->r[1];for(int k=0;k<10&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}}

/* ---- snapshots (rollback): guest memory + CPU contexts + thread stacks + HLE state, taken and restored from a helper stack ---- */
typedef void(*STF)(void*,size_t);void hw_state(STF);void si_state(STF);void ax_state(STF);void gx_state(STF);
static Th helper;static volatile int st_op,st_resumed;static uint8_t*sbuf;static size_t scap,slen,spos;
static void put(void*p,size_t n){if(slen+n>scap){scap=(slen+n)*5/4+(1<<20);sbuf=realloc(sbuf,scap);if(!sbuf){fprintf(stderr,"snapshot memory\n");ExitProcess(5);}}memcpy(sbuf+slen,p,n);slen+=n;}
static void get(void*p,size_t n){memcpy(p,sbuf+spos,n);spos+=n;}
static void os_state(STF f){f(th,sizeof th);f(&nth,sizeof nth);f(&cur,sizeof cur);f(mp,sizeof mp);f(&nmp,sizeof nmp);f(in_irq_,sizeof in_irq_);f(&dec_deadline,8);f(&dec_armed,4);
 f((void*)&g_irq,4);f(&g_vt,8);f(&g_vt_evt,8);f(&vt_vi,8);f(&vt_ms,8);f(&rt0,8);f(&vt_nvi,4);}
static void st_blocks(STF f){os_state(f);hw_state(f);si_state(f);ax_state(f);gx_state(f);
 f(MP(0x80000000u),24u<<20);f(MP(0x90000000u),64u<<20);f(MP(0xCC000000u),0x10000);f(MP(0xCD000000u),0x10000);f(MP(0xE0000000u),0x4000);
 for(int i=0;i<nth;i++){if(th[i].c)f(th[i].c,sizeof(Ctx));if(th[i].sp)f(th[i].sp,(size_t)(th[i].hi-(uint8_t*)th[i].sp));}}
static void st_helper(void*a){(void)a;for(;;){if(st_op==1){slen=0;st_blocks(put);}else{spos=0;st_blocks(get);st_resumed=1;g_curc=th[cur].c;g_curfi=cur;}
  teb_stack(th[cur].lo,th[cur].hi);fib_switch(&helper.sp,th[cur].sp);}}
static void st_enter(void){if(!helper.sp){helper.entry=st_helper;fib_new(&helper,1u<<20);}teb_stack(helper.lo,helper.hi);fib_switch(&th[cur].sp,helper.sp);}
int st_save(void){st_op=1;st_enter();int r=st_resumed;st_resumed=0;return r;}   /* 1 = execution resumed here from st_load */
void st_load(void){if(!slen)return;st_op=2;st_enter();}
