/* Render back end interface. render.c (front end) turns the GX state into API-neutral draws; rb_gl.c / rb_vk.c draw them. */
#pragma once
#include <stdint.h>
#include <windows.h>

/* decoded vertex (108 bytes), same layout in every back end */
typedef struct{float pos[3],nrm[3];uint8_t c0[4],c1[4];float t[8][2];uint8_t mi[12];}Vtx;

/* per-draw constants, std140: every member is 16-byte aligned (shader block "UB", binding 1) */
typedef struct{
 float proj[2][4];int ch[2][4];float amb[2][4],mat[2][4];int tg[8][4];int cfg[4];float zp[4];float olp[4];
 int tev[16][4];int creg[4][4],kreg[4][4],swp[4][4];int misc[4];
 int ind[4][4];int iss[2][4];int imr[6][4];int tdim[8][4];int fogi[4];float fogf[4];int xtra[4]; /* xtra: iref,bic,toff */
}UB;

/* blend factors */
enum{BF_ZERO,BF_ONE,BF_SC,BF_ISC,BF_DC,BF_IDC,BF_SA,BF_ISA,BF_DA,BF_IDA,BF_CA};
typedef struct{
 uint8_t zen,zfunc,zwrite;   /* zfunc: GX compare 0 never..7 always */
 uint8_t cmask;              /* bit0 rgb, bit1 alpha */
 uint8_t ben,bs,bd,bas,bad,beq; /* beq 0 add, 1 reverse subtract */
 uint8_t logic,lop;          /* logic op enable + GX op (GL only) */
 uint8_t cull;               /* 0 none 1 front 2 back */
 uint8_t early;              /* early depth test variant */
 uint8_t pad[2];
 float bconst;               /* constant alpha */
}RState;

/* sampler: wrap 0 clamp 1 repeat 2 mirror; mip 0 none 1 nearest 2 linear */
typedef struct{uint8_t ws,wt,mag,min,mip,aniso;int8_t bias;uint8_t minl,maxl;}RSamp; /* lod in 1/16, bias in 1/32 */

typedef struct{
 const Vtx*vb;uint32_t nv;const uint32_t*ib;uint32_t ni;
 const UB*u;const float*xf;int xf_dirty;     /* xf: 0x700 floats (matrices + lights) */
 uint32_t tex[8];RSamp smp[8];uint32_t tmask;
 RState s;
 float vp[4];int sc[4];                        /* viewport x,y,w,h and scissor x0,y0,x1,y1 in EFB pixels, top-left origin */
 uint64_t spec;                                /* specialized program (0 = uber) */
}RDraw;

typedef struct{
 const char*name;
 int (*init)(HWND hwnd,int scale,int msaa);   /* 0 = failed */
 const char*(*gpu)(void);
 uint32_t (*tex_alloc)(uint32_t t,int w,int h,int levels,int fmt); /* fmt 0 RGBA8, 1 R8 read as rrrr */
 void (*tex_upload)(uint32_t t,int lvl,int w,int h,const void*px,int bgra,int stride);
 void (*tex_mips)(uint32_t t);
 void (*draw)(const RDraw*d);
 void (*clear)(uint32_t rgba,uint32_t a,float z); /* EFB color (r,g,b in rgba low 24, alpha a) + depth */
 /* EFB region -> texture t (w*scale x h*scale), mode = format conversion (0 copy), returns t (allocated when 0) */
 uint32_t (*efb_copy)(uint32_t t,int x,int y,int w,int h,int mode,int intens,int noalpha);
 /* XFB region -> window rect; filter 0 none 1 CAS 2 CRT; then menu overlay (BGRA, may be 0 = keep last) */
 void (*present)(int x,int y,int w,int h,int winw,int winh,int dx,int dy,int dw,int dh,int filter,float sharp,
                 const uint32_t*menu,int mw,int mh,int mx,int my,int menu_on);
 void (*swap)(void);
 int  (*readback)(int W,int H,uint8_t*bgr);   /* last presented frame, bottom-up rows (BMP) */
 /* specialized fragment programs: build (async), query */
 void (*spec_start)(uint64_t key);
 void (*spec_build)(uint64_t h,const char*fs_src,int early,int boot);
 int  (*spec_state)(uint64_t h);              /* 0 none/building, 2 ready, 3 failed */
 void (*kick)(void);                          /* optional: send the finished frame to the GPU before the pacing wait (swap then only presents) */
}RB;

extern const RB*rb;
extern const RB rb_gl,rb_vk,rb_dx;
extern int rb_scale;

/* shared shader sources (render.c) */
/* api: 0 OpenGL, 1 Vulkan, 2 Direct3D (GLSL -> SPIR-V -> HLSL) */
const char*gx_vs_src(int api);
const char*gx_fs_src(int api,int early);        /* uber */
const char*gx_post_src(int api,int which); /* 0 fullscreen VS, 1 EFB copy convert FS, 2 present filter FS, 3 menu FS */
int gx_spirv(const char*src,int frag,uint32_t**out,size_t*nwords);   /* glslang, any thread */
