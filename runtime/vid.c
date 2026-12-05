/* Replacement videos: when the game plays files/thp/<lang>/<name>.thp and videos\<name>.mp4 exists next to the exe, the
   game's own decoded planes (Y 640x480 I8, U/V 320x240 I8) are swapped for the same planes of the MP4 frame at any
   resolution, so the game's TEV YUV->RGB conversion, layout, fades and THP audio all stay as they are. Sync: one MP4
   frame per new THP frame shown (the game decodes every frame in order). Decoding: Media Foundation (H.264) on a thread. */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#define RING 6
typedef struct{uint8_t*y,*u,*v;int idx;}VF;
static VF ring[RING];static int r_h,r_t;static CRITICAL_SECTION cs;static CONDITION_VARIABLE cv;static int cs_ok;
static volatile LONG gen;static HANDLE th;static char cur[64],path[MAX_PATH];static int W,H,on,vlog=-1;
static volatile LONG done;static GLuint tx[3];static int vframe=-1,shown=-1;static uint32_t yaddr;
static DWORD WINAPI dec(void*a){LONG my=(LONG)(intptr_t)a;CoInitializeEx(0,COINIT_MULTITHREADED);MFStartup(MF_VERSION,0);
 IMFAttributes*at=0;MFCreateAttributes(&at,2);IMFAttributes_SetUINT32(at,&MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,TRUE);
 WCHAR wp[MAX_PATH];MultiByteToWideChar(CP_ACP,0,path,-1,wp,MAX_PATH);IMFSourceReader*rd=0;
 if(FAILED(MFCreateSourceReaderFromURL(wp,at,&rd))){fprintf(stderr,"[vid] cannot open %s\n",path);goto out;}
 IMFMediaType*mt=0;MFCreateMediaType(&mt);IMFMediaType_SetGUID(mt,&MF_MT_MAJOR_TYPE,&MFMediaType_Video);IMFMediaType_SetGUID(mt,&MF_MT_SUBTYPE,&MFVideoFormat_NV12);
 if(FAILED(IMFSourceReader_SetCurrentMediaType(rd,MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,mt))){fprintf(stderr,"[vid] no NV12 output\n");IMFMediaType_Release(mt);goto out2;}IMFMediaType_Release(mt);
 IMFSourceReader_SetStreamSelection(rd,MF_SOURCE_READER_ALL_STREAMS,FALSE);IMFSourceReader_SetStreamSelection(rd,MF_SOURCE_READER_FIRST_VIDEO_STREAM,TRUE);
 {IMFMediaType*ct=0;IMFSourceReader_GetCurrentMediaType(rd,MF_SOURCE_READER_FIRST_VIDEO_STREAM,&ct);UINT64 fs=0;IMFMediaType_GetUINT64(ct,&MF_MT_FRAME_SIZE,&fs);IMFMediaType_Release(ct);
  int w=(int)(fs>>32),h=(int)(fs&0xFFFFFFFF);EnterCriticalSection(&cs);W=w;H=h;LeaveCriticalSection(&cs);fprintf(stderr,"[vid] %s %dx%d\n",path,w,h);}
 for(int n=0;gen==my;n++){DWORD fl=0;IMFSample*s=0;if(FAILED(IMFSourceReader_ReadSample(rd,MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,0,&fl,0,&s))||(fl&MF_SOURCE_READERF_ENDOFSTREAM)){if(s)IMFSample_Release(s);break;}
  if(!s){n--;continue;}IMFMediaBuffer*b=0;IMFSample_ConvertToContiguousBuffer(s,&b);BYTE*p=0;DWORD len=0;
  int w=W,h=H;uint8_t*y=malloc((size_t)w*h),*u=malloc((size_t)w*h/4),*v=malloc((size_t)w*h/4);
  IMF2DBuffer*b2=0;LONG pitch=w;BYTE*sc=0;if(SUCCEEDED(IMFMediaBuffer_QueryInterface(b,&IID_IMF2DBuffer,(void**)&b2))&&SUCCEEDED(IMF2DBuffer_Lock2D(b2,&sc,&pitch)))p=sc;else{IMFMediaBuffer_Lock(b,&p,0,&len);}
  /* NV12 rows are stored top-down; the planes are read by the game's texcoords top-down as well */
  int ch=h;if(!b2||!sc){ch=h;} for(int r=0;r<h;r++)memcpy(y+(size_t)r*w,p+(size_t)r*pitch,w);
  const uint8_t*uv=p+(size_t)pitch*ch;for(int r=0;r<h/2;r++){const uint8_t*q=uv+(size_t)r*pitch;for(int c=0;c<w/2;c++){u[r*(w/2)+c]=q[2*c];v[r*(w/2)+c]=q[2*c+1];}}
  if(b2&&sc){IMF2DBuffer_Unlock2D(b2);}else IMFMediaBuffer_Unlock(b);if(b2)IMF2DBuffer_Release(b2);IMFMediaBuffer_Release(b);IMFSample_Release(s);
  EnterCriticalSection(&cs);while(gen==my&&r_h-r_t>=RING)SleepConditionVariableCS(&cv,&cs,50);
  if(gen!=my){LeaveCriticalSection(&cs);free(y);free(u);free(v);break;}VF*f=&ring[r_h%RING];free(f->y);free(f->u);free(f->v);f->y=y;f->u=u;f->v=v;f->idx=n;r_h++;LeaveCriticalSection(&cs);}
out2:IMFSourceReader_Release(rd);if(gen==my)done=1;
out:if(at)IMFAttributes_Release(at);return 0;}
/* ios.c: every disc read that touches a .thp file */
void vid_read(const char*p,uint64_t off){size_t n=strlen(p);if(n<4||_stricmp(p+n-4,".thp"))return;const char*b=strrchr(p,'/');b=b?b+1:p;char nm[64];snprintf(nm,64,"%.*s",(int)(strlen(b)-4),b);
 if(off!=0&&!strcmp(nm,cur))return;if(!cs_ok){cs_ok=1;InitializeCriticalSection(&cs);InitializeConditionVariable(&cv);}
 EnterCriticalSection(&cs);InterlockedIncrement(&gen);WakeAllConditionVariable(&cv);r_h=r_t=0;W=H=0;done=0;LeaveCriticalSection(&cs);if(th){WaitForSingleObject(th,3000);CloseHandle(th);th=0;}
 snprintf(cur,64,"%s",nm);char ex[MAX_PATH];GetModuleFileNameA(0,ex,MAX_PATH);{char*s=strrchr(ex,'\\');if(s)s[1]=0;}snprintf(path,MAX_PATH,"%svideos\\%s.mp4",ex,nm);
 vframe=-1;shown=-1;on=GetFileAttributesA(path)!=INVALID_FILE_ATTRIBUTES&&!getenv("TVC_NOVID");fprintf(stderr,"[vid] thp %s -> %s\n",nm,on?path:"(no replacement)");
 if(on)th=CreateThread(0,0,dec,(void*)(intptr_t)gen,0,0);}
/* render.c (GX thread), for each I8 texture bound: returns a replacement texture or 0 */
static uint32_t ybase[4],curbase;static int nyb;
volatile int g_vid_off;  /* F9 toggles the HD video live (A/B comparison) */
GLuint vid_tex(uint32_t addr,int w,int h,int fresh){if(!on)return 0;if(vlog<0)vlog=getenv("TVC_VIDLOG")!=0;int k;uint32_t base;
 /* the game's THP buffers: Y at base, U at base+640*480, V right after U; maps are bound U,V,Y so any fresh plane of a
    different buffer starts the next frame */
 if(w==640&&h==480){k=0;base=addr;int kn=0;for(int i=0;i<nyb;i++)if(ybase[i]==addr)kn=1;if(!kn){ybase[nyb%4]=addr;nyb++;}}
 else if(w==320&&h==240){int kn=0;for(int i=0;i<nyb&&i<4;i++){if(addr==ybase[i]+640*480){k=1;base=ybase[i];kn=1;}else if(addr==ybase[i]+640*480+320*240){k=2;base=ybase[i];kn=1;}}if(!kn)return 0;}
 else return 0;
 (void)fresh;if(base!=curbase){curbase=base;vframe++;}  /* the game rotates its decode buffers every frame, also when two frames are identical */
 if(vframe<0)return 0;
 if(shown!=vframe){EnterCriticalSection(&cs);VF*f=0;while(r_t<r_h&&ring[r_t%RING].idx<vframe)r_t++;if(r_t<r_h&&ring[r_t%RING].idx==vframe)f=&ring[r_t%RING];
  if(f){if(!tx[0]){glGenTextures(3,tx);}int dims[3][2]={{W,H},{W/2,H/2},{W/2,H/2}};uint8_t*pl[3]={f->y,f->u,f->v};
   for(int i=0;i<3;i++){glBindTexture(GL_TEXTURE_2D,tx[i]);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glTexImage2D(GL_TEXTURE_2D,0,0x8229/*R8*/,dims[i][0],dims[i][1],0,0x1903/*RED*/,GL_UNSIGNED_BYTE,pl[i]);glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    GLint sw[4]={0x1903,0x1903,0x1903,0x1903};glTexParameteriv(GL_TEXTURE_2D,0x8E46/*SWIZZLE_RGBA*/,sw);glTexParameteri(GL_TEXTURE_2D,0x813D,0);}
   shown=vframe;r_t++;WakeAllConditionVariable(&cv);}
  LeaveCriticalSection(&cs);if(vlog&&(vframe<5||vframe%300==0))fprintf(stderr,"[vid] frame %d y=%08X %s\n",vframe,addr,f?"swapped":"not ready");}
 if(done&&shown<vframe&&r_t>=r_h)return 0;  /* MP4 shorter than the THP: show the original from here */
 {static int vs=-2,cnt;if(vs==-2){const char*e=getenv("TVC_VIDSHOT");vs=e?atoi(e):-1;}  /* test: frame vs drawn first as the original (U,V,Y order), then replaced; both captured */
  if(vs>=0&&vframe==vs){void r_shot(void);int d=k==0?cnt++:cnt;if(k==0&&d<2)r_shot();if(d==0)return 0;}}
 if(g_vid_off)return 0;
 {static int ab=-1;if(ab<0)ab=getenv("TVC_VIDAB")!=0;if(ab&&((vframe/15)&1)==0)return 0;}  /* test: original on even half-seconds */
 return shown>=0?tx[k]:0;}
