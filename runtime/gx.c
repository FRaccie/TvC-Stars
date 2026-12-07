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
static int gsync;static int gsplit;     /* det mode: CPU-side shadow parse + render thread (see "split" below) */
uint32_t g_split_stamp;                /* split: stamp of the EFB copy the render thread processes next (render.c efb_to_tex) */
void efb_restamp(uint32_t dst,uint32_t stamp);
static volatile uint16_t pe_stat,pe_token;
uint32_t gx_pending(void){uint32_t v=0;if((pe_stat&4)&&(pe_stat&1))v|=0x200;if((pe_stat&8)&&(pe_stat&2))v|=0x400;return v;}
uint32_t gx_pe_r(uint32_t r){r&=0xFF;if(r==0x0A)return pe_stat;if(r==0x0E)return pe_token;return 0;}
void gx_pe_w(uint32_t r,uint32_t v){r&=0xFF;if(r==0x0A){pe_stat=(uint16_t)((pe_stat&0xC)&~(v&0xC))|(v&3);g_irq=1;rt_wake();}}
static const int csz[5]={1,1,2,2,4};
static int attr(int type,int direct){return type==0?0:type==1?direct:type==2?1:2;}
static int vtx_size(const uint32_t*cp,int f);int gx_vtx_size(int f){return vtx_size(g_cp,f);}
static int vtx_size(const uint32_t*cp,int f){uint32_t lo=cp[0x50],hi=cp[0x60],a=cp[0x70+f],b=cp[0x80+f],c=cp[0x90+f];int s=0;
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
 if(gsplit&&reg>=0x45&&reg<=0x48){}                                  /* split det GX: PE is handled on the CPU side (sbp_write) */
 else if(reg==0x45){extern int g_pe_early;if(!g_pe_early){pe_stat|=8;g_irq=1;rt_wake();}}                                  /* PE_DONE: draw done */
 else if(reg==0x47){pe_token=(uint16_t)v;}                          /* PE_TOKEN */
 else if(reg==0x48){extern int g_pe_early;if(!g_pe_early){pe_token=(uint16_t)v;pe_stat|=4;g_irq=1;rt_wake();}}         /* PE_TOKEN_INT */
 else if(reg==0x65){void tex_load_tlut(uint32_t,uint32_t);tex_load_tlut((g_bp[0x64]&0xFFFFFF)<<5,v);}
 else if(reg==0x52){if(v&0x4000)g_frames++;r_copy(v);}}                          /* EFB->XFB copy */
static uint32_t rd32(const uint8_t*p){return (uint32_t)p[0]<<24|p[1]<<16|p[2]<<8|p[3];}
/* returns bytes consumed, 0 if incomplete */
static uint32_t cmd(const uint8_t*p,uint32_t n,int depth);
uint32_t g_dl_hit,g_dl_miss;static uint32_t g_dl_addr;static const uint8_t*g_dl_p;
/* Display lists are copied when the game issues the call (CPU thread, wgp_push) and replayed from the copy: the GX thread runs
   behind the CPU, and by then the game may already be rewriting that memory (stale VAT/VCD -> desync -> garbage -> GPU reset). */
typedef struct{uint64_t pos;uint32_t addr,size;uint8_t*data;}DLC;static DLC dlq[1024];static volatile uint32_t dqw,dqr;static uint64_t g_abs,g_cur;
typedef struct{uint8_t reg,depth;uint32_t v,dl,fr;uint64_t pos;}VW;static VW vw[16];static uint32_t vwn;   /* recent VAT0/VCD writes (desync diagnostics) */
static const uint8_t*dl_copy(uint32_t addr,uint32_t size){const uint8_t*r=0;
 while(dqr!=__atomic_load_n(&dqw,__ATOMIC_ACQUIRE)){DLC*d=&dlq[dqr&1023];if(d->pos>g_cur)break;
  if(d->pos==g_cur&&d->addr==addr&&d->size==size){r=d->data;break;}free(d->data);__atomic_store_n(&dqr,dqr+1,__ATOMIC_RELEASE);}return r;}
static void dl_done(const uint8_t*r){if(r){free(dlq[dqr&1023].data);__atomic_store_n(&dqr,dqr+1,__ATOMIC_RELEASE);}}
static void run_dl(uint32_t addr,uint32_t size,int depth){int async=depth==0&&!gsync&&!gsplit;   /* copies exist only on the async path (dl_track) */const uint8_t*cp=async?dl_copy(addr,size):0;const uint8_t*p=cp?cp:MP(addr&0x3FFFFFFFu|0x80000000u);uint32_t o=0;if(async){if(cp)g_dl_hit++;else{g_dl_miss++;if(g_dl_miss<=6)fprintf(stderr,"[gx] dl from memory %08X+%X frame %u\n",addr,size,g_frames);}}uint32_t sa=g_dl_addr;const uint8_t*sp=g_dl_p;g_dl_addr=addr;g_dl_p=p;
 while(o<size){uint32_t k=cmd(p+o,size-o,depth+1);if(!k)break;o+=k;}g_dl_addr=sa;g_dl_p=sp;dl_done(cp);}
typedef struct{uint8_t op,depth;uint16_t cnt;uint32_t vsz,lo,hi,a,b,c;uint8_t by[12];}HC;static HC hc[24];static uint32_t hn;   /* recent commands, dumped at the first desync */
static void hc_add(const uint8_t*p,uint32_t n,int depth,uint32_t cnt,uint32_t vsz){HC*h=&hc[hn++%24];h->op=p[0];h->depth=(uint8_t)depth;h->cnt=(uint16_t)cnt;h->vsz=vsz;int f=p[0]&7;h->lo=g_cp[0x50];h->hi=g_cp[0x60];h->a=g_cp[0x70+f];h->b=g_cp[0x80+f];h->c=g_cp[0x90+f];for(int i=0;i<12;i++)h->by[i]=i<(int)n?p[i]:0;}
static int g_gx_force;uint32_t g_gx_forced;
static int op_ok(uint8_t o){return o==0||o==0x08||o==0x10||o==0x20||o==0x28||o==0x30||o==0x38||o==0x40||o==0x48||o==0x61||(o>=0x80&&o<0xC0);}
/* lookahead: how many commands parse cleanly from p (NOP padding not counted); -1 = garbage found. Stops at the buffer end. */
static int run_ok(const uint8_t*p,uint32_t n,int maxc){uint32_t o=0;int c=0;while(o<n&&c<maxc){uint8_t q=p[o];uint32_t k;
  if(q==0||q==0x48){o++;continue;}
  if(q==0x08)k=6;else if(q==0x10){if(o+5>n)break;k=5+((rd32(p+o+1)>>16)+1)*4;}else if(q==0x20||q==0x28||q==0x30||q==0x38||q==0x61)k=5;else if(q==0x40)k=9;
  else if(q>=0x80&&q<0xC0){if(o+3>n)break;k=3+((uint32_t)p[o+1]<<8|p[o+2])*(uint32_t)gx_vtx_size(q&7);}else return -1;o+=k;c++;}return c;}
static uint32_t cmd(const uint8_t*p,uint32_t n,int depth){uint8_t op=p[0];if(op&&op!=0x48&&(op<0x80||op>=0xC0))hc_add(p,n,depth,0,0);
 switch(op){
 case 0x00:case 0x48:return 1;
 /* split det GX private ops (only the CPU-side parser emits them, see below) */
 case 0x01:if(!gsplit)break;if(n<5)return 0;g_split_stamp=rd32(p+1);return 5;                                   /* stamp of the next EFB copy */
 case 0x02:if(!gsplit)break;{if(n<5)return 0;uint32_t len=rd32(p+1);if(n<5+len)return 0;extern uint32_t g_tevr[2][8];   /* register resync */
  r_flush();const uint8_t*b=p+5;memcpy(g_cp,b,sizeof g_cp);b+=sizeof g_cp;memcpy(g_bp,b,sizeof g_bp);b+=sizeof g_bp;memcpy(g_xf,b,sizeof g_xf);b+=sizeof g_xf;
  memcpy(g_tevr,b,sizeof g_tevr);g_xf_dirty=1;return 5+len;}
 case 0x03:if(!gsplit)break;if(n<9)return 0;efb_restamp(rd32(p+1),rd32(p+5));return 9;   /* resim copy */
 case 0x08:if(n<6)return 0;{uint32_t v=rd32(p+2);if(p[1]==0x70||p[1]==0x50){VW*w=&vw[vwn++%16];w->reg=p[1];w->v=v;w->depth=depth;w->dl=g_dl_addr;w->fr=g_frames;w->pos=depth?0:g_cur;}if(g_cp[p[1]]!=v){r_flush();g_cp[p[1]]=v;}}return 6;
 case 0x10:{if(n<5)return 0;uint32_t h=rd32(p+1),cnt=(h>>16)+1,ad=h&0xFFFF;if(n<5+cnt*4)return 0;
  for(uint32_t i=0;i<cnt;i++)if(ad+i<0x1100){uint32_t v=rd32(p+5+4*i);if(g_xf[ad+i]!=v){r_flush();g_xf[ad+i]=v;g_xf_dirty=1;}}return 5+cnt*4;}
 case 0x20:case 0x28:case 0x30:case 0x38:{if(n<5)return 0;uint32_t h=rd32(p+1),idx=h>>16,sz=((h>>12)&15)+1,ad=h&0xFFF,k=12+((op-0x20)>>3);
  uint32_t base=(g_cp[0xA0+k]&0x3FFFFFFFu)|0x80000000u,stride=g_cp[0xB0+k]&0xFFFF;const uint8_t*m=MP(base+idx*stride);{extern uint32_t g_frames;static int on=-1;if(on<0){const char*e=getenv("TVC_STATF");on=e?atoi(e):0;}if(on&&g_frames==(uint32_t)on){fprintf(stderr,"[xfi] op=%02X idx=%u sz=%u ad=%03X base=%08X stride=%u:",op,idx,sz,ad,base,stride);for(uint32_t i=0;i<sz;i++){uint32_t w=rd32(m+4*i);float f;memcpy(&f,&w,4);fprintf(stderr," %g",f);}fprintf(stderr,"\n");}}
  for(uint32_t i=0;i<sz;i++)if(ad+i<0x1100){uint32_t v=rd32(m+4*i);if(g_xf[ad+i]!=v){r_flush();g_xf[ad+i]=v;g_xf_dirty=1;}}return 5;}
 case 0x40:if(n<9)return 0;if(depth<4)run_dl(rd32(p+1),rd32(p+5),depth);return 9;
 case 0x61:if(n<5)return 0;bp_write(rd32(p+1));return 5;
 }
 if(op>=0x80&&op<0xC0){if(n<3)return 0;uint32_t cnt=(uint32_t)p[1]<<8|p[2],vs=(uint32_t)gx_vtx_size(op&7),sz=cnt*vs;if(n<3+sz)return 0;int f=op&7;
  static int nofix=-1;if(nofix<0)nofix=getenv("TVC_NOGXFIX")!=0||gsplit;   /* split det GX: the stream was cut into commands on the CPU thread (scmd), the render thread must not re-cut it */
  if(!nofix&&depth==0&&n==3+sz&&!g_gx_force&&!gsync)return 0;   /* wait for the next byte so the alignment check below can run (gx_thread forces it when idle) */
  /* safety net: the byte after a draw must be a command; if not, the format registers don't match the data (seen: a fullscreen
     flash quad sent as XYZ f32 while VAT0 said XY s16). Use another format whose size keeps the stream aligned. */
  if(!nofix&&depth==0&&cnt&&n>3+sz&&run_ok(p+3+sz,n-3-sz,1)<0){int bg=-1,bs=0,more=0;uint32_t bsz=0;
   for(int g=0;g<8;g++){uint32_t s2=cnt*(uint32_t)gx_vtx_size(g);if(s2==sz)continue;if(n<3+s2){more=1;continue;}int r=run_ok(p+3+s2,n-3-s2,8)+1;if(r>bs){bs=r;bg=g;bsz=s2;}}
   if(more&&!g_gx_force)return 0;   /* a candidate needs bytes that have not arrived yet */
   static int nl;if(nl++<40)fprintf(stderr,"[gx] draw %02X x%u: fmt %d size %u misaligned -> %s fmt %d size %u, %d cmds ok (frame %u)\n",op,cnt,f,vs,bg>=0?"using":"no fix",bg,bg>=0?bsz/cnt:0,bs,g_frames);
   if(bg>=0){f=bg;sz=bsz;vs=bsz/cnt;}}
  hc_add(p,n,depth,cnt,vs);g_draws++;r_draw(op&0xF8,f,cnt,p+3);return 3+sz;}
 /* garbage: inside a display list stop the list (continuing byte by byte turns data into huge bogus draws that can hang the GPU) */
 {static int dv;if(!dv++){for(uint32_t i=vwn>16?vwn-16:0;i<vwn;i++){VW*w=&vw[i%16];fprintf(stderr,"[gxv] cp %02X = %08X depth %u dl %08X frame %u pos %llu\n",w->reg,w->v,w->depth,w->dl,w->fr,(unsigned long long)w->pos);}fprintf(stderr,"[gxv] now pos %llu frame %u\n",(unsigned long long)g_cur,g_frames);}}
 {static int dumped;if(!dumped++)for(uint32_t i=hn>24?hn-24:0;i<hn;i++){HC*h=&hc[i%24];fprintf(stderr,"[gxh] op %02X d%u cnt %u vsz %u vcd %X/%X vat %08X %08X %08X :",h->op,h->depth,h->cnt,h->vsz,h->lo,h->hi,h->a,h->b,h->c);for(int j=0;j<12;j++)fprintf(stderr," %02X",h->by[j]);fprintf(stderr,"\n");}}
 static int warned;if(warned++<16){fprintf(stderr,"[gx] unknown opcode %02X depth %d dl %08X+%X frame %u:",op,depth,g_dl_addr,depth?(uint32_t)(p-g_dl_p):0,g_frames);for(int i=0;i<16&&i<(int)n;i++)fprintf(stderr," %02X",p[i]);fprintf(stderr,"\n");}
 return depth?0:1;}
uint64_t g_gx_tb,g_gx_max;uint64_t rt_tb(void);
/* GX parse timing (g_gx_tb: ftstat "gx" column, netplay slow-frame log, TVC_AXSTAT) is a diagnostic: reading the host clock
   around every FIFO write (~36k per fight frame) cost ~1 ms per frame, so it is off unless TVC_GXTIME=1, and never taken
   in rollback resim frames */
static int gx_timing;
static void gx_parse(const uint8_t*src,uint32_t n){uint64_t t0=gx_timing?rt_tb():0;
 memcpy(fifo+fl,src,n);fl+=n;
 uint32_t o=0;for(;;){if(o>=fl)break;g_cur=g_abs+o;uint32_t k=cmd(fifo+o,fl-o,0);if(!k)break;o+=k;}
 if(o){memmove(fifo,fifo+o,fl-o);fl-=o;g_abs+=o;}
 if(!gsplit&&gx_timing){uint64_t d=rt_tb()-t0;g_gx_tb+=d;if(d>g_gx_max)g_gx_max=d;}
 if(fl>sizeof fifo-64){fprintf(stderr,"[gx] fifo desync, dropping\n");g_abs+=fl;fl=0;}}

/* Asynchronous GX: the CPU thread appends FIFO bytes to a ring, a host thread owning the GL context parses and renders. */
#include <windows.h>
#define RSZ (32u<<20)
#include <synchapi.h>
static volatile int gsleep,cwait;static uint8_t*gring;static volatile uint64_t gw,gr;static uint64_t gw_local;
void r_init(void);void r_swap_deferred(void);
static DWORD WINAPI gx_thread(LPVOID p){{void rt_game_prio(int);rt_game_prio(0);}(void)p;r_init();static uint8_t tmp[16384];int idle=0;
 for(;;){uint64_t w=__atomic_load_n(&gw,__ATOMIC_ACQUIRE),r=gr;
  if(w==r){if(++idle<2000){YieldProcessor();continue;}gsleep=1;if(__atomic_load_n(&gw,__ATOMIC_ACQUIRE)==r){uint64_t cw=r;WaitOnAddress((volatile void*)&gw,&cw,sizeof cw,4);}gsleep=0;
  if(fl&&__atomic_load_n(&gw,__ATOMIC_ACQUIRE)==r){g_gx_forced++;g_gx_force=1;gx_parse(tmp,0);g_gx_force=0;}   /* 4 ms with no new data: stop waiting for a lookahead byte */continue;}idle=0;
  uint32_t n=(uint32_t)(w-r);if(n>sizeof tmp)n=sizeof tmp;if(n>sizeof fifo-fl-64)n=(uint32_t)(sizeof fifo-fl-64);
  for(uint32_t i=0;i<n;i++)tmp[i]=gring[(r+i)&(RSZ-1)];{extern uint64_t g_gxb;uint64_t rt_tb(void);uint64_t t0=rt_tb();gx_parse(tmp,n);uint64_t dt=rt_tb()-t0;g_gxb+=dt;
   if(gsplit&&dt>20*60750ull){static int nl;extern uint64_t g_spc_tb,g_tex_tb,g_gly_tb;static uint64_t ls,lt,lg;if(nl++<60)fprintf(stderr,"[gxslow] chunk %u B took %.1f ms: shader compile %.1f, texture %.1f, glyph %.1f (since last slow chunk)\n",n,dt/60750.0,(g_spc_tb-ls)/60750.0,(g_tex_tb-lt)/60750.0,(g_gly_tb-lg)/60750.0);ls=g_spc_tb;lt=g_tex_tb;lg=g_gly_tb;}}__atomic_store_n(&gr,r+n,__ATOMIC_RELEASE);if(cwait)WakeByAddressAll((void*)&gr);if(gsplit)r_swap_deferred();}}
/* ---- split det GX (det mode default; TVC_DETSYNCGX=1 keeps everything on the CPU thread) ----
   The CPU thread parses the FIFO into shadow registers (s_cp/s_bp/s_xf/s_tevr): command boundaries, PE finish/token
   status + interrupts and the EFB-copy stamp written into guest RAM all happen there, at the same FIFO write and virtual
   time as with fully synchronous GX, so guest-visible behaviour is unchanged. Each complete command is forwarded to the
   render thread (gx_thread: r_init, vertex decode, GL, present), which keeps its own copy of the registers in g_cp/g_bp/
   g_xf. Forwarded stream: display lists are inlined, indexed XF loads become direct XF writes (their data is read from
   guest RAM at the FIFO write), EFB copies carry their stamp (op 01), rollback loads resync the render registers
   (op 02), copies in resim frames only re-stamp the render cache (op 03); nothing else is forwarded in resim frames.
   The CPU thread waits for the render thread to drain the ring (host wait, no virtual time passes) before it signals
   draw done / a draw-sync token (the guest may then reuse vertex/texture/display-list memory, as on hardware) and
   before it re-stamps an EFB copy destination (pending draws may still look up the old stamp). */
extern int g_pe_early;static uint32_t s_cp[256],s_bp[256],s_xf[0x1100],s_tevr[2][8];static uint8_t sfifo[1<<16];static uint32_t sfl,sneed;
static int resync=1;static uint32_t cdst[64];static int ncdst;
uint64_t g_gx_drain_tb;uint32_t g_gx_drains;
static void ring_put(const uint8_t*p,uint32_t n){
 while(gw_local+n-__atomic_load_n(&gr,__ATOMIC_ACQUIRE)>RSZ-8)SwitchToThread();
 uint32_t o=(uint32_t)(gw_local&(RSZ-1)),a=RSZ-o<n?RSZ-o:n;memcpy(gring+o,p,a);if(a<n)memcpy(gring,p+a,n-a);gw_local+=n;
 __atomic_store_n(&gw,gw_local,__ATOMIC_RELEASE);if(gsleep)WakeByAddressSingle((void*)&gw);}
static void put32(uint8_t*b,uint32_t v){b[0]=(uint8_t)(v>>24);b[1]=(uint8_t)(v>>16);b[2]=(uint8_t)(v>>8);b[3]=(uint8_t)v;}
static void fwd(const uint8_t*p,uint32_t n){extern int g_resim;if(g_resim)return;
 if(resync){resync=0;static uint8_t b[5+sizeof s_cp+sizeof s_bp+sizeof s_xf+sizeof s_tevr];uint8_t*q=b+5;b[0]=0x02;put32(b+1,sizeof b-5);
  memcpy(q,s_cp,sizeof s_cp);q+=sizeof s_cp;memcpy(q,s_bp,sizeof s_bp);q+=sizeof s_bp;memcpy(q,s_xf,sizeof s_xf);q+=sizeof s_xf;memcpy(q,s_tevr,sizeof s_tevr);ring_put(b,sizeof b);}
 ring_put(p,n);}
static void drain_to(uint64_t tgt);static void drain(void){drain_to(gw_local);}
/* Waits are bounded (DRAIN_MAX_MS): they only protect what the renderer shows (it reads guest RAM later than the CPU
   wrote it), never guest-visible state, so a renderer stalled by the driver/GPU (seen: SwapBuffers and plain GL calls
   blocking 100-300 ms with two GL windows on one PC) must not stall the game; the render thread then drops frames to
   catch up (render.c r_skip). */
#define DRAIN_MAX_MS 3.0
uint32_t g_gx_drain_timeouts;volatile uint32_t g_xfb_fwd;
static void drain_to(uint64_t tgt){extern int g_resim;if(g_resim)return;   /* resim frames forward nothing: no renderer reads to wait for */
 if(__atomic_load_n(&gr,__ATOMIC_ACQUIRE)>=tgt)return;uint64_t t0=rt_tb();g_gx_drains++;int k=0;
 for(;;){uint64_t r=__atomic_load_n(&gr,__ATOMIC_ACQUIRE);if(r>=tgt)break;if(rt_tb()-t0>(uint64_t)(DRAIN_MAX_MS*60750)){g_gx_drain_timeouts++;break;}if(++k<4000){YieldProcessor();continue;}cwait=1;
  if(__atomic_load_n(&gr,__ATOMIC_ACQUIRE)==r)WaitOnAddress((volatile void*)&gr,&r,sizeof r,1);}
 cwait=0;g_gx_drain_tb+=rt_tb()-t0;}
/* draw-done / draw-sync token: by default wait only until the renderer has consumed everything up to the PREVIOUS sync
   point (one sync interval of pipelining, like the real GPU running behind the CPU: the guest double-buffers its GX data),
   TVC_GXLAG=0: wait for everything up to this one */
static uint64_t sync_prev;static int gxlag=-1;
static void sync_drain(void){if(gxlag<0){const char*e=getenv("TVC_GXLAG");gxlag=e?atoi(e)!=0:1;}if(!gxlag){drain();return;}
 uint64_t tgt=sync_prev;sync_prev=gw_local;drain_to(tgt);}
static void scopy(uint32_t v){if(v&0x4000)return;                    /* EFB -> texture copy: stamp the destination (render.c efb_to_tex) */
 uint32_t dst=(s_bp[0x4B]&0xFFFFFF)<<5;int seen=0;for(int i=0;i<ncdst;i++)if(cdst[i]==dst){seen=1;break;}
 if(seen)drain();else if(ncdst<64)cdst[ncdst++]=dst;else{drain();ncdst=0;}
 uint32_t det_efb_stamp(void);uint32_t st=det_efb_stamp();st32(dst|0x80000000u,st);
 extern int g_resim;uint8_t b[9];if(g_resim){b[0]=0x03;put32(b+1,dst);put32(b+5,st);ring_put(b,9);}else{b[0]=0x01;put32(b+1,st);fwd(b,5);}}
static void sbp_write(const uint8_t*p,uint32_t v){uint32_t reg=v>>24;
 if(reg==0xFE){s_bp[0xFE]=v&0xFFFFFF;fwd(p,5);return;}
 uint32_t m=s_bp[0xFE]?s_bp[0xFE]:0xFFFFFF,nv=(s_bp[reg]&~m)|(v&m);s_bp[reg]=nv;s_bp[0xFE]=0;if(reg>=0xE0&&reg<=0xE7)s_tevr[(nv>>23)&1][reg-0xE0]=nv;
 if(reg==0x45){if(!g_pe_early){sync_drain();pe_stat|=8;g_irq=1;rt_wake();}}
 else if(reg==0x47){sync_drain();pe_token=(uint16_t)v;}
 else if(reg==0x48){sync_drain();pe_token=(uint16_t)v;pe_stat|=4;g_irq=1;rt_wake();}
 else if(reg==0x52){scopy(v);extern int g_resim;if((v&0x4000)&&!g_resim)__atomic_add_fetch(&g_xfb_fwd,1,__ATOMIC_RELEASE);}
 fwd(p,5);}
static uint32_t scmd(const uint8_t*p,uint32_t n,int depth);
static void srun_dl(uint32_t addr,uint32_t size,int depth){const uint8_t*p=MP(addr&0x3FFFFFFFu|0x80000000u);uint32_t o=0;
 while(o<size){uint32_t k=scmd(p+o,size-o,depth+1);if(!k)break;o+=k;}}
/* NEED: incomplete command at the FIFO head (depth 0): spush only parses again once sneed bytes are buffered */
#define NEED(x) do{if(!depth)sneed=(x);return 0;}while(0)
static int vpass=1;static uint32_t vskip;   /* resim frames: vertex payload bytes still to drop without buffering (TVC_GXVSKIP=0: off) */
static uint32_t scmd(const uint8_t*p,uint32_t n,int depth){uint8_t op=p[0];
 switch(op){
 case 0x00:case 0x48:return 1;
 case 0x08:if(n<6)NEED(6);s_cp[p[1]]=rd32(p+2);fwd(p,6);return 6;
 case 0x10:{if(n<5)NEED(5);uint32_t h=rd32(p+1),cnt=(h>>16)+1,ad=h&0xFFFF;if(n<5+cnt*4){if(!depth)sneed=5+cnt*4;return 0;}
  for(uint32_t i=0;i<cnt;i++)if(ad+i<0x1100)s_xf[ad+i]=rd32(p+5+4*i);fwd(p,5+cnt*4);return 5+cnt*4;}
 case 0x20:case 0x28:case 0x30:case 0x38:{if(n<5)NEED(5);uint32_t h=rd32(p+1),idx=h>>16,sz=((h>>12)&15)+1,ad=h&0xFFF,k=12+((op-0x20)>>3);
  uint32_t base=(s_cp[0xA0+k]&0x3FFFFFFFu)|0x80000000u,stride=s_cp[0xB0+k]&0xFFFF;const uint8_t*m=MP(base+idx*stride);
  uint8_t b[5+16*4];b[0]=0x10;put32(b+1,((sz-1)<<16)|ad);for(uint32_t i=0;i<sz;i++){uint32_t v=rd32(m+4*i);put32(b+5+4*i,v);if(ad+i<0x1100)s_xf[ad+i]=v;}
  fwd(b,5+sz*4);return 5;}
 case 0x40:if(n<9)NEED(9);if(depth<4)srun_dl(rd32(p+1),rd32(p+5),depth);return 9;
 case 0x61:if(n<5)NEED(5);sbp_write(p,rd32(p+1));return 5;
 }
 if(op>=0x80&&op<0xC0){if(n<3)NEED(3);uint32_t cnt=(uint32_t)p[1]<<8|p[2],sz=cnt*vtx_size(s_cp,op&7);
  if(n<3+sz){extern int g_resim;if(!depth&&g_resim&&vpass){vskip=3+sz-n;return n;}NEED(3+sz);}   /* resim forwards nothing: drop the payload as it arrives */
  fwd(p,3+sz);return 3+sz;}
 static int warned;if(warned++<8)fprintf(stderr,"[gx] unknown opcode %02X\n",op);return 1;}
static void spush(const uint8_t*src,uint32_t n){
 if(vskip){uint32_t k=n<vskip?n:vskip;vskip-=k;src+=k;n-=k;if(!n)return;}
 memcpy(sfifo+sfl,src,n);sfl+=n;if(sfl<sneed)return;extern int g_resim;int tm=gx_timing&&!g_resim;uint64_t t0=tm?rt_tb():0;sneed=0;
 uint32_t o=0;for(;;){if(o>=sfl)break;uint32_t k=scmd(sfifo+o,sfl-o,0);if(!k)break;o+=k;}
 if(o){memmove(sfifo,sfifo+o,sfl-o);sfl-=o;}
 if(tm)g_gx_tb+=rt_tb()-t0;
 if(sfl>sizeof sfifo-64){fprintf(stderr,"[gx] fifo desync, dropping\n");sfl=0;sneed=0;}}
int g_gx_split;
void gx_start(void){extern volatile int g_det;{const char*e=getenv("TVC_GXTIME");gx_timing=e&&*e&&*e!='0';e=getenv("TVC_GXVSKIP");vpass=!(e&&*e=='0');}g_pe_early=getenv("TVC_PEEARLY")!=0;gsplit=g_det&&!getenv("TVC_DETSYNCGX")&&!getenv("TVC_SYNCGX");g_gx_split=gsplit;gsync=!gsplit&&(g_det||getenv("TVC_SYNCGX")!=0);   /* det: split GX unless TVC_DETSYNCGX/TVC_SYNCGX ask for fully synchronous GX */if(gsync){r_init();return;}gring=malloc(RSZ);
 HANDLE h=CreateThread(0,0,gx_thread,0,0,0);SetThreadPriority(h,THREAD_PRIORITY_ABOVE_NORMAL);}
/* upstream's display lists copied at call time (bebcd41), for the async (non-det) path: the render thread parses the ring
   behind the CPU, and by then the game may already be rewriting a list's memory. The split det path inlines the list on the
   CPU thread at the call (srun_dl), so it never sends a list call to the render thread. */
static void dl_track(uint32_t v,int sz){static int st,off=-1;static uint64_t pos;static uint32_t ad;if(off<0)off=getenv("TVC_NODLCOPY")!=0;   /* DL call = u8 0x40, u32 addr, u32 size */
  if(off){}else if(sz==1&&v==0x40){st=1;pos=gw_local;}else if(st==1&&sz==4){ad=v;st=2;}
  else if(st==2&&sz==4){st=0;if(v&&v<=(4u<<20)&&dqw-__atomic_load_n(&dqr,__ATOMIC_ACQUIRE)<1024){uint8_t*d=malloc(v);if(d){memcpy(d,MP(ad&0x3FFFFFFFu|0x80000000u),v);DLC*e=&dlq[dqw&1023];e->pos=pos;e->addr=ad;e->size=v;e->data=d;__atomic_store_n(&dqw,dqw+1,__ATOMIC_RELEASE);}}}
  else st=0;}
int g_pe_early=-1;void wgp_push(uint32_t v,int sz){extern uint32_t g_wgp_bytes;g_wgp_bytes+=sz;if(__builtin_expect(g_pe_early,0)){static uint32_t sh;static uint64_t s5;for(int i=sz-1;i>=0;i--){sh=(sh<<8)|((v>>(8*i))&255);if((sh&0xFFFF)==0x6145){pe_stat|=8;g_irq=1;rt_wake();}s5=(s5<<8)|((v>>(8*i))&255);if(((s5>>32)&0xFFFF)==0x6148){pe_token=(uint16_t)s5;pe_stat|=4;g_irq=1;rt_wake();}}}   /* TVC_PEEARLY (non-det): PE done/token at the FIFO write */
 if(gsplit){uint32_t be=__builtin_bswap32(v<<(8*(4-sz)));spush((const uint8_t*)&be,(uint32_t)sz);return;}   /* sz 1, 2 or 4: big-endian bytes */
 if(gsync){uint8_t b[4];for(int i=0;i<sz;i++)b[i]=(uint8_t)(v>>(8*(sz-1-i)));gx_parse(b,(uint32_t)sz);return;}
 dl_track(v,sz);
 while(gw_local-__atomic_load_n(&gr,__ATOMIC_ACQUIRE)>RSZ-8)SwitchToThread();
 for(int i=sz-1;i>=0;i--)gring[(gw_local++)&(RSZ-1)]=(uint8_t)(v>>(8*i));
 __atomic_store_n(&gw,gw_local,__ATOMIC_RELEASE);if(gsleep)WakeByAddressSingle((void*)&gw);}
/* rollback (state.c): GX register mirrors + pending FIFO bytes + PE status (det mode: the CPU-side shadow of split GX,
   or the synchronous parser's state with TVC_DETSYNCGX); a load makes the next forwarded command resync the renderer */
void gx_state_blobs(void(*cb)(void*,size_t),int load){extern uint32_t g_tevr[2][8];
 /* pending FIFO bytes: only the sfl (fl) valid ones (a load reads the length first); TVC_STATE_FULLMISC=1: whole buffer */
 static int full=-1;if(full<0){const char*e=getenv("TVC_STATE_FULLMISC");full=e&&*e&&*e!='0';}
 if(gsplit){cb(s_cp,sizeof s_cp);cb(s_bp,sizeof s_bp);cb(s_xf,sizeof s_xf);cb(s_tevr,sizeof s_tevr);cb(&sfl,4);cb(sfifo,full?sizeof sfifo:sfl);cb(&vskip,4);cb((void*)&pe_stat,2);cb((void*)&pe_token,2);if(load){sneed=0;resync=1;}return;}
 cb(g_cp,sizeof g_cp);cb(g_bp,sizeof g_bp);cb(g_xf,sizeof g_xf);cb(g_tevr,sizeof g_tevr);cb(&fl,4);cb(fifo,full?sizeof fifo:fl);cb((void*)&pe_stat,2);cb((void*)&pe_token,2);if(load)g_xf_dirty=1;}
/* upstream's snapshot core (os.c st_save/st_load, TVC_RBTEST): the render thread idle, then the same state as above (the
   load-side resync is also harmless on a save) */
void gx_drain(void){if(gsync)return;while(__atomic_load_n(&gr,__ATOMIC_ACQUIRE)!=gw_local)YieldProcessor();}
void gx_state(void(*f)(void*,size_t)){gx_drain();gx_state_blobs(f,1);}
uint64_t gx_backlog(void){return gsync?0:gw_local-__atomic_load_n(&gr,__ATOMIC_ACQUIRE);}
