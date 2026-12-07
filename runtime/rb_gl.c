/* OpenGL 4.3 back end. */
#include "rb.h"
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint64_t rt_tb(void);
/* ---------- loader ---------- */
typedef char GLchar;typedef ptrdiff_t GLsizeiptr,GLintptr;typedef struct __GLsync*GLsync;
#define GLF(r,n,a) typedef r(APIENTRY*PFN_##n)a;static PFN_##n n;
GLF(GLuint,glCreateShader,(GLenum))GLF(void,glShaderSource,(GLuint,GLsizei,const GLchar*const*,const GLint*))GLF(void,glCompileShader,(GLuint))
GLF(void,glGetShaderiv,(GLuint,GLenum,GLint*))GLF(void,glGetShaderInfoLog,(GLuint,GLsizei,GLsizei*,GLchar*))GLF(GLuint,glCreateProgram,(void))
GLF(void,glAttachShader,(GLuint,GLuint))GLF(void,glLinkProgram,(GLuint))GLF(void,glDeleteProgram,(GLuint))GLF(void,glDetachShader,(GLuint,GLuint))GLF(void,glDeleteShader,(GLuint))GLF(void,glUseProgram,(GLuint))
GLF(GLint,glGetUniformLocation,(GLuint,const GLchar*))GLF(void,glUniform4fv,(GLint,GLsizei,const GLfloat*))GLF(void,glGetProgramiv,(GLuint,GLenum,GLint*))GLF(void,glGetProgramInfoLog,(GLuint,GLsizei,GLsizei*,GLchar*))
GLF(void,glGenBuffers,(GLsizei,GLuint*))GLF(void,glBindBuffer,(GLenum,GLuint))GLF(void,glBufferData,(GLenum,GLsizeiptr,const void*,GLenum))
GLF(void,glGenVertexArrays,(GLsizei,GLuint*))GLF(void,glBindVertexArray,(GLuint))GLF(void,glVertexAttribPointer,(GLuint,GLint,GLenum,GLboolean,GLsizei,const void*))
GLF(void,glVertexAttribIPointer,(GLuint,GLint,GLenum,GLsizei,const void*))GLF(void,glEnableVertexAttribArray,(GLuint))
GLF(void,glGenSamplers,(GLsizei,GLuint*))GLF(void,glBindSampler,(GLuint,GLuint))GLF(void,glSamplerParameteri,(GLuint,GLenum,GLint))GLF(void,glSamplerParameterf,(GLuint,GLenum,GLfloat))
GLF(void,glGenFramebuffers,(GLsizei,GLuint*))GLF(void,glBindFramebuffer,(GLenum,GLuint))GLF(void,glFramebufferTexture2D,(GLenum,GLenum,GLenum,GLuint,GLint))
GLF(void,glBlitFramebuffer,(GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLbitfield,GLenum))GLF(void,glActiveTexture,(GLenum))
GLF(void,glBlendFuncSeparate,(GLenum,GLenum,GLenum,GLenum))GLF(void,glBlendEquation,(GLenum))GLF(void,glGenRenderbuffers,(GLsizei,GLuint*))GLF(void,glBindRenderbuffer,(GLenum,GLuint))
GLF(void,glRenderbufferStorageMultisample,(GLenum,GLsizei,GLenum,GLsizei,GLsizei))GLF(void,glFramebufferRenderbuffer,(GLenum,GLenum,GLenum,GLuint))GLF(GLenum,glCheckFramebufferStatus,(GLenum))
GLF(void,glBlendColor,(GLfloat,GLfloat,GLfloat,GLfloat))GLF(void,glBindBufferRange,(GLenum,GLuint,GLuint,GLintptr,GLsizeiptr))
GLF(void,glBufferStorage,(GLenum,GLsizeiptr,const void*,GLuint))GLF(GLsync,glFenceSync,(GLenum,GLuint))GLF(GLenum,glClientWaitSync,(GLsync,GLuint,uint64_t))GLF(void,glDeleteSync,(GLsync))
GLF(void*,glMapBufferRange,(GLenum,intptr_t,intptr_t,GLbitfield))GLF(void,glGenerateMipmap,(GLenum))
GLF(void,glProgramBinary,(GLuint,GLenum,const void*,GLsizei))GLF(void,glGetProgramBinary,(GLuint,GLsizei,GLsizei*,GLenum*,void*))GLF(void,glProgramParameteri,(GLuint,GLenum,GLint))
GLF(HGLRC,wglCreateContextAttribsARB,(HDC,HGLRC,const int*))GLF(BOOL,wglSwapIntervalEXT,(int))
static void*glp(const char*n){void*p=(void*)wglGetProcAddress(n);if(!p)fprintf(stderr,"[gl] missing %s\n",n);return p;}
#define L(n) n=(PFN_##n)glp(#n)

static HWND hwnd;static HDC hdc;static HGLRC rc2;static int scale,msaa;static char gpu_s[160];
static GLuint progs[2],dfbo,ms_fbo,efb_fbo,efb_col,efb_dep,vao,conv_p,pres_p,menu_p,post_vao,cv_fbo,menu_tex;static int efb_dirty,mn_w,mn_h;
static GLuint st_fb,st_pr;   /* bind cache */
static void bfb(GLuint f){if(st_fb!=f){glBindFramebuffer(0x8D40,f);st_fb=f;}}
static void upr(GLuint p){if(st_pr!=p){glUseProgram(p);st_pr=p;}}
static GLuint shader(GLenum t,const char*src){GLuint s=glCreateShader(t);glShaderSource(s,1,&src,0);glCompileShader(s);GLint ok;glGetShaderiv(s,0x8B81,&ok);
 if(!ok){char log[4096];glGetShaderInfoLog(s,4096,0,log);fprintf(stderr,"[gl] shader error:\n%s\n",log);}return s;}
static GLuint program(const char*vs,const char*fs){GLuint p=glCreateProgram(),v=shader(0x8B31,vs),f=shader(0x8B30,fs);glAttachShader(p,v);glAttachShader(p,f);glLinkProgram(p);
 GLint ok;glGetProgramiv(p,0x8B82,&ok);if(!ok){char lg[2048];glGetProgramInfoLog(p,2048,0,lg);fprintf(stderr,"[gl] link: %s\n",lg);}glDeleteShader(v);glDeleteShader(f);return p;}

/* ---------- streaming rings: persistent mapped buffers, 3 fenced segments ---------- */
typedef struct{GLuint b;GLenum t;uint8_t*m;uint32_t sz,ofs,seg;GLsync f[3];}RING;
static RING rg_v,rg_i,rg_x,rg_u;static GLint ub_al=256,sb_al=256;static uint32_t rg_sal=256;
static int rg_init(RING*r,GLenum t,uint32_t sz){r->t=t;r->sz=sz;glGenBuffers(1,&r->b);glBindBuffer(t,r->b);glBufferStorage(t,sz,0,0x0002|0x0040|0x0080);r->m=(uint8_t*)glMapBufferRange(t,0,sz,0x0002|0x0040|0x0080);return r->m!=0;}
static uint32_t rg_put(RING*r,const void*d,uint32_t n,uint32_t al){uint32_t o=(r->ofs+al-1)&~(al-1);uint32_t ss=(r->sz/3)&~(rg_sal-1);   /* segment starts must stay aligned (sz/3 is not: misaligned uniform/SSBO/index offsets) */
 if(o+n>ss*3)o=ss*3;else if(o/ss!=(o+n-1)/ss)o=((o+n-1)/ss)*ss;uint32_t ns=o/ss;if(ns>2)ns=3;
 if(ns!=r->seg){for(uint32_t k=r->seg;k!=ns&&k<3;k++){if(r->f[k])glDeleteSync(r->f[k]);r->f[k]=glFenceSync(0x9117,0);}
  if(ns>2){ns=0;o=0;}
  if(r->f[ns]){glClientWaitSync(r->f[ns],1,~0ull);glDeleteSync(r->f[ns]);r->f[ns]=0;}r->seg=ns;}
 memcpy(r->m+o,d,n);r->ofs=o+n;return o;}

static int gl_init(HWND h,int sc,int ms){hwnd=h;scale=sc;msaa=ms;hdc=GetDC(hwnd);
 PIXELFORMATDESCRIPTOR pfd={sizeof pfd,1,PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,PFD_TYPE_RGBA,32};pfd.cDepthBits=24;
 SetPixelFormat(hdc,ChoosePixelFormat(hdc,&pfd),&pfd);HGLRC tmp=wglCreateContext(hdc);if(!tmp)return 0;wglMakeCurrent(hdc,tmp);L(wglCreateContextAttribsARB);if(!wglCreateContextAttribsARB)return 0;
 int at[]={0x2091,4,0x2092,3,0x9126,1,0};HGLRC rcx=wglCreateContextAttribsARB(hdc,0,at);if(!rcx)return 0;wglMakeCurrent(hdc,rcx);wglDeleteContext(tmp);rc2=wglCreateContextAttribsARB(hdc,rcx,at);
 L(glCreateShader);L(glShaderSource);L(glCompileShader);L(glGetShaderiv);L(glGetShaderInfoLog);L(glCreateProgram);L(glAttachShader);L(glLinkProgram);L(glDeleteProgram);L(glDetachShader);L(glDeleteShader);L(glUseProgram);
 L(glGetUniformLocation);L(glUniform4fv);L(glGetProgramiv);L(glGetProgramInfoLog);L(glGenBuffers);L(glBindBuffer);L(glBufferData);L(glGenVertexArrays);L(glBindVertexArray);
 L(glVertexAttribPointer);L(glVertexAttribIPointer);L(glEnableVertexAttribArray);L(glGenSamplers);L(glBindSampler);L(glSamplerParameteri);L(glSamplerParameterf);L(glGenFramebuffers);L(glBindFramebuffer);L(glFramebufferTexture2D);L(glBlitFramebuffer);
 L(glActiveTexture);L(glBlendFuncSeparate);L(glBlendEquation);L(glBlendColor);L(glGenRenderbuffers);L(glBindRenderbuffer);L(glRenderbufferStorageMultisample);L(glFramebufferRenderbuffer);L(glCheckFramebufferStatus);
 L(glBindBufferRange);L(glBufferStorage);L(glFenceSync);L(glClientWaitSync);L(glDeleteSync);L(glMapBufferRange);L(glGenerateMipmap);L(glProgramBinary);L(glGetProgramBinary);L(glProgramParameteri);L(wglSwapIntervalEXT);
 if(!glBufferStorage||!glBindBufferRange)return 0;
 if(wglSwapIntervalEXT)wglSwapIntervalEXT(0);   /* never block: presents are paced to the emulated VI */
 snprintf(gpu_s,sizeof gpu_s,"%s / %s",(const char*)glGetString(GL_RENDERER),(const char*)glGetString(GL_VERSION));
 glGenTextures(1,&efb_col);glBindTexture(GL_TEXTURE_2D,efb_col);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,640*scale,528*scale,0,GL_RGBA,GL_UNSIGNED_BYTE,0);
 glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,0x812F);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,0x812F);
 glGenTextures(1,&efb_dep);glBindTexture(GL_TEXTURE_2D,efb_dep);glTexImage2D(GL_TEXTURE_2D,0,0x81A6,640*scale,528*scale,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,0);
 glGenFramebuffers(1,&efb_fbo);bfb(efb_fbo);glFramebufferTexture2D(0x8D40,0x8CE0,GL_TEXTURE_2D,efb_col,0);glFramebufferTexture2D(0x8D40,0x8D00,GL_TEXTURE_2D,efb_dep,0);dfbo=efb_fbo;
 if(msaa>1){GLuint rb[2];glGenRenderbuffers(2,rb);glBindRenderbuffer(0x8D41,rb[0]);glRenderbufferStorageMultisample(0x8D41,msaa,GL_RGBA8,640*scale,528*scale);
  glBindRenderbuffer(0x8D41,rb[1]);glRenderbufferStorageMultisample(0x8D41,msaa,0x81A6,640*scale,528*scale);glGenFramebuffers(1,&ms_fbo);bfb(ms_fbo);
  glFramebufferRenderbuffer(0x8D40,0x8CE0,0x8D41,rb[0]);glFramebufferRenderbuffer(0x8D40,0x8D00,0x8D41,rb[1]);if(glCheckFramebufferStatus(0x8D40)==0x8CD5)dfbo=ms_fbo;else fprintf(stderr,"[gl] msaa fbo incomplete\n");}
 for(int e=0;e<2;e++)progs[e]=program(gx_vs_src(0),gx_fs_src(0,e));
 conv_p=program(gx_post_src(0,0),gx_post_src(0,1));pres_p=program(gx_post_src(0,0),gx_post_src(0,2));menu_p=program(gx_post_src(0,0),gx_post_src(0,3));
 glGenVertexArrays(1,&vao);glBindVertexArray(vao);glGenVertexArrays(1,&post_vao);glGenFramebuffers(1,&cv_fbo);
 for(int i=0;i<11;i++)glEnableVertexAttribArray(i);
 glGetIntegerv(0x8A34/*UNIFORM_BUFFER_OFFSET_ALIGNMENT*/,&ub_al);if(ub_al<16)ub_al=16;glGetIntegerv(0x90DF/*SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT*/,&sb_al);if(sb_al<16)sb_al=16;
 while(rg_sal<(uint32_t)ub_al||rg_sal<(uint32_t)sb_al)rg_sal<<=1;
 if(!rg_init(&rg_v,0x8892,64u<<20)||!rg_init(&rg_i,0x8893,32u<<20)||!rg_init(&rg_x,0x90D2,16u<<20)||!rg_init(&rg_u,0x8A11,16u<<20))return 0;
 return 1;}
static const char*gl_gpu(void){return gpu_s;}

/* ---------- textures ---------- */
typedef struct{uint16_t w,h;uint8_t lv,fmt;}TI;static TI*ti;static uint32_t tin;
static TI*tinfo(uint32_t t){if(t>=tin){uint32_t n=t*2+1024;ti=realloc(ti,n*sizeof(TI));memset(ti+tin,0,(n-tin)*sizeof(TI));tin=n;}return &ti[t];}
static uint32_t gl_tex_alloc(uint32_t t,int w,int h,int lv,int fmt){if(!t)glGenTextures(1,&t);TI*i=tinfo(t);glBindTexture(GL_TEXTURE_2D,t);
 if(i->w!=w||i->h!=h||i->lv!=lv||i->fmt!=fmt){i->w=(uint16_t)w;i->h=(uint16_t)h;i->lv=(uint8_t)lv;i->fmt=(uint8_t)fmt;glTexParameteri(GL_TEXTURE_2D,0x813D,lv-1);
  {GLint sw[4]={0x1903,0x1903,0x1903,0x1903},id[4]={0x1903,0x1904,0x1905,0x1906};glTexParameteriv(GL_TEXTURE_2D,0x8E46,fmt==1?sw:id);}}return t;}
static void gl_tex_upload(uint32_t t,int lvl,int w,int h,const void*px,int bgra,int stride){glBindTexture(GL_TEXTURE_2D,t);TI*i=tinfo(t);
 if(i->fmt==1){glPixelStorei(GL_UNPACK_ALIGNMENT,1);glTexImage2D(GL_TEXTURE_2D,lvl,0x8229,w,h,0,0x1903,GL_UNSIGNED_BYTE,px);glPixelStorei(GL_UNPACK_ALIGNMENT,4);return;}
 if(stride&&stride!=w)glPixelStorei(GL_UNPACK_ROW_LENGTH,stride);glTexImage2D(GL_TEXTURE_2D,lvl,GL_RGBA8,w,h,0,bgra?0x80E1:GL_RGBA,GL_UNSIGNED_BYTE,px);if(stride&&stride!=w)glPixelStorei(GL_UNPACK_ROW_LENGTH,0);}
static void gl_tex_mips(uint32_t t){glBindTexture(GL_TEXTURE_2D,t);glGenerateMipmap(GL_TEXTURE_2D);}

/* ---------- samplers ---------- */
static GLuint sampler(const RSamp*s){uint64_t key;memcpy(&key,s,8);key^=(uint64_t)s->maxl<<56;static struct{uint64_t k;GLuint s;}sc[1024];uint32_t hh=(uint32_t)((key*0x9E3779B97F4A7C15ull)>>54);
 for(int t=0;t<1024;t++){uint32_t q=(hh+t)&1023;if(sc[q].s&&sc[q].k==key)return sc[q].s;if(!sc[q].s){GLuint smp;glGenSamplers(1,&smp);static const GLint wr[3]={0x812F,GL_REPEAT,0x8370};
   glSamplerParameteri(smp,GL_TEXTURE_WRAP_S,wr[s->ws]);glSamplerParameteri(smp,GL_TEXTURE_WRAP_T,wr[s->wt]);glSamplerParameteri(smp,GL_TEXTURE_MAG_FILTER,s->mag?GL_LINEAR:GL_NEAREST);
   GLint mn=!s->mip?(s->min?GL_LINEAR:GL_NEAREST):s->mip==1?(s->min?0x2701:0x2700):(s->min?0x2703:0x2702);glSamplerParameteri(smp,GL_TEXTURE_MIN_FILTER,mn);
   if(s->aniso>1)glSamplerParameterf(smp,0x84FE,(float)s->aniso);if(s->mip){glSamplerParameterf(smp,0x813A,s->minl/16.f);glSamplerParameterf(smp,0x813B,s->maxl/16.f);glSamplerParameterf(smp,0x8501,s->bias/32.f);}
   sc[q].k=key;sc[q].s=smp;return smp;}}return 0;}

/* ---------- specialized programs: worker thread with a shared context, binary cache shadercache\tev.bin ---------- */
typedef struct{uint64_t h;GLuint p;volatile LONG st;}SPV;static SPV spv[8192];
typedef struct{SPV*e;char*src;uint8_t*bin;uint32_t fmt,len;int early;}SPJ;static SPJ spq[16384];static volatile LONG spq_h,spq_t;
static CRITICAL_SECTION spq_cs;static CONDITION_VARIABLE spq_cv;static char sp_path[MAX_PATH];static uint64_t sp_key;static GLuint sp_vs;static int sp_on;
static SPV*sp_slot(uint64_t h){uint32_t q=(uint32_t)(h>>51);for(int t=0;t<8192;t++){SPV*c=&spv[(q+t)&8191];if(c->h==h||!c->h)return c;}return 0;}
static void sp_push(SPJ j){EnterCriticalSection(&spq_cs);if(spq_h-spq_t<16384){spq[spq_h&16383]=j;spq_h++;WakeConditionVariable(&spq_cv);}else{free(j.src);j.e->st=3;}LeaveCriticalSection(&spq_cs);}
static uint32_t sp_ck(const uint8_t*p,uint32_t n){uint32_t h=2166136261u;for(uint32_t i=0;i<n;i++){h^=p[i];h*=16777619u;}return h;}
/* warm-up draw with the real vertex layout and target format, so the driver finishes the program here and not at first use */
static void sp_warm(GLuint pr){static GLuint wv,wb,wf,wu,wx;if(!wf){GLuint rb[2];glGenRenderbuffers(2,rb);int ms=msaa>1?msaa:0;
  glBindRenderbuffer(0x8D41,rb[0]);glRenderbufferStorageMultisample(0x8D41,ms,GL_RGBA8,16,16);glBindRenderbuffer(0x8D41,rb[1]);glRenderbufferStorageMultisample(0x8D41,ms,0x81A6,16,16);
  glGenFramebuffers(1,&wf);glBindFramebuffer(0x8D40,wf);glFramebufferRenderbuffer(0x8D40,0x8CE0,0x8D41,rb[0]);glFramebufferRenderbuffer(0x8D40,0x8D00,0x8D41,rb[1]);
  glGenVertexArrays(1,&wv);glBindVertexArray(wv);glGenBuffers(1,&wb);glBindBuffer(0x8892,wb);static Vtx z[3];glBufferData(0x8892,sizeof z,z,0x88E4);
  for(int i=0;i<11;i++)glEnableVertexAttribArray(i);
  glVertexAttribPointer(0,3,GL_FLOAT,0,sizeof(Vtx),(void*)0);glVertexAttribPointer(1,3,GL_FLOAT,0,sizeof(Vtx),(void*)12);
  glVertexAttribPointer(2,4,GL_UNSIGNED_BYTE,1,sizeof(Vtx),(void*)24);glVertexAttribPointer(3,4,GL_UNSIGNED_BYTE,1,sizeof(Vtx),(void*)28);
  for(int i=0;i<4;i++)glVertexAttribPointer(4+i,4,GL_FLOAT,0,sizeof(Vtx),(void*)(intptr_t)(32+16*i));
  for(int i=0;i<3;i++)glVertexAttribIPointer(8+i,4,GL_UNSIGNED_BYTE,sizeof(Vtx),(void*)(intptr_t)(96+4*i));
  static UB u0;static float x0[0x700];glGenBuffers(1,&wu);glBindBuffer(0x8A11,wu);glBufferData(0x8A11,sizeof u0,&u0,0x88E4);glGenBuffers(1,&wx);glBindBuffer(0x90D2,wx);glBufferData(0x90D2,sizeof x0,x0,0x88E4);
  glEnable(GL_DEPTH_TEST);glEnable(GL_BLEND);glViewport(0,0,16,16);}
 glBindBufferRange(0x8A11,1,wu,0,sizeof(UB));glBindBufferRange(0x90D2,0,wx,0,0x700*4);glUseProgram(pr);glDrawArrays(GL_TRIANGLES,0,3);glUseProgram(0);}
static void sp_ready(SPV*e,GLuint pr){if(!getenv("TVC_NOWARM"))sp_warm(pr);glFinish();e->p=pr;InterlockedExchange(&e->st,2);}
static DWORD WINAPI sp_worker(void*a){(void)a;wglMakeCurrent(hdc,rc2);FILE*out=0;int nr=0;
 for(;;){EnterCriticalSection(&spq_cs);while(spq_t==spq_h)SleepConditionVariableCS(&spq_cv,&spq_cs,INFINITE);SPJ j=spq[spq_t&16383];spq_t++;LeaveCriticalSection(&spq_cs);
  GLuint pr=glCreateProgram();GLint ok=0;
  if(j.bin){glProgramBinary(pr,j.fmt,j.bin,j.len);glGetProgramiv(pr,0x8B82,&ok);if(ok)sp_ready(j.e,pr);else{glDeleteProgram(pr);InterlockedExchange(&j.e->st,5);}continue;}
  uint64_t t0=rt_tb();GLuint f=shader(0x8B30,j.src);glProgramParameteri(pr,0x8257,1);glAttachShader(pr,sp_vs);glAttachShader(pr,f);glLinkProgram(pr);
  glGetProgramiv(pr,0x8B82,&ok);glDetachShader(pr,f);glDeleteShader(f);free(j.src);{extern uint64_t g_spc_tb;g_spc_tb+=rt_tb()-t0;}
  if(!ok){static int w;if(w++<2){char lg[2048];glGetProgramInfoLog(pr,sizeof lg,0,lg);fprintf(stderr,"[spec] link failed: %s\n",lg);}glDeleteProgram(pr);InterlockedExchange(&j.e->st,3);continue;}
  sp_ready(j.e,pr);if(++nr%25==0)fprintf(stderr,"[spec] %d compiled\n",nr);
  GLint bl=0;glGetProgramiv(pr,0x8741,&bl);if(bl>0){uint8_t*b=malloc(bl);GLsizei ln=0;GLenum fm=0;glGetProgramBinary(pr,bl,&ln,&fm,b);
   if(!out){out=fopen(sp_path,"ab");if(out)fseek(out,0,SEEK_END);if(out&&ftell(out)==0)fwrite(&sp_key,8,1,out);}
   if(out){uint8_t*r=malloc(24+ln);uint32_t hd[4]={0x52435654u,fm,(uint32_t)ln,sp_ck(b,ln)};memcpy(r,hd,16);memcpy(r+16,&j.e->h,8);memcpy(r+24,b,ln);fwrite(r,1,24+ln,out);fflush(out);free(r);}free(b);}}}
static void gl_spec_start(uint64_t key){if(!rc2||!glProgramBinary)return;sp_on=1;sp_vs=shader(0x8B31,gx_vs_src(0));
 {uint64_t h=key;const char*ss[3]={(const char*)glGetString(0x1F00),(const char*)glGetString(0x1F01),(const char*)glGetString(0x1F02)};
  for(int i=0;i<3;i++)for(const char*p=ss[i];p&&*p;p++){h^=(uint8_t)*p;h*=1099511628211ull;}sp_key=h;}
 GetModuleFileNameA(0,sp_path,MAX_PATH);{char*s=strrchr(sp_path,'\\');if(s)s[1]=0;}strcat(sp_path,"shadercache");CreateDirectoryA(sp_path,0);strcat(sp_path,"\\tev.bin");
 InitializeCriticalSection(&spq_cs);InitializeConditionVariable(&spq_cv);
 int nl=0;FILE*f=fopen(sp_path,"rb");if(f){fseek(f,0,SEEK_END);long sz=ftell(f);fseek(f,0,SEEK_SET);uint8_t*d=malloc(sz>0?sz:1);long rd=(long)fread(d,1,sz,f);fclose(f);
  if(rd>=8&&*(uint64_t*)d==sp_key){long o=8;while(o+24<=rd){uint32_t*hd=(uint32_t*)(d+o);uint32_t fm=hd[1],ln=hd[2];if(hd[0]!=0x52435654u||o+24+(long)ln>rd||sp_ck(d+o+24,ln)!=hd[3])break;uint64_t h=*(uint64_t*)(d+o+16);
    SPV*e=sp_slot(h);if(e&&!e->h){e->h=h;e->st=1;SPJ j={e,0,d+o+24,fm,ln,0};sp_push(j);nl++;}o+=24+ln;}
   if(o<rd){FILE*w=fopen(sp_path,"wb");if(w){fwrite(d,1,o,w);fclose(w);}fprintf(stderr,"[spec] cache: dropped %ld damaged bytes\n",rd-o);}}
  else{free(d);DeleteFileA(sp_path);}}
 CloseHandle(CreateThread(0,0,sp_worker,0,0,0));fprintf(stderr,"[spec] tev shaders on, %d cached\n",nl);}
/* a cached binary may still be loading (st 1) or was rejected (st 0): then build from source */
static void gl_spec_build(uint64_t h,const char*src,int early,int boot){(void)boot;if(!sp_on)return;SPV*e=sp_slot(h);if(!e)return;
 if(e->h==h&&(e->st==1||e->st==2||e->st==3))return;e->h=h;e->st=1;SPJ j={e,_strdup(src),0,0,0,early};sp_push(j);}
static int gl_spec_state(uint64_t h){SPV*e=sp_slot(h);if(!e||e->h!=h)return 0;LONG s=e->st;return s==1?0:(int)s;}  /* 5 = cached binary rejected: build from source */
static GLuint spec_prog(uint64_t h){SPV*e=sp_slot(h);return(e&&e->h==h&&e->st==2)?e->p:0;}

/* ---------- draw ---------- */
static const GLenum BFG[11]={GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA,0x8003};
static void apply_state(const RDraw*d){const RState*s=&d->s;static const GLenum fn[8]={GL_NEVER,GL_LESS,GL_EQUAL,GL_LEQUAL,GL_GREATER,GL_NOTEQUAL,GL_GEQUAL,GL_ALWAYS};
 if(s->zen){glEnable(GL_DEPTH_TEST);glDepthFunc(fn[s->zfunc]);}else glDisable(GL_DEPTH_TEST);glDepthMask(s->zwrite);
 glColorMask(s->cmask&1,s->cmask&1,s->cmask&1,(s->cmask>>1)&1);
 if(s->ben){glEnable(GL_BLEND);if(s->bas==BF_CA)glBlendColor(0,0,0,s->bconst);glBlendFuncSeparate(BFG[s->bs],BFG[s->bd],BFG[s->bas],BFG[s->bad]);glBlendEquation(s->beq?0x800B:0x8006);}else glDisable(GL_BLEND);
 if(s->logic){glEnable(0x0BF2);glLogicOp(0x1500+s->lop);}else glDisable(0x0BF2);
 if(!s->cull)glDisable(GL_CULL_FACE);else{glEnable(GL_CULL_FACE);glCullFace(s->cull==1?GL_FRONT:GL_BACK);}
 glViewport((GLint)(d->vp[0]*scale),(GLint)((528-d->vp[1]-d->vp[3])*scale),(GLsizei)(d->vp[2]*scale),(GLsizei)(d->vp[3]*scale));
 glEnable(GL_SCISSOR_TEST);glScissor(d->sc[0]*scale,(528-d->sc[3])*scale,(d->sc[2]-d->sc[0])*scale,(d->sc[3]-d->sc[1])*scale);}
static void gl_draw(const RDraw*d){GLuint pr=d->spec?spec_prog(d->spec):0;if(!pr)pr=progs[d->s.early];
 bfb(dfbo);upr(pr);glBindVertexArray(vao);apply_state(d);efb_dirty=1;
 if(d->xf_dirty||!rg_x.ofs){static uint32_t xo;xo=rg_put(&rg_x,d->xf,0x700*4,(uint32_t)sb_al);glBindBufferRange(0x90D2,0,rg_x.b,xo,0x700*4);}
 {static UB last;static uint32_t uo;static int have;if(!have||memcmp(&last,d->u,sizeof(UB))){have=1;memcpy(&last,d->u,sizeof(UB));uo=rg_put(&rg_u,d->u,sizeof(UB),(uint32_t)ub_al);glBindBufferRange(0x8A11,1,rg_u.b,uo,sizeof(UB));}}
 for(int n=0;n<8;n++)if(d->tmask&(1u<<n)){glActiveTexture(0x84C0+n);glBindTexture(GL_TEXTURE_2D,d->tex[n]);glBindSampler(n,sampler(&d->smp[n]));}
 glBindBuffer(0x8892,rg_v.b);uintptr_t vb0=rg_put(&rg_v,d->vb,d->nv*(uint32_t)sizeof(Vtx),64);
 glVertexAttribPointer(0,3,GL_FLOAT,0,sizeof(Vtx),(void*)(vb0+0));glVertexAttribPointer(1,3,GL_FLOAT,0,sizeof(Vtx),(void*)(vb0+12));
 glVertexAttribPointer(2,4,GL_UNSIGNED_BYTE,1,sizeof(Vtx),(void*)(vb0+24));glVertexAttribPointer(3,4,GL_UNSIGNED_BYTE,1,sizeof(Vtx),(void*)(vb0+28));
 for(int i=0;i<4;i++)glVertexAttribPointer(4+i,4,GL_FLOAT,0,sizeof(Vtx),(void*)(vb0+32+16*i));
 for(int i=0;i<3;i++)glVertexAttribIPointer(8+i,4,GL_UNSIGNED_BYTE,sizeof(Vtx),(void*)(vb0+96+4*i));
 glBindBuffer(0x8893,rg_i.b);uintptr_t ib0=rg_put(&rg_i,d->ib,d->ni*4,64);
 glDrawElements(GL_TRIANGLES,d->ni,GL_UNSIGNED_INT,(void*)ib0);{static int n;GLenum e=glGetError();if(e&&n<5){n++;fprintf(stderr,"[gl] draw err %X\n",e);}}}
static void gl_clear(uint32_t rgb,uint32_t a,float z){bfb(dfbo);glDisable(GL_SCISSOR_TEST);
 glClearColor((rgb&255)/255.f,((rgb>>8)&255)/255.f,((rgb>>16)&255)/255.f,a/255.f);glClearDepth(z);glColorMask(1,1,1,1);glDepthMask(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);efb_dirty=1;}
static void resolve(void){if(dfbo!=efb_fbo&&efb_dirty){glBindFramebuffer(0x8CA8,ms_fbo);glBindFramebuffer(0x8CA9,efb_fbo);st_fb=~0u;glDisable(GL_SCISSOR_TEST);
  glBlitFramebuffer(0,0,640*scale,528*scale,0,0,640*scale,528*scale,GL_COLOR_BUFFER_BIT,GL_NEAREST);}efb_dirty=0;}
static void post_state(void){glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glDisable(GL_SCISSOR_TEST);glDisable(0x0BF2);glColorMask(1,1,1,1);glBindVertexArray(post_vao);}
static void post_draw(GLuint p,GLuint tex,const float*rect,const float*prm){upr(p);glActiveTexture(0x84C0);glBindTexture(GL_TEXTURE_2D,tex);glBindSampler(0,0);
 glUniform4fv(glGetUniformLocation(p,"rect"),1,rect);glUniform4fv(glGetUniformLocation(p,"prm"),1,prm);glDrawArrays(GL_TRIANGLES,0,3);}
/* EFB rows are bottom-up in GL: the copy flips so texture row 0 is the top of the region */
static uint32_t gl_efb_copy(uint32_t t,int x,int y,int w,int h,int mode,int intens,int noalpha){resolve();
 {int W=w*scale,H=h*scale;TI o={0};if(t)o=*tinfo(t);t=gl_tex_alloc(t,W,H,1,0);if(o.w!=W||o.h!=H||o.fmt!=0||o.lv!=1)glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,W,H,0,GL_RGBA,GL_UNSIGNED_BYTE,0);}
 glBindFramebuffer(0x8D40,cv_fbo);st_fb=cv_fbo;glFramebufferTexture2D(0x8D40,0x8CE0,GL_TEXTURE_2D,t,0);glViewport(0,0,w*scale,h*scale);post_state();
 float rect[4]={x/640.f,(528-y)/528.f,w/640.f,-h/528.f},prm[4]={(float)mode,(float)intens,(float)noalpha,0};post_draw(conv_p,efb_col,rect,prm);glBindVertexArray(vao);return t;}
static void gl_present(int x,int y,int w,int h,int winw,int winh,int dx,int dy,int dw,int dh,int filter,float sharp,const uint32_t*menu,int mw,int mh,int mx,int my,int menu_on){resolve();
 bfb(0);glDisable(GL_SCISSOR_TEST);glViewport(0,0,winw,winh);glClearColor(0,0,0,1);glColorMask(1,1,1,1);glClear(GL_COLOR_BUFFER_BIT);
 glViewport(dx,winh-dy-dh,dw,dh);post_state();float rect[4]={x/640.f,(528-y-h)/528.f,w/640.f,h/528.f},prm[4]={(float)filter,sharp,0,0};post_draw(pres_p,efb_col,rect,prm);
 if(menu&&mw&&mh){if(!menu_tex){glGenTextures(1,&menu_tex);glBindTexture(GL_TEXTURE_2D,menu_tex);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,0x813D,0);}
  glBindTexture(GL_TEXTURE_2D,menu_tex);if(mw!=mn_w||mh!=mn_h){glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,mw,mh,0,0x80E1,GL_UNSIGNED_BYTE,menu);mn_w=mw;mn_h=mh;}else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,mw,mh,0x80E1,GL_UNSIGNED_BYTE,menu);}
 if(menu_on&&mn_w){glEnable(GL_BLEND);glBlendEquation(0x8006);glBlendFuncSeparate(GL_ONE,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);glViewport(mx,winh-my-mn_h,mn_w,mn_h);
  float rect[4]={0,1,1,-1},prm[4]={0};post_draw(menu_p,menu_tex,rect,prm);glDisable(GL_BLEND);}
 glBindVertexArray(vao);{static int n;GLenum e=glGetError();if(e&&n<5){n++;fprintf(stderr,"[gl] present err %X\n",e);}}}
static void gl_swap(void){SwapBuffers(hdc);}
static void gl_kick(void){glFlush();}
static int gl_readback(int W,int H,uint8_t*bgr){bfb(0);glBindFramebuffer(0x8CA8,0);glPixelStorei(GL_PACK_ALIGNMENT,1);glReadPixels(0,0,W,H,0x80E0,GL_UNSIGNED_BYTE,bgr);glPixelStorei(GL_PACK_ALIGNMENT,4);return 1;}
const RB rb_gl={"OpenGL",gl_init,gl_gpu,gl_tex_alloc,gl_tex_upload,gl_tex_mips,gl_draw,gl_clear,gl_efb_copy,gl_present,gl_swap,gl_readback,gl_spec_start,gl_spec_build,gl_spec_state,gl_kick};
