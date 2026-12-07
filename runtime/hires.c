/* HD texture packs (Dolphin-compatible names: tex1_WxH[_m]_HASH[_TLUTHASH]_FMT.png) + texture dumping.
   Packs: <exe dir>/textures\ tree (any subfolder). Dump: dumptex=1 -> <exe dir>/dump/. PNG via GDI+. */
#include <windows.h>
#include "rb.h"
#include "region.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
extern uint8_t g_tmem[];uint32_t tex_size(int w,int h,int fmt);extern int cfg_dumptex,cfg_hires;
/* ---- XXH64 ---- */
#define P1 11400714785074694791ull
#define P2 14029467366897019727ull
#define P3 1609587929392839161ull
#define P4 9650029242287828579ull
#define P5 2870177450012600261ull
static uint64_t rl(uint64_t x,int r){return (x<<r)|(x>>(64-r));}
static uint64_t r8(const uint8_t*p){uint64_t v;memcpy(&v,p,8);return v;}
static uint32_t r4(const uint8_t*p){uint32_t v;memcpy(&v,p,4);return v;}
static uint64_t rnd(uint64_t a,uint64_t i){a+=i*P2;a=rl(a,31);return a*P1;}
static uint64_t mrg(uint64_t a,uint64_t v){v=rnd(0,v);a^=v;return a*P1+P4;}
static uint64_t xxh64(const uint8_t*p,size_t n,uint64_t seed){const uint8_t*e=p+n;uint64_t h;
 if(n>=32){uint64_t v1=seed+P1+P2,v2=seed+P2,v3=seed,v4=seed-P1;const uint8_t*lim=e-32;
  do{v1=rnd(v1,r8(p));v2=rnd(v2,r8(p+8));v3=rnd(v3,r8(p+16));v4=rnd(v4,r8(p+24));p+=32;}while(p<=lim);
  h=rl(v1,1)+rl(v2,7)+rl(v3,12)+rl(v4,18);h=mrg(h,v1);h=mrg(h,v2);h=mrg(h,v3);h=mrg(h,v4);}else h=seed+P5;
 h+=n;while(p+8<=e){h^=rnd(0,r8(p));h=rl(h,27)*P1+P4;p+=8;}
 if(p+4<=e){h^=(uint64_t)r4(p)*P1;h=rl(h,23)*P2+P3;p+=4;}while(p<e){h^=(*p)*P5;h=rl(h,11)*P1;p++;}
 h^=h>>33;h*=P2;h^=h>>29;h*=P3;h^=h>>32;return h;}
/* ---- GDI+ flat API ---- */
typedef struct{UINT32 v;void*cb;BOOL a,b;}GSI;typedef struct{UINT W,H;INT Stride,Fmt;void*Scan0;UINT_PTR r;}BD;typedef struct{INT X,Y,W,H;}GR;
int __stdcall GdiplusStartup(ULONG_PTR*,const GSI*,void*);int __stdcall GdipCreateBitmapFromFile(const WCHAR*,void**);int __stdcall GdipGetImageWidth(void*,UINT*);
int __stdcall GdipGetImageHeight(void*,UINT*);int __stdcall GdipBitmapLockBits(void*,const GR*,UINT,INT,BD*);int __stdcall GdipBitmapUnlockBits(void*,BD*);int __stdcall GdipDisposeImage(void*);
int __stdcall GdipCreateBitmapFromScan0(INT,INT,INT,INT,BYTE*,void**);int __stdcall GdipSaveImageToFile(void*,const WCHAR*,const CLSID*,const void*);
static int gdi_ok;static void gdi_init(void){if(gdi_ok)return;GSI si={1,0,0,0};ULONG_PTR t;gdi_ok=GdiplusStartup(&t,&si,0)==0?1:-1;}
/* ---- pack index ---- */
typedef struct{uint64_t k;char*path;}HE;static HE*ht;static uint32_t hcap,hn;static char root[MAX_PATH];
static uint64_t nh(const char*s){uint64_t h=1469598103934665603ull;for(;*s;s++)h=(h^(uint8_t)(*s|0x20))*1099511628211ull;return h;}
static void hput(const char*name,const char*path){if(hn*2>=hcap){uint32_t oc=hcap;HE*o=ht;hcap=hcap?hcap*2:4096;ht=calloc(hcap,sizeof(HE));hn=0;for(uint32_t i=0;i<oc;i++)if(o[i].path){uint32_t j=(uint32_t)o[i].k&(hcap-1);while(ht[j].path)j=(j+1)&(hcap-1);ht[j]=o[i];hn++;}free(o);}
 uint64_t k=nh(name);uint32_t j=(uint32_t)k&(hcap-1);while(ht[j].path){if(ht[j].k==k)return;j=(j+1)&(hcap-1);}ht[j].k=k;ht[j].path=_strdup(path);hn++;}
static const char*hget(const char*name){if(!hcap)return 0;uint64_t k=nh(name);uint32_t j=(uint32_t)k&(hcap-1);while(ht[j].path){if(ht[j].k==k)return ht[j].path;j=(j+1)&(hcap-1);}return 0;}
static void scan(const char*dir){char q[MAX_PATH*2];snprintf(q,sizeof q,"%s\\*",dir);WIN32_FIND_DATAA f;HANDLE h=FindFirstFileA(q,&f);if(h==INVALID_HANDLE_VALUE)return;
 do{if(f.cFileName[0]=='.')continue;char p[MAX_PATH*2];snprintf(p,sizeof p,"%s\\%s",dir,f.cFileName);if(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){scan(p);continue;}
  size_t l=strlen(f.cFileName);if(l>4&&!_stricmp(f.cFileName+l-4,".png")&&!_strnicmp(f.cFileName,"tex1_",5)){f.cFileName[l-4]=0;hput(f.cFileName,p);}}while(FindNextFileA(h,&f));FindClose(h);}
void glyph_preload(void);void hires_init(void){GetModuleFileNameA(0,root,MAX_PATH);char*s=strrchr(root,'\\');if(s)*s=0;glyph_preload();if(!cfg_hires)return;char d[MAX_PATH*2];snprintf(d,sizeof d,"%s\\textures",root);scan(d);
 if(hn){fprintf(stderr,"[hires] %u textures indexed\n",hn);gdi_init();}}
/* ---- name ---- */
static void mkname(char*o,size_t on,const uint8_t*s,int w,int h,int fmt,int nl,int tlo){uint32_t n=tex_size(w,h,fmt);uint64_t th=xxh64(s,n,0);
 int pal=fmt>=8&&fmt<=10;int k=snprintf(o,on,"tex1_%dx%d%s_%016llx",w,h,nl>1?"_m":"",(unsigned long long)th);
 if(pal){uint32_t mn=0xFFFF,mx=0;if(fmt==8){for(uint32_t i=0;i<n;i++){uint32_t a=s[i]&15,b=s[i]>>4;if(a<mn)mn=a;if(b<mn)mn=b;if(a>mx)mx=a;if(b>mx)mx=b;}}
  else if(fmt==9){for(uint32_t i=0;i<n;i++){if(s[i]<mn)mn=s[i];if(s[i]>mx)mx=s[i];}}else{for(uint32_t i=0;i+1<n;i+=2){uint32_t v=((s[i]<<8)|s[i+1])&0x3FFF;if(v<mn)mn=v;if(v>mx)mx=v;}}
  if(mn>mx)mn=mx=0;uint64_t lh=xxh64(g_tmem+tlo+2*mn,2*(mx+1-mn),0);k+=snprintf(o+k,on-k,"_%016llx",(unsigned long long)lh);}
 snprintf(o+k,on-k,"_%d",fmt);}
static void wpath(WCHAR*w,const char*p){MultiByteToWideChar(CP_UTF8,0,p,-1,w,MAX_PATH*2);}

/* returns 1 if an HD replacement was uploaded to the currently bound texture */

/* Controller glyphs: the game draws its GameCube/Classic button icons (A B Y X Z R L / a b y x - R L, 24x24 cells) from a sheet and
   copies them into its font cache textures. Any CI texture on a 24px grid is scanned; cells equal to a reference icon are replaced by
   the PlayStation / Xbox / Switch glyph (pads\<kind>\glyphs.png, 7x2 cells of any size), and the texture is uploaded at that resolution. */
static uint32_t*g_ref,*g_hd;static int g_cs,g_ld;
static uint32_t*load_rgba(const char*p,UINT*w,UINT*h){gdi_init();if(gdi_ok<=0)return 0;WCHAR wp[MAX_PATH*2];wpath(wp,p);void*bm;if(GdipCreateBitmapFromFile(wp,&bm))return 0;
 GdipGetImageWidth(bm,w);GdipGetImageHeight(bm,h);GR r={0,0,(INT)*w,(INT)*h};BD bd;if(GdipBitmapLockBits(bm,&r,1,0x26200A,&bd)){GdipDisposeImage(bm);return 0;}
 uint32_t*o=malloc((size_t)*w**h*4);for(UINT y=0;y<*h;y++)for(UINT x=0;x<*w;x++){uint32_t c=((uint32_t*)((uint8_t*)bd.Scan0+y*bd.Stride))[x];o[y**w+x]=(c&0xFF00FF00u)|((c>>16)&255)|((c&255)<<16);}
 GdipBitmapUnlockBits(bm,&bd);GdipDisposeImage(bm);return o;}
/* the three glyph sheets are decoded at boot on a background thread (PNG decode mid-game cost ~12 ms) */
static uint32_t*g_pk[3];static UINT g_pw[3],g_ph[3];static HANDLE g_pth;
static DWORD WINAPI glyph_pre(void*a){(void)a;static const char*kn[]={"xbox","ps","switch"};char p[MAX_PATH*2];
 for(int k=0;k<3;k++){snprintf(p,sizeof p,"%s\\pads\\%s\\glyphs.png",root,kn[k]);g_pk[k]=load_rgba(p,&g_pw[k],&g_ph[k]);}return 0;}
void glyph_preload(void){if(!getenv("TVC_NOGLYPH")){gdi_init();g_pth=CreateThread(0,0,glyph_pre,0,0,0);}}
static void glyph_load(void){if(g_ld)return;g_ld=1;if(getenv("TVC_NOGLYPH"))return;int si_pad_kind(void);static const char*kn[]={"xbox","ps","switch"};
 if(g_pth){WaitForSingleObject(g_pth,INFINITE);CloseHandle(g_pth);g_pth=0;}
 g_ref=(uint32_t*)1;int k=si_pad_kind();UINT w=g_pw[k],h=g_ph[k];g_hd=g_pk[k];g_pk[k]=0;for(int i=0;i<3;i++){free(g_pk[i]);g_pk[i]=0;}
 if(g_hd&&(w%7||h%2||w/7!=h/2)){free(g_hd);g_hd=0;}if(g_hd)g_cs=(int)w/7;
 if(!g_hd){fprintf(stderr,"[pad] glyphs missing (%s) gdi=%d\n",kn[k],gdi_ok);g_ref=0;}else fprintf(stderr,"[pad] glyphs %s (%dpx)\n",kn[k],g_cs);}

static void cmask(const uint32_t*px,int w,int cx,int cy,uint64_t*m){memset(m,0,72);for(int y=0;y<24;y++)for(int x=0;x<24;x++){int b=y*24+x;if(px[(cy+y)*w+cx+x]>>31)m[b>>6]|=1ull<<(b&63);}}
/* reference glyphs as shape hash (24x24 alpha mask, FNV-1a) + mean colour: no game art is shipped */
static const struct{uint64_t h;int r,g,b;}REF[14]={{0xabdc5403277b9869ull,188,188,188},{0x5e52441fc19da6cfull,183,183,183},{0x5c17ccd539dcd54full,189,189,189},{0x4cd5b4e4bd34a68bull,197,197,197},
 {0x409f5bc0f1b2b790ull,213,213,213},{0xed809ca75c1d7cd5ull,193,193,193},{0xc34956fa819f7099ull,208,208,208},{0xb88e979e6ba17f0full,8,109,79},{0xb88e979e6ba17f0full,136,14,21},
 {0x6210ea6fd4e1df2eull,139,139,139},{0x6210ea6fd4e1df2eull,130,130,130},{0xed809ca75c1d7cd5ull,64,56,114},{0x5f3bc9259687dc77ull,135,135,135},{0x5f3bc9259687dc77ull,148,148,148}};
static int cell_match(const uint32_t*px,int w,int cx,int cy){uint64_t cm[9];cmask(px,w,cx,cy,cm);uint64_t h=0xcbf29ce484222325ull;for(int i=0;i<9;i++)for(int k=0;k<8;k++){h^=(cm[i]>>(8*k))&255;h*=0x100000001b3ull;}
 int r=0,g=0,b=0,n=0;for(int y=0;y<24;y++)for(int x=0;x<24;x++){uint32_t a=px[(cy+y)*w+cx+x];if(a>>31){r+=a&255;g+=(a>>8)&255;b+=(a>>16)&255;n++;}}if(!n)return -1;r/=n;g/=n;b/=n;
 int best=-1,bd=30;for(int k=0;k<14;k++)if(REF[k].h==h){int d=abs(r-REF[k].r)+abs(g-REF[k].g)+abs(b-REF[k].b);if(d<bd){bd=d;best=k;}}return best;}
uint64_t g_gly_tb;uint64_t rt_tb(void);static int mipn(int w,int h){int m=w>h?w:h,n=1;while(m>1){m>>=1;n++;}return n;}static int glyph_swap_(int w,int h,int fmt,const uint32_t*px,uint32_t*tex);static int glyph_swap(int w,int h,int fmt,const uint32_t*px,uint32_t*tex){uint64_t t=rt_tb();int r=glyph_swap_(w,h,fmt,px,tex);g_gly_tb+=rt_tb()-t;return r;}
static int glyph_swap_(int w,int h,int fmt,const uint32_t*px,uint32_t*tex){if(fmt<8||fmt>10||w%24||h%24||w<168)return 0;glyph_load();if(!g_hd)return 0;
 int cw=w/24,ch=h/24,any=0;signed char*m=malloc(cw*ch);for(int i=0;i<cw*ch;i++){int cx=(i%cw)*24,cy=(i/cw)*24;int a=0;for(int y=0;y<24;y+=3)for(int x=0;x<24;x+=3)a+=px[(cy+y)*w+cx+x]>>31;
  m[i]=a>=4?(signed char)cell_match(px,w,cx,cy):-1;if(m[i]>=0)any=1;}
 if(!any){free(m);return 0;}int S=g_cs,sc=(S+23)/24,W=w*sc,H=h*sc;uint32_t*o=malloc((size_t)W*H*4);
 for(int y=0;y<H;y++)for(int x=0;x<W;x++)o[(size_t)y*W+x]=px[(y/sc)*w+x/sc];
 for(int i=0;i<cw*ch;i++)if(m[i]>=0){int g=m[i],ox=(i%cw)*24*sc,oy=(i/cw)*24*sc,gx=(g%7)*S,gy=(g/7)*S,D=24*sc;
  for(int y=0;y<D;y++)for(int x=0;x<D;x++)o[(size_t)(oy+y)*W+ox+x]=g_hd[(gy+y*S/D)*(7*S)+gx+x*S/D];}
 *tex=rb->tex_alloc(*tex,W,H,mipn(W,H),0);rb->tex_upload(*tex,0,W,H,o,0,0);rb->tex_mips(*tex);free(o);free(m);return 1;}

/* ---- main menu: the "Nintendo Wi-Fi Connection" label becomes "ONLINE ROLLBACK", built at run time from letters of the
   game's own menu labels (SHOP, OPTIONS, GALLERY, TIME ATTACK, VERSUS, ARCADE; B is made from P). Nothing is shipped. ---- */
enum{LS_SHOP,LS_OPT,LS_GAL,LS_TIME,LS_VER,LS_ARC,LS_N};
#define LBL_SRC g_region->lbl_src   /* per region (region.c) */
#define LBL_WFC g_region->lbl_wfc
static uint32_t*lsrc[LS_N];static uint32_t wfc_id;static int wfc_pending;uint32_t g_wfc_tex;   /* texture id of the (renamed) label: drawn = cursor on it */
typedef struct{char c;int src,x0,x1;}LG;
static const LG LGS[]={{'O',LS_SHOP,230,324},{'N',LS_OPT,318,396},{'L',LS_GAL,198,268},{'I',LS_TIME,57,87},{'E',LS_VER,85,162},{'R',LS_VER,158,241},
 {'A',LS_ARC,8,92},{'C',LS_ARC,166,242},{'K',LS_TIME,401,456},{'P',LS_SHOP,338,432}};
static uint32_t blend(uint32_t d,uint32_t s){uint32_t a=s>>24;if(a==255)return s;if(!a)return d;uint32_t r=0;for(int k=0;k<32;k+=8){uint32_t sv=(s>>k)&255,dv=(d>>k)&255;r|=((sv*a+dv*(255-a))/255)<<k;}
 uint32_t da=d>>24,oa=a+da*(255-a)/255;return (r&0x00FFFFFF)|(oa<<24);}
/* glyph c into g (w x 128), returns width */
static int lbl_glyph(char c,uint32_t*g){if(c=='B'){static uint32_t p[128*128];int w=lbl_glyph('P',p);memset(g,0,(size_t)w*128*4);
  for(int y=10;y<68;y++){int sy=10+(y-10)*60/58;for(int x=0;x<w;x++)g[y*w+x]=p[sy*w+x];}
  for(int y=64;y<124;y++){int sy=10+(y-64);for(int x=0;x<w;x++){uint32_t v=p[sy*w+x];if((v>>24)>(g[y*w+x]>>24))g[y*w+x]=v;}}return w;}
 for(size_t i=0;i<sizeof LGS/sizeof*LGS;i++)if(LGS[i].c==c){const uint32_t*sp=lsrc[LGS[i].src];int w=LGS[i].x1-LGS[i].x0;for(int y=0;y<128;y++)memcpy(g+y*w,sp+y*512+LGS[i].x0,(size_t)w*4);return w;}return 0;}
static void lbl_line(const char*word,uint32_t*out,int ox,int oy,int ow,int oh){static uint32_t ln[128*1400],g[128*128];int W=0;
 for(const char*c=word;*c;c++)W+=lbl_glyph(*c,g)-3;W+=3;memset(ln,0,(size_t)W*128*4);int x=0;
 for(const char*c=word;*c;c++){int w=lbl_glyph(*c,g);for(int y=0;y<128;y++)for(int i=0;i<w;i++){uint32_t v=g[y*w+i];if(v>>24)ln[y*W+x+i]=blend(ln[y*W+x+i],v);}x+=w-3;}
 for(int y=0;y<oh;y++)for(int i=0;i<ow;i++){uint32_t v=ln[(y*128/oh)*W+i*W/ow];uint32_t*d=&out[(oy+y)*512+ox+i];*d=blend(*d,v);}}
static void lbl_upload(void){static uint32_t o[512*128];memset(o,0,sizeof o);lbl_line("ONLINE",o,10,0,300,64);lbl_line("ROLLBACK",o,30,62,470,64);
 *(&wfc_id)=rb->tex_alloc(wfc_id,512,128,1,0);rb->tex_upload(wfc_id,0,512,128,o,0,0);wfc_pending=0;g_wfc_tex=wfc_id;}
static int lbl_hook(const uint8_t*s,int w,int h,int fmt,const uint32_t*rgba,uint32_t*tex){
#ifndef TVC_UPSTREAM_ONLINE   /* fork: upstream online off: the Nintendo Wi-Fi Connection label stays the game's own */
 return 0;
#endif
 if(*tex&&*tex==wfc_id&&!(fmt==14&&w==512&&h==128)){wfc_id=0;g_wfc_tex=0;}
 if(fmt!=14||w!=512||h!=128||!LBL_WFC)return 0;static int off=-1;if(off<0)off=getenv("TVC_NOLABEL")!=0;if(off)return 0;uint64_t th=xxh64(s,tex_size(w,h,fmt),0);
 for(int i=0;i<LS_N;i++)if(th==LBL_SRC[i]){if(!lsrc[i])lsrc[i]=malloc(512*128*4);memcpy(lsrc[i],rgba,512*128*4);int all=1;for(int k=0;k<LS_N;k++)all&=lsrc[k]!=0;if(all&&wfc_pending)lbl_upload();return 0;}
 if(th!=LBL_WFC){if(*tex==wfc_id){wfc_id=0;g_wfc_tex=0;}return 0;}
 wfc_id=*tex;int all=1;for(int k=0;k<LS_N;k++)all&=lsrc[k]!=0;
 if(all){lbl_upload();*tex=wfc_id;return 1;}
 wfc_id=*tex=rb->tex_alloc(*tex,512,128,1,0);rb->tex_upload(*tex,0,512,128,rgba,0,0);g_wfc_tex=wfc_id;wfc_pending=1;return 1;}   /* original until all letters are loaded */
int hires_apply(const uint8_t*s,int w,int h,int fmt,int nl,int tlo,int tlf,const uint32_t*rgba,uint32_t*tex){(void)tlf;if(lbl_hook(s,w,h,fmt,rgba,tex))return 1;
 if(glyph_swap(w,h,fmt,rgba,tex))return 1;
 if(fmt==14&&w==32&&h==16){static int on=-1;if(on<0)on=getenv("TVC_LILITH")!=0;if(on&&xxh64(s,tex_size(w,h,fmt),0)==0x1ea22e5c4982441eull){extern volatile int g_autolog;if(!g_autolog){g_autolog=1;fprintf(stderr,"[lilith] face texture loaded\n");}}}
 if(!hn&&!cfg_dumptex)return 0;char nm[160];mkname(nm,sizeof nm,s,w,h,fmt,nl,tlo);
 if(cfg_dumptex){static HE*dn;static uint32_t dc;uint64_t k=nh(nm);int seen=0;for(uint32_t i=0;i<dc;i++)if(dn[i].k==k){seen=1;break;}
  if(!seen){dn=realloc(dn,(dc+1)*sizeof(HE));dn[dc++].k=k;gdi_init();char d[MAX_PATH*2],p[MAX_PATH*2];snprintf(d,sizeof d,"%s\\dump",root);CreateDirectoryA(d,0);snprintf(p,sizeof p,"%s\\%s.png",d,nm);
   if(GetFileAttributesA(p)==INVALID_FILE_ATTRIBUTES&&gdi_ok>0){uint8_t*b=malloc((size_t)w*h*4);for(int i=0;i<w*h;i++){uint32_t c=rgba[i];b[i*4]=(c>>16)&255;b[i*4+1]=(c>>8)&255;b[i*4+2]=c&255;b[i*4+3]=c>>24;}
    void*bm;if(!GdipCreateBitmapFromScan0(w,h,w*4,0x26200A,b,&bm)){static const CLSID png={0x557CF406,0x1A04,0x11D3,{0x9A,0x73,0x00,0x00,0xF8,0x1E,0xF3,0x2E}};WCHAR wp[MAX_PATH*2];wpath(wp,p);GdipSaveImageToFile(bm,wp,&png,0);GdipDisposeImage(bm);}free(b);}}}
 const char*p=hget(nm);if(getenv("TVC_HRLOG"))fprintf(stderr,"[hr] lookup %s -> %s gdi=%d\n",nm,p?p:"-",gdi_ok);if(!p||gdi_ok<=0)return 0;WCHAR wp[MAX_PATH*2];wpath(wp,p);void*bm;if(GdipCreateBitmapFromFile(wp,&bm))return 0;
 UINT W,H;GdipGetImageWidth(bm,&W);GdipGetImageHeight(bm,&H);GR r={0,0,(INT)W,(INT)H};BD bd;if(GdipBitmapLockBits(bm,&r,1,0x26200A,&bd)){GdipDisposeImage(bm);return 0;}
 *tex=rb->tex_alloc(*tex,(int)W,(int)H,mipn((int)W,(int)H),0);rb->tex_upload(*tex,0,(int)W,(int)H,bd.Scan0,1,bd.Stride/4);
 GdipBitmapUnlockBits(bm,&bd);GdipDisposeImage(bm);rb->tex_mips(*tex);
 static int ln;if(ln++<5)fprintf(stderr,"[hires] loaded %s (%ux%u)\n",nm,W,H);return 1;}
