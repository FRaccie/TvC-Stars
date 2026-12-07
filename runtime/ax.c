/* AX ucode HLE (Wii new-style command lists) + waveOut output. 96 samples (3 ms @ 32 kHz) per command list. */
#include "ppc.h"
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#define N 96
static int nodev;
uint32_t g_ax_lists,g_ax_voices;extern uint64_t g_pt[6];extern uint64_t g_irq_tb,g_irq_max,g_ax_tb,g_gx_tb,g_gx_max,g_swap_tb;extern uint32_t g_ai_raise,g_ai_ack,g_ai_lost,g_ai_lat3,g_ai_latmax;
static int32_t mainL[N],mainR[N],mainS[N],auxL[3][N],auxR[3][N],auxS[3][N];
static int upd=-1;                                   /* 5 if PBUpdatesWii present, 0 if not */
static uint16_t pb[192];
static uint32_t pba(uint32_t a){return (a&0x1FFFFFFFu)|0x80000000u;}
#define W(i) pb[(i)>=53?(i)+upd-5:(i)]               /* word index assuming updates present */
static int16_t clamp16(int32_t v){return (int16_t)(v<-32768?-32768:v>32767?32767:v);}
/* ---------- host output (waveOut ring) ---------- */
#define RING (32000*2)
static int16_t ring[RING*2];static volatile uint32_t rw,rr;static HWAVEOUT wo;static WAVEHDR hdr[8];static int16_t hb[8][320*2];static HANDLE ev;
volatile uint32_t g_au_under,g_au_drop,g_au_push;
static DWORD WINAPI play(LPVOID p){(void)p;for(;;){WaitForSingleObject(ev,INFINITE);for(int i=0;i<8;i++)if(hdr[i].dwFlags&WHDR_DONE){
  for(int k=0;k<320;k++){if(rr!=rw){hb[i][2*k]=ring[(rr%RING)*2];hb[i][2*k+1]=ring[(rr%RING)*2+1];rr++;}else{hb[i][2*k]=hb[i][2*k+1]=0;g_au_under++;}}
  hdr[i].dwFlags&=~WHDR_DONE;waveOutWrite(wo,&hdr[i],sizeof hdr[i]);}}}
static void out_init(void){static int done;if(done)return;done=1;if(getenv("TVC_MUTE")){nodev=1;return;}  /* TVC_MUTE: no host audio output (mixing still runs) */WAVEFORMATEX f={WAVE_FORMAT_PCM,2,32000,32000*4,4,16,0};ev=CreateEventA(0,0,0,0);
 if(waveOutOpen(&wo,WAVE_MAPPER,&f,(DWORD_PTR)ev,0,CALLBACK_EVENT)!=MMSYSERR_NOERROR){fprintf(stderr,"[ax] no audio device\n");nodev=1;return;}
 for(int i=0;i<8;i++){memset(hb[i],0,sizeof hb[i]);hdr[i].lpData=(LPSTR)hb[i];hdr[i].dwBufferLength=sizeof hb[i];waveOutPrepareHeader(wo,&hdr[i],sizeof hdr[i]);waveOutWrite(wo,&hdr[i],sizeof hdr[i]);}
 CreateThread(0,0,play,0,0,0);}
uint32_t ax_buffered(void){if(nodev)return 0;static uint32_t lrr;static DWORD lt;DWORD now=GetTickCount();if(rr!=lrr||rw==rr){lrr=rr;lt=now;}else if(now-lt>300){static int n;if(n++<3)fprintf(stderr,"[ax] audio device stalled, dropping\n");rr=rw;lrr=rr;lt=now;}return rw-rr;}
static double rms_acc;static uint32_t rms_n;
static FILE*wavf;static int wav_on=-1;
static void wav_put(int16_t l,int16_t r){if(wav_on<0){wav_on=getenv("TVC_WAV")!=0;if(wav_on){wavf=fopen("audio_dump.raw","wb");}}if(wavf){int16_t b[2]={l,r};fwrite(b,4,1,wavf);}}
static void out_push(int16_t l,int16_t r){extern volatile int g_noshow;if(g_noshow)return;wav_put(l,r);rms_acc+=(double)l*l;rms_n++;g_au_push++;if(rw-rr>=RING-1){g_au_drop++;return;}ring[(rw%RING)*2]=l;ring[(rw%RING)*2+1]=r;rw++;}
/* ---------- voice processing ---------- */
static int detect(uint16_t*p){/* plausibility of audio_addr block for a given layout */
 for(int u=5;u>=0;u-=5){int b=60+u-5;uint16_t loop=p[b],fmt=p[b+1];if(loop<=1&&(fmt==0||fmt==0x0A||fmt==0x19)&&p[88+u-5]<8)return u;}return -1;}
static int32_t fetch(uint32_t*cur,int fmt){uint32_t a=*cur;int32_t s;
 if(fmt==0x0A){s=(int16_t)ld16(pba(a*2));(*cur)++;return s;}
 if(fmt==0x19){s=(int8_t)ld8(pba(a))<<8;(*cur)++;return s;}
 if((a&15)==0){W(85)=(uint16_t)ld8(pba(a>>1));a+=2;}
 int ps=W(85),sc=1<<(ps&15),ci=(ps>>4)&7;int nib=(ld8(pba(a>>1))>>((a&1)?0:4))&15;if(nib>=8)nib-=16;
 int32_t c1=(int16_t)W(68+ci*2),c2=(int16_t)W(69+ci*2),y1=(int16_t)W(86),y2=(int16_t)W(87);
 s=((nib*sc)<<11)+1024+c1*y1+c2*y2;s=clamp16(s>>11);W(87)=(uint16_t)y1;W(86)=(uint16_t)s;*cur=a+1;return s;}
static void voice(void){if(W(8)!=1)return;g_ax_voices++;
 int fmt=W(61);uint32_t cur=(uint32_t)W(66)<<16|W(67),end=(uint32_t)W(64)<<16|W(65),loop=(uint32_t)W(62)<<16|W(63);
 uint32_t ratio=(uint32_t)W(88)<<16|W(89),frac=W(90);int16_t last[4];for(int i=0;i<4;i++)last[i]=(int16_t)W(91+i);
 int32_t smp[N];int stopped=0;
 for(int i=0;i<N;i++){
  if(!stopped){frac+=ratio;while(frac>=0x10000){frac-=0x10000;last[0]=last[1];last[1]=last[2];last[2]=last[3];
    last[3]=(int16_t)fetch(&cur,fmt);
    if(cur>end){if(W(60)){cur=loop;if(fmt==0){W(85)=W(95);if(!W(9)){W(86)=W(96);W(87)=W(97);}}}else{stopped=1;W(8)=0;break;}}}}
  smp[i]=last[2]+(((int32_t)(last[3]-last[2])*(int32_t)frac)>>16);}
 W(66)=(uint16_t)(cur>>16);W(67)=(uint16_t)cur;W(90)=(uint16_t)frac;for(int i=0;i<4;i++)W(91+i)=(uint16_t)last[i];
 int32_t ve=(int16_t)W(58),vd=(int16_t)W(59);
 for(int i=0;i<N;i++){smp[i]=(smp[i]*ve)>>15;ve+=vd;}W(58)=(uint16_t)ve;
 if(W(98)){int32_t y=(int16_t)W(99),a0=W(100),b0=(int16_t)W(101);for(int i=0;i<N;i++){y=(a0*smp[i]+b0*y)>>15;smp[i]=y;}W(99)=(uint16_t)y;}
 int32_t*dst[12]={mainL,mainR,auxL[0],auxR[0],auxL[1],auxR[1],auxL[2],auxR[2],mainS,auxS[0],auxS[1],auxS[2]};
 for(int m=0;m<12;m++){int32_t v=W(10+2*m),d=(int16_t)W(11+2*m);if(!v&&!d)continue;
  for(int i=0;i<N;i++){dst[m][i]+=(smp[i]*v)>>15;v+=d;if(v<0)v=0;if(v>0xFFFF)v=0xFFFF;}W(10+2*m)=(uint16_t)v;}}
static void process(uint32_t a){int guard=0;while(a&&guard++<256){uint32_t p=pba(a);if(ld16(p+16)!=1){a=(uint32_t)ld16(p)<<16|ld16(p+2);continue;}for(int i=0;i<192;i++)pb[i]=(uint16_t)ld16(p+2*i);
  if(upd<0){int u=detect(pb);if(u>=0&&pb[8]==1){upd=u;fprintf(stderr,"[ax] PB layout: updates block %s\n",u?"present":"absent");}}
  if(upd>=0){voice();   /* write back only what the mixer changes: a full 384-byte write-back raced the CPU and undid its own PB/neighbour updates (gallery THP crash) */
   static const uint8_t WB[]={8,10,12,14,16,18,20,22,24,26,28,30,32,58,66,67,85,86,87,90,91,92,93,94,99};
   for(size_t j=0;j<sizeof WB;j++){int i=WB[j],x=i>=53?i+upd-5:i;st16(p+2*x,pb[x]);}}
  a=(uint32_t)pb[0]<<16|pb[1];}}
static void mixaux(int id,uint32_t vol,uint32_t wr,uint32_t rd){uint32_t w=pba(wr),r=pba(rd);
 for(int i=0;i<N;i++){st32(w+4*i,(uint32_t)auxL[id][i]);st32(w+4*(N+i),(uint32_t)auxR[id][i]);st32(w+4*(2*N+i),(uint32_t)auxS[id][i]);}
 for(int i=0;i<N;i++){mainL[i]+=((int32_t)ld32(r+4*i)*(int32_t)vol)>>15;mainR[i]+=((int32_t)ld32(r+4*(N+i))*(int32_t)vol)>>15;}}
static void output(uint32_t vol,uint32_t lr){uint32_t o=pba(lr);
 for(int i=0;i<N;i++){int16_t l=clamp16((mainL[i]*(int32_t)vol)>>15),r=clamp16((mainR[i]*(int32_t)vol)>>15);st16(o+4*i,(uint16_t)r);st16(o+4*i+2,(uint16_t)l);}}
/* AI DMA: play the buffer from RAM when the AI starts it (THP movies mix their audio into it after AX) */
void ax_play_block(uint32_t addr,uint32_t bytes){out_init();uint32_t o=pba(addr);for(uint32_t i=0;i+4<=bytes;i+=4)out_push((int16_t)ld16(o+i+2),(int16_t)ld16(o+i));}
void ax_cmdlist(uint32_t addr){g_ax_lists++;out_init();
 if(getenv("TVC_AXSTAT")&&g_ax_lists%1000==0){fprintf(stderr,"[ax] pt=%.0f/%.0f/%.0f/%.0f/%.0f irq=%.0fms irqmax=%.1fms gx=%.0fms gxmax=%.1fms swap=%.0fms mix=%.1fms ai=%u/%u lost=%u lat3=%u max=%ums lists=%u voices=%u rms=%.0f ring=%u\n",g_pt[0]/60750.0,g_pt[1]/60750.0,g_pt[2]/60750.0,g_pt[3]/60750.0,g_pt[4]/60750.0,g_irq_tb/60750.0,g_irq_max/60750.0,g_gx_tb/60750.0,g_gx_max/60750.0,g_swap_tb/60750.0,g_ax_tb/60750.0,g_ai_raise,g_ai_ack,g_ai_lost,g_ai_lat3,g_ai_latmax,g_ax_lists,g_ax_voices,rms_n?__builtin_sqrt(rms_acc/rms_n):0.0,rw-rr);rms_acc=0;rms_n=0;}uint32_t p=pba(addr);
#define A32(k) ((uint32_t)ld16(p+2*(k))<<16|ld16(p+2*(k)+2))
 for(int guard=0;guard<64;guard++){uint16_t c=(uint16_t)ld16(p);p+=2;
  switch(c){
  case 0x00:memset(mainL,0,sizeof mainL);memset(mainR,0,sizeof mainR);memset(mainS,0,sizeof mainS);memset(auxL,0,sizeof auxL);memset(auxR,0,sizeof auxR);memset(auxS,0,sizeof auxS);p+=4;break;
  case 0x01:case 0x02:{uint32_t s=pba(A32(0));for(int i=0;i<N;i++){int32_t v=(int32_t)ld32(s+4*i);mainL[i]+=c==1?v:-v;mainR[i]+=v;}p+=4;break;}
  case 0x03:{uint32_t s=pba(A32(0));for(int i=0;i<N;i++){mainL[i]+=(int32_t)ld32(s+4*i);mainR[i]-=(int32_t)ld32(s+4*(N+i));}p+=4;break;}
  case 0x04:process(A32(0));p+=4;break;
  case 0x05:case 0x06:case 0x07:{uint32_t v=ld16(p);mixaux(c-5,v,(uint32_t)ld16(p+2)<<16|ld16(p+4),(uint32_t)ld16(p+6)<<16|ld16(p+8));p+=10;break;}
  case 0x08:case 0x09:p+=26;break;
  case 0x0A:p+=8;break;
  case 0x0B:case 0x0C:{uint32_t v=ld16(p);output(v,(uint32_t)ld16(p+6)<<16|ld16(p+8));p+=10;break;}
  case 0x0D:p+=16;break;
  case 0x0E:return;
  default:{static int w;if(w++<4)fprintf(stderr,"[ax] unknown cmd %04X\n",c);return;}}}}

void ax_state(void(*f)(void*,size_t)){f(&upd,sizeof upd);f(pb,sizeof pb);}
