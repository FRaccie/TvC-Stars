void rt_wake(void);
/* GX command-processor front end: parses the FIFO (write-gather pipe + display lists), tracks CP/XF/BP state,
   raises PE finish/token interrupts and counts XFB copies. The renderer consumes the same state later. */
#include "ppc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern volatile int g_irq;void r_draw(int,int,uint32_t,const uint8_t*);void r_copy(uint32_t);void r_flush(void);
uint32_t g_cp[256],g_bp[256],g_xf[0x1100];volatile int g_xf_dirty=1;uint32_t g_frames,g_draws;
static uint8_t fifo[1<<16];static uint32_t fl;
static volatile uint16_t pe_stat,pe_token;
uint32_t gx_pending(void){uint32_t v=0;if((pe_stat&4)&&(pe_stat&1))v|=0x200;if((pe_stat&8)&&(pe_stat&2))v|=0x400;return v;}
uint32_t gx_pe_r(uint32_t r){r&=0xFF;if(r==0x0A)return pe_stat;if(r==0x0E)return pe_token;return 0;}
void gx_pe_w(uint32_t r,uint32_t v){r&=0xFF;if(r==0x0A){pe_stat=(uint16_t)((pe_stat&0xC)&~(v&0xC))|(v&3);g_irq=1;rt_wake();}}
static const int csz[5]={1,1,2,2,4};
static int attr(int type,int direct){return type==0?0:type==1?direct:type==2?1:2;}
int gx_vtx_size(int f){uint32_t lo=g_cp[0x50],hi=g_cp[0x60],a=g_cp[0x70+f],b=g_cp[0x80+f],c=g_cp[0x90+f];int s=0;
 for(int i=0;i<9;i++)if(lo&(1u<<i))s++;                                              /* matrix indices */
 s+=attr((lo>>9)&3,((a&1)?3:2)*csz[(a>>1)&7]);                                       /* position */
 {int t=(lo>>11)&3,n=(a>>9)&1?9:3;if(t==1)s+=n*csz[(a>>10)&7];else if(t>=2)s+=((n==9&&(a>>31))?3:1)*(t==2?1:2);} /* normal */
 static const int cs[6]={2,3,4,2,3,4};
 s+=attr((lo>>13)&3,cs[((a>>14)&7)%6]);s+=attr((lo>>15)&3,cs[((a>>18)&7)%6]);       /* colors */
 int tc[8]={(a>>21)&1,b&1,(b>>9)&1,(b>>18)&1,(b>>27)&1,(c>>5)&1,(c>>14)&1,(c>>23)&1};
 int tf[8]={(a>>22)&7,(b>>1)&7,(b>>10)&7,(b>>19)&7,(b>>28)&7,(c>>6)&7,(c>>15)&7,(c>>24)&7};
 for(int i=0;i<8;i++)s+=attr((hi>>(2*i))&3,(tc[i]?2:1)*csz[tf[i]%5]);
 return s;}
static void bp_write(uint32_t v){uint32_t reg=v>>24;
 if(reg==0xFE){g_bp[0xFE]=v&0xFFFFFF;return;}
 uint32_t m=g_bp[0xFE]?g_bp[0xFE]:0xFFFFFF,nv=(g_bp[reg]&~m)|(v&m);if(nv!=g_bp[reg]||(reg>=0x52&&reg<=0x67)||(reg>=0xE0&&reg<=0xE7))r_flush();g_bp[reg]=nv;g_bp[0xFE]=0;if(reg>=0xE0&&reg<=0xE7){extern uint32_t g_tevr[2][8];g_tevr[(nv>>23)&1][reg-0xE0]=nv;}
 if(reg==0x45){extern int g_pe_early;if(!g_pe_early){pe_stat|=8;g_irq=1;rt_wake();}}                                  /* PE_DONE: draw done */
 else if(reg==0x47){pe_token=(uint16_t)v;}                          /* PE_TOKEN */
 else if(reg==0x48){extern int g_pe_early;if(!g_pe_early){pe_token=(uint16_t)v;pe_stat|=4;g_irq=1;rt_wake();}}         /* PE_TOKEN_INT */
 else if(reg==0x65){void tex_load_tlut(uint32_t,uint32_t);tex_load_tlut((g_bp[0x64]&0xFFFFFF)<<5,v);}
 else if(reg==0x52){if(v&0x4000)g_frames++;r_copy(v);}}                          /* EFB->XFB copy */
static uint32_t rd32(const uint8_t*p){return (uint32_t)p[0]<<24|p[1]<<16|p[2]<<8|p[3];}
/* returns bytes consumed, 0 if incomplete */
static uint32_t cmd(const uint8_t*p,uint32_t n,int depth);
static void run_dl(uint32_t addr,uint32_t size,int depth){const uint8_t*p=MP(addr&0x3FFFFFFFu|0x80000000u);uint32_t o=0;
 while(o<size){uint32_t k=cmd(p+o,size-o,depth+1);if(!k)break;o+=k;}}
static uint32_t cmd(const uint8_t*p,uint32_t n,int depth){uint8_t op=p[0];
 switch(op){
 case 0x00:case 0x48:return 1;
 case 0x08:if(n<6)return 0;{uint32_t v=rd32(p+2);if(g_cp[p[1]]!=v){r_flush();g_cp[p[1]]=v;}}return 6;
 case 0x10:{if(n<5)return 0;uint32_t h=rd32(p+1),cnt=(h>>16)+1,ad=h&0xFFFF;if(n<5+cnt*4)return 0;
  for(uint32_t i=0;i<cnt;i++)if(ad+i<0x1100){uint32_t v=rd32(p+5+4*i);if(g_xf[ad+i]!=v){r_flush();g_xf[ad+i]=v;g_xf_dirty=1;}}return 5+cnt*4;}
 case 0x20:case 0x28:case 0x30:case 0x38:{if(n<5)return 0;uint32_t h=rd32(p+1),idx=h>>16,sz=((h>>12)&15)+1,ad=h&0xFFF,k=12+((op-0x20)>>3);
  uint32_t base=(g_cp[0xA0+k]&0x3FFFFFFFu)|0x80000000u,stride=g_cp[0xB0+k]&0xFFFF;const uint8_t*m=MP(base+idx*stride);{extern uint32_t g_frames;static int on=-1;if(on<0){const char*e=getenv("TVC_STATF");on=e?atoi(e):0;}if(on&&g_frames==(uint32_t)on){fprintf(stderr,"[xfi] op=%02X idx=%u sz=%u ad=%03X base=%08X stride=%u:",op,idx,sz,ad,base,stride);for(uint32_t i=0;i<sz;i++){uint32_t w=rd32(m+4*i);float f;memcpy(&f,&w,4);fprintf(stderr," %g",f);}fprintf(stderr,"\n");}}
  for(uint32_t i=0;i<sz;i++)if(ad+i<0x1100){uint32_t v=rd32(m+4*i);if(g_xf[ad+i]!=v){r_flush();g_xf[ad+i]=v;g_xf_dirty=1;}}return 5;}
 case 0x40:if(n<9)return 0;if(depth<4)run_dl(rd32(p+1),rd32(p+5),depth);return 9;
 case 0x01:if(n<9)return 0;{void efb_det_next(uint32_t,uint32_t);efb_det_next(rd32(p+1),rd32(p+5));}return 9;   /* TVC_DET: stamp of the next EFB copy (see wgp_push) */
 case 0x61:if(n<5)return 0;bp_write(rd32(p+1));return 5;
 }
 if(op>=0x80&&op<0xC0){if(n<3)return 0;uint32_t cnt=(uint32_t)p[1]<<8|p[2],sz=cnt*gx_vtx_size(op&7);if(n<3+sz)return 0;g_draws++;r_draw(op&0xF8,op&7,cnt,p+3);return 3+sz;}
 static int warned;if(warned++<8)fprintf(stderr,"[gx] unknown opcode %02X\n",op);return 1;}
uint64_t g_gx_tb,g_gx_max;uint64_t rt_tb(void);
static void gx_parse(const uint8_t*src,uint32_t n){uint64_t t0=rt_tb();
 memcpy(fifo+fl,src,n);fl+=n;
 uint32_t o=0;for(;;){if(o>=fl)break;uint32_t k=cmd(fifo+o,fl-o,0);if(!k)break;o+=k;}
 if(o){memmove(fifo,fifo+o,fl-o);fl-=o;}
 {uint64_t d=rt_tb()-t0;g_gx_tb+=d;if(d>g_gx_max)g_gx_max=d;}
 if(fl>sizeof fifo-64){fprintf(stderr,"[gx] fifo desync, dropping\n");fl=0;}}

/* Asynchronous GX: the CPU thread appends FIFO bytes to a ring, a host thread owning the GL context parses and renders. */
#include <windows.h>
#define RSZ (32u<<20)
#include <synchapi.h>
static volatile int gsleep;static uint8_t*gring;static volatile uint64_t gw,gr;static uint64_t gw_local;static int gsync;
void r_init(void);
static DWORD WINAPI gx_thread(LPVOID p){{void rt_game_prio(int);rt_game_prio(0);}(void)p;r_init();static uint8_t tmp[16384];int idle=0;
 for(;;){uint64_t w=__atomic_load_n(&gw,__ATOMIC_ACQUIRE),r=gr;
  if(w==r){if(++idle<2000){YieldProcessor();continue;}gsleep=1;if(__atomic_load_n(&gw,__ATOMIC_ACQUIRE)==r){uint64_t cw=r;WaitOnAddress((volatile void*)&gw,&cw,sizeof cw,4);}gsleep=0;continue;}idle=0;
  uint32_t n=(uint32_t)(w-r);if(n>sizeof tmp)n=sizeof tmp;if(n>sizeof fifo-fl-64)n=(uint32_t)(sizeof fifo-fl-64);
  for(uint32_t i=0;i<n;i++)tmp[i]=gring[(r+i)&(RSZ-1)];{extern uint64_t g_gxb;uint64_t rt_tb(void);uint64_t t0=rt_tb();gx_parse(tmp,n);g_gxb+=rt_tb()-t0;}__atomic_store_n(&gr,r+n,__ATOMIC_RELEASE);}}
void gx_start(void){gsync=getenv("TVC_SYNCGX")!=0;if(gsync){r_init();return;}gring=malloc(RSZ);
 HANDLE h=CreateThread(0,0,gx_thread,0,0,0);SetThreadPriority(h,THREAD_PRIORITY_ABOVE_NORMAL);}
/* bytes into the GX FIFO: parsed right away (TVC_SYNCGX) or appended to the render thread's ring */
static void wgp_out(const uint8_t*b,uint32_t n){if(gsync){gx_parse(b,n);return;}
 while(gw_local+n-__atomic_load_n(&gr,__ATOMIC_ACQUIRE)>RSZ-8)SwitchToThread();
 for(uint32_t i=0;i<n;i++)gring[(gw_local++)&(RSZ-1)]=b[i];
 __atomic_store_n(&gw,gw_local,__ATOMIC_RELEASE);if(gsleep)WakeByAddressSingle((void*)&gw);}
/* TVC_DET: deterministic EFB-copy stamps. render.c marks each EFB->texture copy by writing a stamp into the first word of
   the destination in guest RAM (efb_lookup later checks it). Written from the render thread, that store lands at a
   timing-dependent moment, so two machines (or two runs) with the same input can see different MEM1 (the online
   desync hash, TVC_HASH) and in the worst case different guest data. In det mode the CPU thread does it instead, when the
   game writes the copy command to the FIFO: the BP opcode byte (0x61, an 8-bit write) is held until its 32-bit value
   arrives; for a copy to texture (BP 0x52 without the XFB bit) the stamp (virtual VI number + copy index in that VI) is
   stored into the destination and a private op 0x01 {stamp, dst} is put in the stream right before the copy command,
   so the render thread uses the same stamp and doesn't write guest RAM. Copies inside display lists (not seen here) keep
   the old behaviour. Normal (non-det) mode is unchanged. */
static int det_held;static uint32_t det_bpm,det_4b;
static uint32_t det_stamp(void){extern volatile uint32_t g_vi_cnt;static uint32_t lv=~0u,k;uint32_t vi=g_vi_cnt;if(vi!=lv){lv=vi;k=0;}return 0xD0000000u|(vi&0xFFFFFu)<<8|(k++&0xFFu);}
static int det_copy(uint32_t v,int sz){static const uint8_t bp=0x61;
 if(det_held){det_held=0;
  if(sz==4){uint32_t reg=v>>24;
   if(reg==0xFE)det_bpm=v&0xFFFFFF;
   else{uint32_t m=det_bpm?det_bpm:0xFFFFFF;det_bpm=0;if(reg==0x4B)det_4b=(det_4b&~m)|(v&m);
    if(reg==0x52&&!(v&0x4000)){uint32_t dst=(det_4b&0xFFFFFF)<<5,st=det_stamp();void efb_det_announce(uint32_t,uint32_t);
     st32(dst|0x80000000u,st);efb_det_announce(dst,st);
     uint8_t b[9]={0x01,(uint8_t)(st>>24),(uint8_t)(st>>16),(uint8_t)(st>>8),(uint8_t)st,(uint8_t)(dst>>24),(uint8_t)(dst>>16),(uint8_t)(dst>>8),(uint8_t)dst};wgp_out(b,9);}}}
  wgp_out(&bp,1);}
 if(sz==1&&(v&0xFF)==0x61){det_held=1;return 1;}
 return 0;}
int g_pe_early=-1;void wgp_push(uint32_t v,int sz){extern uint32_t g_wgp_bytes;g_wgp_bytes+=sz;if(g_pe_early<0){extern volatile int g_det;g_pe_early=getenv("TVC_PEEARLY")!=0||g_det;}if(g_pe_early){static uint32_t sh;for(int i=sz-1;i>=0;i--){sh=(sh<<8)|((v>>(8*i))&255);if((sh&0xFFFF)==0x6145){pe_stat|=8;g_irq=1;rt_wake();}{static uint64_t s5;s5=(s5<<8)|((v>>(8*i))&255);if(((s5>>32)&0xFFFF)==0x6148){pe_token=(uint16_t)s5;pe_stat|=4;g_irq=1;rt_wake();}}}}
 {extern volatile int g_det;if(g_det&&det_copy(v,sz))return;}
 uint8_t b[4];for(int i=0;i<sz;i++)b[i]=(uint8_t)(v>>(8*(sz-1-i)));wgp_out(b,(uint32_t)sz);}
