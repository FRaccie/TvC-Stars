void rt_wake(void);
/* Minimal Wii hardware register layer (Hollywood/Broadway MMIO). Backing store = committed RAM at 0xCC/0xCD. */
#include "ppc.h"
#include <stdio.h>
#include <stdlib.h>
static uint8_t seen[0x20000];
static uint32_t rawr(uint32_t a,int sz){uint8_t*p=MP(a);return sz==4?(uint32_t)p[0]<<24|p[1]<<16|p[2]<<8|p[3]:sz==2?(uint32_t)p[0]<<8|p[1]:p[0];}
/* 256-byte blocks of the 0xCC/0xCD 64 KB register windows ever written through raww (all writes to the backing go through
   it): rollback saves only these, the rest still holds its initial contents (state.c misc_save, TVC_STATE_FULLMMIO=1 off) */
uint8_t g_mmio_touched[512];
static void raww(uint32_t a,uint32_t v,int sz){uint8_t*p=MP(a);if(!(a&0x00FF0000u)){g_mmio_touched[((a>>16)&0x100)|((a>>8)&0xFF)]=1;g_mmio_touched[((a>>16)&0x100)|(((a+(uint32_t)sz-1)>>8)&0xFF)]=1;}if(sz==4){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}else if(sz==2){p[0]=v>>8;p[1]=v;}else p[0]=v;}
static void logacc(const char*k,uint32_t a,uint32_t v){uint32_t i=(a&0xFFFF)|((a>>8)&0x10000);if(!seen[i]){seen[i]=1;fprintf(stderr,"[mmio] %s %08X = %08X\n",k,a,v);}}
uint32_t g_wgp_bytes;uint32_t g_vi_line;
extern volatile int g_irq;uint32_t si_r(uint32_t);void si_w(uint32_t,uint32_t);uint32_t si_pending(void);uint32_t gx_pending(void);uint32_t gx_pe_r(uint32_t);void gx_pe_w(uint32_t,uint32_t);void si_vi_tick(void);int ios_request(uint32_t req);
static uint32_t ipc_ctrl,rq[64],rqh,rqt;
static void ipc_update(void){uint32_t f=rawr(0xCD000030,4)&~0x40000000u;
 if(((ipc_ctrl&2)&&(ipc_ctrl&0x20))||((ipc_ctrl&4)&&(ipc_ctrl&0x10)))f|=0x40000000u;raww(0xCD000030,f,4);g_irq=1;rt_wake();}
static uint64_t rqd[64];static int ipl=-1;static uint32_t ilog[256],iln;static void ipl_add(uint32_t v){ilog[iln++&255]=v;}
void ipc_dump(void){if(ipl<=0)return;fprintf(stderr,"[ipc] ctrl=%X q=%u/%u:",ipc_ctrl,rqh,rqt);for(uint32_t i=iln>40?iln-40:0;i<iln;i++)fprintf(stderr," %08X",ilog[i&255]);fprintf(stderr,"\n");}
uint64_t rt_tb(void);
/* replies are delivered ~1 ms after the request, like real IOS: an instant reply races the game's own bookkeeping (lost DVD replies -> boot stalls) */
static int ipc_relaunch;/* after a reply IOS waits for the PPC's relaunch (ctrl bit 3) before the next one */
static void ipc_try_reply(void){if(!(ipc_ctrl&6)&&!ipc_relaunch&&rqh!=rqt&&rt_tb()>=rqd[rqh&63]){ipc_relaunch=1;if(ipl)ipl_add(0x80000000u|rq[rqh&63]);raww(0xCD000008,rq[rqh++&63],4);ipc_ctrl|=4;}ipc_update();}
static void ipc_due(void){if(!(ipc_ctrl&6)&&!ipc_relaunch&&rqh!=rqt&&rt_tb()>=rqd[rqh&63])ipc_try_reply();}
void ipc_reply(uint32_t req){rqd[rqt&63]=0;rq[rqt++&63]=req;ipc_try_reply();}
static void ipc_ctrl_w(uint32_t v){if(v&8)ipc_relaunch=0;if(ipl<0)ipl=getenv("TVC_IPCLOG")!=0;if(ipl)ipl_add(v<<28|(rawr(0xCD000000,4)&0x0FFFFFFF)*(v&1));if(v&2)ipc_ctrl&=~2u;if(v&4)ipc_ctrl&=~4u;ipc_ctrl=(ipc_ctrl&7)|(v&0x38);
 if(v&1){ipc_ctrl|=2;uint32_t req=rawr(0xCD000000,4);if(ios_request(req|0x80000000u)){rqd[rqt&63]=0;rq[rqt++&63]=req;}}ipc_try_reply();}
/* ---- DSP (AX ucode HLE at mailbox level) + AI DMA ---- */
uint32_t g_ai_raise,g_ai_ack,g_ai_lost;uint64_t rt_tb(void);uint64_t g_ax_tb;static uint64_t ai_t0;uint32_t g_ai_lat3,g_ai_latmax;static volatile uint16_t dspcr;static uint32_t dmq[64],dmh,dmt,cpu_mail,cmdlist_next;static uint32_t aidma_ms,aidma_acc;
static void dsp_push(uint32_t m){dmq[dmt++&63]=m;__atomic_fetch_or(&dspcr,0x80,__ATOMIC_SEQ_CST);g_irq=1;rt_wake();}
static int upload_left,boot_param,rom_wait=1;
static void dsp_mail(uint32_t m){
 if(upload_left){if(--upload_left==0){dsp_push(0xDCD10000u);}return;}
 if(m==0xCDD10001u){upload_left=8;return;}
 if((m>>16)==0x80F3){if(m==0x80F3D001u)upload_left=1;else boot_param=1;return;}
 if(boot_param){boot_param=0;return;}
 if(cmdlist_next){cmdlist_next=0;void ax_cmdlist(uint32_t);uint64_t t0=rt_tb();ax_cmdlist(m);g_ax_tb+=rt_tb()-t0;dsp_push(0xDCD10002u);return;}
 if((m&0xFFFF0000u)==0xBABE0000u){cmdlist_next=1;return;}
 if(m==0xCDD10000u){dsp_push(0xDCD10001u);return;}
 if(getenv("TVC_DSPLOG"))fprintf(stderr,"[dsp] mail %08X\n",m);}
static uint32_t dsp_r(uint32_t r,int sz){(void)sz;
 switch(r){case 0x5000:return 0;case 0x5002:return 0;
 case 0x5004:if(dmh==dmt&&rom_wait){rom_wait=0;dmq[dmt++&63]=0x8071FEEDu;}return (dmh!=dmt)?(0x8000|(dmq[dmh&63]>>16)):0;
 case 0x5006:{uint32_t v=(dmh!=dmt)?(dmq[dmh&63]&0xFFFF):0;if(dmh!=dmt)dmh++;return v;}
 case 0x500A:return dspcr&~0x0801u;}
 return rawr(0xCC000000u|r,sz);}
static void dsp_w(uint32_t r,uint32_t v,int sz){
 switch(r){case 0x5000:cpu_mail=(v&0xFFFF)<<16|(cpu_mail&0xFFFF);return;
 case 0x5002:cpu_mail=(cpu_mail&0xFFFF0000u)|(v&0xFFFF);dsp_mail(cpu_mail);return;
 case 0x500A:if(v&0x08&&dspcr&0x08){g_ai_ack++;uint64_t d=(rt_tb()-ai_t0)/60750;if(d>=3)g_ai_lat3++;if(d>g_ai_latmax)g_ai_latmax=(uint32_t)d;}if(v&1){rom_wait=1;dmh=dmt;}{uint16_t o=dspcr,n;do n=(uint16_t)((o&0xA8&~(v&0xA8))|(v&~0xA8u&0xFFFF));while(!__atomic_compare_exchange_n(&dspcr,&o,n,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST));}return;}
 raww(0xCC000000u|r,v,sz);
 if(r==0x5036){uint32_t ctl=rawr(0xCC005036,2);aidma_ms=(ctl&0x8000)?((ctl&0x7FFF)*32*1000/(32000*4)):0;if(aidma_ms==0&&(ctl&0x8000))aidma_ms=1;if(getenv("TVC_AXSTAT")){static int k;if(k++<3)fprintf(stderr,"[ai] dma ctl=%04X ms=%u\n",ctl,aidma_ms);}}}
uint32_t ax_buffered(void);
void hw_tick_ms(void){if(aidma_ms&&!(dspcr&0x08)&&ax_buffered()<32*50){aidma_acc=0;if(dspcr&0x08)g_ai_lost++;else ai_t0=rt_tb();{void ax_play_block(uint32_t,uint32_t);uint32_t ad=((rawr(0xCC005030,2)&0x3FF)<<16|(rawr(0xCC005032,2)&0xFFE0)),ln=(rawr(0xCC005036,2)&0x7FFF)*32;if(ln&&ln<65536)ax_play_block(ad,ln);}__atomic_fetch_or(&dspcr,0x08,__ATOMIC_SEQ_CST);g_ai_raise++;g_irq=1;rt_wake();}}
/* det mode: called every virtual ms on the CPU thread. Raise the AI DMA interrupt every aidma_ms virtual ms once the previous
   one was acked, independent of the host audio buffer level (host output drops samples when its ring is full). */
static uint32_t det_ms_acc;uint32_t hw_det_ms_acc(int set,uint32_t v){if(set)det_ms_acc=v;return det_ms_acc;}
void hw_tick_ms_det(void){if(!aidma_ms||(dspcr&0x08)){det_ms_acc=0;return;}if(++det_ms_acc<aidma_ms)return;det_ms_acc=0;
 {extern int g_resim;void ax_play_block(uint32_t,uint32_t);uint32_t ad=((rawr(0xCC005030,2)&0x3FF)<<16|(rawr(0xCC005032,2)&0xFFE0)),ln=(rawr(0xCC005036,2)&0x7FFF)*32;if(ln&&ln<65536&&!g_resim)ax_play_block(ad,ln);}  /* resim: no host audio */
 __atomic_fetch_or(&dspcr,0x08,__ATOMIC_SEQ_CST);g_ai_raise++;g_irq=1;rt_wake();}
static uint32_t dsp_pending(void){return ((dspcr&0x08)&&(dspcr&0x10))||((dspcr&0x20)&&(dspcr&0x40))||((dspcr&0x80)&&(dspcr&0x100));}
uint32_t hw_intsr(void){uint32_t v=rawr(0xCC003000,4)&~(0x4000u|0x100u);if(rawr(0xCD000030,4)&rawr(0xCD000034,4))v|=0x4000;
 for(int i=0;i<4;i++){uint32_t d=rawr(0xCC002030+4*i,4);if((d&0x80000000u)&&(d&0x10000000u))v|=0x100;}
 if(si_pending())v|=0x8;else v&=~0x8u;
 v=(v&~0x600u)|gx_pending();if(dsp_pending())v|=0x40;else v&=~0x40u;return v;}
uint32_t hw_pending(void){ipc_due();return hw_intsr()&rawr(0xCC003004,4);}
void hw_vi_tick(void){for(int i=0;i<4;i++){uint32_t d=rawr(0xCC002030+4*i,4);if(d&0x10000000u)raww(0xCC002030+4*i,d|0x80000000u,4);}si_vi_tick();g_irq=1;rt_wake();}
void wgp_push(uint32_t v,int sz);
uint32_t mmio_r(uint32_t a,int sz){
 if((a>>20)==0xCD8)a=0xCD000000u|(a&0xFFFF);
 uint32_t r=a&0x00FFFFFF; if((a>>24)==0xCC&&r>=0x6000&&r<0x7000)a=0xCD000000|r; /* legacy mirror */
 r=a&0x00FFFFFF;
 if((a>>24)==0xCC){
  if(r==0x302C)return 0x46000000|0x2C; /* PI flipper rev */
  if(r==0x3000)return hw_intsr();
  if(r>=0x5000&&r<0x5040)return dsp_r(r,sz);
  if(r>=0x1000&&r<0x1100)return gx_pe_r(r);
  if(r==0x0000)return 0x000C;
  if(r==0x202C||r==0x202E){g_vi_line=(g_vi_line+1)%625;return r==0x202C?g_vi_line:0;} /* VI beam pos */
 }
 if(a==0xCD000004)return ipc_ctrl;
 if((a&0xFFFFFF00u)==0xCD006400u)return si_r(a);
 uint32_t v=rawr(a,sz);logacc("R",a,v);return v;}
void mmio_w(uint32_t a,uint32_t v,int sz){
 if((a&0xFFFFF000u)==0xCC008000u){wgp_push(v,sz);return;}   /* write-gather pipe first: ~36k writes per frame */
 if((a>>20)==0xCD8)a=0xCD000000u|(a&0xFFFF);
 uint32_t r=a&0x00FFFFFF;
 if((a>>24)==0xCC&&r>=0x8000&&r<0x9000){wgp_push(v,sz);return;}
 if((a>>24)==0xCC&&r>=0x6000&&r<0x7000)a=0xCD000000|r;
 r=a&0x00FFFFFF;
 if(a==0xCD000004){ipc_ctrl_w(v);return;}
 if((a>>24)==0xCC&&r>=0x1000&&r<0x1100){gx_pe_w(r,v);return;}
 if((a>>24)==0xCC&&r>=0x5000&&r<0x5040){dsp_w(r,v,sz);return;}
 if(a==0xCD000030){raww(a,rawr(a,4)&~v,4);ipc_update();return;}
 if(a==0xCC003000){raww(a,rawr(a,4)&~v,4);return;}
 raww(a,v,sz);
 if(a==0xCD000034){ipc_update();return;}
 if((a>>24)==0xCD&&r>=0x6800&&r<0x6800+0x14*3){ /* EXI: complete transfers instantly */
  uint32_t ch=(r-0x6800)/0x14,o=(r-0x6800)%0x14,b=0xCD006800+ch*0x14;
  if(o==0x0C&&(v&1)){raww(b+0x0C,v&~1u,4);raww(b,rawr(b,4)|8,4);} return;}
 if((a>>24)==0xCD&&r>=0x6400&&r<0x6500){ /* SI: complete com transfers */
  si_w(a,v);return;}
 logacc("W",a,v);}
uint32_t g_ipc_ctrl_dbg(void){return ipc_ctrl;}
uint32_t hw_ipc_inflight(void){return (rqt-rqh)+((ipc_ctrl&4)?1:0);}   /* IPC replies queued or not yet acked by the PPC */
/* rollback (state.c): emulated hardware state that lives outside guest RAM / MMIO backing */
void hw_state_blobs(void(*cb)(void*,size_t)){cb(&ipc_ctrl,4);cb(rq,sizeof rq);cb(&rqh,4);cb(&rqt,4);cb(rqd,sizeof rqd);cb(&ipc_relaunch,sizeof ipc_relaunch);cb((void*)&dspcr,2);cb(dmq,sizeof dmq);cb(&dmh,4);cb(&dmt,4);cb(&cpu_mail,4);cb(&cmdlist_next,4);cb(&aidma_ms,4);cb(&aidma_acc,4);cb(&upload_left,4);cb(&boot_param,4);cb(&rom_wait,4);cb(&det_ms_acc,4);cb(&g_vi_line,4);}
/* upstream's snapshot core (os.c st_save, TVC_RBTEST): the same state */
void hw_state(void(*f)(void*,size_t)){hw_state_blobs(f);f(&ai_t0,8);}
