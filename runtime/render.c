/* GX render front end: window, frame pacing, vertex decoding, GX state -> API-neutral draws (rb.h), EFB copies, present.
   The graphics API lives in a back end: rb_gl.c (OpenGL 4.3) or rb_vk.c (Vulkan 1.3). */
#include <stdarg.h>
#include "ppc.h"
#include "rb.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
extern unsigned char*g_mem;
extern uint32_t g_cp[256],g_bp[256],g_xf[0x1100];
int gx_vtx_size(int f);
char*gx_spec_src(int vk,const uint32_t*B,int early);uint64_t gx_shader_key(void);
const RB*rb;int rb_scale=2;
/* ---------- window ---------- */
uint64_t g_swap_tb;extern int cfg_scale,cfg_fullscreen,cfg_widescreen,cfg_vsync,cfg_aniso,cfg_msaa,cfg_renderer;static HWND hwnd;static int scale=2,winw=1280,winh=960;
static int fs;static WINDOWPLACEMENT wpl={sizeof wpl};
static void toggle_fs(void){DWORD st=GetWindowLongA(hwnd,GWL_STYLE);if(!fs){MONITORINFO mi={sizeof mi};GetWindowPlacement(hwnd,&wpl);GetMonitorInfoA(MonitorFromWindow(hwnd,MONITOR_DEFAULTTOPRIMARY),&mi);
 SetWindowLongA(hwnd,GWL_STYLE,st&~WS_OVERLAPPEDWINDOW);SetWindowPos(hwnd,HWND_TOP,mi.rcMonitor.left,mi.rcMonitor.top,mi.rcMonitor.right-mi.rcMonitor.left,mi.rcMonitor.bottom-mi.rcMonitor.top,SWP_NOOWNERZORDER|SWP_FRAMECHANGED);}
 else{SetWindowLongA(hwnd,GWL_STYLE,st|WS_OVERLAPPEDWINDOW);SetWindowPlacement(hwnd,&wpl);SetWindowPos(hwnd,0,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_FRAMECHANGED);}fs=!fs;}
int r_focused(void){return hwnd&&GetForegroundWindow()==hwnd;}
int menu_key(int);int menu_open(void);const uint32_t*menu_frame(int,int,int*,int*,int*,int*);void menu_set_gpu(const char*);
void r_set_fullscreen(int on){if(!!on!=fs)PostMessageA(hwnd,WM_APP+1,0,0);}int r_is_fullscreen(void){return fs;}void r_set_vsync(int on){(void)on;}void apply_vsync_ext(int on){(void)on;}
static volatile int g_f12;void r_shot(void){g_f12=1;}volatile int g_f11;volatile int g_autolog;
static LRESULT CALLBACK wp(HWND h,UINT m,WPARAM w,LPARAM l){if(m==WM_KEYDOWN&&w==VK_F12){g_f12=1;return 0;}if(m==WM_KEYDOWN&&w==VK_F9){extern volatile int g_vid_off;g_vid_off=!g_vid_off;char t[64];snprintf(t,64,"TvC - video HD %s (F9)",g_vid_off?"OFF":"ON");SetWindowTextA(h,t);return 0;}
 if(m==WM_KEYDOWN&&w==VK_F11&&(GetKeyState(VK_CONTROL)&0x8000)){g_f11=2;return 0;}if(m==WM_APP+1){toggle_fs();return 0;}if((m==WM_KEYDOWN||m==WM_SYSKEYDOWN)&&menu_key((int)w))return 0;
 if((m==WM_SYSKEYDOWN&&w==VK_RETURN&&(l&(1<<29)))||(m==WM_KEYDOWN&&w==VK_F11)){toggle_fs();{void cfg_set(const char*,int);cfg_fullscreen=fs;cfg_set("fullscreen",fs);}return 0;}
 if(m==WM_CLOSE){void net_quit(void);net_quit();ExitProcess(0);}if(m==WM_SIZE){winw=LOWORD(l);winh=HIWORD(l);}return DefWindowProcA(h,m,w,l);}
/* ---------- frame pacing ----------
   The game makes 60 frames/s. refresh=2 switches 144/165 Hz displays to 120 Hz; with a 60-multiple display the emulated VI is
   locked to vblank (vs_k vblanks per VI), otherwise each frame is presented just before the next emulated VI. */
extern int cfg_refresh;extern volatile uint64_t g_vi_period;static int vs_k=1;
static int cur_hz(void){DEVMODEA d;memset(&d,0,sizeof d);d.dmSize=sizeof d;EnumDisplaySettingsA(0,ENUM_CURRENT_SETTINGS,&d);return d.dmDisplayFrequency?(int)d.dmDisplayFrequency:60;}
static int hz_ok(int hz){return hz%60==0||hz%60==59;}
static void pace_init(void){int hz=cur_hz();
 if(cfg_refresh==2&&!hz_ok(hz)){DEVMODEA c;memset(&c,0,sizeof c);c.dmSize=sizeof c;EnumDisplaySettingsA(0,ENUM_CURRENT_SETTINGS,&c);
  static const int want[]={120,240,180,60};int done=0;
  for(int w=0;w<4&&!done;w++)for(DWORD i=0;!done;i++){DEVMODEA m;memset(&m,0,sizeof m);m.dmSize=sizeof m;if(!EnumDisplaySettingsA(0,i,&m))break;
   if(m.dmPelsWidth==c.dmPelsWidth&&m.dmPelsHeight==c.dmPelsHeight&&m.dmBitsPerPel==c.dmBitsPerPel&&(int)m.dmDisplayFrequency==want[w]){
    m.dmFields=DM_PELSWIDTH|DM_PELSHEIGHT|DM_BITSPERPEL|DM_DISPLAYFREQUENCY;if(ChangeDisplaySettingsExA(0,&m,0,CDS_FULLSCREEN,0)==DISP_CHANGE_SUCCESSFUL){done=1;fprintf(stderr,"[pace] display %d Hz -> %d Hz\n",hz,want[w]);hz=want[w];}}}}
 if(hz_ok(hz)){vs_k=(hz+30)/60;if(vs_k<1)vs_k=1;g_vi_period=(uint64_t)(60750000.0*vs_k/(hz%60==59?(hz+1)*1000.0/1001.0:(double)hz));}
 else{vs_k=0;}fprintf(stderr,"[pace] display %d Hz: %s\n",hz,vs_k?"VI locked to vblank":"internal timer");}
extern volatile LONG g_vi_req;extern volatile int g_vi_ext;
static DWORD WINAPI vbl_thread(LPVOID p){(void)p;typedef struct{HDC hDc;UINT hAdapter;LUID luid;UINT src;}OAH;typedef struct{UINT hAdapter;UINT hDevice;UINT src;}WVB;
 typedef LONG(APIENTRY*FO)(OAH*);typedef LONG(APIENTRY*FW)(WVB*);HMODULE m=GetModuleHandleA("gdi32.dll");FO fo=(FO)GetProcAddress(m,"D3DKMTOpenAdapterFromHdc");FW fw=(FW)GetProcAddress(m,"D3DKMTWaitForVerticalBlankEvent");
 if(!fo||!fw)return 0;OAH o;memset(&o,0,sizeof o);o.hDc=GetDC(0);if(fo(&o)!=0)return 0;WVB w={o.hAdapter,0,o.src};
 SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_TIME_CRITICAL);int n=0;for(;;){if(!vs_k||fw(&w)!=0){g_vi_ext=0;Sleep(5);continue;}g_vi_ext=1;if(++n>=vs_k){n=0;InterlockedExchange(&g_vi_req,1);{static int nv;static uint64_t t0;uint64_t rt_tb(void);uint64_t t=rt_tb();if(!t0)t0=t;if(++nv==240){double sec=(t-t0)/60750000.0;if(sec<3.88||sec>4.12){vs_k=0;g_vi_ext=0;fprintf(stderr,"[pace] vblank clock gives %.1f VI/s: using the internal timer\n",240/sec);return 0;}nv=0;t0=t;}}}}}
/* high-resolution waitable timer + short spin (hrtime.c, the same precise wait the det pacer and the netplay session use).
   Default; TVC_OLDPACE: the old Sleep(1) steps, then spin (TVC_NEWPACE, the earlier opt-in, is no longer needed) */
#include "hrtime.h"
static void pace_wait(uint64_t tgt){uint64_t rt_tb(void);static int init,old;if(!init){init=1;old=getenv("TVC_OLDPACE")!=0;}
 uint64_t t=rt_tb();if(!old){if(tgt>t)hr_wait_until(hr_now_ms()+(double)(tgt-t)/60750.0);return;}
 while((int64_t)(tgt-t)>2*60750){Sleep(1);t=rt_tb();}
 while(rt_tb()<tgt)YieldProcessor();}
void r_init(void){scale=cfg_scale;if(!getenv("TVC_NOMSCAP")){int mx=scale>=6?2:scale>=4?4:8;if(cfg_msaa>mx){fprintf(stderr,"[r] msaa %d -> %d (scale %d)\n",cfg_msaa,mx,scale);cfg_msaa=mx;}}rb_scale=scale;
 pace_init();if(vs_k&&!getenv("TVC_NOVBL"))CreateThread(0,0,vbl_thread,0,0,0);if(cfg_widescreen)winw=1280,winh=720;
 WNDCLASSA wc={0};wc.style=CS_OWNDC;wc.lpfnWndProc=wp;wc.hInstance=GetModuleHandleA(0);wc.lpszClassName="tvc";wc.hCursor=LoadCursor(0,IDC_ARROW);wc.hIcon=LoadIconA(wc.hInstance,MAKEINTRESOURCEA(1));RegisterClassA(&wc);
 RECT rc={0,0,winw,winh};AdjustWindowRect(&rc,WS_OVERLAPPEDWINDOW,0);
 hwnd=CreateWindowA("tvc","TvC native",WS_OVERLAPPEDWINDOW|WS_VISIBLE,CW_USEDEFAULT,CW_USEDEFAULT,rc.right-rc.left,rc.bottom-rc.top,0,0,wc.hInstance,0);
 {const char*e=getenv("TVC_RENDERER");int want=e?atoi(e):cfg_renderer;rb=0;
  if(want==1){if(rb_vk.init(hwnd,scale,cfg_msaa))rb=&rb_vk;else fprintf(stderr,"[r] Vulkan no disponible: uso OpenGL\n");}
  if(want==2){if(rb_dx.init(hwnd,scale,cfg_msaa))rb=&rb_dx;else fprintf(stderr,"[r] Direct3D 11 no disponible: uso OpenGL\n");}
  if(!rb){if(!rb_gl.init(hwnd,scale,cfg_msaa)){MessageBoxA(hwnd,"Could not start OpenGL 4.3 or Vulkan 1.3.","TvC",MB_ICONERROR);ExitProcess(1);}rb=&rb_gl;}}
 if(cfg_fullscreen)toggle_fs();
 fprintf(stderr,"[r] %s: %s\n",rb->name,rb->gpu());menu_set_gpu(rb->gpu());{void hires_init(void);hires_init();}}
/* ---------- vertex decoding ---------- */
static Vtx*vb;static uint32_t vcap;static uint32_t*ib;static uint32_t icap;
static float fx(uint32_t u){float f;memcpy(&f,&u,4);return f;}
static const uint8_t*src;
static float comp(int fmt,int sh){float v;switch(fmt){case 0:v=*src;src+=1;break;case 1:v=(int8_t)*src;src+=1;break;
 case 2:v=(uint16_t)(src[0]<<8|src[1]);src+=2;break;case 3:v=(int16_t)(src[0]<<8|src[1]);src+=2;break;
 default:{uint32_t u=(uint32_t)src[0]<<24|src[1]<<16|src[2]<<8|src[3];src+=4;return fx(u);}}return v/(float)(1<<sh);}
static void color(int fmt,uint8_t*o){const uint8_t*p=src;switch(fmt){
 case 0:{uint16_t v=p[0]<<8|p[1];o[0]=((v>>11)&31)*255/31;o[1]=((v>>5)&63)*255/63;o[2]=(v&31)*255/31;o[3]=255;src+=2;break;}
 case 1:o[0]=p[0];o[1]=p[1];o[2]=p[2];o[3]=255;src+=3;break;case 2:o[0]=p[0];o[1]=p[1];o[2]=p[2];o[3]=255;src+=4;break;
 case 3:{uint16_t v=p[0]<<8|p[1];o[0]=(v>>12)*17;o[1]=((v>>8)&15)*17;o[2]=((v>>4)&15)*17;o[3]=(v&15)*17;src+=2;break;}
 case 4:{uint32_t v=p[0]<<16|p[1]<<8|p[2];o[0]=((v>>18)&63)*255/63;o[1]=((v>>12)&63)*255/63;o[2]=((v>>6)&63)*255/63;o[3]=(v&63)*255/63;src+=3;break;}
 default:o[0]=p[0];o[1]=p[1];o[2]=p[2];o[3]=p[3];src+=4;}}
static const uint8_t*s_save;
static int open_attr(int type,int n,const uint8_t**sp){if(type<2)return type;uint32_t idx;if(type==2)idx=*(*sp)++;else{idx=(*sp)[0]<<8|(*sp)[1];*sp+=2;}
 s_save=*sp;src=MP((g_cp[0xA0+n]+idx*(g_cp[0xB0+n]&0xFF))|0x80000000u);return 1;}
static void close_attr(int type,const uint8_t**sp){if(type>=2)src=s_save;else *sp=src;}
static void decode(int f,uint32_t cnt,const uint8_t*p,uint32_t base){uint32_t lo=g_cp[0x50],hi=g_cp[0x60],a=g_cp[0x70+f],b=g_cp[0x80+f],c=g_cp[0x90+f];
 if(base+cnt>vcap){vcap=(base+cnt)*2;vb=realloc(vb,vcap*sizeof(Vtx));}
 int tc[8]={(a>>21)&1,b&1,(b>>9)&1,(b>>18)&1,(b>>27)&1,(c>>5)&1,(c>>14)&1,(c>>23)&1};
 int tf[8]={(a>>22)&7,(b>>1)&7,(b>>10)&7,(b>>19)&7,(b>>28)&7,(c>>6)&7,(c>>15)&7,(c>>24)&7};
 int ts[8]={(a>>25)&31,(b>>4)&31,(b>>13)&31,(b>>22)&31,c&31,(c>>9)&31,(c>>18)&31,(c>>27)&31};
 uint32_t mA=g_xf[0x1018],mB=g_xf[0x1019];uint8_t dm[9]={mA&63,(mA>>6)&63,(mA>>12)&63,(mA>>18)&63,(mA>>24)&63,mB&63,(mB>>6)&63,(mB>>12)&63,(mB>>18)&63};
 for(uint32_t v=0;v<cnt;v++){Vtx*o=&vb[base+v];memset(o,0,sizeof*o);memcpy(o->mi,dm,9);src=p;
  for(int i=0;i<9;i++)if(lo&(1u<<i))o->mi[i]=*src++&63;
  const uint8_t*sp=src;int t;
  t=(lo>>9)&3;if(t){open_attr(t,0,&sp);if(t==1)src=sp;int n=(a&1)?3:2;for(int i=0;i<n;i++)o->pos[i]=comp((a>>1)&7,(a>>4)&31);close_attr(t,&sp);}
  t=(lo>>11)&3;if(t){open_attr(t,1,&sp);if(t==1)src=sp;int nf=(a>>10)&7,sh=(nf==1)?6:(nf==3)?14:0;for(int i=0;i<3;i++)o->nrm[i]=comp(nf,sh);
   if((a>>9)&1){if(t==1)for(int i=0;i<6;i++)comp(nf,sh);}close_attr(t,&sp);
   if((a>>9)&1&&t>=2&&(a>>31)){sp+=2*(t==2?1:2);}}
  t=(lo>>13)&3;if(t){open_attr(t,2,&sp);if(t==1)src=sp;color((a>>14)&7,o->c0);close_attr(t,&sp);}else{o->c0[0]=o->c0[1]=o->c0[2]=o->c0[3]=255;}
  t=(lo>>15)&3;if(t){open_attr(t,3,&sp);if(t==1)src=sp;color((a>>18)&7,o->c1);close_attr(t,&sp);}
  for(int i=0;i<8;i++){t=(hi>>(2*i))&3;if(!t)continue;open_attr(t,4+i,&sp);if(t==1)src=sp;o->t[i][0]=comp(tf[i],ts[i]);if(tc[i])o->t[i][1]=comp(tf[i],ts[i]);close_attr(t,&sp);}
  p=sp;}}
/* ---------- draw ---------- */
static int s11(uint32_t v){return (v&0x400)?(int)v-0x800:(int)v;}
uint32_t g_tevr[2][8];
uint32_t tex_get(uint32_t addr,int w,int h,int fmt,int tlo,int tlf,int nl,int*fresh);uint32_t vid_tex(uint32_t,int,int,int);
static uint32_t bicmask;
static void bind_tex(RDraw*d,int n){if(d->tmask&(1u<<n))return;int b=n<4?n:0x20+n-4;uint32_t m0=g_bp[0x80+b],m1=g_bp[0x84+b],im=g_bp[0x88+b],a=(g_bp[0x94+b]&0xFFFFFF)<<5,tl=g_bp[0x98+b];
 int w=(im&0x3FF)+1,h=((im>>10)&0x3FF)+1,fmt=(im>>20)&15,fr,mm=(m0>>5)&3,nl=1;if(mm){int mx=w>h?w:h,lg=0;while((1<<lg)<mx)lg++;nl=(int)((m1>>8)&255)/16+1;if(nl>lg+1)nl=lg+1;if(nl<1)nl=1;}
 uint32_t id=tex_get(a,w,h,fmt,(tl&0x3FF)<<9,(tl>>10)&3,nl,&fr);if(fmt==1){uint32_t vt=vid_tex(a,w,h,fr);if(vt){id=vt;fr=2;}}if(fr==2)nl=1;
 if(fmt==1&&((w==640&&h==480)||(w==320&&h==240)))bicmask|=1u<<n;else bicmask&=~(1u<<n);
 static const uint8_t wr[4]={0,1,2,1};RSamp s;s.ws=wr[m0&3];s.wt=wr[(m0>>2)&3];s.mag=(m0>>4)&1;s.min=(m0>>7)&1;s.mip=nl<=1?0:mm==1?1:2;
 s.aniso=(nl>1&&s.min&&cfg_aniso>1)?(uint8_t)cfg_aniso:1;s.bias=nl>1?(int8_t)((m0>>9)&255):0;s.minl=nl>1?(uint8_t)(m1&255):0;s.maxl=nl>1?(uint8_t)((m1>>8)&255):0;
 d->tex[n]=id;d->smp[n]=s;d->tmask|=1u<<n;{extern uint32_t g_wfc_tex,g_wfc_seen,g_frames,g_wfc_cnt;if(id&&id==g_wfc_tex){g_wfc_seen=g_frames;g_wfc_cnt++;}}}
static void get_state(RDraw*d){RState*s=&d->s;uint32_t z=g_bp[0x40];s->zen=z&1;s->zfunc=(z>>1)&7;s->zwrite=(z>>4)&1;
 uint32_t bm=g_bp[0x41];s->cmask=((bm>>3)&1)|((bm>>4)&1)<<1;
 {int pf=g_bp[0x43]&7,da=pf==1;uint32_t dc=g_bp[0x42];int cda=(dc>>8)&1;int bs=BF_ONE,bd=BF_ZERO,eq=0;
  int be=(bm&1)||((bm>>11)&1);if(be){static const uint8_t bf[8]={BF_ZERO,BF_ONE,BF_SC,BF_ISC,BF_SA,BF_ISA,BF_DA,BF_IDA};
   bs=bf[(bm>>8)&7];bd=bf[(bm>>5)&7];if(bs==BF_SC)bs=BF_DC;if(bs==BF_ISC)bs=BF_IDC;
   if(!da){if(bs==BF_DA)bs=BF_ONE;else if(bs==BF_IDA)bs=BF_ZERO;if(bd==BF_DA)bd=BF_ONE;else if(bd==BF_IDA)bd=BF_ZERO;}
   if((bm>>11)&1){eq=1;bs=bd=BF_ONE;}}
  s->ben=be||cda;s->bs=bs;s->bd=bd;s->beq=eq;if(cda){s->bas=BF_CA;s->bad=BF_ZERO;s->bconst=(dc&255)/255.f;}else{s->bas=bs;s->bad=bd;s->bconst=0;}
  s->logic=!be&&((bm>>1)&1);s->lop=(bm>>12)&15;}
 uint32_t cull=(g_bp[0x00]>>14)&3;s->cull=cull==1?1:cull==2?2:0;
 float sx=fx(g_xf[0x101A]),sy=fx(g_xf[0x101B]),ox=fx(g_xf[0x101D]),oy=fx(g_xf[0x101E]);
 d->vp[0]=ox-sx-342;d->vp[1]=oy+sy-342;d->vp[2]=2*sx;d->vp[3]=-2*sy;
 uint32_t s0=g_bp[0x20],s1=g_bp[0x21];d->sc[1]=(s0&0x7FF)-342;d->sc[0]=((s0>>12)&0x7FF)-342;d->sc[3]=(s1&0x7FF)-342+1;d->sc[2]=((s1>>12)&0x7FF)-342+1;}
extern uint32_t g_frames;uint64_t g_pt[6];uint64_t rt_tb(void);
static uint32_t bv,bi;
/* split det GX (gx.c): r_iconic skips all back-end work (updated at each XFB copy): window minimized, or the render thread is
   2+ frames behind the CPU (driver/GPU stall) and drops frames to catch up. g_xfb_done counts the XFB copies the render
   thread has reached (in r_copy, once per copy), g_xfb_fwd the ones the CPU side forwarded. */
static int r_iconic;static uint32_t g_xfb_done;uint32_t g_render_dropped;
static int r_skip_now(void){extern volatile uint32_t g_xfb_fwd;int behind=(int)(__atomic_load_n(&g_xfb_fwd,__ATOMIC_ACQUIRE)-g_xfb_done)>=2;
 if(behind)g_render_dropped++;static int di=-1;if(di<0)di=getenv("TVC_DRAWICONIC")!=0;   /* test aid: keep rendering while minimized */
 return (IsIconic(hwnd)&&!di)||behind;}
/* rollback resim frames (det.c g_resim): with split GX the CPU side forwards nothing, so the renderer never sees them; with
   fully synchronous GX (TVC_DETSYNCGX) the front end drops their draws here and only re-stamps EFB copies (efb_stamp_only) */
extern int g_resim,g_gx_split;
void r_flush(void);
void r_draw(int prim,int f,uint32_t cnt,const uint8_t*p){extern uint32_t g_ndraw;g_ndraw++;if((g_resim&&!g_gx_split)||r_iconic)return;if(!rb||!cnt)return;uint64_t T0=rt_tb();decode(f,cnt,p,bv);g_pt[0]+=rt_tb()-T0;
 uint32_t n=bi,o=bv;if(icap<bi+cnt*6){icap=(bi+cnt*6)*2+64;ib=realloc(ib,icap*4);}
 switch(prim){case 0x80:case 0x88:for(uint32_t i=0;i+3<cnt;i+=4){ib[n++]=o+i;ib[n++]=o+i+1;ib[n++]=o+i+2;ib[n++]=o+i;ib[n++]=o+i+2;ib[n++]=o+i+3;}break;
 case 0x90:for(uint32_t i=0;i+2<cnt;i+=3){ib[n++]=o+i;ib[n++]=o+i+1;ib[n++]=o+i+2;}break;
 case 0x98:for(uint32_t i=0;i+2<cnt;i++){if(i&1){ib[n++]=o+i+1;ib[n++]=o+i;}else{ib[n++]=o+i;ib[n++]=o+i+1;}ib[n++]=o+i+2;}break;
 case 0xA0:for(uint32_t i=1;i+1<cnt;i++){ib[n++]=o;ib[n++]=o+i;ib[n++]=o+i+1;}break;default:return;}
 if(n==bi)return;bi=n;bv+=cnt;{static int nb=-1;if(nb<0)nb=getenv("TVC_NOBATCH")!=0;if(nb||bv>200000||bi>600000)r_flush();}}

/* ---------- specialized TEV programs ----------
   Each TEV configuration met gets a fragment program with the setup baked in as constants (the compiler removes every
   unused path). Built in the background by the back end; the uber program draws until it is ready. shaders.lst (next to
   the exe) records every configuration met, replayed at boot so all known ones are built before they are needed. */
typedef struct{uint64_t h;uint8_t inl,req;}SPC;static SPC spc[8192];static int sp_init,sp_off,sp_n;static FILE*sp_lst;uint64_t g_spc_tb;
static const uint8_t sp_ri[69]={0,0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1A,0x1B,0x1C,0x1D,0x1E,0x1F,0x25,0x26,0x27,0x28,0x29,0x2A,0x2B,0x2C,0x2D,0x2E,0x2F,0xC0,0xC1,0xC2,0xC3,0xC4,0xC5,0xC6,0xC7,0xC8,0xC9,0xCA,0xCB,0xCC,0xCD,0xCE,0xCF,0xD0,0xD1,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xDB,0xDC,0xDD,0xDE,0xDF,0xF3,0xF6,0xF7,0xF8,0xF9,0xFA,0xFB,0xFC,0xFD};
static SPC*sp_slot(uint64_t h){uint32_t q=(uint32_t)(h>>51);for(int t=0;t<8192;t++){SPC*c=&spc[(q+t)&8191];if(c->h==h||!c->h)return c;}return 0;}
static uint64_t spec_get(const uint32_t*B,int early,int lst){
 int ns=((B[0]>>10)&15)+1,k[96],n=0;k[n++]=ns|early<<8;k[n++]=(int)(B[0xF3]&0xFFFFFF);
 for(int st=0;st<ns;st++){uint32_t ord=B[0x28+st/2]>>((st&1)*12);uint32_t ks=B[0xF6+st/2];k[n++]=(int)(B[0xC0+st*2]&0xFFFFFF);k[n++]=(int)(B[0xC1+st*2]&0xFFFFFF);k[n++]=(int)(ord&0x3FF);
  k[n++]=(st&1)?(int)(((ks>>14)&31)|((ks>>19)&31)<<5):(int)(((ks>>4)&31)|((ks>>9)&31)<<5);k[n++]=(int)(B[0x10+st]&0x1FFFFF);}
 for(int i=0;i<4;i++){uint32_t a2=B[0xF6+2*i],b2=B[0xF7+2*i];k[n++]=(int)((a2&15)|(b2&15)<<4);}
 k[n++]=(int)(B[0x27]&0xFFFFFF);k[n++]=(int)(B[0x25]&0xFFFF);k[n++]=(int)(B[0x26]&0xFFFF);
 uint64_t h=1469598103934665603ull;for(int i=0;i<n;i++){h^=(uint32_t)k[i];h*=1099511628211ull;}if(!h)h=1;
 SPC*e=sp_slot(h);if(!e)return 0;if(!e->h){e->h=h;sp_n++;}
 if(!e->inl){e->inl=1;if(!lst&&sp_lst){uint32_t r[70];r[0]=(uint32_t)early;for(int i=0;i<69;i++)r[i+1]=B[sp_ri[i]];fwrite(r,4,70,sp_lst);fflush(sp_lst);}}
 if(e->req){int st=rb->spec_state(h);if(st==2)return h;if(st!=5)return 0;}
 {static int live=-1;if(live<0)live=getenv("TVC_SPECLIVE")!=0;if(!lst&&!live)return 0;}   /* new configs met in game: recorded, built at next boot */
 {static uint32_t lfr,nfr;if(lfr!=g_frames){lfr=g_frames;nfr=0;}if(!lst&&nfr>=64u)return 0;nfr++;}
 e->req=1;rb->spec_build(h,gx_spec_src(rb==&rb_vk?1:rb==&rb_dx?2:0,B,early),early,lst);return 0;}
static void sp_start(void){if(getenv("TVC_NOSPEC")){sp_off=1;return;}rb->spec_start(gx_shader_key());
 char p[MAX_PATH];GetModuleFileNameA(0,p,MAX_PATH);{char*s=strrchr(p,'\\');if(s)s[1]=0;}strcat(p,"shaders.lst");
 int n=0;FILE*f=fopen(p,"rb");if(f){uint32_t r[70];static uint32_t B[256];while(fread(r,4,70,f)==70){memset(B,0,sizeof B);for(int i=0;i<69;i++)B[sp_ri[i]]=r[i+1];spec_get(B,(int)r[0],1);n++;}fclose(f);}
 sp_lst=fopen(p,"ab");fprintf(stderr,"[spec] shaders.lst %d configs\n",n);}
static uint64_t spec_pick(int early){if(!sp_init){sp_init=1;sp_start();}if(sp_off)return 0;return spec_get(g_bp,early,0);}

/* Ctrl+F11 draw log (CMPR maps <= 64 px) */
static void f11_log(const RDraw*d,const UB*u){extern volatile int g_autolog;if(g_f11!=1)return;int hit=g_autolog>0;
 for(int t=0;t<8;t++)if(d->tmask&(1u<<t)){int b2=t<4?t:0x20+t-4;uint32_t im=g_bp[0x88+b2];int w=(im&0x3FF)+1,h=((im>>10)&0x3FF)+1,f=(im>>20)&15;if(f==14&&w<=64&&h<=64)hit=1;}
 if(!hit)return;static FILE*lf;if(!lf)lf=fopen("f11.txt","a");if(!lf)return;
 fprintf(lf,"draw idx=%u ns=%d gen=%06X ch0c=%X ch0a=%X mat=%08X amb=%08X z=%06X blend=%06X alpha=%06X\n",d->ni,((g_bp[0]>>10)&15)+1,g_bp[0]&0xFFFFFF,g_xf[0x100E],g_xf[0x1010],g_xf[0x100C],g_xf[0x100A],g_bp[0x40]&0xFFFFFF,g_bp[0x41]&0xFFFFFF,g_bp[0xF3]&0xFFFFFF);
 for(int st=0;st<((g_bp[0]>>10)&15)+1;st++)fprintf(lf," s%d c=%06X a=%06X ord=%06X ind=%06X k=%06X\n",st,g_bp[0xC0+st*2]&0xFFFFFF,g_bp[0xC1+st*2]&0xFFFFFF,g_bp[0x28+st/2]&0xFFFFFF,g_bp[0x10+st]&0xFFFFFF,g_bp[0xF6+st/2]&0xFFFFFF);
 for(int t=0;t<8;t++){int b2=t<4?t:0x20+t-4;uint32_t im=g_bp[0x88+b2];fprintf(lf," map%d %dx%d f%d ad=%08X m0=%06X%s",t,(im&0x3FF)+1,((im>>10)&0x3FF)+1,(im>>20)&15,(g_bp[0x94+b2]&0xFFFFFF)<<5,g_bp[0x80+b2]&0xFFFFFF,(d->tmask&(1u<<t))?" B\n":"\n");}
 for(int r=0;r<4;r++)fprintf(lf," creg%d %d %d %d %d kreg %d %d %d %d\n",r,u->creg[r][0],u->creg[r][1],u->creg[r][2],u->creg[r][3],u->kreg[r][0],u->kreg[r][1],u->kreg[r][2],u->kreg[r][3]);fflush(lf);}

uint32_t g_nfl,g_nubo,g_nvtx;
void r_flush(void){if(g_resim&&!g_gx_split)return;if(r_iconic){bv=bi=0;return;}if(!bi){bv=0;return;}uint32_t cnt=bv,n=bi;g_nvtx+=n;bv=bi=0;uint64_t T1=rt_tb();
 static RDraw d;static UB u;memset(&d,0,sizeof d);
 {uint32_t ac=g_bp[0xF3];int at=!(((ac>>16)&7)==7&&((ac>>19)&7)==7);static int nz=-1;if(nz<0)nz=getenv("TVC_NOEARLYZ")!=0;int ez=!nz&&((g_bp[0x43]>>6)&1)&&at;d.s.early=(uint8_t)ez;d.spec=spec_pick(ez);}
 get_state(&d);uint64_t T2=rt_tb();g_pt[1]+=T2-T1;
 {extern volatile int g_xf_dirty;g_nfl++;d.xf=(const float*)g_xf;d.xf_dirty=g_xf_dirty;if(g_xf_dirty){g_nubo++;g_xf_dirty=0;}}
 float pj[8]={fx(g_xf[0x1020]),fx(g_xf[0x1021]),fx(g_xf[0x1022]),fx(g_xf[0x1023]),fx(g_xf[0x1024]),fx(g_xf[0x1025]),(float)(g_xf[0x1026]&1),0};memcpy(u.proj,pj,32);
 u.zp[0]=fx(g_xf[0x101C]);u.zp[1]=fx(g_xf[0x101F]);u.zp[2]=u.zp[3]=0;
 {int chv[8]={(int)g_xf[0x100E],(int)g_xf[0x1010],0,0,(int)g_xf[0x100F],(int)g_xf[0x1011],0,0};memcpy(u.ch,chv,32);}
 for(int i=0;i<2;i++)for(int k=0;k<4;k++){u.amb[i][k]=((g_xf[0x100A+i]>>(24-8*k))&255)/255.f;u.mat[i][k]=((g_xf[0x100C+i]>>(24-8*k))&255)/255.f;}
 for(int i=0;i<8;i++){u.tg[i][0]=(int)g_xf[0x1040+i];u.tg[i][1]=(int)g_xf[0x1050+i];u.tg[i][2]=u.tg[i][3]=0;}
 {uint32_t lo=g_cp[0x50];u.cfg[0]=(int)(g_xf[0x103F]&15);u.cfg[1]=(((lo>>13)&3)?1:0)|(((lo>>15)&3)?2:0);u.cfg[2]=(int)(g_xf[0x1012]&1);u.cfg[3]=0;}
 int ns=((g_bp[0]>>10)&15)+1;memset(u.tev,0,sizeof u.tev);
 for(int st=0;st<ns;st++){uint32_t ord=g_bp[0x28+st/2]>>((st&1)*12);uint32_t ks=g_bp[0xF6+st/2];
  u.tev[st][0]=g_bp[0xC0+st*2];u.tev[st][1]=g_bp[0xC1+st*2];u.tev[st][2]=ord&0x3FF;u.tev[st][3]=(st&1)?(((ks>>14)&31)|((ks>>19)&31)<<5):(((ks>>4)&31)|((ks>>9)&31)<<5);
  if((u.tev[st][2]>>6)&1)bind_tex(&d,ord&7);}
 {int ni=(g_bp[0]>>16)&7;for(int i=0;i<ni&&i<4;i++)bind_tex(&d,(g_bp[0x27]>>(6*i))&7);}
 uint64_t T3=rt_tb();g_pt[2]+=T3-T2;
 for(int i=0;i<4;i++)for(int t=0;t<2;t++){uint32_t ra=g_tevr[t][2*i],bg=g_tevr[t][2*i+1];int*q=t?u.kreg[i]:u.creg[i];
  if(t){q[0]=ra&0xFF;q[3]=(ra>>12)&0xFF;q[2]=bg&0xFF;q[1]=(bg>>12)&0xFF;}else{q[0]=s11(ra&0x7FF);q[3]=s11((ra>>12)&0x7FF);q[2]=s11(bg&0x7FF);q[1]=s11((bg>>12)&0x7FF);}}
 for(int i=0;i<4;i++){uint32_t a2=g_bp[0xF6+2*i],b2=g_bp[0xF7+2*i];u.swp[i][0]=a2&3;u.swp[i][1]=(a2>>2)&3;u.swp[i][2]=b2&3;u.swp[i][3]=(b2>>2)&3;}
 u.misc[0]=ns;u.misc[1]=(int)g_bp[0xF3];u.misc[2]=u.misc[3]=0;
 {static int na=-1;if(na<0)na=getenv("TVC_NOATEST")!=0;if(na)u.misc[1]=0x3F0000;}
 {static int hl=-2,hz,hb;if(hl==-2){const char*e=getenv("TVC_HL");hl=-1;if(e)sscanf(e,"%d,%x,%x",&hl,&hz,&hb);}if(hl==ns&&(int)(g_bp[0x40]&0xFFFFFF)==hz&&(int)(g_bp[0x41]&0xFFFFFF)==hb){u.misc[2]=2;d.spec=0;}}
 /* outline: the inverted-hull pass is pushed outward in screen space (thin at high resolution otherwise) */
 {extern int cfg_outline;uint32_t vcd=g_cp[0x50];u.olp[0]=u.olp[1]=u.olp[2]=u.olp[3]=0;
  if(cfg_outline>0&&ns==1&&(g_bp[0x40]&0xFFFFFF)==7&&(g_bp[0x41]&0xFFFFFF)==0x34AD&&(g_bp[0xC0]&0xFFFFFF)==0x08F8AF&&!(g_xf[0x100E]&2)&&((vcd>>11)&3)){
   float sx=fx(g_xf[0x101A]),sy=fx(g_xf[0x101B]);u.olp[0]=cfg_outline*0.01f*(scale>1?scale:1)*0.5f;u.olp[1]=fabsf(2*sx*scale);u.olp[2]=fabsf(2*sy*scale);}}
 for(int i=0;i<16;i++)u.ind[i>>2][i&3]=(int)(g_bp[0x10+i]&0x1FFFFF);
 for(int i=0;i<8;i++)u.iss[i>>2][i&3]=(int)((g_bp[0x25+(i>>2)]>>((i&3)*4))&15);
 for(int m=0;m<3;m++){uint32_t r0=g_bp[0x06+3*m],r1=g_bp[0x07+3*m],r2=g_bp[0x08+3*m];int sc=(int)(((r0>>22)&3)|(((r1>>22)&3)<<2)|(((r2>>22)&3)<<4));
  int*q=u.imr[m*2];q[0]=s11(r0&0x7FF);q[1]=s11(r1&0x7FF);q[2]=s11(r2&0x7FF);q[3]=17-sc;q[4]=s11((r0>>11)&0x7FF);q[5]=s11((r1>>11)&0x7FF);q[6]=s11((r2>>11)&0x7FF);q[7]=17-sc;}
 for(int t=0;t<8;t++){int b2=t<4?t:0x20+t-4;uint32_t im=g_bp[0x88+b2];u.tdim[t][0]=(int)(im&0x3FF)+1;u.tdim[t][1]=(int)((im>>10)&0x3FF)+1;u.tdim[t][2]=u.tdim[t][3]=0;}
 {uint32_t p3=g_bp[0xF1];int ft=(p3>>21)&7;u.fogi[0]=ft==0?0:(ft|((p3>>20)&1)<<3);u.fogi[1]=(int)(g_bp[0xEF]&0xFFFFFF);u.fogi[2]=(int)(g_bp[0xF0]&31);u.fogi[3]=(int)(g_bp[0xF2]&0xFFFFFF);
  uint32_t a=((g_bp[0xEE]>>19)&1)<<31|((g_bp[0xEE]>>11)&255)<<23|(g_bp[0xEE]&0x7FF)<<12,c=((p3>>19)&1)<<31|((p3>>11)&255)<<23|(p3&0x7FF)<<12;u.fogf[0]=fx(a);u.fogf[1]=fx(c);u.fogf[2]=u.fogf[3]=0;
  {static int nf=-1;if(nf<0)nf=getenv("TVC_NOFOG")!=0;if(nf)u.fogi[0]=0;}}
 {static int nb=-1;if(nb<0)nb=getenv("TVC_NOBIC")!=0;u.xtra[0]=(int)(g_bp[0x27]&0xFFFFFF);u.xtra[1]=nb?0:(int)bicmask;
  static int tm=-1;if(tm<0){const char*e=getenv("TVC_TEXOFF");tm=e?(int)strtol(e,0,16):0;}u.xtra[2]=((g_frames/30)&1)?tm:0;u.xtra[3]=0;}
 uint64_t T4=rt_tb();g_pt[3]+=T4-T3;
 d.vb=vb;d.nv=cnt;d.ib=ib;d.ni=n;d.u=&u;f11_log(&d,&u);
 rb->draw(&d);g_pt[4]+=rt_tb()-T4;}

/* ---------- EFB copy / present ---------- */
typedef struct{uint32_t addr,stamp,tex;}EC;static EC ec[256];static uint32_t ec_n,ec_stamp=0xEFB00000u;
uint32_t efb_lookup(uint32_t addr){addr&=0x1FFFFFFF;for(uint32_t i=0;i<256;i++)if(ec[i].tex&&ec[i].addr==addr&&ld32(addr|0x80000000u)==ec[i].stamp)return ec[i].tex;return 0;}
uint32_t g_ndraw;uint64_t g_gxb;uint32_t g_texnew,g_texpx,g_ncopy;
uint32_t g_wfc_seen,g_wfc_cnt;   /* upstream (hires.c ONLINE ROLLBACK label, TVC_UPSTREAM_ONLINE only) */
static void efb_to_tex(void){g_ncopy++;uint32_t s=g_bp[0x49],d=g_bp[0x4A],dst=(g_bp[0x4B]&0xFFFFFF)<<5;int x=s&0x3FF,y=(s>>10)&0x3FF,w=(d&0x3FF)+1,h=((d>>10)&0x3FF)+1;
 EC*e=0;for(uint32_t i=0;i<256;i++)if(ec[i].tex&&ec[i].addr==dst){e=&ec[i];break;}if(!e)e=&ec[ec_n++&255];
 uint32_t v=g_bp[0x52];int tf=(int)(((v>>4)&7)|((v>>3)&1)<<3),pf=(int)(g_bp[0x43]&7),intens=(v>>15)&1,noalpha=(pf!=1)||tf==4;
 int mode=(tf==0||tf==1||tf==8)?1:(tf==2||tf==3)?2:tf==7?3:tf==9?4:tf==10?5:tf==11?6:tf==12?7:0;
 e->tex=rb->efb_copy(e->tex,x,y,w,h,mode,intens,noalpha);e->addr=dst;
 {extern volatile int g_det;extern uint32_t g_split_stamp;uint32_t det_efb_stamp(void);
  if(g_gx_split){e->stamp=g_split_stamp;return;}   /* split det GX: the CPU side computed the stamp and wrote it to guest RAM (gx.c scopy) */
  e->stamp=g_det?det_efb_stamp():++ec_stamp;}st32(dst|0x80000000u,e->stamp);}
/* split det GX, copy in a resim frame (gx.c op 03): the CPU side already wrote the stamp to guest RAM; keep the cached texture
   of the same destination valid (its content is from an earlier frame) */
void efb_restamp(uint32_t dst,uint32_t st){for(uint32_t i=0;i<256;i++)if(ec[i].tex&&ec[i].addr==dst){ec[i].stamp=st;break;}}
/* synchronous det GX, copy in a resim frame: no back-end work; write the guest-visible stamp exactly like efb_to_tex */
static void efb_stamp_only(void){uint32_t dst=(g_bp[0x4B]&0xFFFFFF)<<5,st;{extern volatile int g_det;uint32_t det_efb_stamp(void);st=g_det?det_efb_stamp():++ec_stamp;}
 for(uint32_t i=0;i<256;i++)if(ec[i].tex&&ec[i].addr==dst){ec[i].stamp=st;break;}st32(dst|0x80000000u,st);}
static void shot(int f12,int fr){int W=winw,H=winh;if(W<=0||H<=0)return;uint8_t*px=malloc((size_t)W*H*3);if(!rb->readback(W,H,px)){free(px);return;}char nm[96];
 if(f12){SYSTEMTIME st;GetLocalTime(&st);CreateDirectoryA("screenshots",0);snprintf(nm,96,"screenshots\\tvc_%04d%02d%02d_%02d%02d%02d_%03d.bmp",st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute,st.wSecond,st.wMilliseconds);}else snprintf(nm,64,"shot_%05d_s%u.bmp",fr,(g_frames/40)%9);
 FILE*f=fopen(nm,"wb");if(f){uint32_t rs=(W*3+3)&~3u,sz=54+rs*H;uint8_t hd[54]={'B','M'};memcpy(hd+2,&sz,4);hd[10]=54;hd[14]=40;memcpy(hd+18,&W,4);memcpy(hd+22,&H,4);hd[26]=1;hd[28]=24;
  fwrite(hd,1,54,f);uint8_t pad[4]={0};for(int y=0;y<H;y++){fwrite(px+(size_t)y*W*3,1,W*3,f);fwrite(pad,1,rs-W*3,f);}fclose(f);}free(px);}
static void present(int x,int y,int w,int h){float ar=cfg_widescreen?16.f/9.f:4.f/3.f;int dw=winw,dh=(int)(winw/ar);if(dh>winh){dh=winh;dw=(int)(winh*ar);}
 extern int cfg_filter,cfg_sharp;int mw=0,mh=0,mx=0,my=0;const uint32_t*mb=menu_frame(winw,winh,&mw,&mh,&mx,&my);
 rb->present(x,y,w,h,winw,winh,(winw-dw)/2,(winh-dh)/2,dw,dh,cfg_filter,cfg_sharp/100.f,mb,mw,mh,mx,my,menu_open());}
static void prof(void){static int pf=-1;if(pf<0)pf=getenv("TVC_PROF")!=0;if(!pf)return;static uint64_t lt,lb;uint64_t t=rt_tb();
 if(lt){static double sb,mb;static int nf;static uint32_t ld,sd;double b=(g_gxb-lb)/60750.0;sb+=b;if(b>mb)mb=b;sd+=g_ndraw-ld;ld=g_ndraw;
  if(++nf==300){static uint32_t lcp;fprintf(stderr,"[prof] copies/frame %u idx/frame %u avg gxbusy %.1fms max %.1fms draws/frame %u flush/frame %u xf/frame %u\n",(g_ncopy-lcp)/nf,g_nvtx/nf,sb/nf,mb,sd/nf,g_nfl/nf,g_nubo/nf);g_nfl=g_nubo=g_nvtx=0;lcp=g_ncopy;sb=mb=0;nf=0;sd=0;}}
 {extern volatile uint64_t g_vi_tb;static uint32_t hh[6];static int k2;double L=(double)(int64_t)(t-g_vi_tb)/60750.0;hh[L<8?0:L<12?1:L<14?2:L<15.5?3:L<16.6?4:5]++;if(++k2==600){fprintf(stderr,"[lat] <8:%u <12:%u <14:%u <15.5:%u <16.6:%u more:%u\n",hh[0],hh[1],hh[2],hh[3],hh[4],hh[5]);memset(hh,0,sizeof hh);k2=0;}}
 if(lt){extern uint64_t g_irq_tb,g_ax_tb,g_di_tb;extern volatile uint32_t g_vi_cnt;static uint64_t li,la,ld2,ls;static uint32_t lv;uint32_t dv=g_vi_cnt-lv;lv=g_vi_cnt;double busy=((g_gxb-lb)-(g_swap_tb-ls))/60750.0;
  extern volatile uint32_t g_busy_s,g_all_s;static uint32_t lbs,las;uint32_t bs=g_busy_s-lbs,as=g_all_s-las;lbs=g_busy_s;las=g_all_s;extern uint64_t g_gly_tb,g_tex_tb;static uint64_t lg_,ls_,lt_;
  double gly=(g_gly_tb-lg_)/60750.0,spc=(g_spc_tb-ls_)/60750.0,txt=(g_tex_tb-lt_)/60750.0;lg_=g_gly_tb;ls_=g_spc_tb;lt_=g_tex_tb;
  if(dv>1)fprintf(stderr,"[miss] tex %.1f glyph %.1f spec %.1f cpubusy %u/%ums vis=%u gxreal %.1fms texnew %u (%ukpx) draws %u irq %.1f ax %.1f disc %.1f\n",txt,gly,spc,bs,as,dv,busy,g_texnew,g_texpx/1000,g_ndraw,(g_irq_tb-li)/60750.0,(g_ax_tb-la)/60750.0,(g_di_tb-ld2)/60750.0);
  li=g_irq_tb;la=g_ax_tb;ld2=g_di_tb;ls=g_swap_tb;g_ndraw=0;}lt=t;lb=g_gxb;g_texnew=g_texpx=g_ncopy=0;}
uint32_t g_npresent;/* Vulkan device lost (seen on RTX 50 + driver 621): continue on Direct3D 11 instead of a frozen picture */
static void rb_recover(void){extern volatile int g_rb_lost;if(!g_rb_lost||rb!=&rb_vk)return;g_rb_lost=0;void vk_lost_release(void);vk_lost_release();
 fprintf(stderr,"[r] Vulkan device lost: switching to Direct3D 11\n");const RB*nr=rb_dx.init(hwnd,scale,cfg_msaa)?&rb_dx:rb_gl.init(hwnd,scale,cfg_msaa)?&rb_gl:0;if(!nr)return;rb=nr;
 void tex_reset(void);tex_reset();void vid_tex_reset(void);vid_tex_reset();memset(ec,0,sizeof ec);memset(spc,0,sizeof spc);sp_init=0;sp_n=0;
 fprintf(stderr,"[r] %s: %s\n",rb->name,rb->gpu());menu_set_gpu(rb->gpu());}
static int swap_pending;   /* split det GX: present done, swap deferred to r_swap_deferred */
static void ps_ev(int kind,double sw);static int r_shown;   /* presents since the last title update */
void r_copy(uint32_t v){if((v&0x4000)&&g_gx_split)g_xfb_done++;
 if(r_iconic){   /* split det GX, minimized/behind: no back-end work at all */
  if(!(v&0x4000)){extern uint32_t g_split_stamp;efb_restamp((g_bp[0x4B]&0xFFFFFF)<<5,g_split_stamp);}
  else{ps_ev(IsIconic(hwnd)?3:1,0);r_iconic=r_skip_now();MSG m;while(PeekMessageA(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageA(&m);}}
  return;}
 if(g_resim&&!g_gx_split){if(!(v&0x4000))efb_stamp_only();return;}
 if(!rb)return;rb_recover();r_flush();
 if(!(v&0x4000))efb_to_tex();
 if(v&0x4000){uint32_t s=g_bp[0x49],d=g_bp[0x4A];int x=s&0x3FF,y=(s>>10)&0x3FF,w=(d&0x3FF)+1,h=((d>>10)&0x3FF)+1;
  extern volatile int g_noshow;if(!g_noshow){   /* rollback resimulation: frames are computed but not shown */
  present(x,y,w,h);
  {static int fr;fr++;const char*e=getenv("TVC_SHOT");int f12=g_f12;g_f12=0;if(g_f11==1)g_f11=0;else if(g_f11==2)g_f11=1;
   {extern volatile int g_autolog;if(g_autolog>0){int k=g_autolog++;if(k%20==10&&k<=130){g_f11=1;f12=1;static FILE*lf;if(!lf)lf=fopen("f11.txt","a");if(lf){fprintf(lf,"=== FRAME k=%d\n",k);fflush(lf);}}}}
   if(e||f12){int want=e?atoi(e):1;if(want<1)want=1;if(f12||fr%want==0)shot(f12,fr);}}
  /* kick: only when the swap follows in this call. Split det GX defers the swap to the chunk's end (r_swap_deferred), may
     record the next frame's draws before it and may skip it (minimized/behind): a kick there would end Vulkan's command
     buffer under them. That path has no pacing wait between present and swap (det.c paces the CPU thread), so it loses nothing. */
  {static int nk=-1;if(nk<0)nk=getenv("TVC_NOKICK")!=0;if(!nk&&rb->kick&&!g_gx_split)rb->kick();}
  {uint64_t tp0=rt_tb();
   {static int np=-1;if(np<0)np=getenv("TVC_NOPACER")!=0;extern volatile int g_det;if(!(g_vi_ext&&np)&&!g_det){   /* det: det.c pace() is the 60 Hz cadence (g_vi_tb is virtual time there) */extern volatile uint64_t g_vi_tb;uint64_t per=g_vi_period,tgt=g_vi_tb+per-(vs_k?91125:30375),t=rt_tb();if(t<tgt&&tgt-t<per)pace_wait(tgt);}}
   prof();g_swap_tb+=rt_tb()-tp0;}
  if(g_gx_split){swap_pending++;g_npresent++;}else{uint64_t t0=rt_tb();rb->swap();g_swap_tb+=rt_tb()-t0;g_npresent++;}}
  {static int pc=-1;if(pc<0)pc=getenv("TVC_PACE")!=0;if(pc){static uint64_t lt,h[8];static int n;uint64_t t=rt_tb();if(lt){double ms=(t-lt)/60750.0;int b=ms<12?0:ms<15?1:ms<16?2:ms<17.5?3:ms<20?4:ms<30?5:ms<40?6:7;h[b]++;}lt=t;if(++n%600==0){fprintf(stderr,"[pace] <12:%llu <15:%llu <16:%llu <17.5:%llu <20:%llu <30:%llu <40:%llu more:%llu\n",h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7]);memset(h,0,sizeof h);}}}
  {static DWORD lt;static int fc;if(g_gx_split){fc+=r_shown;r_shown=0;}else fc++;   /* title: frames actually presented */DWORD now=GetTickCount();if(now-lt>=1000){char tt[96];snprintf(tt,96,"TvC - %d fps",fc*1000/(int)(now-lt?now-lt:1));SetWindowTextA(hwnd,tt);
   if(getenv("TVC_FPS")){extern volatile uint32_t g_vi_cnt;static uint32_t lv;extern uint64_t g_si_max,g_si_tot;fprintf(stderr,"[fps] %d vi %u si %.2fms max %.2fms\n",fc,g_vi_cnt-lv,g_si_tot/60750.0,g_si_max/60750.0);g_si_max=0;g_si_tot=0;lv=g_vi_cnt;}fc=0;lt=now;}}
  MSG m;while(PeekMessageA(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageA(&m);}
  /* menu open: the game waits (CPU blocks on the GX fifo); keep redrawing the last frame + menu */
  while(menu_open()){present(x,y,w,h);{static int pf;const char*e=getenv("TVC_SHOT");if(e&&++pf%40==0)shot(0,90000+pf);}rb->swap();while(PeekMessageA(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageA(&m);}Sleep(cfg_vsync?1:15);}}
 if(v&0x800){uint32_t ar=g_bp[0x4F],gb=g_bp[0x50];rb->clear((ar&255)|((gb>>8)&255)<<8|(gb&255)<<16,(ar>>8)&255,(g_bp[0x51]&0xFFFFFF)/16777215.f);}}
/* split det GX: the swap of an XFB copy is deferred until gx_thread has published its read position (gx.c), so the CPU
   thread's draw-done wait never includes the swap. Presenting is cosmetic and must not hold the game: a minimized window is
   not presented (and not rendered, r_iconic); all other rendered frames are presented. When the GPU is shared (a second
   game window, other GPU clients) the swap blocks while the GPU is behind, which throttles the render thread to what the
   GPU can show, and r_skip_now drops the frames it can no longer catch up on before any back-end work is spent on them.
   No time-based back-off: spacing presents by "time since the previous present" fed back on itself and settled at 3-5
   presents/s (two visible windows on the test PC: 12.6 presents/s with it, ~43 without). */
static double swap_prev;uint32_t g_swaps_skipped;
/* present-rate stats (TVC_FTSTAT=1: "present" lines in ftstat.txt, written here every 600 XFB frames): what the window
   really shows, as opposed to the game frame rate. frames = XFB copies reached by the renderer, shown = presents (each a
   distinct frame), dropped = not shown because the renderer was 2+ frames behind (r_skip_now) or two copies arrived in one
   parsed chunk, iconic = minimized; interval = end of one swap to the end of the next, swap = time the swap blocked.
   win = last 600 frames, all = whole run, fight = scene mode 2 frames only. */
typedef struct{uint32_t h[2001];uint64_t n,ni,frames,drop,icon;double max,swsum,swmax,t0,t1;}PsWin;static PsWin psw[3];static double ps_last;
FILE*det_ftstat_file(void);
static int ps_pct(const PsWin*w,int p){uint64_t a=0;for(int i=0;i<=2000;i++){a+=w->h[i];if(a*100>=w->ni*(uint64_t)p)return i;}return 2000;}
static void ps_line(FILE*f,const char*tag,const PsWin*w){if(!w->frames)return;double sec=(w->t1-w->t0)/1000.0;
 fprintf(f,"present %s frames=%llu shown=%llu (%.1f/s, %.1f%%) dropped %llu iconic %llu | interval p50 %.1f p95 %.1f p99 %.1f max %.1f ms | swap avg %.2f max %.1f ms\n",
  tag,(unsigned long long)w->frames,(unsigned long long)w->n,sec>0?w->n/sec:0.0,100.0*w->n/w->frames,(unsigned long long)w->drop,(unsigned long long)w->icon,
  ps_pct(w,50)/10.0,ps_pct(w,95)/10.0,ps_pct(w,99)/10.0,w->max,w->n?w->swsum/w->n:0.0,w->swmax);}
/* kind 0 shown (sw = swap ms), 1 dropped, 3 iconic */
static void ps_ev(int kind,double sw){static int on=-1;if(on<0)on=getenv("TVC_FTSTAT")!=0;if(!on)return;
 double t=rt_tb()/60750.0,iv=-1;if(kind==0){if(ps_last>0)iv=t-ps_last;ps_last=t;}
 for(int k=0;k<3;k++){if(k==2&&ld32(0x80478594u)!=2)break;PsWin*w=&psw[k];if(!w->frames)w->t0=t;w->t1=t;w->frames++;
  if(kind==1)w->drop++;else if(kind==3)w->icon++;
  else{w->n++;w->swsum+=sw;if(sw>w->swmax)w->swmax=sw;if(iv>=0){int b=(int)(iv*10);if(b>2000)b=2000;w->h[b]++;w->ni++;if(iv>w->max)w->max=iv;}}}
 if(psw[0].frames>=600){FILE*f=det_ftstat_file();if(f){fprintf(f,"present renderer %s\n",rb?rb->name:"-");ps_line(f,"win",&psw[0]);ps_line(f,"all",&psw[1]);ps_line(f,"fight",&psw[2]);fflush(f);}memset(&psw[0],0,sizeof psw[0]);}}
void r_swap_deferred(void){if(!swap_pending)return;for(;swap_pending>1;swap_pending--)ps_ev(1,0);swap_pending=0;   /* several XFB copies in one parsed chunk: the last one is shown */
 {extern uint64_t g_gxb,g_tex_tb,g_gly_tb;static uint64_t lb,ls,lt,lg,lw;static uint32_t ltn,lsn;static int nl;uint64_t w=rt_tb();   /* diagnostics: heavy render frames */
  double busy=(g_gxb-lb)/60750.0;if(lw&&busy>25&&nl<60){nl++;fprintf(stderr,"[rframe] render busy %.1f ms over %.1f ms: shader compile %.1f (%u new), texture %.1f (%u new), glyph %.1f\n",busy,(w-lw)/60750.0,(g_spc_tb-ls)/60750.0,sp_n-lsn,(g_tex_tb-lt)/60750.0,g_texnew-ltn,(g_gly_tb-lg)/60750.0);}
  lb=g_gxb;ls=g_spc_tb;lt=g_tex_tb;lg=g_gly_tb;lw=w;ltn=g_texnew;lsn=(uint32_t)sp_n;}
 uint32_t dr0=g_render_dropped;if((r_iconic=r_skip_now())){ps_ev(g_render_dropped!=dr0?1:3,0);g_swaps_skipped++;return;}
 uint64_t t0=rt_tb();rb->swap();uint64_t t1=rt_tb();g_swap_tb+=t1-t0;
 double d=(t1-t0)/60750.0,per=t1/60750.0-swap_prev;swap_prev=t0/60750.0;ps_ev(0,d);r_shown++;{static int nl;if(d>12&&nl<80){nl++;fprintf(stderr,"[swap] %.1f ms (since previous present %.1f ms)\n",d,per);}}}
/* rollback (state.c): the EFB-copy stamp counter is written into guest RAM (st32 in efb_to_tex), so it is guest-visible state */
void render_state_blobs(void(*cb)(void*,size_t)){cb(&ec_stamp,sizeof ec_stamp);}
