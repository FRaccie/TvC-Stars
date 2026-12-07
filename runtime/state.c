/* Rollback save/load state (see state.h). */
#include "ppc.h"
#include "state.h"
#include "det.h"
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <emmintrin.h>

_Alignas(64) uint8_t g_dirty[0x20000000u>>DIRTY_SHIFT];   /* 2 MB, committed lazily: only the MEM1/MEM2 parts are touched */

/* tracked physical page ranges: MEM1 phys 0x00000000-0x01800000, MEM2 phys 0x10000000-0x14000000 */
#define PG 4096u
#define M1_PAGES (0x01800000u/PG)
#define M2_FIRST (0x10000000u/PG)
#define M2_PAGES (0x04000000u/PG)
static uint8_t*host_page(uint32_t p){return p<M1_PAGES?MP(0x80000000u+p*PG):MP(0x90000000u+(p-M2_FIRST)*PG);}
static uint8_t*shadow1,*shadow2;
static uint8_t*shadow_page(uint32_t p){return p<M1_PAGES?shadow1+(size_t)p*PG:shadow2+(size_t)(p-M2_FIRST)*PG;}
#define FOR_PAGES(p) for(uint32_t p=0;p<M2_FIRST+M2_PAGES;p=(p+1==M1_PAGES)?M2_FIRST:p+1)

/* ---- growable byte buffer ---- */
typedef struct{uint8_t*d;size_t n,cap;}Buf;
static void*bput(Buf*b,const void*s,size_t n){if(b->n+n>b->cap){size_t c=b->cap?b->cap:65536;while(c<b->n+n)c*=2;b->d=realloc(b->d,c);b->cap=c;}
 void*o=b->d+b->n;if(s)memcpy(o,s,n);b->n+=n;return o;}

typedef struct{int id,cur;Buf undo;Buf misc;uint32_t nundo,stackbytes,misc_core,fgen;}Slot;
static Slot slots[STATE_SLOTS];static int s_head=-1,s_count,s_nextid;   /* s_head = newest */

/* ---- external runtime state (os.c / runtime.c accessors) ---- */
int os_nth(void);int os_cur(void);Ctx*os_fiber_ctx(int i);void os_state_blobs(void(*cb)(void*,size_t));uint32_t os_fiber_gen(void);uint32_t*rt_spr_regs(void);
int os_thread_parked(int i,uint8_t**sp,uint8_t**lo,uint8_t**hi);int os_thread_check(char*why,size_t n);int st_active(void);

/* Guest threads run on os.c's own stack switching (upstream's fib_switch): a parked thread's host state is its stack from
   the saved sp (where fib_switch left its callee-saved registers and return address) up to the stack top, plus th[].sp
   in the OS blob. Slots keep their stacks for good, and the thread generation guard (state_load) refuses a load when any
   slot changed thread since the save. Checked once at the first save (os_thread_check); stack restore is off if it fails. */
static int fiber_ok=-1;
static int check_thread_layout(void){char why[160];int ok=os_thread_check(why,sizeof why);
 fprintf(stderr,"[state] thread layout %s (%s)\n",ok?"ok":"check FAILED, thread stacks are not saved",why);return ok;}
/* this runtime's rollback is in use (si.c then leaves upstream's snapshot tests TVC_RBTEST / TVC_STTEST off): state.c
   saved or loaded once, or a user of it was asked for in the environment */
static int inited;
int state_in_use(void){static int env=-1;if(env<0){const char*v[]={"TVC_SYNCTEST","TVC_STATETEST","TVC_STATEPROF","TVC_PERFSTAT_SAVE","TVC_NET","TVC_EMBER_NET"};env=0;
  for(unsigned i=0;i<sizeof v/sizeof*v;i++){const char*e=getenv(v[i]);if(e&&*e&&*e!='0')env=1;}
  if(env&&(getenv("TVC_RBTEST")||getenv("TVC_STTEST")))fprintf(stderr,"[state] TVC_RBTEST / TVC_STTEST ignored: this runtime's rollback (state.c) is in use\n");}
 return inited||env;}
/* misc state: serialize in a fixed order; load replays the same order */
static Buf*mb;static uint8_t*mp_;
static void cb_save(void*p,size_t n){bput(mb,p,n);}
static void cb_load(void*p,size_t n){memcpy(p,mp_,n);mp_+=n;}
void hw_state_blobs(void(*cb)(void*,size_t));void si_state_blobs(void(*cb)(void*,size_t));void gx_state_blobs(void(*cb)(void*,size_t),int load);void render_state_blobs(void(*cb)(void*,size_t));
extern volatile uint64_t g_vi_tb;extern volatile uint32_t g_vi_cnt;extern volatile int g_irq;
/* misc layout groups (offsets of the newest save), for synctest divergence reports */
static const char*grp_name[24];static uint32_t grp_off[24];static int ngrp;
static void grp(const char*nm,int load){if(load||!mb||ngrp>=24)return;grp_name[ngrp]=nm;grp_off[ngrp++]=(uint32_t)mb->n;}
static void ext_blobs(void(*cb)(void*,size_t),int load){ngrp=0;
 grp("os",load);os_state_blobs(cb);grp("hw",load);hw_state_blobs(cb);grp("si",load);si_state_blobs(cb);grp("gx",load);gx_state_blobs(cb,load);grp("render",load);render_state_blobs(cb);
 grp("vi/irq",load);cb((void*)&g_vi_tb,8);cb((void*)&g_vi_cnt,4);cb((void*)&g_irq,sizeof g_irq);
 grp("det",load);DetState d;if(!load)det_state_get(&d);cb(&d,sizeof d);if(load)det_state_set(&d);
 /* det_set_input overrides (netplay/scripted input) are latched by the SI at VI time; keep them with the state */
 grp("input",load);for(int p=0;p<4;p++){uint32_t v[3]={0,0,0};if(!load)v[0]=(uint32_t)det_get_input(p,&v[1],&v[2]);cb(v,sizeof v);if(load){if(v[0])det_set_input(p,v[1],v[2]);else det_clear_input(p);}}}
static int fullmisc,mmiocheck;extern uint8_t g_mmio_touched[512];static uint8_t*mmio_init;static uint64_t n_mmio_bad;
static uint8_t*mmio_blk(int k){return MP((k&0x100?0xCD000000u:0xCC000000u)+(uint32_t)(k&0xFF)*256);}
/* TVC_STATE_MMIOCHECK=1: every save checks that the register blocks it leaves out still hold their initial contents */
static void mmio_check(void){for(int k=0;k<512;k++)if(!g_mmio_touched[k]&&memcmp(mmio_blk(k),mmio_init+k*256,256)){
  if(n_mmio_bad++<16)fprintf(stderr,"[state] MMIOCHECK: untracked write in register block %08X\n",(k&0x100?0xCD000000u:0xCC000000u)+(uint32_t)(k&0xFF)*256);}}
uint64_t state_mmio_bad(void){return n_mmio_bad;}
static uint32_t misc_save(Buf*b,uint32_t*core){mb=b;b->n=0;uint32_t stk=0;if(mmiocheck)mmio_check();
 ext_blobs(cb_save,0);
 int n=os_nth();grp("nfib+ctx",0);bput(b,&n,sizeof n);
 for(int i=0;i<n;i++){Ctx*c=os_fiber_ctx(i);if(c)bput(b,c,sizeof(Ctx));}
 grp("spr",0);bput(b,rt_spr_regs(),1024*4);
 /* hw register backing (PI/VI/DSP/SI/EXI/IPC...): only the 256-byte blocks hw.c raww has ever written, the others still
    hold their initial contents (TVC_STATE_FULLMISC=1: both 64 KB windows) */
 if(fullmisc){grp("mmio CC",0);bput(b,MP(0xCC000000u),0x10000);grp("mmio CD",0);bput(b,MP(0xCD000000u),0x10000);}
 else{grp("mmio",0);bput(b,g_mmio_touched,sizeof g_mmio_touched);for(int k=0;k<512;k++)if(g_mmio_touched[k])bput(b,mmio_blk(k),256);}
 grp("locked cache",0);bput(b,MP(0xE0000000u),0x4000);                                      /* locked cache */
 *core=(uint32_t)b->n;grp("fiber stacks",0);
 /* parked threads: the live part of each stack, from just below the saved sp (fib_switch's frame) up to the stack top
    (fullmisc: the whole stack). Records [slot int][len u64][bytes], ended by slot -1 */
 if(fiber_ok){for(int i=0;i<n;i++){uint8_t*sp,*lo,*hi;if(!os_thread_parked(i,&sp,&lo,&hi))continue;
  uint8_t*from=lo;if(!fullmisc){uint8_t*l=(uint8_t*)(((uint64_t)sp-256)&~63ull);if(l>lo&&l<hi)from=l;}
  uint64_t len=(uint64_t)(hi-from);bput(b,&i,sizeof i);bput(b,&len,8);bput(b,from,len);stk+=(uint32_t)len;}}
 {int end=-1;bput(b,&end,sizeof end);}
 return stk;}
static void misc_load(Buf*b){mp_=b->d;
 ext_blobs(cb_load,1);
 int n;memcpy(&n,mp_,sizeof n);mp_+=sizeof n;
 for(int i=0;i<n;i++){Ctx*c=os_fiber_ctx(i);if(c){memcpy(c,mp_,sizeof(Ctx));mp_+=sizeof(Ctx);}}
 memcpy(rt_spr_regs(),mp_,1024*4);mp_+=1024*4;
 if(fullmisc){memcpy(MP(0xCC000000u),mp_,0x10000);mp_+=0x10000;memcpy(MP(0xCD000000u),mp_,0x10000);mp_+=0x10000;}
 else{const uint8_t*msk=mp_;mp_+=sizeof g_mmio_touched;
  for(int k=0;k<512;k++){if(msk[k]){memcpy(mmio_blk(k),mp_,256);mp_+=256;}
   else if(g_mmio_touched[k])memcpy(mmio_blk(k),mmio_init+k*256,256);}}   /* first written after that save: back to the initial contents */
 memcpy(MP(0xE0000000u),mp_,0x4000);mp_+=0x4000;
 /* thread stacks: the OS blob above has put back th[] (which thread is parked in which slot, at which sp) */
 for(;;){int i;memcpy(&i,mp_,sizeof i);mp_+=sizeof i;if(i<0)break;uint64_t len;memcpy(&len,mp_,8);mp_+=8;uint8_t*sp,*lo,*hi;
  if(os_thread_parked(i,&sp,&lo,&hi)&&len<=(uint64_t)(hi-lo))memcpy(hi-len,mp_,len);
  else fprintf(stderr,"[state] load: thread %d has no parked stack for its saved %llu bytes (skipped)\n",i,(unsigned long long)len);
  mp_+=len;}}

static int undoold;static uint64_t*seenm;static uint32_t*touched;static uint32_t lut4[256];   /* lut4: 8 dirty-block bits -> 32 line bits */
static void init(void){
 shadow1=VirtualAlloc(0,0x01800000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);shadow2=VirtualAlloc(0,0x04000000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
 if(!shadow1||!shadow2){fprintf(stderr,"[state] shadow alloc failed\n");exit(1);}
 memcpy(shadow1,MP(0x80000000u),0x01800000);memcpy(shadow2,MP(0x90000000u),0x04000000);memset(g_dirty,0,sizeof g_dirty);
 {const char*e;fullmisc=(e=getenv("TVC_STATE_FULLMISC"))&&*e&&*e!='0';mmiocheck=(e=getenv("TVC_STATE_MMIOCHECK"))&&*e&&*e!='0';undoold=(e=getenv("TVC_STATE_UNDOOLD"))&&*e&&*e!='0';}
 mmio_init=malloc(512*256);for(int k=0;k<512;k++)memcpy(mmio_init+k*256,mmio_blk(k),256);
 seenm=calloc(M1_PAGES+M2_PAGES,8);touched=malloc((M1_PAGES+M2_PAGES)*4);
 for(int b=0;b<256;b++){uint32_t m=0;for(int i=0;i<8;i++)if(b>>i&1)m|=0xFu<<(4*i);lut4[b]=m;}
 if(fiber_ok<0)fiber_ok=check_thread_layout();if(st_active())fprintf(stderr,"[state] upstream's snapshot core (st_save) is active too: TVC_RBTEST / TVC_STTEST stop now\n");inited=1;}

static uint32_t last_dirty;
/* undo record: page index (4), mask of changed 64-byte lines (8), then the old shadow contents of those lines.
   Line granularity: a frame typically changes a few lines of most dirty pages, so only those are copied (twice). */
#define LN 64u
static inline int line_differs(const uint8_t*a,const uint8_t*b){const uint64_t*x=(const uint64_t*)a,*y=(const uint64_t*)b;uint64_t d=0;
 for(int i=0;i<8;i++)d|=x[i]^y[i];return d!=0;}
/* dirty map: 16 block bytes per 4 KB page (DIRTY_SHIFT 8); page_blocks = bit i set if block i of page p is marked */
#define BPP (PG>>DIRTY_SHIFT)
#define BLK (1u<<DIRTY_SHIFT)
static inline uint32_t page_blocks(uint32_t p){return (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_load_si128((const __m128i*)(g_dirty+(size_t)p*BPP)),_mm_setzero_si128()))^0xFFFFu;}
static inline uint32_t undo_rec_size(const uint8_t*q){uint64_t m;memcpy(&m,q+4,8);return 12+(uint32_t)__builtin_popcountll(m)*LN;}
static void undo_apply(const uint8_t*q){uint32_t p;uint64_t m;memcpy(&p,q,4);memcpy(&m,q+4,8);q+=12;uint8_t*h=host_page(p),*sh=shadow_page(p);
 while(m){int l=__builtin_ctzll(m);m&=m-1;memcpy(h+l*LN,q,LN);memcpy(sh+l*LN,q,LN);q+=LN;}}
int state_save(void){if(!inited)init();
 int k=(s_head+1)%STATE_SLOTS;Slot*s=&slots[k];s->undo.n=0;s->nundo=0;
 uint32_t nd=0;
 for(int r=0;r<2;r++){uint32_t p0=r?M2_FIRST:0,p1=r?M2_FIRST+M2_PAGES:M1_PAGES;
  for(uint32_t g=p0;g<p1;g+=4){const __m128i*v=(const __m128i*)(g_dirty+(size_t)g*BPP);   /* 4 pages (64 block bytes) at a time */
   __m128i o=_mm_or_si128(_mm_or_si128(_mm_load_si128(v),_mm_load_si128(v+1)),_mm_or_si128(_mm_load_si128(v+2),_mm_load_si128(v+3)));
   if(_mm_movemask_epi8(_mm_cmpeq_epi8(o,_mm_setzero_si128()))==0xFFFF)continue;
   for(uint32_t p=g;p<g+4;p++){uint32_t bm=page_blocks(p);if(!bm)continue;nd++;
    _mm_store_si128((__m128i*)(g_dirty+(size_t)p*BPP),_mm_setzero_si128());
    uint64_t lm=(uint64_t)lut4[bm&0xFF]|(uint64_t)lut4[bm>>8]<<32;   /* lines of the marked blocks */
    uint8_t*h=host_page(p),*sh=shadow_page(p);uint64_t m=0;
    while(lm){int l=__builtin_ctzll(lm);lm&=lm-1;if(line_differs(h+l*LN,sh+l*LN))m|=1ull<<l;}
    if(!m)continue;                                    /* written but unchanged: no undo needed */
    uint8_t*q=bput(&s->undo,0,12+(size_t)__builtin_popcountll(m)*LN);memcpy(q,&p,4);memcpy(q+4,&m,8);q+=12;
    while(m){int l=__builtin_ctzll(m);m&=m-1;memcpy(q,sh+l*LN,LN);memcpy(sh+l*LN,h+l*LN,LN);q+=LN;}
    s->nundo++;}}}
 last_dirty=nd;
 s->stackbytes=misc_save(&s->misc,&s->misc_core);s->cur=os_cur();s->fgen=os_fiber_gen();s->id=s_nextid++;
 s_head=k;if(s_count<STATE_SLOTS)s_count++;return s->id;}
/* ---- introspection for synctest ---- */
void state_newest_changed(void(*cb)(uint32_t addr)){if(s_head<0)return;Slot*s=&slots[s_head];uint8_t*q=s->undo.d;
 for(uint32_t i=0;i<s->nundo;i++){uint32_t p;memcpy(&p,q,4);q+=undo_rec_size(q);cb(p<M1_PAGES?0x80000000u+p*PG:0x90000000u+(p-M2_FIRST)*PG);}}
uint32_t state_newest_misc(const uint8_t**p){if(s_head<0)return 0;*p=slots[s_head].misc.d;return slots[s_head].misc_core;}
const char*state_misc_group(uint32_t off,uint32_t*goff){int g=0;for(int i=0;i<ngrp;i++)if(grp_off[i]<=off)g=i;if(goff)*goff=off-grp_off[g];return ngrp?grp_name[g]:"?";}
uint32_t state_last_dirty(void){return last_dirty;}

int state_load(int id){if(!inited||!s_count)return -1;
 /* ids are monotonic but not contiguous in the ring (a load pops newer slots, later saves get fresh ids): search */
 int k=-1;for(int i=0;i<s_count;i++){int j=(s_head-i+STATE_SLOTS)%STATE_SLOTS;if(slots[j].id==id){k=j;break;}if(slots[j].id<id)break;}
 if(k<0)return -1;if(slots[k].cur!=os_cur())return -2;
 /* a guest thread fiber was created or freed since the save: the snapshot's th[], fiber contexts and stacks describe other
    fibers (and the number of saved contexts depends on the slots in use), so nothing may be written back. Checked before
    any memory is touched; the ring is left as it was */
 if(slots[k].fgen!=os_fiber_gen()){static int logged;if(!logged){logged=1;fprintf(stderr,"[state] load refused: guest thread fiber created/freed since the save (fiber generation %u at save, %u now); further refusals not logged\n",slots[k].fgen,os_fiber_gen());}return -3;}
 /* 1: blocks written since the newest save -> back to the newest save (shadow) */
 for(int r=0;r<2;r++){uint32_t p0=r?M2_FIRST:0,p1=r?M2_FIRST+M2_PAGES:M1_PAGES;
  for(uint32_t g=p0;g<p1;g+=4){const __m128i*v=(const __m128i*)(g_dirty+(size_t)g*BPP);
   __m128i o=_mm_or_si128(_mm_or_si128(_mm_load_si128(v),_mm_load_si128(v+1)),_mm_or_si128(_mm_load_si128(v+2),_mm_load_si128(v+3)));
   if(_mm_movemask_epi8(_mm_cmpeq_epi8(o,_mm_setzero_si128()))==0xFFFF)continue;
   for(uint32_t p=g;p<g+4;p++){uint32_t bm=page_blocks(p);if(!bm)continue;_mm_store_si128((__m128i*)(g_dirty+(size_t)p*BPP),_mm_setzero_si128());
    uint8_t*h=host_page(p),*sh=shadow_page(p);while(bm){int b=__builtin_ctz(bm);bm&=bm-1;memcpy(h+b*BLK,sh+b*BLK,BLK);}}}}
 /* 2: unwind undo records k+1 .. newest. Old line contents: for every line the oldest of the popped records that holds it
    has its contents at save k, so the records are applied oldest first and a line already restored is skipped
    (TVC_STATE_UNDOOLD=1: newest first, every record in full) */
 if(undoold){
  while(slots[s_head].id>id){Slot*s=&slots[s_head];uint8_t*q=s->undo.d;
   for(uint32_t i=0;i<s->nundo;i++){undo_apply(q);q+=undo_rec_size(q);}
   s_head=(s_head-1+STATE_SLOTS)%STATE_SLOTS;s_count--;}}
 else if(s_head!=k){uint32_t nt=0;
  for(int j=(k+1)%STATE_SLOTS;;j=(j+1)%STATE_SLOTS){Slot*s=&slots[j];const uint8_t*q=s->undo.d;
   for(uint32_t i=0;i<s->nundo;i++){uint32_t p;uint64_t m;memcpy(&p,q,4);memcpy(&m,q+4,8);q+=12;
    uint32_t pc=p<M1_PAGES?p:M1_PAGES+(p-M2_FIRST);uint64_t sm=seenm[pc];if(!sm)touched[nt++]=pc;seenm[pc]=sm|m;
    uint8_t*h=host_page(p),*sh=shadow_page(p);
    if(!(m&sm)){while(m){int l=__builtin_ctzll(m);m&=m-1;memcpy(h+l*LN,q,LN);memcpy(sh+l*LN,q,LN);q+=LN;}}
    else while(m){int l=__builtin_ctzll(m);m&=m-1;if(!(sm>>l&1)){memcpy(h+l*LN,q,LN);memcpy(sh+l*LN,q,LN);}q+=LN;}}
   s_count--;if(j==s_head)break;}
  for(uint32_t i=0;i<nt;i++)seenm[touched[i]]=0;
  s_head=k;}
 misc_load(&slots[k].misc);
 return 0;}

/* ---------------- self-test / measurement ---------------- */
static uint64_t hpage(const uint8_t*p){uint64_t h=0xcbf29ce484222325ull;const uint64_t*w=(const uint64_t*)p;for(unsigned i=0;i<PG/8;i++){h^=w[i];h*=0x100000001b3ull;h^=h>>29;}return h;}
static uint64_t*phash(uint64_t*out){FOR_PAGES(p)out[p<M1_PAGES?p:M1_PAGES+(p-M2_FIRST)]=hpage(host_page(p));return out;}
static uint64_t hall(const uint64_t*ph){uint64_t h=0;for(uint32_t i=0;i<M1_PAGES+M2_PAGES;i++)h=(h^ph[i])*0x9E3779B97F4A7C15ull;return h;}
static uint32_t pidx_addr(uint32_t i){return i<M1_PAGES?0x80000000u+i*PG:0x90000000u+(i-M1_PAGES)*PG;}
static double now_ms(void){LARGE_INTEGER q,f;QueryPerformanceCounter(&q);QueryPerformanceFrequency(&f);return q.QuadPart*1000.0/f.QuadPart;}

/* ---- resim self-test (TVC_STATETEST=2): per round r (TVC_STATE_R rounds, starting at fight frame N + r*(K+M+30)):
   pass1 runs K+M normal frames from a save (no saves in between), snapshotting all of MEM1+MEM2 after K and after K+M frames; then it loads the
   save and pass2 runs the first K frames with g_resim=1 (skip draw) and the remaining M frames normally. Pages that differ
   from pass1 after the K resim frames are listed (with byte counts) and must all be gone after the M normal frames.
   Also reports wall time per normal frame vs per resim frame. Output: statetest.txt */
static void diff_report(FILE*o,const uint8_t*snap,const char*what){uint32_t np=0,nb=0,lines=0,run0=0,runn=0,runb=0;
 for(uint32_t i=0;i<=M1_PAGES+M2_PAGES;i++){int d=0;uint32_t db=0,first=0;
  if(i<M1_PAGES+M2_PAGES){const uint8_t*h=MP(pidx_addr(i)),*s=snap+(size_t)i*PG;if(memcmp(h,s,PG)){d=1;for(uint32_t k=0;k<PG;k++)if(h[k]!=s[k]){if(!db)first=k;db++;}(void)first;}}
  if(d){np++;nb+=db;if(runn&&run0+runn==i){runn++;runb+=db;}else{if(runn&&lines<80){fprintf(o,"    %08X..%08X  %u pages  %u bytes\n",pidx_addr(run0),pidx_addr(run0+runn-1)+PG-1,runn,runb);lines++;}run0=i;runn=1;runb=db;}}}
 if(runn&&lines<80)fprintf(o,"    %08X..%08X  %u pages  %u bytes\n",pidx_addr(run0),pidx_addr(run0+runn-1)+PG-1,runn,runb);
 fprintf(o,"  %s: %u pages / %u bytes differ from the normal pass%s\n",what,np,nb,np?"":"  -> IDENTICAL");
 if(np&&(np<=8||strstr(what,"+ M"))){uint32_t shown=0;for(uint32_t i=0;i<M1_PAGES+M2_PAGES&&shown<48;i++){const uint8_t*h=MP(pidx_addr(i)),*s=snap+(size_t)i*PG;if(!memcmp(h,s,PG))continue;
  for(uint32_t k=0;k<PG&&shown<48;k+=4)if(memcmp(h+k,s+k,4)){uint32_t a,b;memcpy(&a,s+k,4);memcpy(&b,h+k,4);fprintf(o,"      %08X: normal %08X resim %08X\n",pidx_addr(i)+k,__builtin_bswap32(a),__builtin_bswap32(b));shown++;}}}
 fflush(o);}
static void resim_test(void){
 static int init_,N,K,M,R,round,base,phase,id0;static uint8_t*s1,*s2;static FILE*o;static double t_end,nsum,nmax,rsum,rmax;static uint32_t nn,rn,prev_resim;
 static uint32_t rand0;extern uint32_t g_draw_rand_used;
 if(!init_){init_=1;const char*e;N=(e=getenv("TVC_STATE_N"))?atoi(e):600;K=(e=getenv("TVC_STATE_K"))?atoi(e):8;M=(e=getenv("TVC_STATE_M"))?atoi(e):4;R=(e=getenv("TVC_STATE_R"))?atoi(e):4;
s1=malloc(0x05800000);s2=malloc(0x05800000);o=fopen("statetest.txt","w");base=N;rand0=g_draw_rand_used;
  fprintf(o,"resim test: N=%d K=%d (resim frames) M=%d (normal frames after) rounds=%d\n",N,K,M,R);fflush(o);}
 static int fm;double t=now_ms();
 if(t_end>0){double dt=t-t_end;if(prev_resim){rsum+=dt;rn++;if(dt>rmax)rmax=dt;}else{nsum+=dt;nn++;if(dt>nmax)nmax=dt;}}
 if(round<R){
  if(phase==1&&fm==base+K){memcpy(s1,MP(0x80000000u),0x01800000);memcpy(s1+0x01800000,MP(0x90000000u),0x04000000);}
  if(phase==1&&fm==base+K+M){memcpy(s2,MP(0x80000000u),0x01800000);memcpy(s2+0x01800000,MP(0x90000000u),0x04000000);
   int r=state_load(id0);fprintf(o,"round %d: saved at fight frame %d, ran %d normal frames, load -> %d\n",round,base,K+M,r);fm=base;phase=2;}
  if(phase==2){g_resim=fm<base+K;
   if(fm==base+K)diff_report(o,s1,"after K resim frames");
   if(fm==base+K+M){diff_report(o,s2,"after K resim + M normal frames");round++;base+=K+M+30;phase=0;}}}
 int id=-1;if(phase==0)id=state_save();   /* no saves inside a round: the load goes back to the newest save, so K+M is unbounded */
 if(round<R&&phase==0&&fm==base){id0=id;phase=1;}
 if(round==R){round++;fprintf(o,"frame cost (wall, TVC_DETFAST, excl. save): normal avg %.3f ms max %.3f ms (%u frames); resim avg %.3f ms max %.3f ms (%u frames)\n"
  "draw sections that changed the rand seed (restored): %u; OS idles inside draw sections: %u\n",nn?nsum/nn:0,nmax,nn,rn?rsum/rn:0,rmax,rn,g_draw_rand_used-rand0,det_idle_frozen());fflush(o);}
 fm++;prev_resim=g_resim;t_end=now_ms();}

/* ---- TVC_PERFSTAT=N (measurement aid): CPU cost of fight frames. Skips the first 120 fight frames, then measures N frames
   (frame-top to frame-top: wall time and CPU-thread time from QueryThreadCycleTime), writes perfstat.txt and exits.
   TVC_PERFSTAT_SAVE=1 also does a state_save() every frame (as netplay does) and reports its cost separately. ---- */
#include <intrin.h>
static int dcmp(const void*a,const void*b){double x=*(const double*)a,y=*(const double*)b;return x<y?-1:x>y;}
static void perf_report(const char*nm,double*v,int n,FILE*o){double s=0;for(int i=0;i<n;i++)s+=v[i];qsort(v,n,sizeof*v,dcmp);
 fprintf(o,"%-10s avg %7.3f  med %7.3f  p10 %7.3f  p90 %7.3f  p99 %7.3f ms\n",nm,s/n,v[n/2],v[n/10],v[n*9/10],v[n*99/100]);}
static void perf_frame(void){static int n=-1,save,fm,k;static double*wall,*cpu,*sv;static uint64_t q0,c0,t0,qs,ts;static LARGE_INTEGER qf;
 if(n<0){const char*e=getenv("TVC_PERFSTAT");n=e?atoi(e):0;save=getenv("TVC_PERFSTAT_SAVE")!=0;if(n>0){wall=malloc(n*8);cpu=malloc(n*8);sv=malloc(n*8);QueryPerformanceFrequency(&qf);}}
 if(n<=0||ld32(0x80478594u)!=2)return;
 LARGE_INTEGER q;QueryPerformanceCounter(&q);uint64_t cy;QueryThreadCycleTime(GetCurrentThread(),&cy);uint64_t t=__rdtsc();
 if(fm==120){qs=q.QuadPart;ts=t;}
 if(fm>120&&k<n){wall[k]=(q.QuadPart-q0)*1000.0/qf.QuadPart;cpu[k]=(double)(cy-c0);sv[k]=0;k++;}   /* frame cost, save excluded */
 fm++;
 if(save){uint64_t a=__rdtsc();state_save();uint64_t b=__rdtsc();if(fm>121&&k>0)sv[k-1]=(double)(b-a);}
 if(k==n){double tscms=(double)(t-ts)/((q.QuadPart-qs)*1000.0/qf.QuadPart);for(int i=0;i<n;i++){cpu[i]/=tscms;sv[i]/=tscms;}
  FILE*o=fopen("perfstat.txt","w");if(o){fprintf(o,"fight frames %d (after 120 warmup), tsc %.0f MHz\n",n,tscms/1000);perf_report("wall",wall,n,o);perf_report("cpu",cpu,n,o);if(save)perf_report("save",sv,n,o);fclose(o);}
  _flushall();
#ifdef TVC_PGO_GEN
  {int __llvm_profile_write_file(void);__llvm_profile_write_file();}   /* instrumented build: TerminateProcess skips the atexit writer */
#endif
  TerminateProcess(GetCurrentProcess(),0);}
 QueryPerformanceCounter(&q);QueryThreadCycleTime(GetCurrentThread(),&cy);q0=q.QuadPart;c0=cy;(void)t0;}
void synctest_frame_top(Ctx*c);
void state_frame_top(Ctx*c){(void)c;
 perf_frame();
 synctest_frame_top(c);
 static int on=-1,N,K;if(on<0){const char*st=getenv("TVC_STATETEST");on=st?(atoi(st)==2?3:1):getenv("TVC_STATEPROF")?2:0;const char*e;N=(e=getenv("TVC_STATE_N"))?atoi(e):600;K=(e=getenv("TVC_STATE_K"))?atoi(e):30;if(K>=STATE_SLOTS)K=STATE_SLOTS-2;}
 if(!on||ld32(0x80478594u)!=2){if(on==3)g_resim=0;return;}
 if(on==3){resim_test();return;}
 static int fm,phase,id0;static uint64_t h0,*A,*B,*T;static FILE*o;
 static double sv_sum,sv_max,ld_ms;static uint64_t dp_sum,up_sum,misc_sum;static uint32_t dp_max,up_max,nsv,stk;
 if(!o){o=fopen("statetest.txt","w");A=malloc(8*(M1_PAGES+M2_PAGES));B=malloc(8*(M1_PAGES+M2_PAGES));T=malloc(8*(M1_PAGES+M2_PAGES));}
 if(on==1&&phase==1&&fm==N+K){
  phash(A);uint64_t hA=hall(A);double t0=now_ms();int r=state_load(id0);ld_ms=now_ms()-t0;uint64_t hL=hall(phash(T));
  fprintf(o,"pass1 end (frame %d): hash %016llx\nload(id %d -> %d frames back): ret %d, %.2f ms; hash after load %016llx vs at save %016llx -> %s\n",
   fm,(unsigned long long)hA,id0,K,r,ld_ms,(unsigned long long)hL,(unsigned long long)h0,hL==h0?"MATCH (memory restore exact)":"MISMATCH");
  if(hL!=h0){int nd=0;fprintf(o,"  pages differing from save-time hash:");for(uint32_t i=0;i<M1_PAGES+M2_PAGES&&nd<40;i++)if(T[i]!=B[i]){fprintf(o," %08X",pidx_addr(i));nd++;}fprintf(o,"\n");}
  fflush(o);fm=N;phase=2;}
 else if(on==1&&phase==2&&fm==N+K){
  phash(B);uint32_t nd=0;for(uint32_t i=0;i<M1_PAGES+M2_PAGES;i++)nd+=A[i]!=B[i];
  fprintf(o,"pass2 end: hash %016llx -> %s; %u pages differ between pass1 and pass2\n",(unsigned long long)hall(B),nd?"DIVERGED":"IDENTICAL (deterministic replay)",nd);
  if(nd){int k=0;fprintf(o,"  first differing pages:");for(uint32_t i=0;i<M1_PAGES+M2_PAGES&&k<60;i++)if(A[i]!=B[i]){fprintf(o," %08X",pidx_addr(i));k++;}fprintf(o,"\n");}
  fflush(o);phase=3;}
 double t0=now_ms();int id=state_save();double dt=now_ms()-t0;
 {int k=s_head;Slot*s=&slots[k];nsv++;sv_sum+=dt;if(dt>sv_max)sv_max=dt;dp_sum+=last_dirty;if(last_dirty>dp_max)dp_max=last_dirty;up_sum+=s->nundo;if(s->nundo>up_max)up_max=s->nundo;misc_sum+=s->misc.n;stk=s->stackbytes;}
 if(on==1&&phase==0&&fm==N){id0=id;phase=1;phash(B);h0=hall(B);fprintf(o,"save at fight frame %d: id %d, hash %016llx\n",fm,id0,(unsigned long long)h0);fflush(o);}
 if(nsv%300==0){fprintf(o,"[%u saves] dirty pages/frame avg %.1f max %u (changed avg %.1f max %u) = avg %.0f KB; save avg %.3f ms max %.3f ms; misc %.0f KB/save (fiber stacks %u KB)\n",
  nsv,(double)dp_sum/nsv,dp_max,(double)up_sum/nsv,up_max,(double)up_sum/nsv*4,sv_sum/nsv,sv_max,(double)misc_sum/nsv/1024,stk/1024);fflush(o);}
 fm++;}
