void rt_wake(void);
/* OS-level HLE: guest threads on our own stack switching, interrupt/decrementer delivery, timers. */
#include "ppc.h"
#include "region.h"
#include <stdio.h>
#include <windows.h>
volatile int g_irq;
uint32_t hw_pending(void);             /* hw.c: PI INTSR & mask */
void hw_vi_tick(void);
/* guest threads run on our own stack switching (upstream c3b0776, not Win32 fibers) so their stacks can be saved and
   restored (rollback). A slot's host allocations (stack lo..hi, Ctx c) are made once and never freed: a thread the game
   re-creates (hook_OSCreateThread) leaves its slot free (ctx 0) and the next new thread restarts in it on the same stack
   (upstream f0e4a21). So a slot's stack memory always exists once allocated; what a snapshot restores is which guest
   thread runs in a slot (ctx), where its host stack is parked (sp) and the bindings (rollback state, os_state_blobs). */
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
/* layout of a parked thread's switch frame at its saved sp (written by fib_switch, or by fib_new/fib_reset for a thread
   that has not run yet): xmm6-15 (+0..+159), r15 r14 r13 r12 rsi rdi rbp rbx (+168..+224), return address (+232) */
#define FS_R15 168
#define FS_RBP 216
#define FS_RBX 224
#define FS_RET 232
#define FS_SIZE 240
static void teb_stack(uint8_t*lo,uint8_t*hi){NT_TIB*t=(NT_TIB*)NtCurrentTeb();t->StackBase=hi;t->StackLimit=lo;}
static void fib_reset(Th*t){uint64_t*sp=(uint64_t*)(t->hi-256);memset(sp,0,256);sp[FS_RET/8]=(uint64_t)(void*)fib_start;sp[FS_RBX/8]=(uint64_t)t;sp[FS_RBP/8]=(uint64_t)(void*)t->entry;t->sp=sp;}
static void fib_new(Th*t,size_t size){uint8_t*m=VirtualAlloc(0,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);if(!m){fprintf(stderr,"fiber stack\n");ExitProcess(4);}
 t->lo=m;t->hi=m+size;fib_reset(t);}
void fiber_main(void*p);
void fiber_main(void*p){Th*t=p;uint32_t pc=ld32(t->ctx+0x198);rt_call(t->c,pc);rt_call(t->c,t->c->lr);
 fprintf(stderr,"thread fiber returned past exit\n");ExitProcess(3);}
Ctx*g_curc;int g_curfi;
static void switch_to(int i){if(i==cur)return;int o=cur;cur=i;g_curc=th[i].c;g_curfi=i;teb_stack(th[i].lo,th[i].hi);fib_switch(&th[o].sp,th[i].sp);}
/* ---- HLE entry points ---- */
void hle_OSSaveContext(Ctx*c){uint32_t x=c->r[3];bind_cur(x);st32(x+4,c->r[1]);st32(x+8,c->r[2]);st32(x+0x34,c->r[13]);st32(x+0x84,c->lr);c->r[3]=0;}
static int in_irq_[64];static int nlive=1;
/* thread generation: bumped whenever a slot starts a new guest thread (new slot or restart in a free one) and when a
   thread is retired (hook_OSCreateThread). A snapshot holds, per slot, the guest thread, its parked host stack and its
   context; state.c refuses a load when this differs from the save's value, so a load never writes a stack back into a
   slot that runs another thread now (or ran one in between). */
static uint32_t fib_gen;uint32_t os_fiber_gen(void){return fib_gen;}
void hle_OSLoadContext(Ctx*c){uint32_t x=c->r[3];st16(x+0x1A2,ld16(x+0x1A2)&~2u);int i=find(x);
 if(i==cur)return;
 if(i<0){int re=-1;for(int k=1;k<nth;k++)if(!th[k].ctx&&th[k].lo&&k!=cur){re=k;break;}   /* reuse the stack of a thread the game re-created */
  if(re<0){if(nth==64){fprintf(stderr,"too many threads\n");ExitProcess(4);}re=nth++;}
  i=re;th[i].ctx=x;ctxbind(x,i);if(!th[i].c)th[i].c=_aligned_malloc(sizeof(Ctx),64);memset(th[i].c,0,sizeof(Ctx));load_ctx(th[i].c,x);th[i].entry=fiber_main;
  int fresh=!th[i].lo;if(fresh)fib_new(&th[i],2u<<20);else fib_reset(&th[i]);   /* a slot above nth may still own its stack (a snapshot load lowered nth) */
  in_irq_[i]=0;nlive++;fib_gen++;
  fprintf(stderr,"[os] %s thread %d (%d live) ctx=%08X pc=%08X sp=%08X cur=%d curctx=%08X\n",fresh?"new":"restart",i,nlive,x,ld32(x+0x198),ld32(x+4),cur,th[cur].ctx);}
 switch_to(i);}
/* OSCreateThread (hle.txt hook, runs before the original) on a context that already ran (the THP player re-creates its
   threads for every movie): retire the old native thread, so the next OSLoadContext starts the new one from its entry
   point (in a free slot, reusing a stack) instead of resuming the old one where it stopped */
void hook_OSCreateThread(Ctx*c){uint32_t x=c->r[3];int i=find(x);if(i<0||i==cur)return;
 if(i==0){unbind(x);return;}   /* the main thread's slot is never retired */
 fprintf(stderr,"[os] retire thread %d ctx=%08X (thread re-created)\n",i,x);
 th[i].ctx=0;in_irq_[i]=0;nlive--;fib_gen++;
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
volatile uint32_t g_busy_s,g_all_s;static int is_idle(uint32_t f){for(int i=0;i<9;i++)if(f==g_region->idle[i])return 1;return 0;}
void hr_sleep(double);
/* 1 ms tick on a high-resolution timer (hrtime.c): keeps its rate when the window is in the background */
static DWORD WINAPI timer_thread(LPVOID p){(void)p;uint64_t next=rt_tb(),ms=rt_tb();for(;;){hr_sleep(1.0);{uint64_t t=rt_tb();while(t-ms>=60750){ms+=60750;hw_tick_ms();}}{extern volatile uint32_t g_lastfn;g_all_s++;if(!is_idle(g_lastfn))g_busy_s++;}g_irq=1;rt_wake();
 uint64_t t=rt_tb();if(g_vi_ext){if(InterlockedExchange(&g_vi_req,0)){g_vi_tb=t;g_vi_cnt++;hw_vi_tick();}next=t+g_vi_period;}else if(t>=next){g_vi_tb=next;g_vi_cnt++;next+=g_vi_period;if(t>next+g_vi_period)next=t;hw_vi_tick();}}}
/* the main thread is slot 0 on the process stack (its bounds from the TEB); det: no timer thread, events run on the CPU thread (det.c) */
void os_init(void){{NT_TIB*t=(NT_TIB*)NtCurrentTeb();th[0].lo=t->StackLimit;th[0].hi=t->StackBase;}th[0].c=0;nth=1;cur=0;if(g_det){det_resched();return;}CreateThread(0,0,timer_thread,0,0,0);}
void os_set_main_ctx(Ctx*c){th[0].c=c;g_curc=c;}
/* DSP: no microcode execution; report tasks as booted immediately (audio is replaced natively later). */
void hle_DSPAddTask(Ctx*c){uint32_t t=c->r[3],cb=ld32(t+0x28);fprintf(stderr,"[dsp] AddTask %08X init_cb=%08X\n",t,cb);
 if(cb){Ctx s=*c;c->r[3]=t;rt_call(c,cb);*c=s;}c->r[3]=t;}
void os_dump(void){for(int i=0;i<nth;i++){Ctx*c=th[i].c;if(!c)continue;fprintf(stderr,"[os] thread %d%s sp=%08X lr=%08X stack:",i,i==cur?"*":"",c->r[1],c->lr);
 uint32_t sp=c->r[1];for(int k=0;k<10&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(stderr," %08X",ld32(sp+4));sp=ld32(sp);}fprintf(stderr,"\n");}}

/* side stacks (np_game.c: the netplay session runs on a host stack of its own while the guest is parked at a frame top):
   entered from the running guest thread and left back to it with the same stack switching as guest threads, so the guest
   thread's state stays where os.c keeps it (its stack and TEB bounds) and no Win32 fiber is involved */
typedef struct{Th t;void*ret_sp;uint8_t*ret_lo,*ret_hi;void(*fn)(void*);void*arg;}OsSide;
static void side_main(void*p){OsSide*s=p;s->fn(s->arg);fprintf(stderr,"[os] side stack returned\n");ExitProcess(3);}
void*os_side_new(void(*fn)(void*),void*arg,size_t size){OsSide*s=calloc(1,sizeof*s);if(!s)return 0;s->fn=fn;s->arg=arg;s->t.entry=side_main;fib_new(&s->t,size);return s;}
void os_side_enter(void*p){OsSide*s=p;s->ret_lo=th[cur].lo;s->ret_hi=th[cur].hi;teb_stack(s->t.lo,s->t.hi);fib_switch(&s->ret_sp,s->t.sp);}
void os_side_leave(void*p){OsSide*s=p;teb_stack(s->ret_lo,s->ret_hi);fib_switch(&s->t.sp,s->ret_sp);}
/* ---- rollback (state.c) accessors ---- */
int os_nth(void){return nth;}int os_cur(void){return cur;}Ctx*os_fiber_ctx(int i){return th[i].c;}
/* a parked thread with a host stack to keep: not the running one, a live guest thread (slot 0 always is), allocated */
int os_thread_parked(int i,uint8_t**sp,uint8_t**lo,uint8_t**hi){if(i<0||i>=nth||i==cur||!th[i].lo||!th[i].sp||(i&&!th[i].ctx))return 0;
 if(sp)*sp=th[i].sp;if(lo)*lo=th[i].lo;if(hi)*hi=th[i].hi;return 1;}
/* thread layout check (state.c, once): every parked thread's saved sp lies inside its stack with room for the switch frame,
   and the frame's return address is code of this exe (fib_switch's caller, or fib_start for a thread that has not run) */
int os_thread_check(char*why,size_t n){HMODULE m=GetModuleHandleA(0);IMAGE_NT_HEADERS*nt=(IMAGE_NT_HEADERS*)((uint8_t*)m+((IMAGE_DOS_HEADER*)m)->e_lfanew);
 uint64_t img=(uint64_t)m,isz=nt->OptionalHeader.SizeOfImage;int k=0;
 for(int i=0;i<nth;i++){uint8_t*sp,*lo,*hi;if(!os_thread_parked(i,&sp,&lo,&hi))continue;k++;
  if(sp<lo||sp+FS_SIZE>hi||((uint64_t)sp&7)){snprintf(why,n,"thread %d: sp %p not in its stack [%p,%p)",i,(void*)sp,(void*)lo,(void*)hi);return 0;}
  uint64_t ret=*(uint64_t*)(sp+FS_RET);if(ret<img||ret>=img+isz){snprintf(why,n,"thread %d: switch frame return %llx outside tvc.exe",i,(unsigned long long)ret);return 0;}}
 snprintf(why,n,"%d parked threads, current %d",k,cur);return 1;}
/* the parked thread's host registers for unwinding its call chain (Rip = the switch frame's return address, Rsp above it) */
int os_thread_context(int i,CONTEXT*c){uint8_t*sp;if(!os_thread_parked(i,&sp,0,0))return 0;memset(c,0,sizeof*c);const uint64_t*f=(const uint64_t*)sp;
 c->R15=f[FS_R15/8];c->R14=f[FS_R15/8+1];c->R13=f[FS_R15/8+2];c->R12=f[FS_R15/8+3];c->Rsi=f[FS_R15/8+4];c->Rdi=f[FS_R15/8+5];c->Rbp=f[FS_RBP/8];c->Rbx=f[FS_RBX/8];
 c->Rip=f[FS_RET/8];c->Rsp=(uint64_t)(sp+FS_SIZE);c->ContextFlags=CONTEXT_CONTROL|CONTEXT_INTEGER;return 1;}
/* Thread table in a snapshot: per slot only the guest thread (ctx), its parked sp and entry; the host allocations (lo, hi,
   c) are the slot's own for good and stay as they are, so a load can lower nth or free a slot without losing them. */
typedef struct{uint32_t ctx;void*sp;void(*entry)(void*);}ThS;
#define OSB_THS (64*sizeof(ThS))
void os_state_blobs(void(*cb)(void*,size_t)){static ThS s[64];for(int i=0;i<64;i++){s[i].ctx=th[i].ctx;s[i].sp=th[i].sp;s[i].entry=th[i].entry;}
 cb(s,sizeof s);for(int i=0;i<64;i++){th[i].ctx=s[i].ctx;th[i].sp=s[i].sp;th[i].entry=s[i].entry;}
 cb(&nth,sizeof nth);cb(&cur,sizeof cur);cb(mp,sizeof mp);cb(&nmp,sizeof nmp);cb(in_irq_,sizeof in_irq_);cb(&nlive,sizeof nlive);cb(&dec_deadline,sizeof dec_deadline);cb(&dec_armed,sizeof dec_armed);}

/* ---- upstream's snapshot core (st_save / st_load: net.c with TVC_UPSTREAM_ONLINE=ON, TVC_RBTEST / TVC_STTEST in si.c) ----
   Kept for easy merges; this runtime's rollback is state.c (much cheaper saves and loads). si.c does not run the tests
   while state.c is in use, so only one of them ever hooks the frame.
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
int st_active(void){return st_track;}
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
/* threads + decrementer (os_state_blobs) and det mode's clock (det.c DetState; vt, VI/ms schedule, pending irq) */
static void os_state(STF f){os_state_blobs(f);int ld=f==get;DetState d;if(!ld)det_state_get(&d);f(&d,sizeof d);if(ld)det_state_set(&d);}
static void st_small(STF f){os_state(f);hw_state(f);si_state(f);ax_state(f);gx_state(f);f(MP(0xCC000000u),0x10000);f(MP(0xCD000000u),0x10000);f(MP(0xE0000000u),0x4000);
 for(int i=0;i<nth;i++){if(th[i].c)f(th[i].c,sizeof(Ctx));if(th[i].sp&&th[i].lo)f(th[i].sp,(size_t)(th[i].hi-(uint8_t*)th[i].sp));}}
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
volatile int g_noshow;   /* upstream net.c's resimulation flag (render.c, ax.c); this runtime's is g_resim (det.c) */
void os_pace_delay(uint64_t tb){det_pace_slow(tb/60750.0);}   /* upstream net.c time sync: slow down this side */
