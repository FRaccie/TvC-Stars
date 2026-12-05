/* GX texture decoding to RGBA8 + GL texture cache. */
#include "ppc.h"
#include <windows.h>
#include <GL/gl.h>
#include <stdlib.h>
#include <stdio.h>
uint8_t g_tmem[1<<20];
static uint32_t pal(uint16_t v,int fmt){uint8_t r,g,b,a;
 if(fmt==0){r=g=b=v&0xFF;a=v>>8;}                          /* IA8 */
 else if(fmt==1){r=((v>>11)&31)*255/31;g=((v>>5)&63)*255/63;b=(v&31)*255/31;a=255;}
 else if(v&0x8000){r=((v>>10)&31)*255/31;g=((v>>5)&31)*255/31;b=(v&31)*255/31;a=255;}
 else{a=((v>>12)&7)*255/7;r=((v>>8)&15)*17;g=((v>>4)&15)*17;b=(v&15)*17;}
 return r|g<<8|b<<16|(uint32_t)a<<24;}
static uint16_t be16(const uint8_t*p){return (uint16_t)(p[0]<<8|p[1]);}
static void cmpr_block(const uint8_t*s,uint32_t*o,int stride){uint16_t c0=be16(s),c1=be16(s+2);uint32_t c[4];c[0]=pal(c0,1);c[1]=pal(c1,1);
 uint8_t r0=c[0]&255,g0=(c[0]>>8)&255,b0=(c[0]>>16)&255,r1=c[1]&255,g1=(c[1]>>8)&255,b1=(c[1]>>16)&255;
 if(c0>c1){c[2]=((2*r0+r1)/3)|((2*g0+g1)/3)<<8|((2*b0+b1)/3)<<16|0xFF000000u;c[3]=((r0+2*r1)/3)|((g0+2*g1)/3)<<8|((b0+2*b1)/3)<<16|0xFF000000u;}
 else{c[2]=((r0+r1)/2)|((g0+g1)/2)<<8|((b0+b1)/2)<<16|0xFF000000u;c[3]=c[2]&0x00FFFFFFu;}
 for(int y=0;y<4;y++){uint8_t bits=s[4+y];for(int x=0;x<4;x++)o[y*stride+x]=c[(bits>>(6-2*x))&3];}}
/* decode w x h texture of format fmt at src into out (RGBA8, w*h) */
void tex_decode(uint32_t*out,const uint8_t*s,int w,int h,int fmt,int tlut_off,int tlut_fmt){
 static const int bw[16]={8,8,8,4,4,4,4,0,8,8,4,0,0,0,8,0},bh[16]={8,4,4,4,4,4,4,0,8,4,4,0,0,0,8,0};
 int BW=bw[fmt&15],BH=bh[fmt&15];if(!BW){memset(out,0xFF,w*h*4);return;}
 const uint8_t*tl=g_tmem+tlut_off;
 for(int by=0;by<h;by+=BH)for(int bx=0;bx<w;bx+=BW){
  if(fmt==14){for(int sb=0;sb<4;sb++){int ox=bx+(sb&1)*4,oy=by+(sb>>1)*4;uint32_t tmp[16];cmpr_block(s,tmp,4);s+=8;
    for(int y=0;y<4;y++)for(int x=0;x<4;x++)if(ox+x<w&&oy+y<h)out[(oy+y)*w+ox+x]=tmp[y*4+x];}continue;}
  if(fmt==6){for(int i=0;i<16;i++){int x=bx+(i&3),y=by+(i>>2);if(x<w&&y<h)out[y*w+x]=s[i*2+1]|s[i*2+32]<<8|s[i*2+33]<<16|(uint32_t)s[i*2]<<24;}s+=64;continue;}
  for(int y=0;y<BH;y++)for(int x=0;x<BW;x++){uint32_t c;int i=y*BW+x;
   switch(fmt){
   case 0:{uint8_t v=(s[i>>1]>>((i&1)?0:4))&15;v*=17;c=v|v<<8|v<<16|(uint32_t)v<<24;break;}
   case 1:{uint8_t v=s[i];c=v|v<<8|v<<16|(uint32_t)v<<24;break;}
   case 2:{uint8_t v=s[i],l=(v&15)*17,a=(v>>4)*17;c=l|l<<8|l<<16|(uint32_t)a<<24;break;}
   case 3:{uint8_t a=s[i*2],l=s[i*2+1];c=l|l<<8|l<<16|(uint32_t)a<<24;break;}
   case 4:c=pal(be16(s+i*2),1);break;
   case 5:c=pal(be16(s+i*2),2);break;
   case 8:{int v=(s[i>>1]>>((i&1)?0:4))&15;c=pal(be16(tl+v*2),tlut_fmt);break;}
   case 9:c=pal(be16(tl+s[i]*2),tlut_fmt);break;
   case 10:c=pal(be16(tl+(be16(s+i*2)&0x3FFF)*2),tlut_fmt);break;
   default:c=0xFFFFFFFFu;}
   if(bx+x<w&&by+y<h)out[(by+y)*w+bx+x]=c;}
  s+=(fmt==0||fmt==8)?32:(fmt==1||fmt==2||fmt==9)?32:32;}}
uint32_t tex_size(int w,int h,int fmt){static const int bw[16]={8,8,8,4,4,4,4,0,8,8,4,0,0,0,8,0},bh[16]={8,4,4,4,4,4,4,0,8,4,4,0,0,0,8,0};
 int BW=bw[fmt&15],BH=bh[fmt&15];if(!BW)return 0;uint32_t blocks=((w+BW-1)/BW)*((h+BH-1)/BH);return blocks*(fmt==6?64:32);}
/* big textures: decode in horizontal bands (multiples of the block height) on the Windows thread pool; identical output */
typedef struct{uint32_t*out;const uint8_t*s;int w,h,fmt,tlo,tlf;volatile LONG*left;HANDLE ev;}TDJ;
static VOID CALLBACK td_cb(PTP_CALLBACK_INSTANCE i,void*a){(void)i;TDJ*j=a;tex_decode(j->out,j->s,j->w,j->h,j->fmt,j->tlo,j->tlf);InterlockedDecrement(j->left);}
static void tex_decode_mt(uint32_t*out,const uint8_t*s,int w,int h,int fmt,int tlo,int tlf){
 static const int bh[16]={8,4,4,4,4,4,4,0,8,4,4,0,0,0,8,0};static int off=-1;if(off<0)off=getenv("TVC_NOMTDEC")!=0;
 int BH=bh[fmt&15];if(off||!BH||w*h<65536||h<BH*8){tex_decode(out,s,w,h,fmt,tlo,tlf);return;}
 int rows=(h+BH-1)/BH,nb=4;int per=(rows+nb-1)/nb;TDJ j[4];volatile LONG left=0;HANDLE ev=0;
 int n=0;for(int b=0;b<nb;b++){int r0=b*per,r1=r0+per;if(r1>rows)r1=rows;if(r0>=r1)break;int y0=r0*BH,y1=r1*BH;if(y1>h)y1=h;
  j[n]=(TDJ){out+(size_t)y0*w,s+tex_size(w,y0,fmt),w,y1-y0,fmt,tlo,tlf,&left,ev};n++;}
 left=n-1;for(int k=1;k<n;k++)if(!TrySubmitThreadpoolCallback(td_cb,&j[k],0)){tex_decode(j[k].out,j[k].s,w,j[k].h,fmt,tlo,tlf);InterlockedDecrement(&left);}
 tex_decode(j[0].out,j[0].s,w,j[0].h,fmt,tlo,tlf);while(left>0)SwitchToThread();
 {static int ck=-1;if(ck<0)ck=getenv("TVC_MTCHECK")!=0;if(ck){uint32_t*t=malloc((size_t)w*h*4);tex_decode(t,s,w,h,fmt,tlo,tlf);static int nc,nb2;nc++;if(memcmp(t,out,(size_t)w*h*4)){nb2++;fprintf(stderr,"[mtdec] MISMATCH %dx%d f%d\n",w,h,fmt);}if(nc%20==0)fprintf(stderr,"[mtdec] %d checked %d bad\n",nc,nb2);free(t);}}}
/* cache */
typedef struct{uint32_t addr,key,hash,tl;GLuint id;uint32_t used,chk;}TC;static int dm[2048];extern uint32_t g_frames;static TC tc[4096];static uint32_t tick;
static uint32_t hash(const uint8_t*p,uint32_t n){uint32_t h=2166136261u;for(uint32_t i=0;i<n;i+=4){uint32_t v;memcpy(&v,p+i,4);h=(h^v)*16777619u;}return h;}
GLuint efb_lookup(uint32_t);
uint64_t g_tex_tb;uint64_t rt_tb(void);static GLuint tex_get_(uint32_t addr,int w,int h,int fmt,int tlo,int tlf,int nl,int *fresh);
GLuint tex_get(uint32_t addr,int w,int h,int fmt,int tlo,int tlf,int nl,int *fresh){uint64_t t=rt_tb();GLuint r=tex_get_(addr,w,h,fmt,tlo,tlf,nl,fresh);g_tex_tb+=rt_tb()-t;return r;}
static GLuint tex_get_(uint32_t addr,int w,int h,int fmt,int tlo,int tlf,int nl,int *fresh){tick++;{GLuint t=efb_lookup(addr);if(t){*fresh=2;return t;}}uint32_t n=0;for(int l=0;l<nl;l++){int lw=w>>l,lh=h>>l;n+=tex_size(lw?lw:1,lh?lh:1,fmt);}const uint8_t*s=MP(addr|0x80000000u);
 uint32_t key=(uint32_t)w|(uint32_t)h<<11|(uint32_t)fmt<<22|(uint32_t)nl<<26,tl=(fmt>=8&&fmt<=10)?(hash(g_tmem+tlo,fmt==8?32:512)^(uint32_t)tlf):0;
 uint32_t slot=((addr>>5)^key^(tl*2654435761u))&2047;{TC*q=&tc[dm[slot]];if(q->id&&q->addr==addr&&q->key==key&&q->tl==tl&&q->chk==g_frames){q->used=tick;*fresh=0;return q->id;}}
 uint32_t hv=hash(s,n);
 int lru=0;for(int i=0;i<4096;i++){if(tc[i].id&&tc[i].addr==addr&&tc[i].key==key&&tc[i].hash==hv&&tc[i].tl==tl){tc[i].used=tick;tc[i].chk=g_frames;dm[slot]=i;*fresh=0;return tc[i].id;}if(tc[i].used<tc[lru].used)lru=i;}
 {extern uint32_t g_texnew,g_texpx;g_texnew++;g_texpx+=w*h;}TC*e=&tc[lru];if(!e->id)glGenTextures(1,&e->id);if(getenv("TVC_HRLOG"))fprintf(stderr,"[tex] %08X %dx%d f%d tlo=%X tlf=%d\n",addr,w,h,fmt,tlo,tlf);uint32_t*px=malloc((size_t)w*h*4);tex_decode_mt(px,s,w,h,fmt,tlo,tlf);{static int dt=-1;static int nd;if(dt<0)dt=getenv("TVC_DUMPTEX")!=0;if(dt&&h==1&&nd<40){char fn[64];sprintf(fn,"tex_%02d_%08X_%dx%d_f%d_t%d.raw",nd++,addr,w,h,fmt,tlf);FILE*f=fopen(fn,"wb");if(f){fwrite(px,4,(size_t)w*h,f);fclose(f);}}}
 glBindTexture(GL_TEXTURE_2D,e->id);{int hires_apply(const uint8_t*,int,int,int,int,int,int,const uint32_t*);if(!hires_apply(s,w,h,fmt,nl,tlo,tlf,px)){glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,px);
 {uint32_t off=tex_size(w,h,fmt);for(int l=1;l<nl;l++){int lw=w>>l,lh=h>>l;lw=lw?lw:1;lh=lh?lh:1;tex_decode_mt(px,s+off,lw,lh,fmt,tlo,tlf);glTexImage2D(GL_TEXTURE_2D,l,GL_RGBA8,lw,lh,0,GL_RGBA,GL_UNSIGNED_BYTE,px);off+=tex_size(lw,lh,fmt);}
  glTexParameteri(GL_TEXTURE_2D,0x813D/*MAX_LEVEL*/,nl-1);}}}free(px);
 e->addr=addr;e->key=key;e->hash=hv;e->tl=tl;e->used=tick;e->chk=g_frames;dm[slot]=(int)(e-tc);*fresh=1;return e->id;}
void tex_load_tlut(uint32_t src,uint32_t v){uint32_t off=(v&0x3FF)<<9,cnt=((v>>10)&0x7FF)*32;if(off+cnt<=sizeof g_tmem)memcpy(g_tmem+off,MP(src|0x80000000u),cnt);}
