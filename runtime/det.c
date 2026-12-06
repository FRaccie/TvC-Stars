/* Deterministic mode (TVC_DET=1). See det.h.
   Virtual time: guest-visible time (mftb, decrementer) comes from a counter that only moves on the CPU thread:
   +1 tick every TVC_DETK POLLs (back-edges), +1 per mftb read, and jumps to the next event when the OS idles.
   Events (VI retrace at 60 Hz, 1 ms AI/DSP tick) are processed on the CPU thread at POLL/idle points, so interrupts
   are raised and delivered at the same guest instruction on every run. GX runs synchronously (TVC_SYNCGX is forced),
   so PE finish/token interrupts are raised at the FIFO write that causes them. */
#include "ppc.h"
#include "det.h"
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
int g_det;
int g_resim;                              /* 1 while re-simulating frames after a rollback (netplay) */
int g_det_script_direct=1;                /* 0: TVC_DETINPUT is the netplay local input, not applied to the pads directly */
static int fast,nolive,hashon,detk=1;
static DWORD cpu_tid;static void parse_script(int p,const char*s);
#define VI_TICKS (60750000ull/60)
#define MS_TICKS 60750ull
static uint64_t vt=VI_TICKS,next_vi=2*VI_TICKS,next_ms=VI_TICKS+MS_TICKS,polls,frame_polls;
static uint32_t acc;static volatile int dirty;
extern volatile int g_irq;extern volatile uint64_t g_vi_tb;extern volatile uint32_t g_vi_cnt;
uint64_t rt_tb(void);void hw_vi_tick(void);void hw_tick_ms_det(void);int os_dec_next(uint64_t*);
int net_wanted(void);
void det_init(void){const char*e=getenv("TVC_DET");g_det=(e&&*e&&*e!='0')||net_wanted();if(!g_det)return;
 cpu_tid=GetCurrentThreadId();fast=getenv("TVC_DETFAST")!=0;nolive=getenv("TVC_DETNOLIVE")!=0;hashon=getenv("TVC_DETHASH")!=0;
 {const char*k=getenv("TVC_DETK");if(k&&atoi(k)>0)detk=atoi(k);}
 _putenv("TVC_SYNCGX=1");   /* GX parse + PE interrupts on the CPU thread */
 {const char*s=getenv("TVC_DETINPUT");if(s)parse_script(0,s);s=getenv("TVC_DETINPUT2");if(s)parse_script(1,s);}
 fprintf(stderr,"[det] deterministic mode: k=%d fast=%d nolive=%d hash=%d\n",detk,fast,nolive,hashon);}
int det_nolive(void){return nolive;}
uint64_t det_now(void){return vt;}
uint64_t det_mftb(void){if(GetCurrentThreadId()==cpu_tid)vt++;return vt;}
void det_mark_dirty(void){dirty=1;}
int det_dirty_take(void){int d=dirty;dirty=0;return d;}
static LARGE_INTEGER pf,pbase;static uint32_t pn;
void det_pace_reset(void){pf.QuadPart=0;}    /* rebase the 60 Hz pacer (after a netplay wait/stall: do not sprint to catch up) */
static void pace(void){LARGE_INTEGER now;QueryPerformanceCounter(&now);
 if(!pf.QuadPart){QueryPerformanceFrequency(&pf);pbase=now;pn=0;return;}pn++;
 int64_t tgt=pbase.QuadPart+(int64_t)((double)pn*pf.QuadPart/60.0);
 if(now.QuadPart>tgt+pf.QuadPart/15){pbase=now;pn=0;return;}            /* fell >4 frames behind: rebase, don't sprint */
 while(now.QuadPart<tgt){int64_t left=(tgt-now.QuadPart)*1000/pf.QuadPart;if(left>2)Sleep(1);else YieldProcessor();QueryPerformanceCounter(&now);}}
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
static void events(void){
 while(vt>=next_ms){next_ms+=MS_TICKS;hw_tick_ms_det();}
 while(vt>=next_vi){next_vi+=VI_TICKS;vi_no++;g_vi_cnt++;if(!fast){g_vi_tb=rt_tb();if(!g_resim)pace();}script_input();hw_vi_tick();}
 dirty=1;g_irq=1;}
static inline uint64_t next_event(void){return next_ms<next_vi?next_ms:next_vi;}
void det_poll(void){polls++;if(++acc>=(uint32_t)detk){acc=0;vt++;}if(vt>=next_event())events();}
void det_idle(void){uint64_t t=next_event(),d;if(os_dec_next(&d)&&d>vt&&d<t)t=d;if(t>vt)vt=t;events();}
/* ---- det clock state for save/load (rollback must restore this together with RAM) ---- */
uint32_t hw_det_ms_acc(int set,uint32_t v);
void det_state_get(DetState*s){s->vt=vt;s->next_vi=next_vi;s->next_ms=next_ms;s->vi_no=vi_no;s->acc=acc;s->ms_acc=hw_det_ms_acc(0,0);}
void det_state_set(const DetState*s){vt=s->vt;next_vi=s->next_vi;next_ms=s->next_ms;vi_no=s->vi_no;acc=s->acc;hw_det_ms_acc(1,s->ms_acc);}
/* ---- netplay input override ---- */
static volatile int ovr[4];static volatile uint32_t ovh[4],ovl[4];
void det_set_input(int p,uint32_t hi,uint32_t lo){if(p<0||p>3)return;ovh[p]=hi;ovl[p]=lo;ovr[p]=1;}
void det_clear_input(int p){if(p>=0&&p<4)ovr[p]=0;}
int det_get_input(int p,uint32_t*hi,uint32_t*lo){if(p<0||p>3||!ovr[p])return 0;*hi=ovh[p];*lo=ovl[p];return 1;}
/* ---- per-frame RAM hash (TVC_DETHASH=1) -> dethash.txt: one line per frame, 88 x 1 MB chunk hashes ---- */
static uint64_t hchunk(const uint8_t*p,size_t n){uint64_t a=0x9E3779B97F4A7C15ull,b=0xC2B2AE3D27D4EB4Full,c=0x165667B19E3779F9ull,d=0x27D4EB2F165667C5ull;
 const uint64_t*w=(const uint64_t*)p;for(size_t i=0;i+4<=n/8;i+=4){a=(a^w[i])*0x100000001B3ull;b=(b^w[i+1])*0x100000001B3ull;c=(c^w[i+2])*0x100000001B3ull;d=(d^w[i+3])*0x100000001B3ull;}
 return a^(b*31)^(c*1031)^(d*65537);}
static FILE*hf;static uint32_t frame;
void state_frame_top(Ctx*c);
void net_frame_top(void);extern int g_net;
void rt_frame_top(struct Ctx*c){frame++;
 if(g_net)net_frame_top();               /* netplay session (netplay.c): input exchange, rollback, pacing */
 state_frame_top(c);
 if(!hashon)return;if(!hf){hf=fopen("dethash.txt","w");if(!hf){hashon=0;return;}}
 uint64_t tot=0,ch[88];for(int i=0;i<88;i++){uint32_t base=i<24?0x80000000u+i*0x100000u:0x90000000u+(i-24)*0x100000u;ch[i]=hchunk(MP(base),0x100000);tot=tot*0x100000001B3ull^ch[i];}
 fprintf(hf,"f=%u vi=%u vt=%llu polls=%llu mode=%d sub=%d h=%016llx |",frame,g_vi_cnt,(unsigned long long)vt,(unsigned long long)(polls-frame_polls),
  (int32_t)ld32(0x80478594u),(int32_t)ld32(0x80478598u),(unsigned long long)tot);frame_polls=polls;
 for(int i=0;i<88;i++)fprintf(hf," %08x",(uint32_t)(ch[i]^(ch[i]>>32)));fputc('\n',hf);if((frame&63)==0)fflush(hf);}
