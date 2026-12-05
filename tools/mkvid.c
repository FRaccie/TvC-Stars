/* test video generator: H.264 MP4 via Media Foundation sink writer, NV12 frames showing the frame number.
   usage: mkvid out.mp4 width height frames */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char*SEG[10]={"1110111","0010010","1011101","1011011","0111010","1101011","1101111","1010010","1111111","1111011"};
static void rect(BYTE*y,int W,int x0,int y0,int w,int h,BYTE v){for(int r=y0;r<y0+h;r++)for(int c=x0;c<x0+w;c++)y[r*W+c]=v;}
static void digit(BYTE*y,int W,int x,int yy,int d,int s){const char*g=SEG[d];int L=s*4,T=s;
 if(g[0]=='1')rect(y,W,x+T,yy,L,T,235);if(g[1]=='1')rect(y,W,x,yy+T,T,L,235);if(g[2]=='1')rect(y,W,x+T+L,yy+T,T,L,235);if(g[3]=='1')rect(y,W,x+T,yy+T+L,L,T,235);
 if(g[4]=='1')rect(y,W,x,yy+2*T+L,T,L,235);if(g[5]=='1')rect(y,W,x+T+L,yy+2*T+L,T,L,235);if(g[6]=='1')rect(y,W,x+T,yy+2*T+2*L,L,T,235);}
int main(int argc,char**argv){if(argc<5)return 1;int W=atoi(argv[2]),H=atoi(argv[3]),N=atoi(argv[4]);
 CoInitializeEx(0,COINIT_MULTITHREADED);MFStartup(MF_VERSION,0);WCHAR wp[MAX_PATH];MultiByteToWideChar(CP_ACP,0,argv[1],-1,wp,MAX_PATH);
 IMFSinkWriter*sw=0;if(FAILED(MFCreateSinkWriterFromURL(wp,0,0,&sw))){puts("sinkwriter fail");return 2;}
 IMFMediaType*o=0,*in=0;DWORD si=0;MFCreateMediaType(&o);IMFMediaType_SetGUID(o,&MF_MT_MAJOR_TYPE,&MFMediaType_Video);IMFMediaType_SetGUID(o,&MF_MT_SUBTYPE,&MFVideoFormat_H264);
 IMFMediaType_SetUINT32(o,&MF_MT_AVG_BITRATE,8000000);IMFMediaType_SetUINT32(o,&MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive);
 IMFMediaType_SetUINT64(o,&MF_MT_FRAME_SIZE,((UINT64)W<<32)|H);IMFMediaType_SetUINT64(o,&MF_MT_FRAME_RATE,((UINT64)30000<<32)|1001);IMFMediaType_SetUINT64(o,&MF_MT_PIXEL_ASPECT_RATIO,((UINT64)1<<32)|1);
 if(FAILED(IMFSinkWriter_AddStream(sw,o,&si))){puts("addstream fail");return 3;}
 MFCreateMediaType(&in);IMFMediaType_SetGUID(in,&MF_MT_MAJOR_TYPE,&MFMediaType_Video);IMFMediaType_SetGUID(in,&MF_MT_SUBTYPE,&MFVideoFormat_NV12);IMFMediaType_SetUINT32(in,&MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive);
 IMFMediaType_SetUINT64(in,&MF_MT_FRAME_SIZE,((UINT64)W<<32)|H);IMFMediaType_SetUINT64(in,&MF_MT_FRAME_RATE,((UINT64)30000<<32)|1001);IMFMediaType_SetUINT64(in,&MF_MT_PIXEL_ASPECT_RATIO,((UINT64)1<<32)|1);
 if(FAILED(IMFSinkWriter_SetInputMediaType(sw,si,in,0))){puts("input type fail");return 4;}IMFSinkWriter_BeginWriting(sw);
 DWORD sz=W*H*3/2;LONGLONG dur=10000000LL*1001/30000;
 for(int f=0;f<N;f++){IMFMediaBuffer*b=0;MFCreateMemoryBuffer(sz,&b);BYTE*p=0;IMFMediaBuffer_Lock(b,&p,0,0);
  for(int r=0;r<H;r++)for(int c=0;c<W;c++)p[r*W+c]=(BYTE)(16+((c+r+f*4)&127));
  for(int r=0;r<H/2;r++)for(int c=0;c<W/2;c++){p[W*H+r*W+2*c]=(BYTE)(64+(c*128/(W/2)));p[W*H+r*W+2*c+1]=(BYTE)(64+(r*128/(H/2)));}
  int s=W/40,x=W/8;char t[8];sprintf(t,"%04d",f);rect(p,W,x-s,H/3-s,(s*6+s)*4+s,s*11+2*s,16);for(int i=0;i<4;i++)digit(p,W,x+i*(s*7),H/3,t[i]-'0',s);
  IMFMediaBuffer_Unlock(b);IMFMediaBuffer_SetCurrentLength(b,sz);IMFSample*sm=0;MFCreateSample(&sm);IMFSample_AddBuffer(sm,b);IMFSample_SetSampleTime(sm,f*dur);IMFSample_SetSampleDuration(sm,dur);
  if(FAILED(IMFSinkWriter_WriteSample(sw,si,sm))){puts("write fail");return 5;}IMFSample_Release(sm);IMFMediaBuffer_Release(b);}
 IMFSinkWriter_Finalize(sw);puts("ok");return 0;}
