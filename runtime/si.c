void rt_wake(void);
/* Serial Interface: GC controllers: port 0 = XInput pad 0 + keyboard, port 1 = XInput pad 1 + numpad (cfg p2). */
#include "ppc.h"
#include "region.h"
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
extern volatile int g_irq;
volatile uint32_t g_gframe;static uint32_t out[4],inh[4],inl[4],poll_,csr,sr,buf[32];
typedef struct{WORD b;BYTE lt,rt;SHORT lx,ly,rx,ry;}XG;typedef struct{DWORD pkt;XG g;}XS;
static DWORD(WINAPI*xget)(DWORD,XS*);
extern int cfg_p2;static int connected(int ch){return ch==0||(ch==1&&cfg_p2);}
static uint8_t s8(int v){v=128+v/256;return (uint8_t)(v<0?0:v>255?255:v);}
/* bindings: GC bit index 0..12 (left,right,down,up,z,r,l,-,a,b,x,y,start) -> key VK / XInput button mask */
static const char*gcn[13]={"left","right","down","up","z","r","l","","a","b","x","y","start"};
static int kb[2][13]={{VK_LEFT,VK_RIGHT,VK_DOWN,VK_UP,'Q','E','W',0,'A','S','D','F',VK_RETURN},
 {VK_NUMPAD4,VK_NUMPAD6,VK_NUMPAD5,VK_NUMPAD8,VK_DECIMAL,VK_NUMPAD9,VK_NUMPAD7,0,VK_NUMPAD1,VK_NUMPAD2,VK_NUMPAD3,VK_NUMPAD0,VK_ADD}};
#define XLT 0x10000
#define XRT 0x20000
/* default pad layout = Wii Classic/Pro style by position: left=GC Y, top=GC X, right=GC A, bottom=GC B; RB/RT=R, LT=L, LB=Z */
static int pb[2][13]={{4,8,2,1,0x100,0x200|XRT,XLT,0,0x2000,0x1000,0x8000,0x4000,0x10},{4,8,2,1,0x100,0x200|XRT,XLT,0,0x2000,0x1000,0x8000,0x4000,0x10}};
static int padix[2]={0,1};
/* DirectInput/generic pads via winmm: pN.joy = index (-1 off), pN.joy.<button> = B1..B32 / POVUP POVDOWN POVLEFT POVRIGHT. Default layout = PS4 pad (1 Square 2 Cross 3 Circle 4 Triangle 5 L1 6 R1 7 L2 8 R2 10 Options) */
static int joyix[2]={-1,-1};
static uint64_t jb[2][13];static int jbinit;
static void jb_def(void){if(jbinit)return;jbinit=1;for(int p=0;p<2;p++){uint64_t P=1ull<<32;jb[p][0]=P*4;jb[p][1]=P*8;jb[p][2]=P*2;jb[p][3]=P*1;jb[p][4]=1u<<4;jb[p][5]=(1u<<5)|(1u<<7);jb[p][6]=1u<<6;
 jb[p][8]=1u<<2;jb[p][9]=1u<<1;jb[p][10]=1u<<3;jb[p][11]=1u<<0;jb[p][12]=1u<<9;}}
static int64_t joyname(const char*v){if((v[0]=='B'||v[0]=='b')&&v[1]>='0'&&v[1]<='9'){int n=atoi(v+1);if(n>=1&&n<=32)return (int64_t)(1u<<(n-1));}
 if(!_stricmp(v,"POVUP"))return 1ll<<32;if(!_stricmp(v,"POVDOWN"))return 2ll<<32;if(!_stricmp(v,"POVLEFT"))return 4ll<<32;if(!_stricmp(v,"POVRIGHT"))return 8ll<<32;if(!_stricmp(v,"NONE"))return 0;return -1;}
static int keyname(const char*v){static const struct{const char*n;int vk;}t[]={{"UP",VK_UP},{"DOWN",VK_DOWN},{"LEFT",VK_LEFT},{"RIGHT",VK_RIGHT},{"ENTER",VK_RETURN},{"SPACE",VK_SPACE},
 {"TAB",VK_TAB},{"SHIFT",VK_SHIFT},{"LSHIFT",VK_LSHIFT},{"RSHIFT",VK_RSHIFT},{"CTRL",VK_CONTROL},{"LCTRL",VK_LCONTROL},{"RCTRL",VK_RCONTROL},{"ALT",VK_MENU},{"BACKSPACE",VK_BACK},
 {"NUMADD",VK_ADD},{"NUMSUB",VK_SUBTRACT},{"NUMMUL",VK_MULTIPLY},{"NUMDIV",VK_DIVIDE},{"NUMDEC",VK_DECIMAL},{"NONE",0},{0,0}};
 for(int i=0;t[i].n;i++)if(!_stricmp(v,t[i].n))return t[i].vk;
 if(!_strnicmp(v,"NUM",3)&&v[3]>='0'&&v[3]<='9'&&!v[4])return VK_NUMPAD0+v[3]-'0';
 if((v[0]=='F'||v[0]=='f')&&v[1]>='1'&&v[1]<='9'){int n=atoi(v+1);if(n>=1&&n<=12)return VK_F1+n-1;}
 if(!v[1]&&((v[0]>='A'&&v[0]<='Z')||(v[0]>='0'&&v[0]<='9')))return v[0];if(!v[1]&&v[0]>='a'&&v[0]<='z')return v[0]-32;
 if(v[0]=='0'&&(v[1]=='x'||v[1]=='X'))return (int)strtol(v,0,16);return -1;}
static int padname(const char*v){static const struct{const char*n;int m;}t[]={{"A",0x1000},{"B",0x2000},{"X",0x4000},{"Y",0x8000},{"LB",0x100},{"RB",0x200},{"LT",XLT},{"RT",XRT},
 {"START",0x10},{"BACK",0x20},{"LS",0x40},{"RS",0x80},{"UP",1},{"DOWN",2},{"LEFT",4},{"RIGHT",8},{"NONE",0},{0,0}};for(int i=0;t[i].n;i++)if(!_stricmp(v,t[i].n))return t[i].m;return -1;}
/* called by config loader for keys like p1.key.a / p2.pad.start / p1.pad */
int si_cfg(const char*k,const char*v){if((k[0]!='p'&&k[0]!='P')||(k[1]!='1'&&k[1]!='2')||k[2]!='.')return 0;int p=k[1]-'1';const char*r=k+3;
 if(!_stricmp(r,"pad")){padix[p]=atoi(v);return 1;}if(!_stricmp(r,"joy")){joyix[p]=atoi(v);return 1;}jb_def();
 if(!_strnicmp(r,"joy.",4)){r+=4;for(int i=0;i<13;i++)if(gcn[i][0]&&!_stricmp(r,gcn[i])){int64_t x=joyname(v);if(x<0)fprintf(stderr,"[cfg] bad value %s=%s\n",k,v);else jb[p][i]=(uint64_t)x;return 1;}return 0;}
 int isk=!_strnicmp(r,"key.",4),isp=!_strnicmp(r,"pad.",4);if(!isk&&!isp)return 0;r+=4;
 for(int i=0;i<13;i++)if(gcn[i][0]&&!_stricmp(r,gcn[i])){int x=isk?keyname(v):padname(v);if(x<0){fprintf(stderr,"[cfg] bad value %s=%s\n",k,v);return 1;}if(isk)kb[p][i]=x;else pb[p][i]=x;return 1;}
 return 0;}
/* PlayStation / Nintendo pads without XInput (no Steam/DS4Windows): player N uses the N-th such pad found through winmm */
static volatile int ajx[2]={-1,-1},ajv[2];
static DWORD WINAPI joy_scan(LPVOID p){(void)p;SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_LOWEST);for(;;){int n=0,x[2]={-1,-1},v[2]={0,0};UINT nd=joyGetNumDevs();
 for(UINT i=0;i<nd&&i<16&&n<2;i++){JOYCAPSA c;JOYINFO ji;if(joyGetDevCapsA(i,&c,sizeof c)||joyGetPos(i,&ji))continue;if(c.wMid!=0x054C&&c.wMid!=0x057E)continue;x[n]=(int)i;v[n]=c.wMid;n++;}
 for(int k=0;k<2;k++){ajv[k]=v[k];ajx[k]=x[k];}Sleep(2000);}}
static int auto_joy(int ch){static int st;if(!st){st=1;CreateThread(0,0,joy_scan,0,0,0);}return ajx[ch];}
#include "det.h"
/* TVC_INPUT / TVC_INPUT2 script position: part of upstream's snapshots (si_state), so its TVC_RBTEST replays the same scripted input */
static const char*sc_ips[2];static int sc_left[2],sc_cur[2],sc_init[2],sc_ph[2];
static void pad_live(int ch,uint32_t*h,uint32_t*l){
 XS s;memset(&s,0,sizeof s);int px=(ch<2&&!det_nolive())?padix[ch]:-1;int xok=0;
 /* XInput: a missing pad costs ~0.2 ms per query, so retry disconnected slots once a second */
 {static int miss[4];if(xget&&px>=0&&px<4){if(miss[px]>0)miss[px]--;else{if(xget((DWORD)px,&s)==0)xok=1;else{memset(&s,0,sizeof s);miss[px]=60;}}}}
 XG g=s.g;uint32_t k=0;
 if(ch<2){uint32_t xb=g.b|(g.lt>30?XLT:0)|(g.rt>30?XRT:0);for(int i=0;i<13;i++)if(pb[ch][i]&&(xb&(uint32_t)pb[ch][i]))k|=1u<<i;
  int r_focused(void);if(!det_nolive()&&r_focused())for(int i=0;i<13;i++)if(kb[ch][i]&&(GetAsyncKeyState(kb[ch][i])&0x8000))k|=1u<<i;
  jb_def();int jx_=det_nolive()?-1:joyix[ch];if(jx_<0&&!xok&&!det_nolive())jx_=auto_joy(ch);if(jx_>=0){JOYINFOEX j;memset(&j,0,sizeof j);j.dwSize=sizeof j;j.dwFlags=JOY_RETURNALL;if(joyGetPosEx(JOYSTICKID1+jx_,&j)==JOYERR_NOERROR){
   uint64_t pv=0;if(j.dwPOV!=0xFFFF){unsigned a=j.dwPOV;if(a>=31500||a<=4500)pv|=1;if(a>=13500&&a<=22500)pv|=2;if(a>=22500&&a<=31500)pv|=4;if(a>=4500&&a<=13500)pv|=8;}
   uint64_t st=(uint64_t)j.dwButtons|(pv<<32);{const uint64_t*mb=jb[ch];uint64_t nb[13];if(joyix[ch]<0&&ajv[ch]==0x057E){memcpy(nb,jb[ch],sizeof nb);nb[8]=1u<<1;nb[9]=1u<<0;nb[10]=1u<<3;nb[11]=1u<<2;mb=nb;}for(int i=0;i<13;i++)if(mb[i]&&(st&mb[i]))k|=1u<<i;}
   int jx=(int)j.dwXpos-32768,jy=32767-(int)j.dwYpos;if(abs(jx)>6000)g.lx=(SHORT)(jx>32767?32767:jx);if(abs(jy)>6000)g.ly=(SHORT)(jy>32767?32767:jy<-32768?-32768:jy);}}
  if(k&1)g.lx=-32000;if(k&2)g.lx=32000;if(k&8)g.ly=32000;if(k&4)g.ly=-32000;
  if((k&0x40)&&g.lt<200)g.lt=255;if((k&0x20)&&g.rt<200)g.rt=255;}
 {static int np=-1;if(np<0)np=getenv("TVC_NOPADS")!=0;if(np){memset(&g,0,sizeof g);k=0;}}  /* tests: ignore real pads and keyboard */
 {
 {static int fc;const char*ap=getenv("TVC_AUTOPRESS");if(ap&&ch==0){fc++;if((fc/20)%4==0)k|=(ap[0]!='2'&&(fc/80)%8==7)?0x1000:0x0100;}}
 {const char**ips=sc_ips;int*lefts=sc_left,*curs=sc_cur,*inits=sc_init,*phs=sc_ph;if(ch>1)goto noscr;if(!inits[ch]){inits[ch]=1;ips[ch]=getenv(ch?"TVC_INPUT2":"TVC_INPUT");}const char*ip=ips[ch];int left=lefts[ch],cur=curs[ch];  /* "polls:keys,..." keys: LRDUABXYSZ */
  while(ip&&*ip&&left<=0){left=atoi(ip);while(*ip&&*ip!=':')ip++;if(*ip)ip++;cur=0;while(*ip&&*ip!=','){if(*ip=='M'){static int dn;char fn[32];snprintf(fn,32,"memdump_%d.bin",dn++);FILE*df=fopen(fn,"wb");if(df){fwrite(MP(0x80000000u),1,24u<<20,df);fclose(df);}fprintf(stderr,"[dump] %s cur=%u\n",fn,ld32(g_region->in_dump));}const char*m="LRDUZ..*ABXYS",*f=strchr(m,*ip);if(f&&*f!='.')cur|=1<<(f-m);ip++;}if(*ip)ip++;if(getenv("TVC_INLOG")){extern uint32_t g_frames;fprintf(stderr,"[in] f=%u k=%X n=%d\n",g_frames,cur,left);}}
  if(left>0){left--;{uint32_t c2=cur&~0x80u;int ph=++phs[ch];if(!(cur&0x80)||ph%20<5)k|=c2;}if((k&1))g.lx=-32000;if((k&2))g.lx=32000;if((k&8))g.ly=32000;if((k&4))g.ly=-32000;}ips[ch]=ip;lefts[ch]=left;curs[ch]=cur;noscr:;}
 }
#ifdef TVC_UPSTREAM_ONLINE   /* fork: upstream online off (the menu entry stays the game's own) */
 /* main menu, cursor on "Nintendo Wi-Fi Connection" (now ONLINE ROLLBACK), A pressed: open the online lobby instead */
 if(ch==0){static int pa;int a=(k&0x1100)!=0;extern uint32_t g_wfc_seen,g_frames;extern int g_net;   /* A or Start */
  if(a&&!pa&&!g_net){uint32_t mo=ld32(g_region->main_menu),cur=(mo>=0x80000000u&&mo<0x817FFC00u)?ld32(mo+0x224):~0u;int seen=g_wfc_seen&&g_frames-g_wfc_seen<30;
   if(g_wfc_seen&&g_frames-g_wfc_seen<600)fprintf(stderr,"[wfc] press k=%04x seen=%u now=%u cur=%u -> %s\n",k,g_wfc_seen,g_frames,cur,seen&&cur==12?"lobby":"game");
   if(seen&&cur==12){void lobby_open(void);int menu_open(void);if(!menu_open())lobby_open();}}
  pa=a;}
#endif
 {int menu_open(void);if(menu_open()){k=0;memset(&g,0,sizeof g);}}
 *h=(k<<16)|0x00800000u|((uint32_t)s8(g.lx)<<8)|s8(g.ly);
 *l=((uint32_t)s8(g.rx)<<24)|((uint32_t)s8(g.ry)<<16)|((uint32_t)g.lt<<8)|g.rt;}
int np_pad(int ch,uint32_t*h,uint32_t*l);
static void pad_state(int ch,uint32_t*h,uint32_t*l){if(det_get_input(ch,h,l))return;   /* netplay/test override */
 if(np_pad(ch,h,l))return;                                                             /* netplay: no live input outside the session */
 pad_live(ch,h,l);}
/* netplay: the local player's pad (p1 bindings) without feeding it to the game */
void si_local_pad(uint32_t*h,uint32_t*l){static int p=-1;if(p<0){const char*e=getenv("TVC_NET_LOCALPAD");p=(e&&*e=='1')?1:0;}   /* netplay local input: P1 controls (0) or P2 controls (1, for two instances on one PC) */
 pad_live(p,h,l);}
static uint8_t bget(int i){return (uint8_t)(buf[i>>2]>>(24-8*(i&3)));}
static void bset(int i,uint8_t v){int s=24-8*(i&3);buf[i>>2]=(buf[i>>2]&~(0xFFu<<s))|((uint32_t)v<<s);}
static void transfer(void){int ch=(csr>>1)&3,inl_=(csr>>8)&0x7F;if(!inl_)inl_=128;uint8_t cmd=bget(0);
 if(!connected(ch)){csr|=1u<<29;sr|=0x08u<<(8*(3-ch));return;}
 switch(cmd){
 case 0x00:case 0xFF:bset(0,0x09);bset(1,0x00);bset(2,0x00);break;                 /* type: standard controller */
 case 0x41:case 0x42:{uint8_t o[10]={0,0x80,128,128,128,128,0,0,0,0};for(int i=0;i<10&&i<inl_;i++)bset(i,o[i]);break;} /* origin */
 case 0x40:{uint32_t h,l;pad_state(ch,&h,&l);for(int i=0;i<4;i++){bset(i,(uint8_t)(h>>(24-8*i)));bset(4+i,(uint8_t)(l>>(24-8*i)));}break;}
 default:fprintf(stderr,"[si] cmd %02X ch%d\n",cmd,ch);}}
static void si_irq(void){g_irq=1;rt_wake();}
uint32_t si_pending(void){uint32_t c=csr;return ((c>>31)&(c>>30)&1)||((c>>28)&(c>>27)&1);}
static uint32_t si_pending_old(void){return ((csr>>31)&(csr>>30)&1)||((csr>>28)&(csr>>27)&1);}
/* SI state is touched by the CPU thread (si_r/si_w) and the timer thread (si_vi_tick): serialize, or interrupts get lost (boot stall in PAD init) */
static SRWLOCK sil=SRWLOCK_INIT;
/* default fight layout like the Wii Classic Controller: A(right)=H, X(top)=M. Table per action (+0 P,+8 H,+16 M,+24 L), low byte GC bits B=20 X=40 A=10 Y=80; live copy 0x803EC240 (PAL). Only the factory default table is changed (used for a new save and DEFAULT SETTINGS); the save copy
   (0x803EC240) must not be touched: it is checksummed. Table addresses per region: region.c. */
volatile int g_save_seen;static void pad_cfg_fix(void){const uint32_t*ad=g_region->pad_cfg;static int off=-1;if(off<0)off=getenv("TVC_NOPADFIX")!=0;if(off)return;
 for(int i=0;i<2;i++){uint32_t a=ad[i];if(ld32(a)==0x20&&((ld32(a+8)==0x01800040&&ld32(a+16)==0x00800010&&ld32(a+24)==0x00800080)||(ld32(a+8)==0x01800080&&ld32(a+16)==0x00800010&&ld32(a+24)==0x00800040))){st32(a+8,0x01800010);st32(a+16,0x00800040);st32(a+24,0x00800080);}}}
uint64_t g_si_max,g_si_tot;uint64_t rt_tb(void);void si_vi_tick(void){uint64_t t0=rt_tb();AcquireSRWLockExclusive(&sil);pad_cfg_fix();int any=0;for(int ch=0;ch<4;ch++)if((poll_>>(7-ch))&1){if(connected(ch)){{extern int g_net;if(!(g_net&&ch<2))pad_state(ch,&inh[ch],&inl[ch]);}sr|=0x20u<<(8*(3-ch));any=1;}
  else sr|=0x08u<<(8*(3-ch));}
 if(any){csr|=1u<<28;si_irq();}ReleaseSRWLockExclusive(&sil);{uint64_t d=rt_tb()-t0;g_si_tot+=d;if(d>g_si_max)g_si_max=d;}}
/* which glyph set to show: 1 PlayStation, 2 Nintendo, 0 Xbox/other. tvc.ini pads=auto|xbox|ps|switch */
int cfg_padicons=-1;
static int hid_vendor(void){UINT n=0;if(GetRawInputDeviceList(0,&n,sizeof(RAWINPUTDEVICELIST))||!n)return 0;RAWINPUTDEVICELIST*l=malloc(n*sizeof*l);int r=0;
 if(GetRawInputDeviceList(l,&n,sizeof*l)!=(UINT)-1)for(UINT i=0;i<n&&!r;i++)if(l[i].dwType==RIM_TYPEHID){RID_DEVICE_INFO d;UINT sz=sizeof d;d.cbSize=sz;
  if(GetRawInputDeviceInfoA(l[i].hDevice,RIDI_DEVICEINFO,&d,&sz)!=(UINT)-1&&d.hid.usUsagePage==1&&(d.hid.usUsage==4||d.hid.usUsage==5)){if(d.hid.dwVendorId==0x054C)r=1;else if(d.hid.dwVendorId==0x057E)r=2;}}
 free(l);return r;}
int si_pad_kind(void){static int k=-1;if(k<0){k=cfg_padicons>=0?cfg_padicons:hid_vendor();fprintf(stderr,"[pad] icons %s\n",k==1?"PlayStation":k==2?"Nintendo":"Xbox");}return k;}
void si_init(void){{void np_init(void);np_init();}HMODULE m=LoadLibraryA("xinput1_4.dll");if(!m)m=LoadLibraryA("xinput9_1_0.dll");if(m)xget=(void*)GetProcAddress(m,"XInputGetState");}
static uint32_t si_r_(uint32_t r);uint32_t si_r(uint32_t r){AcquireSRWLockExclusive(&sil);uint32_t v=si_r_(r);ReleaseSRWLockExclusive(&sil);return v;}
static uint32_t si_r_(uint32_t r){r&=0xFF;
 if(r<0x30){int ch=r/12,o=r%12;if(o==0)return out[ch];
  if(o==4&&ch==0){extern volatile uint32_t g_gframe;g_gframe++;
   /* online play (net.c): input exchange at the game's read of pad 0. In det mode otherwise the pads are latched at the virtual VI (si_vi_tick, det.c events)
      like on hardware, with det.c's per-VI script / netplay override (det_get_input). TVC_HASH=n prints a MEM1 hash every n reads */
   static int hn=-1;if(hn<0){const char*e=getenv("TVC_HASH");hn=e?atoi(e):0;}
   {extern int g_net;if(g_net){uint32_t h,l;pad_state(0,&h,&l);uint64_t a,b;void net_frame(uint32_t,uint64_t,uint64_t*,uint64_t*);net_frame(g_gframe,(uint64_t)h<<32|l,&a,&b);inh[0]=(uint32_t)(a>>32);inl[0]=(uint32_t)a;inh[1]=(uint32_t)(b>>32);inl[1]=(uint32_t)b;}}
   {static int da=-2;if(da==-2){const char*e=getenv("TVC_DUMPAT");da=e?atoi(e):-1;}static int dv=-2,ddone;if(dv==-2){const char*e=getenv("TVC_DUMPVI");dv=e?atoi(e):-1;}extern uint32_t g_frames;
    if((da>0&&(int)g_gframe==da)||(dv>0&&!ddone&&(int)g_frames>=dv&&(ddone=1))){FILE*f=fopen("memdump.bin","wb");if(f){fwrite(MP(0x80000000u),1,24u<<20,f);fclose(f);}f=fopen("memdump2.bin","wb");if(f){fwrite(MP(0x90000000u),1,64u<<20,f);fclose(f);}fprintf(stderr,"[dump] f=%u\n",g_gframe);}}
   {static int dp=-1;static uint8_t*cp;if(dp<0)dp=getenv("TVC_DIRTY")!=0;   /* measure: 4 KB pages changed in one frame (MEM1+MEM2), every 120 frames */
    if(dp&&g_gframe%120==0){if(!cp)cp=malloc(88u<<20);memcpy(cp,MP(0x80000000u),24u<<20);memcpy(cp+(24u<<20),MP(0x90000000u),64u<<20);}
    if(dp&&g_gframe%120==1&&cp){int n1=0,n2=0;for(uint32_t o=0;o<(24u<<20);o+=4096)n1+=memcmp(cp+o,MP(0x80000000u+o),4096)!=0;for(uint32_t o=0;o<(64u<<20);o+=4096)n2+=memcmp(cp+(24u<<20)+o,MP(0x90000000u+o),4096)!=0;
     fprintf(stderr,"[dirty] f=%u mem1 %d pages mem2 %d pages\n",g_gframe,n1,n2);}}
   /* upstream's snapshot core (os.c st_save/st_load): TVC_RBTEST / TVC_STTEST. Not while this runtime's own rollback (state.c) is in use: both would hook the frame */
   {int state_in_use(void);if(!state_in_use()){
   {static int rb=-2;static uint32_t last;if(rb==-2){const char*e=getenv("TVC_RBTEST");rb=e?atoi(e):0;}   /* TVC_RBTEST=n: snapshot every frame, roll back n frames every 30 */
    if(rb>0&&g_gframe>300){int st_save(uint32_t);void st_load(uint32_t);int st_have(uint32_t);extern uint64_t g_st_save_tb,g_st_load_tb;extern uint32_t g_st_pages;
     st_save(g_gframe);if(g_gframe%30==0&&g_gframe>last&&st_have(g_gframe-rb)){last=g_gframe;if(g_gframe%600==0)fprintf(stderr,"[rb] f=%u pages=%u save %.3f ms/f load %.3f ms\n",g_gframe,g_st_pages,g_st_save_tb/60.75e3/600,g_st_load_tb/60.75e3/20),g_st_save_tb=g_st_load_tb=0;st_load(g_gframe-rb);}}}
   {static int sa=-2,la,done;if(sa==-2){const char*e=getenv("TVC_STTEST");sa=-1;if(e)sscanf(e,"%d,%d",&sa,&la);}   /* TVC_STTEST=save,load: snapshot test */
    if((int)g_gframe==sa){int st_save(uint32_t);uint64_t t0=GetTickCount64();int r=st_save(g_gframe);fprintf(stderr,"[st] %s at f=%u (%llu ms)\n",r?"resumed":"saved",g_gframe,GetTickCount64()-t0);}
    else if((int)g_gframe==la&&!done){void st_load(uint32_t);done=1;fprintf(stderr,"[st] loading at f=%u\n",g_gframe);st_load((uint32_t)sa);}}
   }}
   {static int gt=-2;if(gt==-2){const char*e=getenv("TVC_GXTEST");gt=e?atoi(e):-1;}   /* inject the logged freeze pattern: flash quad XYZ f32 sent with a format saying XY s16 */
    if(gt>0&&(int)g_gframe%gt==0){void wgp_push(uint32_t,int);void gx_drain(void);extern uint32_t g_cp[256];gx_drain();uint32_t lo=g_cp[0x50],hi=g_cp[0x60],v7=g_cp[0x77],v6=g_cp[0x76],v0=g_cp[0x70];
     #define CPW(r,v) wgp_push(0x08,1),wgp_push(r,1),wgp_push(v,4)
     CPW(0x50,0x2200);CPW(0x60,0);CPW(0x70,0x41377006);CPW(0x77,0x41377008);CPW(0x76,0x41377009);
     wgp_push(0x80,1);wgp_push(4,2);const uint32_t q[4][4]={{0,0,0,0xFFFFFF20},{0x44200000,0,0,0xFFFFFF20},{0x44200000,0x43F00000,0,0xFFFFFF20},{0,0x43F00000,0,0xFFFFFF20}};
     for(int i=0;i<4;i++)for(int j=0;j<4;j++)wgp_push(q[i][j],4);
     CPW(0x50,lo);CPW(0x60,hi);CPW(0x77,v7);CPW(0x76,v6);CPW(0x70,v0);
     #undef CPW
     fprintf(stderr,"[gxtest] injected at f=%u\n",g_gframe);}}
   if(hn&&g_gframe%hn==0){const uint64_t*p=(const uint64_t*)MP(0x80000000u);uint64_t h=1469598103934665603ull;for(uint32_t i=0;i<(24u<<20)/8;i++){h^=p[i];h*=1099511628211ull;}fprintf(stderr,"[hash] f=%u %016llx\n",g_gframe,(unsigned long long)h);}}
  if(o==4){sr&=~(0x20u<<(8*(3-ch)));if(!(sr&0x20202020u))csr&=~(1u<<28);return inh[ch];}return inl[ch];}
 if(r==0x30)return poll_;if(r==0x34)return csr;if(r==0x38)return sr;if(r>=0x80)return buf[(r-0x80)>>2];return 0;}
static void si_w_(uint32_t r,uint32_t v);void si_w(uint32_t r,uint32_t v){AcquireSRWLockExclusive(&sil);si_w_(r,v);ReleaseSRWLockExclusive(&sil);}
static void si_w_(uint32_t r,uint32_t v){r&=0xFF;
 if(r<0x30){if(r%12==0)out[r/12]=v;return;}
 if(r==0x30){poll_=v;return;}
 if(r==0x34){if(v&(1u<<31))csr&=~(1u<<31);
  csr=(csr&0xB0000000u)|(v&0x4FFFFFFEu);
  if(v&1){csr&=~(1u<<29);transfer();csr|=1u<<31;si_irq();}return;}
 if(r==0x38){sr&=~(v&0x0F0F0F0Fu);return;}
 if(r>=0x80)buf[(r-0x80)>>2]=v;}
/* rollback (state.c) */
void si_state_blobs(void(*cb)(void*,size_t)){cb(out,sizeof out);cb(inh,sizeof inh);cb(inl,sizeof inl);cb(&poll_,4);cb(&csr,4);cb(&sr,4);cb(buf,sizeof buf);}
/* upstream's snapshot core (os.c st_save, TVC_RBTEST): adds the TVC_INPUT script position and the frame counter */
void si_state(void(*f)(void*,size_t)){f(sc_ips,sizeof sc_ips);f(sc_left,sizeof sc_left);f(sc_cur,sizeof sc_cur);f(sc_init,sizeof sc_init);f(sc_ph,sizeof sc_ph);f((void*)&g_gframe,4);f(out,sizeof out);f(inh,sizeof inh);f(inl,sizeof inl);f(&poll_,4);f(&csr,4);f(&sr,4);f(buf,sizeof buf);}
uint32_t ld32_dbg(uint32_t a){return ld32(a);}
