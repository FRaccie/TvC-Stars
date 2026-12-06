#include <stdarg.h>
extern unsigned char*g_mem;
/* GX -> OpenGL 4.3 renderer. Stage 1: window, EFB FBO, vertex decoder, XF transform, vertex/material color, XFB present. */
#include "ppc.h"
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
extern uint32_t g_cp[256],g_bp[256],g_xf[0x1100];
int gx_vtx_size(int f);
/* ---------- GL loader ---------- */
typedef char GLchar;typedef ptrdiff_t GLsizeiptr,GLintptr;
#define GLF(r,n,a) typedef r(APIENTRY*PFN_##n)a;static PFN_##n n;
GLF(GLuint,glCreateShader,(GLenum))GLF(void,glShaderSource,(GLuint,GLsizei,const GLchar*const*,const GLint*))GLF(void,glCompileShader,(GLuint))
GLF(void,glGetShaderiv,(GLuint,GLenum,GLint*))GLF(void,glGetShaderInfoLog,(GLuint,GLsizei,GLsizei*,GLchar*))GLF(GLuint,glCreateProgram,(void))
GLF(void,glAttachShader,(GLuint,GLuint))GLF(void,glLinkProgram,(GLuint))GLF(void,glDeleteProgram,(GLuint))GLF(void,glDetachShader,(GLuint,GLuint))GLF(void,glDeleteShader,(GLuint))GLF(void,glUseProgram,(GLuint))GLF(GLint,glGetUniformLocation,(GLuint,const GLchar*))
GLF(void,glUniform2fv,(GLint,GLsizei,const GLfloat*))GLF(void,glUniform3fv,(GLint,GLsizei,const GLfloat*))GLF(void,glUniform2f,(GLint,GLfloat,GLfloat))GLF(void,glUniform1f,(GLint,GLfloat))GLF(void,glUniform4fv,(GLint,GLsizei,const GLfloat*))GLF(void,glUniform1i,(GLint,GLint))GLF(void,glUniform1iv,(GLint,GLsizei,const GLint*))GLF(void,glUniform4iv,(GLint,GLsizei,const GLint*))
GLF(void,glGenBuffers,(GLsizei,GLuint*))GLF(void,glBindBuffer,(GLenum,GLuint))GLF(void,glBufferData,(GLenum,GLsizeiptr,const void*,GLenum))
GLF(void,glGenVertexArrays,(GLsizei,GLuint*))GLF(void,glBindVertexArray,(GLuint))GLF(void,glVertexAttribPointer,(GLuint,GLint,GLenum,GLboolean,GLsizei,const void*))
GLF(void,glVertexAttribIPointer,(GLuint,GLint,GLenum,GLsizei,const void*))GLF(void,glEnableVertexAttribArray,(GLuint))
GLF(void,glGenSamplers,(GLsizei,GLuint*))GLF(void,glBindSampler,(GLuint,GLuint))GLF(void,glSamplerParameteri,(GLuint,GLenum,GLint))GLF(void,glSamplerParameterf,(GLuint,GLenum,GLfloat))GLF(void,glGenFramebuffers,(GLsizei,GLuint*))GLF(void,glBindFramebuffer,(GLenum,GLuint))GLF(void,glFramebufferTexture2D,(GLenum,GLenum,GLenum,GLuint,GLint))
/* state cache for r_flush: any other bind invalidates it */
static GLuint st_lf,st_lp,st_lv;
#define BFB(t,f) (st_lf=0,glBindFramebuffer(t,f))
#define UPR(p) (st_lp=0,glUseProgram(p))
#define BVA(v) (st_lv=0,glBindVertexArray(v))
GLF(void,glBlitFramebuffer,(GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLbitfield,GLenum))GLF(void,glActiveTexture,(GLenum))
GLF(void,glBlendFuncSeparate,(GLenum,GLenum,GLenum,GLenum))GLF(void,glBlendEquation,(GLenum))GLF(void,glGenRenderbuffers,(GLsizei,GLuint*))GLF(void,glBindRenderbuffer,(GLenum,GLuint))GLF(void,glRenderbufferStorageMultisample,(GLenum,GLsizei,GLenum,GLsizei,GLsizei))GLF(void,glFramebufferRenderbuffer,(GLenum,GLenum,GLenum,GLuint))GLF(GLenum,glCheckFramebufferStatus,(GLenum))GLF(void,glBlendColor,(GLfloat,GLfloat,GLfloat,GLfloat))GLF(void,glBindBufferBase,(GLenum,GLuint,GLuint))typedef struct __GLsync*GLsync;GLF(void,glBufferStorage,(GLenum,GLsizeiptr,const void*,GLuint))GLF(GLsync,glFenceSync,(GLenum,GLuint))GLF(GLenum,glClientWaitSync,(GLsync,GLuint,uint64_t))GLF(void,glDeleteSync,(GLsync))GLF(void,glBindBufferRange,(GLenum,GLuint,GLuint,GLintptr,GLsizeiptr))
GLF(void,glGenQueries,(GLsizei,GLuint*))GLF(void,glBeginQuery,(GLenum,GLuint))GLF(void,glEndQuery,(GLenum))GLF(void,glGetQueryObjectuiv,(GLuint,GLenum,GLuint*))GLF(void*,glMapBufferRange,(GLenum,intptr_t,intptr_t,GLbitfield))GLF(GLboolean,glUnmapBuffer,(GLenum))GLF(GLuint,glGetUniformBlockIndex,(GLuint,const GLchar*))GLF(void,glUniformBlockBinding,(GLuint,GLuint,GLuint))
GLF(HGLRC,wglCreateContextAttribsARB,(HDC,HGLRC,const int*))GLF(BOOL,wglSwapIntervalEXT,(int))
static void*glp(const char*n){void*p=(void*)wglGetProcAddress(n);if(!p){fprintf(stderr,"[gl] missing %s\n",n);}return p;}
#define L(n) n=(PFN_##n)glp(#n)
/* ---------- window / context ---------- */
uint64_t g_swap_tb;extern int cfg_scale,cfg_fullscreen,cfg_widescreen,cfg_vsync,cfg_aniso,cfg_msaa;static HWND hwnd;static HDC hdc;static int scale=2,winw=1280,winh=960;static GLuint progs[2],dfbo,ms_fbo,efb_fbo,efb_col,efb_dep,vao,vbo,ibo,ubo,prog;
static int fs;static WINDOWPLACEMENT wpl={sizeof wpl};
static void toggle_fs(void){DWORD st=GetWindowLongA(hwnd,GWL_STYLE);if(!fs){MONITORINFO mi={sizeof mi};GetWindowPlacement(hwnd,&wpl);GetMonitorInfoA(MonitorFromWindow(hwnd,MONITOR_DEFAULTTOPRIMARY),&mi);
 SetWindowLongA(hwnd,GWL_STYLE,st&~WS_OVERLAPPEDWINDOW);SetWindowPos(hwnd,HWND_TOP,mi.rcMonitor.left,mi.rcMonitor.top,mi.rcMonitor.right-mi.rcMonitor.left,mi.rcMonitor.bottom-mi.rcMonitor.top,SWP_NOOWNERZORDER|SWP_FRAMECHANGED);}
 else{SetWindowLongA(hwnd,GWL_STYLE,st|WS_OVERLAPPEDWINDOW);SetWindowPlacement(hwnd,&wpl);SetWindowPos(hwnd,0,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_FRAMECHANGED);}fs=!fs;}
int r_focused(void){return hwnd&&GetForegroundWindow()==hwnd;}
int menu_key(int);int menu_open(void);const uint32_t*menu_frame(int,int,int*,int*,int*,int*);void menu_set_gpu(const char*);
void r_set_fullscreen(int on){if(!!on!=fs)PostMessageA(hwnd,WM_APP+1,0,0);}int r_is_fullscreen(void){return fs;}void apply_vsync_ext(int on);void r_set_vsync(int on){apply_vsync_ext(on);}
static volatile int g_f12;void r_shot(void){g_f12=1;}static LRESULT CALLBACK wp(HWND h,UINT m,WPARAM w,LPARAM l){if(m==WM_KEYDOWN&&w==VK_F12){g_f12=1;return 0;}if(m==WM_KEYDOWN&&w==VK_F9){extern volatile int g_vid_off;g_vid_off=!g_vid_off;char t[64];snprintf(t,64,"TvC - video HD %s (F9)",g_vid_off?"OFF":"ON");SetWindowTextA(h,t);return 0;}if(m==WM_KEYDOWN&&w==VK_F11&&(GetKeyState(VK_CONTROL)&0x8000)){extern volatile int g_f11;g_f11=2;return 0;}if(m==WM_APP+1){toggle_fs();return 0;}if((m==WM_KEYDOWN||m==WM_SYSKEYDOWN)&&menu_key((int)w))return 0;if((m==WM_SYSKEYDOWN&&w==VK_RETURN&&(l&(1<<29)))||(m==WM_KEYDOWN&&w==VK_F11)){toggle_fs();{void cfg_set(const char*,int);cfg_fullscreen=fs;cfg_set("fullscreen",fs);}return 0;}if(m==WM_CLOSE){void net_quit(void);net_quit();ExitProcess(0);}if(m==WM_SIZE){winw=LOWORD(l);winh=HIWORD(l);}return DefWindowProcA(h,m,w,l);}
static GLuint sh(GLenum t,const char*src){GLuint s=glCreateShader(t);glShaderSource(s,1,&src,0);glCompileShader(s);GLint ok;glGetShaderiv(s,0x8B81,&ok);
 if(!ok){char log[4096];glGetShaderInfoLog(s,4096,0,log);fprintf(stderr,"[gl] shader error:\n%s\n",log);}return s;}
static const char*VS="#version 430\n"
"layout(std430,binding=0) buffer XF{float xf[];};\n"
"uniform vec4 proj[2];uniform ivec4 ch[2];uniform vec4 amb[2],mat[2];uniform ivec4 tg[8];uniform ivec4 cfg;uniform vec2 zp;uniform vec3 olp;\n"
"layout(location=0)in vec3 pos;layout(location=1)in vec3 nrm;layout(location=2)in vec4 c0;layout(location=3)in vec4 c1;\n"
"layout(location=4)in vec4 t01;layout(location=5)in vec4 t23;layout(location=6)in vec4 t45;layout(location=7)in vec4 t67;\n"
"layout(location=8)in uvec4 mia;layout(location=9)in uvec4 mib;layout(location=10)in uvec4 mic;\n"
"out vec4 col0,col1;out vec3 tc[8];\n"
"vec4 prj(vec3 e){if(proj[1].z<0.5)return vec4(proj[0].x*e.x+proj[0].y*e.z,proj[0].z*e.y+proj[0].w*e.z,proj[1].x*e.z+proj[1].y,-e.z);return vec4(proj[0].x*e.x+proj[0].y,proj[0].z*e.y+proj[0].w,proj[1].x*e.z+proj[1].y,1.0);}\n""vec4 row(int a){return vec4(xf[a],xf[a+1],xf[a+2],xf[a+3]);}\n"
"vec4 ucol(float f){uint u=floatBitsToUint(f);return vec4((u>>24)&255u,(u>>16)&255u,(u>>8)&255u,u&255u)/255.0;}\n"
"float lit(int cc,vec3 p,vec3 n,int l,out vec3 lc,out float la){int b=0x600+l*16;vec4 c=ucol(xf[b+3]);lc=c.rgb;la=c.a;\n"
" vec3 lp=vec3(xf[b+10],xf[b+11],xf[b+12]),ld=vec3(xf[b+13],xf[b+14],xf[b+15]);vec3 v=lp-p;float d2=dot(v,v),d=sqrt(d2);vec3 vn=v/max(d,1e-6);\n"
" int df=(cc>>7)&3;float dif=df==0?1.0:(df==1?dot(n,vn):max(0.0,dot(n,vn)));float at=1.0;\n"
" if(((cc>>9)&1)!=0){if(((cc>>10)&1)!=0){float cs=max(0.0,dot(vn,-ld));at=max(0.0,xf[b+4]+xf[b+5]*cs+xf[b+6]*cs*cs)/(xf[b+7]+xf[b+8]*d+xf[b+9]*d2);}\n"
"  else{float nl=dot(n,lp);at=nl>0.0?1.0:0.0;float nh=max(0.0,dot(n,ld));at*=max(0.0,xf[b+4]+xf[b+5]*nh+xf[b+6]*nh*nh)/(xf[b+7]+xf[b+8]*nh+xf[b+9]*nh*nh);}}\n"
" return dif*at;}\n"
"vec4 chan(int i,vec4 vc,vec3 p,vec3 n,bool hasvc){int cc=ch[i].x,ac=ch[i].y;vec4 m=((cc&1)!=0&&hasvc)?vc:mat[i];vec4 ma=((ac&1)!=0&&hasvc)?vc:mat[i];\n"
" vec3 rc=m.rgb;float ra=ma.a;\n"
" if((cc&2)!=0){vec3 a=((cc&64)!=0&&hasvc)?vc.rgb:amb[i].rgb;for(int l=0;l<8;l++){int bit=l<4?(2+l):(7+l);if(((cc>>bit)&1)!=0){vec3 lc;float la;a+=lit(cc,p,n,l,lc,la)*lc;}}rc=m.rgb*clamp(a,0.0,1.0);}\n"
" if((ac&2)!=0){float a=((ac&64)!=0&&hasvc)?vc.a:amb[i].a;for(int l=0;l<8;l++){int bit=l<4?(2+l):(7+l);if(((ac>>bit)&1)!=0){vec3 lc;float la;a+=lit(ac,p,n,l,lc,la)*la;}}ra=ma.a*clamp(a,0.0,1.0);}\n"
" return vec4(rc,ra);}\n"
"void main(){int r=int(mia.x)*4;vec4 p4=vec4(pos,1.0);vec3 e=vec3(dot(row(r),p4),dot(row(r+4),p4),dot(row(r+8),p4));\n"
" int nb=0x400+(int(mia.x)&31)*3;vec3 n=normalize(vec3(dot(vec3(xf[nb],xf[nb+1],xf[nb+2]),nrm),dot(vec3(xf[nb+3],xf[nb+4],xf[nb+5]),nrm),dot(vec3(xf[nb+6],xf[nb+7],xf[nb+8]),nrm))+1e-9);\n"
" vec4 c;if(proj[1].z<0.5)c=vec4(proj[0].x*e.x+proj[0].y*e.z,proj[0].z*e.y+proj[0].w*e.z,proj[1].x*e.z+proj[1].y,-e.z);\n"
" else c=vec4(proj[0].x*e.x+proj[0].y,proj[0].z*e.y+proj[0].w,proj[1].x*e.z+proj[1].y,1.0);\n"
" if(olp.x>0.0){vec4 c2=prj(e-n*0.02);vec2 d=c2.xy/c2.w-c.xy/c.w;float l=length(d*olp.yz);if(l>1e-6)c.xy+=d*olp.yz/l*olp.x*2.0/olp.yz*c.w;}\n"
" c.z=(2.0*zp.y/16777215.0-1.0)*c.w+2.0*zp.x/16777215.0*c.z;gl_Position=c;\n"
" col0=chan(0,c0,e,n,(cfg.y&1)!=0);col1=chan(1,c1,e,n,(cfg.y&2)!=0);\n"
" vec2 T[8]=vec2[8](t01.xy,t01.zw,t23.xy,t23.zw,t45.xy,t45.zw,t67.xy,t67.zw);uint TM[8]=uint[8](mia.y,mia.z,mia.w,mib.x,mib.y,mib.z,mib.w,mic.x);\n"
" for(int i=0;i<8;i++){if(i>=cfg.x){tc[i]=vec3(0);continue;}int info=tg[i].x;int src=(info>>7)&31,typ=(info>>4)&7;vec4 s;\n"
"  if(src==0)s=p4;else if(src==1)s=vec4(nrm,1.0);else if(src==2)s=vec4(col0.rg,1.0,1.0);else if(src>=5&&src<=12)s=vec4(T[src-5],1.0,1.0);else s=vec4(0,0,1,1);\n"
"  if(((info>>2)&1)==0)s.z=1.0;vec3 o;\n"
"  if(typ==0){int m=int(TM[i])*4;o.x=dot(row(m),s);o.y=dot(row(m+4),s);o.z=((info>>1)&1)!=0?dot(row(m+8),s):1.0;}\n"
"  else if(typ==1){o=tc[max(0,((info>>12)&7))];}else{o=vec3((typ==2?col0:col1).rg,1.0);}\n"
"  if(cfg.z!=0&&typ==0){int pm=0x500+(tg[i].y&63)*4;vec3 q=((tg[i].y>>8)&1)!=0?normalize(o):o;vec4 q4=vec4(q,1.0);o=vec3(dot(row(pm),q4),dot(row(pm+4),q4),dot(row(pm+8),q4));}\n"
"  if(((info>>1)&1)==0)o.z=1.0;tc[i]=o;}}\n";
static const char*FS="#version 430\n"
"in vec4 col0,col1;in vec3 tc[8];uniform sampler2D tx[8];uniform ivec4 tev[16];uniform ivec4 creg[4],kreg[4],swp[4];uniform ivec4 misc;uniform int bic;\n"
"vec4 crs(int m,vec2 uv){vec2 sz=vec2(textureSize(tx[m],0));vec2 p=uv*sz-0.5;vec2 f=fract(p);p=floor(p)+0.5;vec2 w0=f*(-0.5+f*(1.0-0.5*f)),w1=1.0+f*f*(-2.5+1.5*f),w2=f*(0.5+f*(2.0-1.5*f)),w3=f*f*(-0.5+0.5*f);\n"
"vec2 w12=w1+w2;vec2 a=(p-1.0)/sz,b=(p+w2/w12)/sz,c=(p+2.0)/sz;\n"
"vec4 r0=texture(tx[m],vec2(a.x,a.y))*w0.x+texture(tx[m],vec2(b.x,a.y))*w12.x+texture(tx[m],vec2(c.x,a.y))*w3.x;vec4 r1=texture(tx[m],vec2(a.x,b.y))*w0.x+texture(tx[m],vec2(b.x,b.y))*w12.x+texture(tx[m],vec2(c.x,b.y))*w3.x;\n"
"vec4 r2=texture(tx[m],vec2(a.x,c.y))*w0.x+texture(tx[m],vec2(b.x,c.y))*w12.x+texture(tx[m],vec2(c.x,c.y))*w3.x;return clamp(r0*w0.y+r1*w12.y+r2*w3.y,0.0,1.0);}\nuniform int ind[16];uniform int iref;uniform int iss[8];uniform ivec4 imr[6];uniform ivec4 tdim[8];uniform ivec4 fogi;uniform int toff;uniform vec2 fogf;out vec4 o;\n"
"ivec4 sw(ivec4 c,int t){return ivec4(c[swp[t].x],c[swp[t].y],c[swp[t].z],c[swp[t].w]);}\n"
"int kfrac(int k){return k==0?255:(8-k)*32;}\n"
"ivec3 kc(int k){if(k<8)return ivec3(kfrac(k));if(k<12)return ivec3(0);if(k<16)return kreg[(k-12)&3].rgb;return ivec3(kreg[(k-16)&3][((k-16)>>2)&3]);}\n"
"int ka(int k){if(k<8)return kfrac(k);if(k<16)return 0;return kreg[(k-16)&3][((k-16)>>2)&3];}\n"
"bool acmp(int f,int a,int r){return f==0?false:f==1?a<r:f==2?a==r:f==3?a<=r:f==4?a>r:f==5?a!=r:f==6?a>=r:true;}\n"
"void main(){ivec4 R[4]=ivec4[4](creg[0],creg[1],creg[2],creg[3]);ivec2 prevc=ivec2(0);\n"
" for(int s=0;s<misc.x;s++){int ce=tev[s].x,ae=tev[s].y,od=tev[s].z,ks=tev[s].w;\n"
"  ivec4 t=ivec4(255);{vec3 q=tc[(od>>3)&7];vec2 uv=q.xy/(q.z==0.0?1.0:q.z);int ic=ind[s];ivec2 dim=max(tdim[od&7].xy,ivec2(1));ivec2 fx=ivec2(floor(uv*vec2(dim)*128.0));\n"
"   if(ic!=0){int bt=ic&3,fm=(ic>>2)&3,bi=(ic>>4)&7,mid=(ic>>9)&15,sw=(ic>>13)&7,tw=(ic>>16)&7;int im=(iref>>(6*bt))&7,icr=(iref>>(6*bt+3))&7;\n"
"    vec3 iq=tc[icr];vec2 iuv=iq.xy/(iq.z==0.0?1.0:iq.z);iuv/=vec2(float(1<<iss[bt*2]),float(1<<iss[bt*2+1]));\n"
"    ivec3 it=ivec3(round(texture(tx[im],iuv).abg*255.0));if(fm==1)it&=31;else if(fm==2)it&=15;else if(fm==3)it&=7;int bv=fm==0?-128:1;\n"
"    if((bi&1)!=0)it.x+=bv;if((bi&2)!=0)it.y+=bv;if((bi&4)!=0)it.z+=bv;ivec2 tr=ivec2(0);\n"
"    if(mid>=1&&mid<=3){int m=(mid-1)*2;tr=ivec2(it.x*imr[m].x+it.y*imr[m].y+it.z*imr[m].z,it.x*imr[m+1].x+it.y*imr[m+1].y+it.z*imr[m+1].z)>>3;int sh=imr[m].w;tr=sh>=0?(tr>>sh):(tr<<(-sh));}\n"
"    else if(mid>=5){int m=((mid&3)-1)*2;if(m>=0){tr=(mid<9)?(fx*it.x)>>8:(fx*it.y)>>8;int sh=imr[m].w;tr=sh>=0?(tr>>sh):(tr<<(-sh));}}\n"
"    int ws[8]=int[8](0,256,128,64,32,16,0,0);if(sw==6)fx.x=0;else if(sw>0)fx.x&=(ws[sw]<<7)-1;if(tw==6)fx.y=0;else if(tw>0)fx.y&=(ws[tw]<<7)-1;\n"
"    fx+=tr;if(((ic>>20)&1)!=0)fx+=prevc;uv=(vec2(fx)/128.0)/vec2(dim);}\n"
"   prevc=fx;if(((od>>6)&1)!=0)t=ivec4(round((((bic>>(od&7))&1)!=0?crs(od&7,uv):texture(tx[od&7],uv))*255.0));if(((toff>>(od&7))&1)!=0)t=ivec4(255);}\n"
"  int cn=(od>>7)&7;ivec4 ras=cn==0?ivec4(round(col0*255.0)):cn==1?ivec4(round(col1*255.0)):ivec4(0);\n"
"  ras=sw(ras,ae&3);t=sw(t,(ae>>2)&3);ivec3 K=kc(ks&31);int KA=ka((ks>>5)&31);\n"
"  ivec3 CI[16]=ivec3[16](R[0].rgb,ivec3(R[0].a),R[1].rgb,ivec3(R[1].a),R[2].rgb,ivec3(R[2].a),R[3].rgb,ivec3(R[3].a),t.rgb,ivec3(t.a),ras.rgb,ivec3(ras.a),ivec3(255),ivec3(128),K,ivec3(0));\n"
"  int AI[8]=int[8](R[0].a,R[1].a,R[2].a,R[3].a,t.a,ras.a,KA,0);\n"
"  ivec3 a=CI[(ce>>12)&15]&255,b=CI[(ce>>8)&15]&255,c=CI[(ce>>4)&15]&255,d=CI[ce&15];int bias=(ce>>16)&3,sc=(ce>>20)&3;ivec3 rc;\n"
"  if(bias==3){int f=(sc<<1)|((ce>>18)&1);ivec3 m;\n"
"   if(f<6){int av=f<2?a.r:f<4?(a.r|a.g<<8):(a.r|a.g<<8|a.b<<16),bv=f<2?b.r:f<4?(b.r|b.g<<8):(b.r|b.g<<8|b.b<<16);bool ok=(f&1)==0?av>bv:av==bv;m=ok?c:ivec3(0);}\n"
"   else m=ivec3(((f&1)==0)?greaterThan(a,b):equal(a,b))*c;rc=d+m;}\n"
"  else{int cc=c.r;ivec3 cv=c+(c>>7);ivec3 l=(a*(256-cv)+b*cv);int bv=bias==1?128:bias==2?-128:0;ivec3 v=(d<<8)+(((ce>>18)&1)!=0?-l:l)+ivec3(bv<<8);\n"
"   int s2=sc==0?0:sc==1?1:sc==2?2:-1;v=s2>=0?(v<<s2):(v>>1);rc=(v+ivec3(128))>>8;}\n"
"  int aa=AI[(ae>>13)&7]&255,ab=AI[(ae>>10)&7]&255,ac=AI[(ae>>7)&7]&255,ad=AI[(ae>>4)&7];int abi=(ae>>16)&3,asc=(ae>>20)&3,ra;\n"
"  if(abi==3){int f=(asc<<1)|((ae>>18)&1);bool ok=(f&1)==0?aa>ab:aa==ab;ra=ad+(ok?ac:0);}\n"
"  else{int cv=ac+(ac>>7);int l=aa*(256-cv)+ab*cv;int bv=abi==1?128:abi==2?-128:0;int v=(ad<<8)+(((ae>>18)&1)!=0?-l:l)+(bv<<8);int s2=asc==0?0:asc==1?1:asc==2?2:-1;v=s2>=0?(v<<s2):(v>>1);ra=(v+128)>>8;}\n"
"  if(((ce>>19)&1)!=0)rc=clamp(rc,0,255);else rc=clamp(rc,-1024,1023);if(((ae>>19)&1)!=0)ra=clamp(ra,0,255);else ra=clamp(ra,-1024,1023);\n"
"  R[(ce>>22)&3]=ivec4(rc,R[(ce>>22)&3].a);R[(ae>>22)&3].a=ra;}\n"
" ivec4 f=R[0]&255;int ac=misc.y;bool p0=acmp((ac>>16)&7,f.a,ac&255),p1=acmp((ac>>19)&7,f.a,(ac>>8)&255);int lg=(ac>>22)&3;\n"
" bool pass=lg==0?(p0&&p1):lg==1?(p0||p1):lg==2?(p0!=p1):(p0==p1);if(!pass)discard;\n"
" if(fogi.x!=0){int zc=int(gl_FragCoord.z*16777215.0);float ze=fogi.x>=8?fogf.x*float(zc)/16777216.0:fogf.x*16777216.0/float(fogi.y-(zc>>fogi.z));float fg=clamp(ze-fogf.y,0.0,1.0);int ft=fogi.x&7;\n"
"  if(ft==4)fg=1.0-exp2(-8.0*fg);else if(ft==5)fg=1.0-exp2(-8.0*fg*fg);else if(ft==6)fg=exp2(-8.0*(1.0-fg));else if(ft==7){fg=1.0-fg;fg=exp2(-8.0*fg*fg);}\n"
"  int iv=int(round(fg*256.0));ivec3 fc=ivec3((fogi.w>>16)&255,(fogi.w>>8)&255,fogi.w&255);f.rgb=(f.rgb*(256-iv)+fc*iv)>>8;}\n"
" o=vec4(f)/255.0;if(misc.z==1)o=vec4(vec3(o.a),1.0);if(misc.z==2)o=vec4(0.0,1.0,0.0,1.0);}\n";
/* smooth pacing: the game makes 60 frames/s. A display whose refresh is not a multiple of 60 (144, 165 Hz) shows them
   unevenly (judder). refresh=1: switch the display to 120/240/60 Hz while the game runs (Windows restores it at exit),
   then vsync with interval hz/60 and run the emulated VI clock at exactly hz/k. */
extern int cfg_refresh;extern volatile uint64_t g_vi_period;static int vs_k=1,disp_hz_=60;
static int cur_hz(void){DEVMODEA d;memset(&d,0,sizeof d);d.dmSize=sizeof d;EnumDisplaySettingsA(0,ENUM_CURRENT_SETTINGS,&d);return d.dmDisplayFrequency?(int)d.dmDisplayFrequency:60;}
static int hz_ok(int hz){return hz%60==0||hz%60==59;}
static void pace_init(void){int hz=cur_hz();
 if(cfg_refresh==2&&!hz_ok(hz)){DEVMODEA c;memset(&c,0,sizeof c);c.dmSize=sizeof c;EnumDisplaySettingsA(0,ENUM_CURRENT_SETTINGS,&c);
  static const int want[]={120,240,180,60};int done=0;
  for(int w=0;w<4&&!done;w++)for(DWORD i=0;!done;i++){DEVMODEA m;memset(&m,0,sizeof m);m.dmSize=sizeof m;if(!EnumDisplaySettingsA(0,i,&m))break;
   if(m.dmPelsWidth==c.dmPelsWidth&&m.dmPelsHeight==c.dmPelsHeight&&m.dmBitsPerPel==c.dmBitsPerPel&&(int)m.dmDisplayFrequency==want[w]){
    m.dmFields=DM_PELSWIDTH|DM_PELSHEIGHT|DM_BITSPERPEL|DM_DISPLAYFREQUENCY;if(ChangeDisplaySettingsExA(0,&m,0,CDS_FULLSCREEN,0)==DISP_CHANGE_SUCCESSFUL){done=1;fprintf(stderr,"[pace] display %d Hz -> %d Hz\n",hz,want[w]);hz=want[w];}}}}
 disp_hz_=hz;if(hz_ok(hz)){vs_k=(hz+30)/60;if(vs_k<1)vs_k=1;g_vi_period=(uint64_t)(60750000.0*vs_k/(hz%60==59?(hz+1)*1000.0/1001.0:(double)hz));}
 else{vs_k=0;}}
/* VI clock locked to the display: every vs_k vblanks (DwmFlush) one emulated retrace. Falls back to the timer if DWM fails. */
extern volatile LONG g_vi_req;extern volatile int g_vi_ext;
static DWORD WINAPI vbl_thread(LPVOID p){(void)p;typedef struct{HDC hDc;UINT hAdapter;LUID luid;UINT src;}OAH;typedef struct{UINT hAdapter;UINT hDevice;UINT src;}WVB;
 typedef LONG(APIENTRY*FO)(OAH*);typedef LONG(APIENTRY*FW)(WVB*);HMODULE m=GetModuleHandleA("gdi32.dll");FO fo=(FO)GetProcAddress(m,"D3DKMTOpenAdapterFromHdc");FW fw=(FW)GetProcAddress(m,"D3DKMTWaitForVerticalBlankEvent");
 if(!fo||!fw)return 0;OAH o;memset(&o,0,sizeof o);o.hDc=GetDC(0);if(fo(&o)!=0)return 0;WVB w={o.hAdapter,0,o.src};
 SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_TIME_CRITICAL);int n=0;for(;;){if(!vs_k||fw(&w)!=0){g_vi_ext=0;Sleep(5);continue;}g_vi_ext=1;if(++n>=vs_k){n=0;InterlockedExchange(&g_vi_req,1);{static int nv;static uint64_t t0;uint64_t rt_tb(void);uint64_t t=rt_tb();if(!t0)t0=t;if(++nv==240){double sec=(t-t0)/60750000.0;if(sec<3.88||sec>4.12){vs_k=0;g_vi_ext=0;fprintf(stderr,"[pace] vblank clock gives %.1f VI/s: using the internal timer\n",240/sec);return 0;}nv=0;t0=t;}}}}}
static void apply_vsync(int on){(void)on;if(wglSwapIntervalEXT)wglSwapIntervalEXT(0);/* never block the GX thread: presents are paced to the VI/vblank instead (DWM composes tear-free) */}
void r_init(void){scale=cfg_scale;if(!getenv("TVC_NOMSCAP")){int mx=scale>=6?2:scale>=4?4:8;if(cfg_msaa>mx){fprintf(stderr,"[r] msaa %d -> %d (scale %d)\n",cfg_msaa,mx,scale);cfg_msaa=mx;}}pace_init();if(vs_k&&!getenv("TVC_NOVBL"))CreateThread(0,0,vbl_thread,0,0,0);if(cfg_widescreen)winw=1280,winh=720;WNDCLASSA wc={0};wc.lpfnWndProc=wp;wc.hInstance=GetModuleHandleA(0);wc.lpszClassName="tvc";wc.hCursor=LoadCursor(0,IDC_ARROW);RegisterClassA(&wc);
 RECT rc={0,0,winw,winh};AdjustWindowRect(&rc,WS_OVERLAPPEDWINDOW,0);
 hwnd=CreateWindowA("tvc","TvC native",WS_OVERLAPPEDWINDOW|WS_VISIBLE,CW_USEDEFAULT,CW_USEDEFAULT,rc.right-rc.left,rc.bottom-rc.top,0,0,wc.hInstance,0);
 hdc=GetDC(hwnd);PIXELFORMATDESCRIPTOR pfd={sizeof pfd,1,PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,PFD_TYPE_RGBA,32};pfd.cDepthBits=24;
 SetPixelFormat(hdc,ChoosePixelFormat(hdc,&pfd),&pfd);HGLRC tmp=wglCreateContext(hdc);wglMakeCurrent(hdc,tmp);L(wglCreateContextAttribsARB);
 int at[]={0x2091,4,0x2092,3,0x9126,1,0};HGLRC rcx=wglCreateContextAttribsARB(hdc,0,at);wglMakeCurrent(hdc,rcx);wglDeleteContext(tmp);
 {extern HGLRC sp_rc2;extern HDC sp_dc;sp_rc2=wglCreateContextAttribsARB(hdc,rcx,at);sp_dc=hdc;}
 L(glCreateShader);L(glShaderSource);L(glCompileShader);L(glGetShaderiv);L(glGetShaderInfoLog);L(glCreateProgram);L(glAttachShader);L(glLinkProgram);L(glDeleteProgram);L(glDetachShader);L(glDeleteShader);L(glUseProgram);
 L(glGetUniformLocation);L(glUniform4fv);L(glUniform2fv);L(glUniform1i);L(glUniform1iv);L(glUniform4iv);L(glGenBuffers);L(glBindBuffer);L(glBufferData);L(glGenVertexArrays);L(glBindVertexArray);
 L(glVertexAttribPointer);L(glVertexAttribIPointer);L(glEnableVertexAttribArray);L(glGenSamplers);L(glBindSampler);L(glSamplerParameteri);L(glSamplerParameterf);L(glGenFramebuffers);L(glBindFramebuffer);L(glFramebufferTexture2D);L(glBlitFramebuffer);
 L(glActiveTexture);L(glBlendFuncSeparate);L(glBlendEquation);L(glBlendColor);L(glUniform3fv);L(glUniform2f);L(glUniform1f);L(glGenRenderbuffers);L(glBindRenderbuffer);L(glRenderbufferStorageMultisample);L(glFramebufferRenderbuffer);L(glCheckFramebufferStatus);L(glBindBufferBase);L(glBufferStorage);L(glFenceSync);L(glClientWaitSync);L(glDeleteSync);L(glBindBufferRange);L(glMapBufferRange);L(glGenQueries);L(glBeginQuery);L(glEndQuery);L(glGetQueryObjectuiv);L(glUnmapBuffer);L(glGetUniformBlockIndex);L(glUniformBlockBinding);L(wglSwapIntervalEXT);
 apply_vsync(cfg_vsync);if(cfg_fullscreen)toggle_fs();
 glGenTextures(1,&efb_col);glBindTexture(GL_TEXTURE_2D,efb_col);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,640*scale,528*scale,0,GL_RGBA,GL_UNSIGNED_BYTE,0);
 glGenTextures(1,&efb_dep);glBindTexture(GL_TEXTURE_2D,efb_dep);glTexImage2D(GL_TEXTURE_2D,0,0x81A6/*DEPTH24*/,640*scale,528*scale,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,0);
 glGenFramebuffers(1,&efb_fbo);BFB(0x8D40,efb_fbo);glFramebufferTexture2D(0x8D40,0x8CE0,GL_TEXTURE_2D,efb_col,0);glFramebufferTexture2D(0x8D40,0x8D00,GL_TEXTURE_2D,efb_dep,0);dfbo=efb_fbo;
 if(cfg_msaa>1){GLuint rb[2];glGenRenderbuffers(2,rb);glBindRenderbuffer(0x8D41,rb[0]);glRenderbufferStorageMultisample(0x8D41,cfg_msaa,GL_RGBA8,640*scale,528*scale);
  glBindRenderbuffer(0x8D41,rb[1]);glRenderbufferStorageMultisample(0x8D41,cfg_msaa,0x81A6,640*scale,528*scale);glGenFramebuffers(1,&ms_fbo);BFB(0x8D40,ms_fbo);
  glFramebufferRenderbuffer(0x8D40,0x8CE0,0x8D41,rb[0]);glFramebufferRenderbuffer(0x8D40,0x8D00,0x8D41,rb[1]);if(glCheckFramebufferStatus(0x8D40)==0x8CD5)dfbo=ms_fbo;else fprintf(stderr,"[gl] msaa fbo incomplete\n");}
 for(int v=1;v>=0;v--){static char fs2[16384];const char*F=FS;if(v){snprintf(fs2,sizeof fs2,"#version 430\nlayout(early_fragment_tests) in;\n%s",FS+13);F=fs2;}
  prog=glCreateProgram();glAttachShader(prog,sh(0x8B31,VS));glAttachShader(prog,sh(0x8B30,F));glLinkProgram(prog);UPR(prog);progs[v]=prog;
  {int sl[8]={0,1,2,3,4,5,6,7};glUniform1iv(glGetUniformLocation(prog,"tx"),8,sl);}}
 glGenVertexArrays(1,&vao);BVA(vao);glGenBuffers(1,&vbo);glGenBuffers(1,&ibo);glGenBuffers(1,&ubo);
 {int sl[8]={0,1,2,3,4,5,6,7};glUniform1iv(glGetUniformLocation(prog,"tx"),8,sl);}
 fprintf(stderr,"[gl] %s / %s\n",glGetString(GL_RENDERER),glGetString(GL_VERSION));menu_set_gpu((const char*)glGetString(GL_RENDERER));{void hires_init(void);hires_init();}}
/* ---------- vertex decoding ---------- */
typedef struct{float pos[3],nrm[3];uint8_t c0[4],c1[4];float t[8][2];uint8_t mi[12];}Vtx;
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
/* fetch an attribute either directly from the stream or via index into its array (n: 0 pos,1 nrm,2 c0,3 c1,4+ tex) */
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
  t=(lo>>11)&3;if(t){open_attr(t,1,&sp);if(t==1)src=sp;int nf=(a>>10)&7,sh=(nf==1)?6:(nf==3)?14:0;for(int i=0;i<3;i++)o->nrm[i]=comp(nf,sh);{static int fl=-1;if(fl<0)fl=getenv("TVC_FLIPN")!=0;if(fl)for(int i=0;i<3;i++)o->nrm[i]=-o->nrm[i];}
   if((a>>9)&1){if(t==1)for(int i=0;i<6;i++)comp(nf,sh);}close_attr(t,&sp);
   if((a>>9)&1&&t>=2&&(a>>31)){sp+=2*(t==2?1:2);}}
  t=(lo>>13)&3;if(t){open_attr(t,2,&sp);if(t==1)src=sp;color((a>>14)&7,o->c0);close_attr(t,&sp);}else{o->c0[0]=o->c0[1]=o->c0[2]=o->c0[3]=255;}
  t=(lo>>15)&3;if(t){open_attr(t,3,&sp);if(t==1)src=sp;color((a>>18)&7,o->c1);close_attr(t,&sp);}
  for(int i=0;i<8;i++){t=(hi>>(2*i))&3;if(!t)continue;open_attr(t,4+i,&sp);if(t==1)src=sp;o->t[i][0]=comp(tf[i],ts[i]);if(tc[i])o->t[i][1]=comp(tf[i],ts[i]);close_attr(t,&sp);}
  p=sp;}}
/* ---------- draw ---------- */

/* persistent-mapped streaming rings (3 fenced segments) */
typedef struct{GLuint b;GLenum t;uint8_t*m;uint32_t sz,ofs,seg;GLsync f[3];}RING;
static RING rg_v,rg_i,rg_x;static int rg_ok=-1;
static void rg_init(RING*r,GLenum t,uint32_t sz){r->t=t;r->sz=sz;glGenBuffers(1,&r->b);glBindBuffer(t,r->b);glBufferStorage(t,sz,0,0x0002|0x0040|0x0080);r->m=(uint8_t*)glMapBufferRange(t,0,sz,0x0002|0x0040|0x0080);}
static uint32_t rg_put(RING*r,const void*d,uint32_t n,uint32_t al){uint32_t o=(r->ofs+al-1)&~(al-1);uint32_t ss=r->sz/3;
 if(o+n>r->sz)o=r->sz;uint32_t ns=o/ss;if(ns>2)ns=3;
 if(ns!=r->seg){for(uint32_t k=r->seg;k!=ns&&k<3;k++){if(r->f[k])glDeleteSync(r->f[k]);r->f[k]=glFenceSync(0x9117,0);}
  if(ns>2){ns=0;o=0;}
  if(r->f[ns]){uint64_t t0=rt_tb();glClientWaitSync(r->f[ns],1,~0ull);{double ms=(double)(rt_tb()-t0)/60750.0;if(ms>2)fprintf(stderr,"[ring] %c wait %.1fms\n",r->t==0x8892?(char)86:r->t==0x8893?(char)73:(char)88,ms);}glDeleteSync(r->f[ns]);r->f[ns]=0;}r->seg=ns;}
 memcpy(r->m+o,d,n);r->ofs=o+n;return o;}
static struct UCE{GLuint p;const char*n;GLint l;uint16_t len;uint8_t d[256];}uc[16384];static struct UCE*u_e;static int u_nocache=-1;
static GLint U(const char*n){uint32_t h=(uint32_t)(((uintptr_t)n>>3)*2654435761u^prog*40503u)&16383;u_e=0;
 for(int t=0;t<64;t++){uint32_t q=(h+t)&16383;if(uc[q].p==prog&&uc[q].n==n){u_e=&uc[q];return uc[q].l;}if(!uc[q].p){uc[q].p=prog;uc[q].n=n;uc[q].l=glGetUniformLocation(prog,n);uc[q].len=0xFFFF;u_e=&uc[q];return uc[q].l;}}return glGetUniformLocation(prog,n);}
/* returns 1 if the value differs from what this program last received */
static int u_chg(const void*v,uint32_t b){if(u_nocache<0)u_nocache=getenv("TVC_NOUCACHE")!=0;if(u_nocache||!u_e||b>256)return 1;if(u_e->len==b&&!memcmp(u_e->d,v,b))return 0;u_e->len=(uint16_t)b;memcpy(u_e->d,v,b);return 1;}
#define UCV(fn,nm,c,v,sz) do{GLint l_=U(nm);if(u_chg(v,(uint32_t)((c)*(sz))))fn(l_,c,v);}while(0)
#define UC1(nm,x) do{int x_=(x);GLint l_=U(nm);if(u_chg(&x_,4))glUniform1i(l_,x_);}while(0)
static int s11(uint32_t v){return (v&0x400)?(int)v-0x800:(int)v;}
uint32_t g_tevr[2][8];
GLuint tex_get(uint32_t addr,int w,int h,int fmt,int tlo,int tlf,int nl,int*fresh);
static uint32_t bound;
static uint32_t bicmask;static void bind_tex(int n){int b=n<4?n:0x20+n-4;uint32_t m0=g_bp[0x80+b],m1=g_bp[0x84+b],im=g_bp[0x88+b],a=(g_bp[0x94+b]&0xFFFFFF)<<5,tl=g_bp[0x98+b];
 int w=(im&0x3FF)+1,h=((im>>10)&0x3FF)+1,fmt=(im>>20)&15,fr,mm=(m0>>5)&3,nl=1;if(mm){int mx=w>h?w:h,lg=0;while((1<<lg)<mx)lg++;nl=(int)((m1>>8)&255)/16+1;if(nl>lg+1)nl=lg+1;if(nl<1)nl=1;}
 glActiveTexture(0x84C0+n);GLuint id=tex_get(a,w,h,fmt,(tl&0x3FF)<<9,(tl>>10)&3,nl,&fr);if(fmt==1){GLuint vid_tex(uint32_t,int,int,int);GLuint vt=vid_tex(a,w,h,fr);if(vt){id=vt;fr=2;}}glBindTexture(GL_TEXTURE_2D,id);if(fr==2)nl=1;if(fmt==1&&((w==640&&h==480)||(w==320&&h==240)))bicmask|=1u<<n;else bicmask&=~(1u<<n);{static int tc=-1;if(tc<0)tc=getenv("TVC_TEXCYC")!=0;if(tc){extern uint32_t g_frames;int st=(int)((g_frames/40)%9)-1;if(st==n){static GLuint wt;if(!wt){uint32_t px=0xFFFFFFFFu;glGenTextures(1,&wt);glBindTexture(GL_TEXTURE_2D,wt);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&px);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);}glBindTexture(GL_TEXTURE_2D,wt);nl=1;}}}
 static const GLint wr[4]={0x812F,GL_REPEAT,0x8370,GL_REPEAT};int ml=(m0>>7)&1;
 /* sampler objects instead of glTexParameter on every bind (mutating textures in flight stalls the driver) */
 GLint mn=nl<=1?(ml?GL_LINEAR:GL_NEAREST):mm==1?(ml?0x2701:0x2700):(ml?0x2703:0x2702);int an=nl>1&&ml&&cfg_aniso>1;
 uint64_t key=(uint64_t)(m0&3)|(uint64_t)((m0>>2)&3)<<2|(uint64_t)((m0>>4)&1)<<4|(uint64_t)(mn&15)<<5|(uint64_t)an<<9|(uint64_t)(nl>1)<<10|(nl>1?((uint64_t)(m1&0xFFFF)<<11|(uint64_t)((m0>>9)&255)<<27):0);
 static struct{uint64_t k;GLuint s;}sc[512];static int scn;GLuint smp=0;uint32_t hh=(uint32_t)((key*0x9E3779B97F4A7C15ull)>>55);
 for(int t=0;t<512;t++){uint32_t q=(hh+t)&511;if(sc[q].s&&sc[q].k==key){smp=sc[q].s;break;}if(!sc[q].s){if(scn<500){glGenSamplers(1,&smp);scn++;
   glSamplerParameteri(smp,GL_TEXTURE_WRAP_S,wr[m0&3]);glSamplerParameteri(smp,GL_TEXTURE_WRAP_T,wr[(m0>>2)&3]);glSamplerParameteri(smp,GL_TEXTURE_MAG_FILTER,(m0>>4)&1?GL_LINEAR:GL_NEAREST);glSamplerParameteri(smp,GL_TEXTURE_MIN_FILTER,mn);
   if(an)glSamplerParameterf(smp,0x84FE,(float)cfg_aniso);if(nl>1){glSamplerParameterf(smp,0x813A,(m1&255)/16.f);glSamplerParameterf(smp,0x813B,((m1>>8)&255)/16.f);glSamplerParameterf(smp,0x8501,(float)(int8_t)((m0>>9)&255)/32.f);}
   sc[q].k=key;sc[q].s=smp;}break;}}
 glBindSampler(n,smp);}
static float xfbuf[448*4];
static void apply_state(void){uint32_t z=g_bp[0x40];{static int nd=-1;if(nd<0)nd=getenv("TVC_NODEPTH")!=0;if(nd)z=0;}if(z&1){glEnable(GL_DEPTH_TEST);static const GLenum fn[8]={GL_NEVER,GL_LESS,GL_EQUAL,GL_LEQUAL,GL_GREATER,GL_NOTEQUAL,GL_GEQUAL,GL_ALWAYS};
  glDepthFunc(fn[(z>>1)&7]);}else glDisable(GL_DEPTH_TEST);glDepthMask((z>>4)&1);
 uint32_t bm=g_bp[0x41];glColorMask((bm>>3)&1,(bm>>3)&1,(bm>>3)&1,(bm>>4)&1);
 {int pf=g_bp[0x43]&7,da=pf==1;uint32_t dc=g_bp[0x42];int cda=(dc>>8)&1;GLenum s=GL_ONE,d=GL_ZERO,eq=0x8006;
  int be=(bm&1)||((bm>>11)&1);if(be){static const GLenum bf[8]={GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA};
   s=bf[(bm>>8)&7];d=bf[(bm>>5)&7];if(s==GL_SRC_COLOR)s=GL_DST_COLOR;if(s==GL_ONE_MINUS_SRC_COLOR)s=GL_ONE_MINUS_DST_COLOR;
   if(!da){if(s==GL_DST_ALPHA)s=GL_ONE;else if(s==GL_ONE_MINUS_DST_ALPHA)s=GL_ZERO;if(d==GL_DST_ALPHA)d=GL_ONE;else if(d==GL_ONE_MINUS_DST_ALPHA)d=GL_ZERO;}
   if((bm>>11)&1){eq=0x800B;s=d=GL_ONE;}}
  if(be||cda){glEnable(GL_BLEND);if(cda){glBlendColor(0,0,0,(dc&255)/255.f);glBlendFuncSeparate(s,d,0x8003/*CONST_ALPHA*/,GL_ZERO);}else glBlendFuncSeparate(s,d,s,d);glBlendEquation(eq);}else glDisable(GL_BLEND);
  if(!be&&((bm>>1)&1)){glEnable(0x0BF2);glLogicOp(0x1500+((bm>>12)&15));}else glDisable(0x0BF2);}
 uint32_t cull=(g_bp[0x00]>>14)&3;if(cull==0||cull==3)glDisable(GL_CULL_FACE);else{glEnable(GL_CULL_FACE);{static int sw=-1;if(sw<0)sw=getenv("TVC_CULLSWAP")!=0;glCullFace((cull==1)^sw?GL_FRONT:GL_BACK);}}
 float sx=fx(g_xf[0x101A]),sy=fx(g_xf[0x101B]),ox=fx(g_xf[0x101D]),oy=fx(g_xf[0x101E]);
 float vx=ox-sx-342,vy=oy+sy-342,vw=2*sx,vh=-2*sy;glViewport((GLint)(vx*scale),(GLint)((528-vy-vh)*scale),(GLsizei)(vw*scale),(GLsizei)(vh*scale));
 uint32_t s0=g_bp[0x20],s1=g_bp[0x21];int y0=(s0&0x7FF)-342,x0=((s0>>12)&0x7FF)-342,y1=(s1&0x7FF)-342+1,x1=((s1>>12)&0x7FF)-342+1;
 {static int ns=-1;if(ns<0)ns=getenv("TVC_NOSCISSOR")!=0;if(ns){glDisable(GL_SCISSOR_TEST);return;}}glEnable(GL_SCISSOR_TEST);glScissor(x0*scale,(528-y1)*scale,(x1-x0)*scale,(y1-y0)*scale);}
extern uint32_t g_frames;uint64_t g_pt[6];uint64_t rt_tb(void);
static uint32_t bv,bi;
void r_flush(void);
uint32_t g_feat[16];
/* pacer wait: high-resolution waitable timer to ~0.7 ms before the target, then spin (Sleep(1) can overshoot 1-2 ms under load) */
static void pace_wait(uint64_t tgt){uint64_t rt_tb(void);static HANDLE tm;static int init,old;if(!init){init=1;old=getenv("TVC_NEWPACE")==0;if(!old)tm=CreateWaitableTimerExW(0,0,0x2/*HIGH_RESOLUTION*/,0x1F0003);}
 uint64_t t=rt_tb();if(old||!tm){while((int64_t)(tgt-t)>2*60750){Sleep(1);t=rt_tb();}}
 else if((int64_t)(tgt-t)>42525){LARGE_INTEGER d;d.QuadPart=-(LONGLONG)(((tgt-t)-42525)*10000000ull/60750000ull);if(SetWaitableTimer(tm,&d,0,0,0,0))WaitForSingleObject(tm,INFINITE);}
 while(rt_tb()<tgt)YieldProcessor();}
void r_draw(int prim,int f,uint32_t cnt,const uint8_t*p){extern uint32_t g_ndraw;g_ndraw++;if(!hwnd||!cnt)return;g_feat[(prim>>3)&7]++;uint64_t T0=rt_tb();decode(f,cnt,p,bv);g_pt[0]+=rt_tb()-T0;
 uint32_t n=bi,o=bv;if(icap<bi+cnt*6){icap=(bi+cnt*6)*2+64;ib=realloc(ib,icap*4);}
 switch(prim){case 0x80:case 0x88:for(uint32_t i=0;i+3<cnt;i+=4){ib[n++]=o+i;ib[n++]=o+i+1;ib[n++]=o+i+2;ib[n++]=o+i;ib[n++]=o+i+2;ib[n++]=o+i+3;}break;
 case 0x90:for(uint32_t i=0;i+2<cnt;i+=3){ib[n++]=o+i;ib[n++]=o+i+1;ib[n++]=o+i+2;}break;
 case 0x98:for(uint32_t i=0;i+2<cnt;i++){if(i&1){ib[n++]=o+i+1;ib[n++]=o+i;}else{ib[n++]=o+i;ib[n++]=o+i+1;}ib[n++]=o+i+2;}break;
 case 0xA0:for(uint32_t i=1;i+1<cnt;i++){ib[n++]=o;ib[n++]=o+i;ib[n++]=o+i+1;}break;default:return;}
 if(n==bi)return;bi=n;bv+=cnt;{static int nb=-1;if(nb<0)nb=getenv("TVC_NOBATCH")!=0;if(nb||bv>200000||bi>600000)r_flush();}}

/* Specialized TEV shaders: the uber shader with the per-draw TEV configuration (stages, orders, swap tables, indirect setup,
   alpha test) baked in as constants, so the compiler unrolls and removes every unused path. Compiled in the background
   (KHR_parallel_shader_compile); the uber shader draws until a variant is ready, so there are no hitches. */
uint64_t g_spc_tb;typedef struct{uint64_t h;GLuint p;volatile LONG st;int inl;}SPV;static SPV spv[8192];static int sp_init,sp_off,sp_n;static GLuint sp_vs;
/* st: 0 free/new, 1 queued, 2 ready, 3 failed, 5 cached binary rejected -> rebuild from source.
   A worker thread with a shared GL context compiles (or loads from shadercache\tev.bin) so the GX thread never blocks. */
HGLRC sp_rc2;HDC sp_dc;typedef struct{SPV*e;char*src;uint8_t*bin;uint32_t fmt,len;}SPJ;static SPJ spq[16384];static volatile LONG spq_h,spq_t;
static CRITICAL_SECTION spq_cs;static CONDITION_VARIABLE spq_cv;static char sp_path[MAX_PATH];static uint64_t sp_key;
typedef void(APIENTRY*PFGPIV)(GLuint,GLenum,GLint*);static PFGPIV sp_gpi;
typedef void(APIENTRY*PFPB)(GLuint,GLenum,const void*,GLsizei);typedef void(APIENTRY*PFGPB)(GLuint,GLsizei,GLsizei*,GLenum*,void*);typedef void(APIENTRY*PFPPI)(GLuint,GLenum,GLint);
static PFPB sp_pb;static PFGPB sp_gpb;static PFPPI sp_ppi;
static void sp_push(SPJ j){EnterCriticalSection(&spq_cs);if(spq_h-spq_t<16384){spq[spq_h&16383]=j;spq_h++;WakeConditionVariable(&spq_cv);}else{free(j.src);j.e->st=3;}LeaveCriticalSection(&spq_cs);}
/* warm-up: one tiny draw with the real vertex layout and target formats, so the driver finishes the program here and not
   on the GX thread at first use */
static void sp_warm(void){static GLuint wv,wb,wf;if(!wf){GLuint rb[2];glGenRenderbuffers(2,rb);int ms=cfg_msaa>1?cfg_msaa:0;
  glBindRenderbuffer(0x8D41,rb[0]);glRenderbufferStorageMultisample(0x8D41,ms,GL_RGBA8,16,16);glBindRenderbuffer(0x8D41,rb[1]);glRenderbufferStorageMultisample(0x8D41,ms,0x81A6,16,16);
  glGenFramebuffers(1,&wf);glBindFramebuffer(0x8D40,wf);glFramebufferRenderbuffer(0x8D40,0x8CE0,0x8D41,rb[0]);glFramebufferRenderbuffer(0x8D40,0x8D00,0x8D41,rb[1]);
  glGenVertexArrays(1,&wv);glBindVertexArray(wv);glGenBuffers(1,&wb);glBindBuffer(0x8892,wb);static Vtx z[3];glBufferData(0x8892,sizeof z,z,0x88E4);
  for(int i=0;i<11;i++)glEnableVertexAttribArray(i);
  glVertexAttribPointer(0,3,GL_FLOAT,0,sizeof(Vtx),(void*)0);glVertexAttribPointer(1,3,GL_FLOAT,0,sizeof(Vtx),(void*)12);
  glVertexAttribPointer(2,4,GL_UNSIGNED_BYTE,1,sizeof(Vtx),(void*)24);glVertexAttribPointer(3,4,GL_UNSIGNED_BYTE,1,sizeof(Vtx),(void*)28);
  for(int i=0;i<4;i++)glVertexAttribPointer(4+i,4,GL_FLOAT,0,sizeof(Vtx),(void*)(intptr_t)(32+16*i));
  for(int i=0;i<3;i++)glVertexAttribIPointer(8+i,4,GL_UNSIGNED_BYTE,sizeof(Vtx),(void*)(intptr_t)(96+4*i));
  glEnable(GL_DEPTH_TEST);glEnable(GL_BLEND);glViewport(0,0,16,16);}
 glDrawArrays(GL_TRIANGLES,0,3);}
static void sp_ready(SPV*e,GLuint pr){glUseProgram(pr);int sl[8]={0,1,2,3,4,5,6,7};glUniform1iv(glGetUniformLocation(pr,"tx"),8,sl);if(!getenv("TVC_NOWARM"))sp_warm();glUseProgram(0);glFinish();e->p=pr;InterlockedExchange(&e->st,2);}
static uint32_t sp_ck(const uint8_t*p,uint32_t n){uint32_t h=2166136261u;for(uint32_t i=0;i<n;i++){h^=p[i];h*=16777619u;}return h;}
static DWORD WINAPI sp_worker(void*a){(void)a;wglMakeCurrent(sp_dc,sp_rc2);FILE*out=0;int nr=0;
 for(;;){EnterCriticalSection(&spq_cs);while(spq_t==spq_h)SleepConditionVariableCS(&spq_cv,&spq_cs,INFINITE);SPJ j=spq[spq_t&16383];spq_t++;LeaveCriticalSection(&spq_cs);
  GLuint pr=glCreateProgram();GLint ok=0;
  if(j.bin){sp_pb(pr,j.fmt,j.bin,j.len);sp_gpi(pr,0x8B82,&ok);if(ok)sp_ready(j.e,pr);else{glDeleteProgram(pr);InterlockedExchange(&j.e->st,5);}continue;}
  uint64_t t0=rt_tb();GLuint f=glCreateShader(0x8B30);const char*s=j.src;glShaderSource(f,1,&s,0);glCompileShader(f);sp_ppi(pr,0x8257,1);glAttachShader(pr,sp_vs);glAttachShader(pr,f);glLinkProgram(pr);
  sp_gpi(pr,0x8B82,&ok);glDetachShader(pr,f);glDeleteShader(f);free(j.src);g_spc_tb+=rt_tb()-t0;
  if(!ok){static int w;if(w++<2){char lg[2048];GLsizei ln=0;typedef void(APIENTRY*PL)(GLuint,GLsizei,GLsizei*,char*);PL gl=(PL)wglGetProcAddress("glGetProgramInfoLog");if(gl)gl(pr,sizeof lg,&ln,lg);lg[ln<2047?ln:2047]=0;fprintf(stderr,"[spec] link failed: %s\n",lg);}glDeleteProgram(pr);InterlockedExchange(&j.e->st,3);continue;}
  sp_ready(j.e,pr);if(++nr%25==0)fprintf(stderr,"[spec] %d compiled\n",nr);
  GLint bl=0;sp_gpi(pr,0x8741,&bl);if(bl>0){uint8_t*b=malloc(bl);GLsizei ln=0;GLenum fm=0;sp_gpb(pr,bl,&ln,&fm,b);
   if(!out){out=fopen(sp_path,"ab");if(out)fseek(out,0,SEEK_END);if(out&&ftell(out)==0)fwrite(&sp_key,8,1,out);}
   if(out){uint8_t*r=malloc(24+ln);uint32_t hd[4]={0x52435654u,fm,(uint32_t)ln,sp_ck(b,ln)};memcpy(r,hd,16);memcpy(r+16,&j.e->h,8);memcpy(r+24,b,ln);fwrite(r,1,24+ln,out);fflush(out);free(r);}free(b);}}}
static SPV*sp_slot(uint64_t h){uint32_t q=(uint32_t)(h>>51);for(int t=0;t<8192;t++){SPV*c=&spv[(q+t)&8191];if(c->h==h||!c->h)return c;}return 0;}
static GLuint spec_get(const uint32_t*B,int early,int lst);static void sp_list_load(void);
static void sp_start(void){
 if(getenv("TVC_NOSPEC")||!sp_rc2){sp_off=1;return;}
 sp_gpi=(PFGPIV)wglGetProcAddress("glGetProgramiv");sp_pb=(PFPB)wglGetProcAddress("glProgramBinary");sp_gpb=(PFGPB)wglGetProcAddress("glGetProgramBinary");sp_ppi=(PFPPI)wglGetProcAddress("glProgramParameteri");
 if(!sp_gpi||!sp_pb||!sp_gpb||!sp_ppi){sp_off=1;return;}
 sp_vs=sh(0x8B31,VS);
 /* cache key: driver + shader sources; a mismatch discards the file */
 {uint64_t h=1469598103934665603ull;const char*ss[5]={(const char*)glGetString(0x1F00),(const char*)glGetString(0x1F01),(const char*)glGetString(0x1F02),VS,FS};
  for(int i=0;i<5;i++)for(const char*p=ss[i];p&&*p;p++){h^=(uint8_t)*p;h*=1099511628211ull;}sp_key=h;}
 GetModuleFileNameA(0,sp_path,MAX_PATH);{char*s=strrchr(sp_path,'\\');if(s)s[1]=0;}strcat(sp_path,"shadercache");CreateDirectoryA(sp_path,0);strcat(sp_path,"\\tev.bin");
 InitializeCriticalSection(&spq_cs);InitializeConditionVariable(&spq_cv);
 int nl=0;FILE*f=fopen(sp_path,"rb");if(f){fseek(f,0,SEEK_END);long sz=ftell(f);fseek(f,0,SEEK_SET);uint8_t*d=malloc(sz>0?sz:1);long rd=(long)fread(d,1,sz,f);fclose(f);
  if(rd>=8&&*(uint64_t*)d==sp_key){long o=8;while(o+24<=rd){uint32_t*hd=(uint32_t*)(d+o);uint32_t fm=hd[1],ln=hd[2];if(hd[0]!=0x52435654u||o+24+(long)ln>rd||sp_ck(d+o+24,ln)!=hd[3])break;uint64_t h=*(uint64_t*)(d+o+16);
    SPV*e=sp_slot(h);if(e&&!e->h){e->h=h;e->st=1;sp_n++;SPJ j={e,0,d+o+24,fm,ln};sp_push(j);nl++;}o+=24+ln;}
   if(o<rd){FILE*w=fopen(sp_path,"wb");if(w){fwrite(d,1,o,w);fclose(w);}fprintf(stderr,"[spec] cache: dropped %ld damaged bytes\n",rd-o);}}   /* d is kept: the worker reads from it */
  else{free(d);DeleteFileA(sp_path);}}
 CloseHandle(CreateThread(0,0,sp_worker,0,0,0));sp_list_load();fprintf(stderr,"[spec] tev shaders on, %d cached\n",nl);}
static void sp_cat(char**o,const char*fmt,...){va_list a;va_start(a,fmt);*o+=vsprintf(*o,fmt,a);va_end(a);}
static FILE*sp_lst;static const uint8_t sp_ri[69]={0,0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1A,0x1B,0x1C,0x1D,0x1E,0x1F,0x25,0x26,0x27,0x28,0x29,0x2A,0x2B,0x2C,0x2D,0x2E,0x2F,0xC0,0xC1,0xC2,0xC3,0xC4,0xC5,0xC6,0xC7,0xC8,0xC9,0xCA,0xCB,0xCC,0xCD,0xCE,0xCF,0xD0,0xD1,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xDB,0xDC,0xDD,0xDE,0xDF,0xF3,0xF6,0xF7,0xF8,0xF9,0xFA,0xFB,0xFC,0xFD};
/* B = BP register snapshot; lst=1 when replaying shaders.lst (no per-frame limit, no re-append) */
static GLuint spec_get(const uint32_t*B,int early,int lst){


 int ns=((B[0]>>10)&15)+1,k[96],n=0;k[n++]=ns|early<<8;k[n++]=(int)(B[0xF3]&0xFFFFFF);
 for(int st=0;st<ns;st++){uint32_t ord=B[0x28+st/2]>>((st&1)*12);uint32_t ks=B[0xF6+st/2];k[n++]=(int)(B[0xC0+st*2]&0xFFFFFF);k[n++]=(int)(B[0xC1+st*2]&0xFFFFFF);k[n++]=(int)(ord&0x3FF);
  k[n++]=(st&1)?(int)(((ks>>14)&31)|((ks>>19)&31)<<5):(int)(((ks>>4)&31)|((ks>>9)&31)<<5);k[n++]=(int)(B[0x10+st]&0x1FFFFF);}
 for(int i=0;i<4;i++){uint32_t a2=B[0xF6+2*i],b2=B[0xF7+2*i];k[n++]=(int)((a2&15)|(b2&15)<<4);}
 k[n++]=(int)(B[0x27]&0xFFFFFF);k[n++]=(int)(B[0x25]&0xFFFF);k[n++]=(int)(B[0x26]&0xFFFF);
 uint64_t h=1469598103934665603ull;for(int i=0;i<n;i++){h^=(uint32_t)k[i];h*=1099511628211ull;}if(!h)h=1;
 SPV*e=sp_slot(h);if(!e)return 0;
 if(!e->inl){e->inl=1;if(!lst&&sp_lst){uint32_t r[70];r[0]=(uint32_t)early;for(int i=0;i<69;i++)r[i+1]=B[sp_ri[i]];fwrite(r,4,70,sp_lst);fflush(sp_lst);}}
 if(e->h==h){LONG st=e->st;if(st==2)return e->p;if(st!=5)return 0;}
 {static int live=-1;if(live<0)live=getenv("TVC_SPECLIVE")!=0;if(!lst&&!live)return 0;}  /* new configs met in game: recorded in shaders.lst, compiled at next boot (an in-game compile stalls the GL driver) */
 {static uint32_t lfr,nfr;extern uint32_t g_frames;if(lfr!=g_frames){lfr=g_frames;nfr=0;}if(!lst&&nfr>=64u)return 0;if(sp_n>=8000)return 0;nfr++;}
 /* build the source */
 static char src[24576];char*o=src;const char*F=FS+13;sp_cat(&o,"#version 430\n%s",early?"layout(early_fragment_tests) in;\n":"");
 const char*d1="uniform ivec4 tev[16];uniform ivec4 creg[4],kreg[4],swp[4];uniform ivec4 misc;",*d2="uniform int ind[16];uniform int iref;uniform int iss[8];";
 const char*p1=strstr(F,d1),*p2=strstr(F,d2);if(!p1||!p2||p2<p1){sp_off=1;return 0;}
 memcpy(o,F,p1-F);o+=p1-F;
 sp_cat(&o,"const ivec4 tev[16]=ivec4[16](");for(int st=0;st<16;st++){if(st<ns){int b=2+st*5;sp_cat(&o,"ivec4(%d,%d,%d,%d)",k[b],k[b+1],k[b+2],k[b+3]);}else sp_cat(&o,"ivec4(0)");sp_cat(&o,st<15?",":");");}
 sp_cat(&o,"uniform ivec4 creg[4],kreg[4];const ivec4 swp[4]=ivec4[4](");int sb=2+ns*5;for(int i=0;i<4;i++){uint32_t a2=B[0xF6+2*i],b2=B[0xF7+2*i];sp_cat(&o,"ivec4(%d,%d,%d,%d)%s",(int)(a2&3),(int)((a2>>2)&3),(int)(b2&3),(int)((b2>>2)&3),i<3?",":");");}(void)sb;
 sp_cat(&o,"const ivec4 misc=ivec4(%d,%d,0,0);",ns,k[1]);
 const char*m1=p1+strlen(d1);memcpy(o,m1,p2-m1);o+=p2-m1;
 sp_cat(&o,"const int ind[16]=int[16](");for(int i=0;i<16;i++)sp_cat(&o,"%d%s",i<ns?(int)(B[0x10+i]&0x1FFFFF):0,i<15?",":");");
 {int ss[8]={(int)(B[0x25]&15),(int)((B[0x25]>>4)&15),(int)((B[0x25]>>8)&15),(int)((B[0x25]>>12)&15),(int)(B[0x26]&15),(int)((B[0x26]>>4)&15),(int)((B[0x26]>>8)&15),(int)((B[0x26]>>12)&15)};
  sp_cat(&o,"const int iref=%d;const int iss[8]=int[8](%d,%d,%d,%d,%d,%d,%d,%d);",(int)B[0x27],ss[0],ss[1],ss[2],ss[3],ss[4],ss[5],ss[6],ss[7]);}
 strcpy(o,p2+strlen(d2));
 {SPJ j={e,_strdup(src),0,0,0};if(e->h!=h)sp_n++;e->h=h;e->st=1;sp_push(j);}return 0;}
/* shaders.lst (portable, next to exe): one record per TEV config seen = early flag + 69 BP regs. Replayed at boot so every
   known config is compiled in the background before it is needed, even on a fresh install with no binary cache. */
static void sp_list_load(void){char p[MAX_PATH];GetModuleFileNameA(0,p,MAX_PATH);{char*s=strrchr(p,'\\');if(s)s[1]=0;}strcat(p,"shaders.lst");
 int n=0;FILE*f=fopen(p,"rb");if(f){uint32_t r[70];static uint32_t B[256];while(fread(r,4,70,f)==70){memset(B,0,sizeof B);for(int i=0;i<69;i++)B[sp_ri[i]]=r[i+1];spec_get(B,(int)r[0],1);n++;}fclose(f);}
 sp_lst=fopen(p,"ab");fprintf(stderr,"[spec] shaders.lst %d configs\n",n);}
static GLuint spec_pick(int early){if(!sp_init){sp_init=1;sp_start();}if(sp_off)return 0;return spec_get(g_bp,early,0);}

static int st_on;static int g_hlprev;static int cr_dbg[16],kr_dbg[16];volatile int g_f11;static int tn2(void){static int tn=-2;if(tn==-2){const char*e=getenv("TVC_TEVNS");tn=e?atoi(e):11;}return tn;}
uint32_t g_nfl,g_nubo,g_nvtx;void r_flush(void){if(!bi){bv=0;return;}uint32_t cnt=bv,n=bi;g_nvtx+=n;bv=bi=0;{static int sk=-1;if(sk<0){const char*e=getenv("TVC_SKIPV");sk=e?atoi(e):0;}if(sk&&cnt==(uint32_t)sk)return;}uint64_t T1=rt_tb();{extern uint32_t g_frames;static int on=-1;if(on<0){const char*e=getenv("TVC_STATF");on=e?atoi(e):0;}
 st_on=on&&g_frames==(uint32_t)on;if(st_on){int ns2=((g_bp[0]>>10)&15)+1,nind=(g_bp[0]>>16)&7;uint32_t ind=0;for(int i=0;i<ns2;i++)ind|=g_bp[0x10+i]?1u<<i:0;
  int fm[8];for(int t=0;t<8;t++){int b2=t<4?t:0x20+t-4;fm[t]=(g_bp[0x88+b2]>>20)&15;}
  if(((g_bp[0]>>10)&15)+1==tn2()){static int once;if(once++<6){fprintf(stderr,"[tev] cnt=%u ns=%d\n",cnt,ns2);fprintf(stderr,"[tev] genmode=%06X iref=%06X ss=%06X,%06X\n",g_bp[0],g_bp[0x27],g_bp[0x25],g_bp[0x26]);
   for(int i=0;i<ns2;i++)fprintf(stderr,"[tev] s%d c=%06X a=%06X ord=%06X ind=%06X k=%06X\n",i,g_bp[0xC0+i*2],g_bp[0xC1+i*2],g_bp[0x28+i/2],g_bp[0x10+i],g_bp[0xF6+i/2]);
   for(int i=0;i<8;i++)fprintf(stderr,"[tev] reg%d %06X %06X\n",i/2,g_bp[0xE0+i],0);
   fprintf(stderr,"[xf] chans=%X ch0c=%X ch1c=%X ch0a=%X ch1a=%X amb=%08X,%08X mat=%08X,%08X ntex=%X\n",g_xf[0x1009],g_xf[0x100E],g_xf[0x100F],g_xf[0x1010],g_xf[0x1011],g_xf[0x100A],g_xf[0x100B],g_xf[0x100C],g_xf[0x100D],g_xf[0x103F]);
   {Vtx*v0=&vb[0];int m=v0->mi[0];float*P=(float*)&g_xf[m*4],*N=(float*)&g_xf[0x400+(m&31)*3];fprintf(stderr,"[xf] mi=%d P=%g %g %g|%g %g %g|%g %g %g  N=%g %g %g|%g %g %g|%g %g %g n=%g %g %g\n",m,P[0],P[1],P[2],P[4],P[5],P[6],P[8],P[9],P[10],N[0],N[1],N[2],N[3],N[4],N[5],N[6],N[7],N[8],v0->nrm[0],v0->nrm[1],v0->nrm[2]);}
   fprintf(stderr,"[xf] m7 im=%06X ad=%08X tl=%06X mode=%06X m2 im=%06X ad=%08X tl=%06X m1 im=%06X ad=%08X ",g_bp[0xAB],g_bp[0xB7]<<5,g_bp[0xBB],g_bp[0xA3],g_bp[0x8A],g_bp[0x96]<<5,g_bp[0x9A],g_bp[0x89],g_bp[0x95]<<5);{GLuint efb_lookup(uint32_t);for(int t=0;t<8;t++){int b2=t<4?t:0x20+t-4;uint32_t im=g_bp[0x88+b2],ad=(g_bp[0x94+b2]&0xFFFFFF)<<5;fprintf(stderr,"[map] %d %dx%d fmt=%d ad=%08X m0=%06X m1=%06X efb=%d\n",t,(im&0x3FF)+1,((im>>10)&0x3FF)+1,(im>>20)&15,ad,g_bp[0x80+b2],g_bp[0x84+b2],efb_lookup(ad)?1:0);}}for(int i=0;i<8;i++)fprintf(stderr,"[xf] tg%d %08X post %08X\n",i,g_xf[0x1040+i],g_xf[0x1050+i]);
   for(int l=0;l<8;l++){uint32_t*L=&g_xf[0x600+l*16];fprintf(stderr,"[xf] light%d col=%08X a=%g,%g,%g k=%g,%g,%g pos=%g,%g,%g dir=%g,%g,%g\n",l,L[3],fx(L[4]),fx(L[5]),fx(L[6]),fx(L[7]),fx(L[8]),fx(L[9]),fx(L[10]),fx(L[11]),fx(L[12]),fx(L[13]),fx(L[14]),fx(L[15]));}}}
  fprintf(stderr,"[vz] %g %g %g %g\n",fx(g_xf[0x101C]),fx(g_xf[0x101F]),fx(g_xf[0x1024]),fx(g_xf[0x1025]));fprintf(stderr,"[st] v=%u ns=%d nind=%d indmask=%X alpha=%06X blend=%06X zm=%06X zc=%06X tex0fmt=%d tex0=%08X gen=%d cull=%d\n",cnt,ns2,nind,ind,g_bp[0xF3],g_bp[0x41],g_bp[0x40],g_bp[0x43],fm[0],(g_bp[0x94]&0xFFFFFF)<<5,(int)(g_xf[0x103F]&15),(int)((g_bp[0]>>14)&3));}}

 {uint32_t ac=g_bp[0xF3];int at=!(((ac>>16)&7)==7&&((ac>>19)&7)==7);if(((g_bp[0x43]>>6)&1)&&at)g_feat[8]++;if((g_bp[0]>>19)&1)g_feat[9]++;if((g_bp[0x41]>>1)&1&&!(g_bp[0x41]&1))g_feat[10]++;if((g_bp[0x43]&7)!=0)g_feat[11]++;if((g_bp[0x42]>>8)&1)g_feat[12]++;}
 {uint32_t ac=g_bp[0xF3];int at=!(((ac>>16)&7)==7&&((ac>>19)&7)==7);static int nz=-1;if(nz<0)nz=getenv("TVC_NOEARLYZ")!=0;{int ez=!nz&&((g_bp[0x43]>>6)&1)&&at;prog=progs[ez];GLuint sp=spec_pick(ez);if(sp)prog=sp;}}
 {if(st_lf!=dfbo){glBindFramebuffer(0x8D40,dfbo);st_lf=dfbo;}if(st_lp!=prog){glUseProgram(prog);st_lp=prog;}if(st_lv!=vao){glBindVertexArray(vao);st_lv=vao;}}apply_state();bound=0;uint64_t T2=rt_tb();g_pt[1]+=T2-T1;
 {extern volatile int g_xf_dirty;static float xff[0x700];g_nfl++;if(g_xf_dirty){g_nubo++;g_xf_dirty=0;memcpy(xff,g_xf,sizeof xff);if(rg_ok>0){uint32_t o=rg_put(&rg_x,xff,sizeof xff,256);glBindBufferRange(0x90D2,0,rg_x.b,o,sizeof xff);}else{glBindBuffer(0x90D2,ubo);glBufferData(0x90D2,sizeof xff,xff,0x88E0);glBindBufferBase(0x90D2,0,ubo);}}}
 float pj[8]={fx(g_xf[0x1020]),fx(g_xf[0x1021]),fx(g_xf[0x1022]),fx(g_xf[0x1023]),fx(g_xf[0x1024]),fx(g_xf[0x1025]),(float)(g_xf[0x1026]&1),0};
 UCV(glUniform4fv,"proj",2,pj,16);{float z2[2]={fx(g_xf[0x101C]),fx(g_xf[0x101F])};UCV(glUniform2fv,"zp",1,z2,8);}
 int chv[8]={(int)g_xf[0x100E],(int)g_xf[0x1010],0,0,(int)g_xf[0x100F],(int)g_xf[0x1011],0,0};{static int nl=-1;if(nl<0)nl=getenv("TVC_NOLIGHT")!=0;if(nl)for(int i=0;i<8;i++)chv[i]&=~2;}UCV(glUniform4iv,"ch",2,chv,16);
 float am[8],mt[8];for(int i=0;i<2;i++)for(int k=0;k<4;k++){am[i*4+k]=((g_xf[0x100A+i]>>(24-8*k))&255)/255.f;mt[i*4+k]=((g_xf[0x100C+i]>>(24-8*k))&255)/255.f;}
 UCV(glUniform4fv,"amb",2,am,16);UCV(glUniform4fv,"mat",2,mt,16);
 int tgv[32];for(int i=0;i<8;i++){tgv[i*4]=g_xf[0x1040+i];tgv[i*4+1]=g_xf[0x1050+i];tgv[i*4+2]=tgv[i*4+3]=0;}UCV(glUniform4iv,"tg",8,tgv,16);
 uint32_t lo=g_cp[0x50];int cfg[4]={(int)(g_xf[0x103F]&15),(((lo>>13)&3)?1:0)|(((lo>>15)&3)?2:0),(int)(g_xf[0x1012]&1),0};UCV(glUniform4iv,"cfg",1,cfg,16);
 /* TEV */
 int ns=((g_bp[0]>>10)&15)+1,tv[64];
 for(int st=0;st<ns;st++){uint32_t ord=g_bp[0x28+st/2]>>((st&1)*12);uint32_t ks=g_bp[0xF6+st/2];
  tv[st*4]=g_bp[0xC0+st*2];tv[st*4+1]=g_bp[0xC1+st*2];tv[st*4+2]=ord&0x3FF;tv[st*4+3]=(st&1)?(((ks>>14)&31)|((ks>>19)&31)<<5):(((ks>>4)&31)|((ks>>9)&31)<<5);
  if(tv[st*4+2]>>6&1){int tm=ord&7;if(!(bound&(1<<tm))){bind_tex(tm);bound|=1<<tm;}}}
 uint64_t T3=rt_tb();g_pt[2]+=T3-T2;{int ni=(g_bp[0]>>16)&7;for(int i=0;i<ni&&i<4;i++){int tm=(g_bp[0x27]>>(6*i))&7;if(!(bound&(1<<tm))){bind_tex(tm);bound|=1<<tm;}}}UCV(glUniform4iv,"tev",ns,tv,16);
 int cr[16],kr[16];for(int i=0;i<4;i++){for(int t=0;t<2;t++){uint32_t ra=g_tevr[t][2*i],bg=g_tevr[t][2*i+1];int*d=t?kr:cr;
  if(t){d[i*4]=ra&0xFF;d[i*4+3]=(ra>>12)&0xFF;d[i*4+2]=bg&0xFF;d[i*4+1]=(bg>>12)&0xFF;}else{d[i*4]=s11(ra&0x7FF);d[i*4+3]=s11((ra>>12)&0x7FF);d[i*4+2]=s11(bg&0x7FF);d[i*4+1]=s11((bg>>12)&0x7FF);}}}
 UCV(glUniform4iv,"creg",4,cr,16);UCV(glUniform4iv,"kreg",4,kr,16);memcpy(cr_dbg,cr,sizeof cr_dbg);memcpy(kr_dbg,kr,sizeof kr_dbg);
 int sw[16];for(int i=0;i<4;i++){uint32_t a2=g_bp[0xF6+2*i],b2=g_bp[0xF7+2*i];sw[i*4]=a2&3;sw[i*4+1]=(a2>>2)&3;sw[i*4+2]=b2&3;sw[i*4+3]=(b2>>2)&3;}UCV(glUniform4iv,"swp",4,sw,16);
 int mi[4]={ns,(int)g_bp[0xF3],0,0};{static int na=-1;if(na<0)na=getenv("TVC_NOATEST")!=0;if(na)mi[1]=0x3F0000;}{static int sa=-1;if(sa<0)sa=getenv("TVC_SHOWA")!=0;if(sa&&ns==11){mi[2]=1;mi[1]=0x3F0000;}}{static int hl=-2,hz,hb;if(hl==-2){const char*e=getenv("TVC_HL");hl=-1;if(e)sscanf(e,"%d,%x,%x",&hl,&hz,&hb);}if(hl==ns&&(int)(g_bp[0x40]&0xFFFFFF)==hz&&(int)(g_bp[0x41]&0xFFFFFF)==hb){mi[2]=2;static int dn;if(g_frames==6600&&dn++<400&&getenv("TVC_HLDUMP")){Vtx*v0=&vb[0];int tm=v0->mi[1];
 fprintf(stderr,"[hl] posbase=%08X nrmbase=%08X vcd=%06X/%06X vat=%08X p0=%g,%g,%g cnt=%u tg0=%08X post0=%08X dual=%d c=%06X a=%06X ord=%06X ch0c=%X ch0a=%X mat=%08X amb=%08X nrm=%g,%g,%g tm=%d pm=%d\n",g_cp[0xA0],g_cp[0xA1],g_cp[0x50],g_cp[0x60],g_cp[0x70],v0->pos[0],v0->pos[1],v0->pos[2],cnt,g_xf[0x1040],g_xf[0x1050],g_xf[0x1012]&1,g_bp[0xC0],g_bp[0xC1],g_bp[0x28],g_xf[0x100E],g_xf[0x1010],g_xf[0x100C],g_xf[0x100A],v0->nrm[0],v0->nrm[1],v0->nrm[2],tm,v0->mi[0]);
 for(int k=0;k<3;k++)fprintf(stderr,"[hl] tm r%d %g %g %g %g\n",k,fx(g_xf[tm*4+k*4]),fx(g_xf[tm*4+k*4+1]),fx(g_xf[tm*4+k*4+2]),fx(g_xf[tm*4+k*4+3]));
 int pm=0x500+(g_xf[0x1050]&63)*4;for(int k=0;k<3;k++)fprintf(stderr,"[hl] pm r%d %g %g %g %g\n",k,fx(g_xf[pm+k*4]),fx(g_xf[pm+k*4+1]),fx(g_xf[pm+k*4+2]),fx(g_xf[pm+k*4+3]));
 uint32_t im=g_bp[0x88];fprintf(stderr,"[hl] tex0 %dx%d fmt=%d ad=%08X m0=%06X tl=%06X\n",(im&0x3FF)+1,((im>>10)&0x3FF)+1,(im>>20)&15,(g_bp[0x94]&0xFFFFFF)<<5,g_bp[0x80],g_bp[0x98]);}}}{static int ev=-1;if(ev<0){const char*e=getenv("TVC_EYEV");ev=e?atoi(e):0;}if(ev&&cnt==(uint32_t)ev){static int done;if(done++<1){for(int k=0;k<6;k++){Vtx*v=&vb[k];fprintf(stderr,"[ev] v%d mi=%d,%d,%d,%d,%d,%d uv0=%g,%g\n",k,v->mi[0],v->mi[1],v->mi[2],v->mi[3],v->mi[4],v->mi[5],v->t[0][0],v->t[0][1]);}int m=vb[0].mi[5]*4;fprintf(stderr,"[ev] tm4 idx=%d:",vb[0].mi[5]);for(int k=0;k<8;k++)fprintf(stderr," %g",fx(g_xf[m+k]));int pm=0x500+(g_xf[0x1054]&63)*4;fprintf(stderr," post(%d):",g_xf[0x1054]&63);for(int k=0;k<12;k++)fprintf(stderr," %g",fx(g_xf[pm+k]));fprintf(stderr," dual=%d mA=%08X mB=%08X xA=%08X xB=%08X\n",g_xf[0x1012]&1,g_cp[0x30],g_cp[0x40],g_xf[0x1018],g_xf[0x1019]);}}}{static int dw=-1;if(dw<0){const char*e=getenv("TVC_DUMPV");dw=e?atoi(e):0;}if(dw&&g_frames==6600&&cnt==(uint32_t)dw){Vtx*v0=&vb[0];int m=v0->mi[0]*4;
 fprintf(stderr,"[dv] ns=%d mi=%d cp30=%08X vcd=%06X p0=%g,%g,%g n0=%g,%g,%g M=",ns,v0->mi[0],g_cp[0x30],g_cp[0x50],v0->pos[0],v0->pos[1],v0->pos[2],v0->nrm[0],v0->nrm[1],v0->nrm[2]);for(int k=0;k<12;k++)fprintf(stderr,"%g ",fx(g_xf[m+k]));
 fprintf(stderr," P=%g %g %g %g %g %g\n",fx(g_xf[0x1020]),fx(g_xf[0x1021]),fx(g_xf[0x1022]),fx(g_xf[0x1023]),fx(g_xf[0x1024]),fx(g_xf[0x1025]));}}
{extern int cfg_outline;float ol[3]={0,0,0};uint32_t vcd=g_cp[0x50];if(cfg_outline>0&&ns==1&&(g_bp[0x40]&0xFFFFFF)==7&&(g_bp[0x41]&0xFFFFFF)==0x34AD&&(g_bp[0xC0]&0xFFFFFF)==0x08F8AF&&!(g_xf[0x100E]&2)&&((vcd>>11)&3)){
  float sx=fx(g_xf[0x101A]),sy=fx(g_xf[0x101B]);ol[0]=cfg_outline*0.01f*(scale>1?scale:1)*0.5f;ol[1]=fabsf(2*sx*scale);ol[2]=fabsf(2*sy*scale);}UCV(glUniform3fv,"olp",1,ol,12);}
UCV(glUniform4iv,"misc",1,mi,16);if(ns>=9)g_hlprev=ns;
 {int iv[16];for(int i=0;i<16;i++)iv[i]=(int)(g_bp[0x10+i]&0x1FFFFF);UCV(glUniform1iv,"ind",16,iv,4);UC1("iref",(int)g_bp[0x27]);{static int nb=-1;if(nb<0)nb=getenv("TVC_NOBIC")!=0;UC1("bic",nb?0:(int)bicmask);}
  int ss[8]={(int)(g_bp[0x25]&15),(int)((g_bp[0x25]>>4)&15),(int)((g_bp[0x25]>>8)&15),(int)((g_bp[0x25]>>12)&15),(int)(g_bp[0x26]&15),(int)((g_bp[0x26]>>4)&15),(int)((g_bp[0x26]>>8)&15),(int)((g_bp[0x26]>>12)&15)};UCV(glUniform1iv,"iss",8,ss,4);
  int mr[24];for(int m=0;m<3;m++){uint32_t r0=g_bp[0x06+3*m],r1=g_bp[0x07+3*m],r2=g_bp[0x08+3*m];int sc=(int)(((r0>>22)&3)|(((r1>>22)&3)<<2)|(((r2>>22)&3)<<4));
   mr[m*8+0]=s11(r0&0x7FF);mr[m*8+1]=s11(r1&0x7FF);mr[m*8+2]=s11(r2&0x7FF);mr[m*8+3]=17-sc;mr[m*8+4]=s11((r0>>11)&0x7FF);mr[m*8+5]=s11((r1>>11)&0x7FF);mr[m*8+6]=s11((r2>>11)&0x7FF);mr[m*8+7]=17-sc;}
  UCV(glUniform4iv,"imr",6,mr,16);int td[32];for(int t=0;t<8;t++){int b2=t<4?t:0x20+t-4;uint32_t im=g_bp[0x88+b2];td[t*4]=(int)(im&0x3FF)+1;td[t*4+1]=(int)((im>>10)&0x3FF)+1;td[t*4+2]=td[t*4+3]=0;}UCV(glUniform4iv,"tdim",8,td,16);}
 {uint32_t p3=g_bp[0xF1];int ft=(p3>>21)&7;int fi[4]={ft==0?0:(ft|((p3>>20)&1)<<3),(int)(g_bp[0xEF]&0xFFFFFF),(int)(g_bp[0xF0]&31),(int)(g_bp[0xF2]&0xFFFFFF)};
  uint32_t a=((g_bp[0xEE]>>19)&1)<<31|((g_bp[0xEE]>>11)&255)<<23|(g_bp[0xEE]&0x7FF)<<12,c=((p3>>19)&1)<<31|((p3>>11)&255)<<23|(p3&0x7FF)<<12;float ff[2]={fx(a),fx(c)};
  {static int nf=-1;if(nf<0)nf=getenv("TVC_NOFOG")!=0;if(nf)fi[0]=0;}{static int lg;if(fi[0]&&lg<3&&getenv("TVC_FOGLOG")){lg++;fprintf(stderr,"[fog] t=%d b=%d sh=%d col=%06X a=%g c=%g\n",fi[0],fi[1],fi[2],fi[3],ff[0],ff[1]);}}UCV(glUniform4iv,"fogi",1,fi,16);UCV(glUniform2fv,"fogf",1,ff,8);}
 {static int tm=-1;if(tm<0){const char*e=getenv("TVC_TEXOFF");tm=e?(int)strtol(e,0,16):0;}extern uint32_t g_frames;UC1("toff",((g_frames/30)&1)?tm:0);}
 uint64_t T4=rt_tb();g_pt[3]+=T4-T3;
 #define SB (32u<<20)
 static uint32_t vofs=SB,iofs=SB;uint32_t vsz=(uint32_t)(cnt*sizeof(Vtx)),isz=n*4;
 if(rg_ok<0){rg_ok=!getenv("TVC_NORING");if(rg_ok){rg_init(&rg_v,0x8892,64u<<20);rg_init(&rg_i,0x8893,32u<<20);rg_init(&rg_x,0x90D2,16u<<20);if(!rg_v.m||!rg_i.m||!rg_x.m)rg_ok=0;}}
 uintptr_t vb0;if(rg_ok){glBindBuffer(0x8892,rg_v.b);vb0=rg_put(&rg_v,vb,vsz,64);}else{
 glBindBuffer(0x8892,vbo);if(vofs+vsz>SB){glBufferData(0x8892,SB,0,0x88E0);vofs=0;}
 {void*m=glMapBufferRange(0x8892,vofs,vsz,0x0002|0x0004|0x0020);memcpy(m,vb,vsz);glUnmapBuffer(0x8892);}
 vb0=vofs;vofs=(vofs+vsz+63)&~63u;}
 glVertexAttribPointer(0,3,GL_FLOAT,0,sizeof(Vtx),(void*)(vb0+0));glVertexAttribPointer(1,3,GL_FLOAT,0,sizeof(Vtx),(void*)(vb0+12));
 glVertexAttribPointer(2,4,GL_UNSIGNED_BYTE,1,sizeof(Vtx),(void*)(vb0+24));glVertexAttribPointer(3,4,GL_UNSIGNED_BYTE,1,sizeof(Vtx),(void*)(vb0+28));
 for(int i=0;i<4;i++)glVertexAttribPointer(4+i,4,GL_FLOAT,0,sizeof(Vtx),(void*)(vb0+32+16*i));
 for(int i=0;i<3;i++)glVertexAttribIPointer(8+i,4,GL_UNSIGNED_BYTE,sizeof(Vtx),(void*)(vb0+96+4*i));
 {static int en;if(!en){en=1;for(int i=0;i<11;i++)glEnableVertexAttribArray(i);}}
 uintptr_t ib0;if(rg_ok){glBindBuffer(0x8893,rg_i.b);ib0=rg_put(&rg_i,ib,isz,64);}else{
 glBindBuffer(0x8893,ibo);if(iofs+isz>SB){glBufferData(0x8893,SB,0,0x88E0);iofs=0;}
 {void*m=glMapBufferRange(0x8893,iofs,isz,0x0002|0x0004|0x0020);memcpy(m,ib,isz);glUnmapBuffer(0x8893);}ib0=iofs;iofs=(iofs+isz+63)&~63u;}
 {extern volatile int g_f11;extern volatile int g_autolog;if(g_f11==1){int hit=g_autolog>0;for(int t=0;t<8;t++)if(bound&(1<<t)){int b2=t<4?t:0x20+t-4;uint32_t im=g_bp[0x88+b2];int w=(im&0x3FF)+1,h=((im>>10)&0x3FF)+1,f=(im>>20)&15;if(f==14&&w<=64&&h<=64)hit=1;}
 if(hit){static FILE*lf;if(!lf)lf=fopen("f11.txt","a");if(lf){fprintf(lf,"draw idx=%u ns=%d gen=%06X chans=%X ch0c=%X ch0a=%X ch1c=%X ch1a=%X mat=%08X amb=%08X dual=%d ntex=%X z=%06X blend=%06X alpha=%06X\n",n,((g_bp[0]>>10)&15)+1,g_bp[0]&0xFFFFFF,g_xf[0x1009],g_xf[0x100E],g_xf[0x1010],g_xf[0x100F],g_xf[0x1011],g_xf[0x100C],g_xf[0x100A],g_xf[0x1012]&1,g_xf[0x103F],g_bp[0x40]&0xFFFFFF,g_bp[0x41]&0xFFFFFF,g_bp[0xF3]&0xFFFFFF);
  for(int st=0;st<((g_bp[0]>>10)&15)+1;st++)fprintf(lf," s%d c=%06X a=%06X ord=%06X ind=%06X k=%06X\n",st,g_bp[0xC0+st*2]&0xFFFFFF,g_bp[0xC1+st*2]&0xFFFFFF,g_bp[0x28+st/2]&0xFFFFFF,g_bp[0x10+st]&0xFFFFFF,g_bp[0xF6+st/2]&0xFFFFFF);
  for(int t=0;t<8;t++){int b2=t<4?t:0x20+t-4;uint32_t im=g_bp[0x88+b2];fprintf(lf," map%d %dx%d f%d ad=%08X m0=%06X tg=%08X post=%08X%s",t,(im&0x3FF)+1,((im>>10)&0x3FF)+1,(im>>20)&15,(g_bp[0x94+b2]&0xFFFFFF)<<5,g_bp[0x80+b2]&0xFFFFFF,g_xf[0x1040+t],g_xf[0x1050+t],(bound&(1<<t))?" B\n":"\n");}
  for(int r=0;r<4;r++)fprintf(lf," creg%d %d %d %d %d kreg %d %d %d %d\n",r,cr_dbg[r*4],cr_dbg[r*4+1],cr_dbg[r*4+2],cr_dbg[r*4+3],kr_dbg[r*4],kr_dbg[r*4+1],kr_dbg[r*4+2],kr_dbg[r*4+3]);
  for(int k=0;k<3&&k<(int)cnt;k++){Vtx*v=&vb[k];fprintf(lf," v%d mi=%d,%d,%d uv0=%g,%g col0=%08X nrm=%g,%g,%g\n",k,v->mi[0],v->mi[1],v->mi[2],v->t[0][0],v->t[0][1],*(uint32_t*)v->c0,v->nrm[0],v->nrm[1],v->nrm[2]);}
  {int m=vb[0].mi[1]*4;fprintf(lf," texmtx0(%d):",vb[0].mi[1]);for(int k=0;k<8;k++)fprintf(lf," %g",fx(g_xf[m+k]));fprintf(lf,"\n");}fflush(lf);}}}}
{static GLuint q;if(st_on){if(!q)glGenQueries(1,&q);glBeginQuery(0x8914,q);}glDrawElements(GL_TRIANGLES,n,GL_UNSIGNED_INT,(void*)ib0);for(int u=0;u<8;u++)if(bound&(1<<u))glBindSampler(u,0);if(st_on){GLuint r=0;glEndQuery(0x8914);glGetQueryObjectuiv(q,0x8866,&r);{static int on=-1;static uint32_t last[64],own[64];if(on<0)on=getenv("TVC_PICK")!=0;if(on){int ch=0,ov=0;for(int k=0;k<64;k++){uint32_t c=0;int X=200+(k&7)*34,Y=100+(k>>3)*40;glReadPixels(X*scale,(528-Y)*scale,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&c);if(c!=last[k]){ch++;if(own[k]>=300&&cnt<300)ov++;own[k]=cnt;}last[k]=c;}if(ch)fprintf(stderr,"[pk] ch=%d over_model=%d cnt=%u ns=%d alpha=%06X blend=%06X zm=%06X fmt=%d tex=%08X\n",ch,ov,cnt,ns,g_bp[0xF3],g_bp[0x41],g_bp[0x40],(int)((g_bp[0x88]>>20)&15),(g_bp[0x94]&0xFFFFFF)<<5);}}fprintf(stderr,"[st]   samples=%u err=%X",r,glGetError());if(!r){Vtx*v0=&vb[0];int m=v0->mi[0];float*M=(float*)&g_xf[m*4];float e[3];for(int k=0;k<3;k++)e[k]=M[k*4]*v0->pos[0]+M[k*4+1]*v0->pos[1]+M[k*4+2]*v0->pos[2]+M[k*4+3];fprintf(stderr," M=%g,%g,%g,%g|%g,%g,%g,%g|%g,%g,%g,%g",M[0],M[1],M[2],M[3],M[4],M[5],M[6],M[7],M[8],M[9],M[10],M[11]);fprintf(stderr," p=%g,%g,%g mi=%d eye=%g,%g,%g proj=%08X,%08X,%08X,%08X,%08X,%08X,%u vp=%.0f,%.0f,%.0f,%.0f",v0->pos[0],v0->pos[1],v0->pos[2],m,e[0],e[1],e[2],g_xf[0x1020],g_xf[0x1021],g_xf[0x1022],g_xf[0x1023],g_xf[0x1024],g_xf[0x1025],g_xf[0x1026],fx(g_xf[0x101A]),fx(g_xf[0x101B]),fx(g_xf[0x101D]),fx(g_xf[0x101E]));{int in=0,mm[64]={0};float*pj=(float*)&g_xf[0x1020];for(uint32_t i=0;i<cnt&&i<20000;i++){Vtx*q=&vb[i];int mq=q->mi[0];mm[(mq/3)&63]++;float*Q=(float*)&g_xf[mq*4],E[3];for(int k=0;k<3;k++)E[k]=Q[k*4]*q->pos[0]+Q[k*4+1]*q->pos[1]+Q[k*4+2]*q->pos[2]+Q[k*4+3];
 float w=-E[2],X=(pj[0]*E[0]+pj[1]*E[2])/w,Y=(pj[2]*E[1]+pj[3]*E[2])/w;if(w>0&&fabsf(X)<1&&fabsf(Y)<1)in++;}fprintf(stderr," in=%d/%u mis:",in,cnt);for(int k=0;k<64;k++)if(mm[k])fprintf(stderr," %d:%d",k*3,mm[k]);}}fprintf(stderr,"\n");}}g_pt[4]+=rt_tb()-T4;}
/* ---------- EFB copy / present ---------- */
typedef struct{uint32_t addr,stamp,w,h;GLuint tex;}EC;static EC ec[256];static uint32_t ec_n,ec_stamp=0xEFB00000u;static GLuint ec_fbo;
GLuint efb_lookup(uint32_t addr){addr&=0x1FFFFFFF;for(uint32_t i=0;i<256;i++)if(ec[i].tex&&ec[i].addr==addr&&ld32(addr|0x80000000u)==ec[i].stamp)return ec[i].tex;return 0;}
static GLuint cv_prog,cv_tmp,cv_fbo,cv_vao;static int cv_w,cv_h;
static const char*CVS="#version 430\nout vec2 uv;void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);uv=p;gl_Position=vec4(p*2.0-1.0,0,1);}\n";
static const char*CFS="#version 430\nin vec2 uv;uniform sampler2D s;uniform int mode,intens,noalpha;out vec4 o;void main(){vec4 c=texture(s,uv);if(noalpha!=0)c.a=1.0;\n"
"float I=intens!=0?dot(c.rgb,vec3(0.257,0.504,0.098))+16.0/255.0:c.r;\n"
"if(mode==1)o=vec4(I);else if(mode==2)o=vec4(vec3(I),c.a);else if(mode==3)o=vec4(c.a);else if(mode==4)o=vec4(c.g);else if(mode==5)o=vec4(c.b);else if(mode==6)o=vec4(vec3(c.r),c.g);else if(mode==7)o=vec4(vec3(c.g),c.b);else o=c;}\n";
static GLuint mkprog(const char*vs,const char*fs){GLuint v=glCreateShader(0x8B31),f=glCreateShader(0x8B30),p=glCreateProgram();glShaderSource(v,1,&vs,0);glCompileShader(v);glShaderSource(f,1,&fs,0);glCompileShader(f);
 GLint ok;glGetShaderiv(f,0x8B81,&ok);if(!ok){char lg[1024];glGetShaderInfoLog(f,1024,0,lg);fprintf(stderr,"[cv] fs: %s\n",lg);}glAttachShader(p,v);glAttachShader(p,f);glLinkProgram(p);return p;}
uint32_t g_ndraw;uint64_t g_gxb;uint32_t g_texnew,g_texpx,g_ncopy;static void efb_to_tex(void){g_ncopy++;uint32_t s=g_bp[0x49],d=g_bp[0x4A],dst=(g_bp[0x4B]&0xFFFFFF)<<5;int x=s&0x3FF,y=(s>>10)&0x3FF,w=(d&0x3FF)+1,h=((d>>10)&0x3FF)+1;
 if(!ec_fbo)glGenFramebuffers(1,&ec_fbo);EC*e=0;for(uint32_t i=0;i<256;i++)if(ec[i].tex&&ec[i].addr==dst){e=&ec[i];break;}
 if(!e){e=&ec[ec_n++&255];if(!e->tex)glGenTextures(1,&e->tex);e->w=e->h=0;}
 if(e->w!=(uint32_t)w||e->h!=(uint32_t)h){glBindTexture(GL_TEXTURE_2D,e->tex);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w*scale,h*scale,0,GL_RGBA,GL_UNSIGNED_BYTE,0);e->w=w;e->h=h;}
 BFB(0x8CA8,efb_fbo);BFB(0x8CA9,ec_fbo);glFramebufferTexture2D(0x8CA9,0x8CE0,GL_TEXTURE_2D,e->tex,0);glDisable(GL_SCISSOR_TEST);
 {uint32_t v=g_bp[0x52];int tf=(int)(((v>>4)&7)|((v>>3)&1)<<3),pf=(int)(g_bp[0x43]&7),intens=(v>>15)&1,noalpha=(pf!=1)||tf==4;
  int mode=(tf==0||tf==1||tf==8)?1:(tf==2||tf==3)?2:tf==7?3:tf==9?4:tf==10?5:tf==11?6:tf==12?7:0;
  if(!mode&&!noalpha){glBlitFramebuffer(x*scale,(528-y-h)*scale,(x+w)*scale,(528-y)*scale,0,h*scale,w*scale,0,GL_COLOR_BUFFER_BIT,GL_LINEAR);}
  else{if(!cv_prog){cv_prog=mkprog(CVS,CFS);glGenFramebuffers(1,&cv_fbo);glGenTextures(1,&cv_tmp);glGenVertexArrays(1,&cv_vao);}
   if(cv_w!=w||cv_h!=h){glBindTexture(GL_TEXTURE_2D,cv_tmp);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w*scale,h*scale,0,GL_RGBA,GL_UNSIGNED_BYTE,0);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);cv_w=w;cv_h=h;}
   BFB(0x8CA9,cv_fbo);glFramebufferTexture2D(0x8CA9,0x8CE0,GL_TEXTURE_2D,cv_tmp,0);
   glBlitFramebuffer(x*scale,(528-y-h)*scale,(x+w)*scale,(528-y)*scale,0,h*scale,w*scale,0,GL_COLOR_BUFFER_BIT,GL_LINEAR);
   BFB(0x8D40,ec_fbo);glViewport(0,0,w*scale,h*scale);glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glColorMask(1,1,1,1);
   UPR(cv_prog);glActiveTexture(0x84C0);glBindTexture(GL_TEXTURE_2D,cv_tmp);glUniform1i(glGetUniformLocation(cv_prog,"s"),0);glUniform1i(glGetUniformLocation(cv_prog,"mode"),mode);
   glUniform1i(glGetUniformLocation(cv_prog,"intens"),intens);glUniform1i(glGetUniformLocation(cv_prog,"noalpha"),noalpha);BVA(cv_vao);glDrawArrays(GL_TRIANGLES,0,3);BVA(vao);UPR(prog);}}
 e->addr=dst;e->stamp=++ec_stamp;st32(dst|0x80000000u,e->stamp);}
static const char*PFS="#version 430\nin vec2 uv;uniform sampler2D s;uniform int mode;uniform vec2 isz,osz;uniform float sh;out vec4 o;\n"
"void main(){vec2 t=1.0/isz;vec3 c=texture(s,uv).rgb;\n"
" if(mode==1){vec3 a=texture(s,uv+vec2(0,-t.y)).rgb,b=texture(s,uv+vec2(-t.x,0)).rgb,d=texture(s,uv+vec2(t.x,0)).rgb,e=texture(s,uv+vec2(0,t.y)).rgb;\n"
"  vec3 mn=min(c,min(min(a,b),min(d,e))),mx=max(c,max(max(a,b),max(d,e)));vec3 amp=sqrt(clamp(min(mn,2.0-mx)/max(mx,1e-4),0.0,1.0));\n"
"  vec3 w=amp*(-1.0/mix(8.0,5.0,sh));c=clamp((c+w*(a+b+d+e))/(1.0+4.0*w),0.0,1.0);}\n"
" else if(mode==2){float ln=uv.y*isz.y/max(isz.y/480.0,1.0);float sl=0.62+0.38*pow(abs(cos(3.14159*ln)),1.6);int mx=int(gl_FragCoord.x)%3;\n"
"  vec3 mk=mx==0?vec3(1.0,0.8,0.8):mx==1?vec3(0.8,1.0,0.8):vec3(0.8,0.8,1.0);vec2 q=uv-0.5;float vg=1.0-dot(q,q)*0.45;c=c*sl*mk*1.35*vg;}\n"
" o=vec4(c,1.0);}\n";
static GLuint pf_prog,pf_tex,pf_fbo,pf_vao;static int pf_w,pf_h;
static void present_blit(int x,int y,int w,int h,int dx,int dy,int dw,int dh){extern int cfg_filter,cfg_sharp;
 if(!cfg_filter){glBlitFramebuffer(x*scale,(528-y-h)*scale,(x+w)*scale,(528-y)*scale,dx,dy,dx+dw,dy+dh,GL_COLOR_BUFFER_BIT,GL_LINEAR);return;}
 if(!pf_prog){pf_prog=mkprog(CVS,PFS);glGenFramebuffers(1,&pf_fbo);glGenTextures(1,&pf_tex);glGenVertexArrays(1,&pf_vao);}
 int W=w*scale,H=h*scale;if(W!=pf_w||H!=pf_h){glBindTexture(GL_TEXTURE_2D,pf_tex);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,W,H,0,GL_RGBA,GL_UNSIGNED_BYTE,0);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,0x812F);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,0x812F);pf_w=W;pf_h=H;}
 BFB(0x8CA9,pf_fbo);glFramebufferTexture2D(0x8CA9,0x8CE0,GL_TEXTURE_2D,pf_tex,0);
 glBlitFramebuffer(x*scale,(528-y-h)*scale,(x+w)*scale,(528-y)*scale,0,0,W,H,GL_COLOR_BUFFER_BIT,GL_NEAREST);
 BFB(0x8D40,0);glViewport(dx,dy,dw,dh);glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glDisable(GL_SCISSOR_TEST);glDisable(0x0BF2);glColorMask(1,1,1,1);
 UPR(pf_prog);glActiveTexture(0x84C0);glBindTexture(GL_TEXTURE_2D,pf_tex);glUniform1i(glGetUniformLocation(pf_prog,"s"),0);glUniform1i(glGetUniformLocation(pf_prog,"mode"),cfg_filter);
 glUniform2f(glGetUniformLocation(pf_prog,"isz"),(float)W,(float)H);glUniform2f(glGetUniformLocation(pf_prog,"osz"),(float)dw,(float)dh);glUniform1f(glGetUniformLocation(pf_prog,"sh"),cfg_sharp/100.f);
 BVA(pf_vao);glDrawArrays(GL_TRIANGLES,0,3);bound=0;}
static GLuint mn_prog,mn_tex;static int mn_w,mn_h;
static const char*MFS="#version 430\nin vec2 uv;uniform sampler2D s;out vec4 o;void main(){o=texture(s,vec2(uv.x,1.0-uv.y)).bgra;}\n";
static void menu_draw(void){int w,h,x,y;const uint32_t*b=menu_frame(winw,winh,&w,&h,&x,&y);if(!menu_open())return;
 if(!mn_prog){mn_prog=mkprog(CVS,MFS);glGenTextures(1,&mn_tex);glBindTexture(GL_TEXTURE_2D,mn_tex);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);}
 glActiveTexture(0x84C0);glBindTexture(GL_TEXTURE_2D,mn_tex);
 if(b){if(w!=mn_w||h!=mn_h){glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,b);mn_w=w;mn_h=h;}else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,b);}
 if(!mn_w)return;BFB(0x8D40,0);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glDisable(GL_SCISSOR_TEST);glDisable(0x0BF2);glColorMask(1,1,1,1);
 glEnable(GL_BLEND);glBlendEquation(0x8006);
 UPR(mn_prog);if(!pf_vao)glGenVertexArrays(1,&pf_vao);BVA(pf_vao);
 glViewport(x,winh-y-mn_h,mn_w,mn_h);glBlendFuncSeparate(GL_ONE,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);glDrawArrays(GL_TRIANGLES,0,3);glDisable(GL_BLEND);bound=0;}
void r_copy(uint32_t v){if(!hwnd)return;r_flush();if(dfbo!=efb_fbo){BFB(0x8CA8,ms_fbo);BFB(0x8CA9,efb_fbo);glDisable(GL_SCISSOR_TEST);glBlitFramebuffer(0,0,640*scale,528*scale,0,0,640*scale,528*scale,GL_COLOR_BUFFER_BIT,GL_NEAREST);}{static int fl=-1;if(fl<0)fl=getenv("TVC_FEAT")!=0;extern uint32_t g_frames;static uint32_t lf;if(fl&&g_frames%600==0&&g_frames!=lf){lf=g_frames;fprintf(stderr,"[feat] f=%u q=%u ?=%u tri=%u strip=%u fan=%u line=%u lstrip=%u pt=%u zloc_at=%u zfrz=%u logic=%u pf=%u dsta=%u\n",g_frames,g_feat[0],g_feat[1],g_feat[2],g_feat[3],g_feat[4],g_feat[5],g_feat[6],g_feat[7],g_feat[8],g_feat[9],g_feat[10],g_feat[11],g_feat[12]);memset(g_feat,0,sizeof g_feat);}}{extern uint32_t g_frames;static int on=-1;if(on<0){const char*e=getenv("TVC_STATF");on=e?atoi(e):0;}if(on&&g_frames==(uint32_t)on)fprintf(stderr,"[cp] v=%06X pe=%06X src=%06X sz=%06X dst=%08X fmt=%d\n",v,g_bp[0x43],g_bp[0x49],g_bp[0x4A],(g_bp[0x4B]&0xFFFFFF)<<5,(int)(((v>>4)&7)|((v>>3)&1)<<3));}
{static uint32_t sv[64];static int ns;static int fl=-1;if(fl<0)fl=getenv("TVC_FEAT")!=0;if(fl){uint32_t k=v&~0x800u;int f=0;for(int i=0;i<ns;i++)if(sv[i]==k)f=1;if(!f&&ns<64){sv[ns++]=k;fprintf(stderr,"[copy] v=%06X pf=%X yscale=%X\n",v,g_bp[0x43],g_bp[0x4E]);}}}
 if(!(v&0x4000))efb_to_tex();
 if(v&0x4000){BFB(0x8CA8,efb_fbo);BFB(0x8CA9,0);glDisable(GL_SCISSOR_TEST);
  uint32_t s=g_bp[0x49],d=g_bp[0x4A];int x=s&0x3FF,y=(s>>10)&0x3FF,w=(d&0x3FF)+1,h=((d>>10)&0x3FF)+1;
  glViewport(0,0,winw,winh);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
  {float ar=cfg_widescreen?16.f/9.f:4.f/3.f;int dw=winw,dh=(int)(winw/ar);if(dh>winh){dh=winh;dw=(int)(winh*ar);}int dx=(winw-dw)/2,dy=(winh-dh)/2;
  present_blit(x,y,w,h,dx,dy,dw,dh);}menu_draw();{static int fr;fr++;{const char*md=getenv("TVC_MEMDUMP");int hit=0;if(md){char tmp[16];const char*q=md;while(*q){int v=atoi(q);if(v==fr)hit=1;while(*q&&*q!=',')q++;if(*q)q++;}(void)tmp;}if(hit){char n[64];sprintf(n,"mem_%05d.bin",fr);FILE*f=fopen(n,"wb");if(f){fwrite(g_mem+0x80000000u,1,24<<20,f);fwrite(g_mem+0x90000000u,1,64<<20,f);fclose(f);}}}const char*e=getenv("TVC_SHOT");int f12=g_f12;g_f12=0;if(g_f11==1)g_f11=0;else if(g_f11==2)g_f11=1;{extern volatile int g_autolog;if(g_autolog>0){int k=g_autolog++;if(k%20==10&&k<=130){g_f11=1;f12=1;static FILE*lf;if(!lf)lf=fopen("f11.txt","a");if(lf){fprintf(lf,"=== FRAME k=%d\n",k);fflush(lf);}}}}if((e&&strstr(e,""))||f12){int want=e?atoi(e):1;if(want<1)want=1;if(f12||fr%want==0){int W=winw,H=winh;uint8_t*px=malloc(W*H*3);
   BFB(0x8CA8,0);glReadPixels(0,0,W,H,0x80E0/*BGR*/,GL_UNSIGNED_BYTE,px);char nm[96];{extern uint32_t g_frames;if(f12){SYSTEMTIME st;GetLocalTime(&st);CreateDirectoryA("capturas",0);snprintf(nm,96,"capturas\\tvc_%04d%02d%02d_%02d%02d%02d_%03d.bmp",st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute,st.wSecond,st.wMilliseconds);}else snprintf(nm,64,"shot_%05d_s%u.bmp",fr,(g_frames/40)%9);}FILE*f=fopen(nm,"wb");
   uint32_t rs=(W*3+3)&~3u,sz=54+rs*H;uint8_t hd[54]={'B','M'};memcpy(hd+2,&sz,4);hd[10]=54;hd[14]=40;memcpy(hd+18,&W,4);memcpy(hd+22,&H,4);hd[26]=1;hd[28]=24;
   fwrite(hd,1,54,f);uint8_t pad[4]={0};for(int y=0;y<H;y++){fwrite(px+y*W*3,1,W*3,f);fwrite(pad,1,rs-W*3,f);}fclose(f);free(px);}}}
  {uint64_t rt_tb(void);extern uint64_t g_swap_tb;{uint64_t tp0=rt_tb();{/* frame pacer: display not locked to 60 (144 Hz / VRR): present each frame right before the next emulated VI, so presents are evenly spaced */static int np=-1;if(np<0)np=getenv("TVC_NOPACER")!=0;{extern volatile int g_vi_ext;if(!(g_vi_ext&&np)){extern volatile uint64_t g_vi_tb;uint64_t per=g_vi_period,tgt=g_vi_tb+per-(vs_k?91125:30375),t=rt_tb();if(t<tgt&&tgt-t<per){pace_wait(tgt);}}}}{static int pf=-1;if(pf<0)pf=getenv("TVC_PROF")!=0;static uint64_t lt,lb;extern uint64_t g_gxb;extern uint32_t g_texnew,g_texpx,g_ncopy;uint64_t t=rt_tb();if(pf&&lt){static double sb,mb;static int nf;extern uint32_t g_ndraw;static uint32_t ld,sd;double b=(g_gxb-lb)/60750.0;sb+=b;if(b>mb)mb=b;sd+=g_ndraw-ld;ld=g_ndraw;if(++nf==300){{extern uint32_t g_nfl,g_nubo,g_nvtx;extern uint32_t g_ncopy;static uint32_t lcp;fprintf(stderr,"[prof] copies/frame %u idx/frame %u avg gxbusy %.1fms max %.1fms draws/frame %u flush/frame %u ubo/frame %u\n",(g_ncopy-lcp)/nf,g_nvtx/nf,sb/nf,mb,sd/nf,g_nfl/nf,g_nubo/nf);g_nfl=g_nubo=g_nvtx=0;lcp=g_ncopy;}sb=mb=0;nf=0;sd=0;}}if(pf){extern volatile uint64_t g_vi_tb;static uint32_t hh[6];static int k2;double L=(double)(int64_t)(t-g_vi_tb)/60750.0;hh[L<8?0:L<12?1:L<14?2:L<15.5?3:L<16.6?4:5]++;if(++k2==600){fprintf(stderr,"[lat] <8:%u <12:%u <14:%u <15.5:%u <16.6:%u more:%u\n",hh[0],hh[1],hh[2],hh[3],hh[4],hh[5]);memset(hh,0,sizeof hh);k2=0;}}if(pf&&lt){extern uint64_t g_irq_tb,g_ax_tb,g_di_tb,g_swap_tb;extern volatile uint32_t g_vi_cnt;static uint64_t li,la,ld2,ls;static uint32_t lv;uint32_t dv=g_vi_cnt-lv;lv=g_vi_cnt;double busy=((g_gxb-lb)-(g_swap_tb-ls))/60750.0;extern volatile uint32_t g_busy_s,g_all_s;static uint32_t lbs,las;uint32_t bs=g_busy_s-lbs,as=g_all_s-las;lbs=g_busy_s;las=g_all_s;extern uint64_t g_gly_tb,g_spc_tb,g_tex_tb;static uint64_t lg_,ls_,lt_;double gly=(g_gly_tb-lg_)/60750.0,spc=(g_spc_tb-ls_)/60750.0,txt=(g_tex_tb-lt_)/60750.0;lg_=g_gly_tb;ls_=g_spc_tb;lt_=g_tex_tb;if(dv>1)fprintf(stderr,"[miss] tex %.1f glyph %.1f spec %.1f cpubusy %u/%ums vis=%u gxreal %.1fms texnew %u (%ukpx) draws %u irq %.1f ax %.1f disc %.1f\n",txt,gly,spc,bs,as,dv,busy,g_texnew,g_texpx/1000,g_ndraw,(g_irq_tb-li)/60750.0,(g_ax_tb-la)/60750.0,(g_di_tb-ld2)/60750.0);li=g_irq_tb;la=g_ax_tb;ld2=g_di_tb;ls=g_swap_tb;g_ndraw=0;}lt=t;lb=g_gxb;g_texnew=g_texpx=g_ncopy=0;}g_swap_tb+=rt_tb()-tp0;}uint64_t t0=rt_tb();SwapBuffers(hdc);g_swap_tb+=rt_tb()-t0;{extern int cfg_bfi;if(0&&cfg_bfi&&vs_k==2&&!menu_open()){uint64_t tb=t0+g_vi_period/2;while(rt_tb()+60750<tb)Sleep(1);while(rt_tb()<tb)YieldProcessor();
 GLboolean sc=glIsEnabled(GL_SCISSOR_TEST);GLboolean cm[4];glGetBooleanv(GL_COLOR_WRITEMASK,cm);BFB(0x8D40,0);glDisable(GL_SCISSOR_TEST);glColorMask(1,1,1,1);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);SwapBuffers(hdc);
 glColorMask(cm[0],cm[1],cm[2],cm[3]);if(sc)glEnable(GL_SCISSOR_TEST);}}{static int pc=-1;if(pc<0)pc=getenv("TVC_PACE")!=0;if(pc){static uint64_t lt,h[8];static int n;uint64_t t=rt_tb();if(lt){double ms=(t-lt)/60750.0;int b=ms<12?0:ms<15?1:ms<16?2:ms<17.5?3:ms<20?4:ms<30?5:ms<40?6:7;h[b]++;}lt=t;if(++n%600==0){fprintf(stderr,"[pace] <12:%llu <15:%llu <16:%llu <17.5:%llu <20:%llu <30:%llu <40:%llu more:%llu\n",h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7]);memset(h,0,sizeof h);}}}
   static DWORD lt;static int fc;fc++;DWORD now=GetTickCount();if(now-lt>=1000){char tt[96];snprintf(tt,96,"TvC - %d fps",fc*1000/(int)(now-lt?now-lt:1));SetWindowTextA(hwnd,tt);if(getenv("TVC_FPS")){extern volatile uint32_t g_vi_cnt;static uint32_t lv;extern uint64_t g_si_max,g_si_tot;fprintf(stderr,"[fps] %d vi %u si %.2fms max %.2fms\n",fc,g_vi_cnt-lv,g_si_tot/60750.0,g_si_max/60750.0);g_si_max=0;g_si_tot=0;lv=g_vi_cnt;}fc=0;lt=now;}}
  MSG m;while(PeekMessageA(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageA(&m);}
  /* menu open: pause the game here (CPU waits on the GX fifo), keep redrawing the last frame + menu */
  while(menu_open()){BFB(0x8CA8,efb_fbo);BFB(0x8CA9,0);glDisable(GL_SCISSOR_TEST);glViewport(0,0,winw,winh);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
   {float ar=cfg_widescreen?16.f/9.f:4.f/3.f;int dw=winw,dh=(int)(winw/ar);if(dh>winh){dh=winh;dw=(int)(winh*ar);}present_blit(x,y,w,h,(winw-dw)/2,(winh-dh)/2,dw,dh);}
   menu_draw();SwapBuffers(hdc);while(PeekMessageA(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageA(&m);}Sleep(cfg_vsync?1:15);}}
 if(v&0x800){BFB(0x8D40,dfbo);glDisable(GL_SCISSOR_TEST);uint32_t ar=g_bp[0x4F],gb=g_bp[0x50];
  glClearColor(((ar)&255)/255.f,((gb>>8)&255)/255.f,(gb&255)/255.f,((ar>>8)&255)/255.f);glClearDepth((g_bp[0x51]&0xFFFFFF)/16777215.0);
  glColorMask(1,1,1,1);glDepthMask(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);}}

void apply_vsync_ext(int on){apply_vsync(on);}
volatile int g_autolog;
