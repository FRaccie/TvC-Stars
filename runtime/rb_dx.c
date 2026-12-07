/* Direct3D 11 back end. Shaders: shared GLSL -> SPIR-V (glslang) -> HLSL (SPIRV-Cross) -> DXBC (d3dcompiler_47, loaded at run time),
   compiled by worker threads and cached in shadercache\dx_cache.bin. Dynamic rings with NO_OVERWRITE (constant buffers via D3D 11.1
   offsets), state object caches, flip-model swap chain with tearing (presents are paced to the emulated VI by render.c). */
#include "rb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(TVC_VK)||!defined(TVC_DX)
static int dx_init0(HWND h,int s,int m){(void)h;(void)s;(void)m;return 0;}
const RB rb_dx={"Direct3D 11",dx_init0};
#else
#define COBJMACROS
#include <initguid.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <spirv_cross_c.h>
uint64_t rt_tb(void);

static ID3D11Device*dv;static ID3D11Device1*dv1;static ID3D11DeviceContext*cx;static ID3D11DeviceContext1*cx1;static IDXGISwapChain1*sw;static HWND hwnd;
static char gpu_s[300];static int scale,EW,EH,msn=1,tearing,cbo;static pD3DCompile pCompile;

/* ---------- shader compile + cache ---------- */
static CRITICAL_SECTION ccs;static char cache_path[MAX_PATH];
typedef struct{uint64_t k;void*d;uint32_t n;}CE;static CE ce[16384];static FILE*cache_out;
#define CACHE_VER 0x44584331u
static uint64_t fnv(const char*s,uint64_t h){for(;*s;s++){h^=(uint8_t)*s;h*=1099511628211ull;}return h;}
static CE*ce_slot(uint64_t k){uint32_t h=(uint32_t)(k>>50);for(int t=0;t<16384;t++){CE*e=&ce[(h+t)&16383];if(e->k==k||!e->k)return e;}return 0;}
static void cache_load(void){GetModuleFileNameA(0,cache_path,MAX_PATH);{char*s=strrchr(cache_path,'\\');if(s)s[1]=0;}strcat(cache_path,"shadercache");CreateDirectoryA(cache_path,0);strcat(cache_path,"\\dx_cache.bin");
 FILE*f=fopen(cache_path,"rb");if(!f)return;fseek(f,0,SEEK_END);long sz=ftell(f);fseek(f,0,SEEK_SET);uint8_t*d=malloc(sz>0?sz:1);long rd=(long)fread(d,1,sz,f);fclose(f);long o=4;
 if(rd>=4&&*(uint32_t*)d==CACHE_VER){while(o+12<=rd){uint32_t n=*(uint32_t*)(d+o);uint64_t k=*(uint64_t*)(d+o+4);if(o+12+(long)n>rd)break;CE*e=ce_slot(k);if(e&&!e->k){e->k=k;e->d=malloc(n);memcpy(e->d,d+o+12,n);e->n=n;}o+=12+n;}
  if(o<rd){FILE*w=fopen(cache_path,"wb");if(w){fwrite(d,1,o,w);fclose(w);}}}else DeleteFileA(cache_path);free(d);}
static void cache_put(uint64_t k,const void*d,uint32_t n){EnterCriticalSection(&ccs);CE*e=ce_slot(k);if(e&&!e->k){e->k=k;e->d=malloc(n);memcpy(e->d,d,n);e->n=n;
  if(!cache_out){cache_out=fopen(cache_path,"ab");if(cache_out){fseek(cache_out,0,SEEK_END);if(ftell(cache_out)==0){uint32_t v=CACHE_VER;fwrite(&v,4,1,cache_out);}}}
  if(cache_out){fwrite(&n,4,1,cache_out);fwrite(&k,8,1,cache_out);fwrite(d,1,n,cache_out);fflush(cache_out);}}LeaveCriticalSection(&ccs);}
/* GLSL -> DXBC; returns malloc'd bytecode */
static void*compile(const char*glsl,int frag,uint32_t*len){uint64_t k=fnv(glsl,frag?0x9E3779B97F4A7C15ull:0xCBF29CE484222325ull);if(!k)k=1;
 EnterCriticalSection(&ccs);CE*e=ce_slot(k);if(e&&e->k==k){void*r=malloc(e->n);memcpy(r,e->d,e->n);*len=e->n;LeaveCriticalSection(&ccs);return r;}LeaveCriticalSection(&ccs);
 uint32_t*w;size_t nw;if(!gx_spirv(glsl,frag,&w,&nw))return 0;
 spvc_context sc;spvc_parsed_ir ir;spvc_compiler cp;spvc_compiler_options op;const char*hlsl=0;void*out=0;spvc_context_create(&sc);
 if(spvc_context_parse_spirv(sc,w,nw,&ir)==SPVC_SUCCESS&&spvc_context_create_compiler(sc,SPVC_BACKEND_HLSL,ir,SPVC_CAPTURE_MODE_TAKE_OWNERSHIP,&cp)==SPVC_SUCCESS){
  spvc_compiler_create_compiler_options(cp,&op);spvc_compiler_options_set_uint(op,SPVC_COMPILER_OPTION_HLSL_SHADER_MODEL,50);spvc_compiler_install_compiler_options(cp,op);
  if(spvc_compiler_compile(cp,&hlsl)==SPVC_SUCCESS){if(getenv("TVC_DXDUMP")){static volatile LONG nd;char fn[64];snprintf(fn,64,"dx_%s_%ld.hlsl",frag?"ps":"vs",InterlockedIncrement(&nd));FILE*f=fopen(fn,"w");if(f){fputs(hlsl,f);fclose(f);}}
   ID3DBlob*b=0,*er=0;HRESULT hr=pCompile(hlsl,strlen(hlsl),0,0,0,"main",frag?"ps_5_0":"vs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&b,&er);
   if(SUCCEEDED(hr)){*len=(uint32_t)ID3D10Blob_GetBufferSize(b);out=malloc(*len);memcpy(out,ID3D10Blob_GetBufferPointer(b),*len);cache_put(k,out,*len);}
   else fprintf(stderr,"[dx] hlsl: %.600s\n",er?(const char*)ID3D10Blob_GetBufferPointer(er):"?");if(b)ID3D10Blob_Release(b);if(er)ID3D10Blob_Release(er);}
  else fprintf(stderr,"[dx] spirv-cross: %s\n",spvc_context_get_last_error_string(sc));}
 spvc_context_destroy(sc);free(w);return out;}
static ID3D11PixelShader*mk_ps(const char*src){uint32_t n;void*b=compile(src,1,&n);if(!b)return 0;ID3D11PixelShader*p=0;ID3D11Device_CreatePixelShader(dv,b,n,0,&p);free(b);return p;}

/* ---------- rings ---------- */
typedef struct{ID3D11Buffer*b;uint32_t sz,ofs,gen;}RING;static RING rv,ri,rc;
static int ring_init(RING*r,uint32_t sz,UINT bind){D3D11_BUFFER_DESC d={sz,D3D11_USAGE_DYNAMIC,bind,D3D11_CPU_ACCESS_WRITE,0,0};r->sz=sz;return SUCCEEDED(ID3D11Device_CreateBuffer(dv,&d,0,&r->b));}
static uint32_t ring_put(RING*r,const void*d,uint32_t n,uint32_t al){uint32_t o=(r->ofs+al-1)/al*al;D3D11_MAP m=D3D11_MAP_WRITE_NO_OVERWRITE;if(o+n>r->sz){o=0;m=D3D11_MAP_WRITE_DISCARD;r->gen++;}
 D3D11_MAPPED_SUBRESOURCE ms;if(FAILED(ID3D11DeviceContext_Map(cx,(ID3D11Resource*)r->b,0,m,0,&ms)))return o;memcpy((uint8_t*)ms.pData+o,d,n);ID3D11DeviceContext_Unmap(cx,(ID3D11Resource*)r->b,0);r->ofs=o+n;return o;}
/* constant data: ring + 11.1 offsets, or one discard buffer per slot when offsets are unsupported */
static ID3D11Buffer*cbs[4];
static void cb_bind(int slot,const void*d,uint32_t n,int vs,int ps){uint32_t n16=(n+255)&~255u;
 if(cbo){uint32_t o=ring_put(&rc,d,n,256);UINT f=o/16,c=n16/16;if(vs)ID3D11DeviceContext1_VSSetConstantBuffers1(cx1,slot,1,&rc.b,&f,&c);if(ps)ID3D11DeviceContext1_PSSetConstantBuffers1(cx1,slot,1,&rc.b,&f,&c);return;}
 if(!cbs[slot]){D3D11_BUFFER_DESC bd={slot==0?7168u:1280u,D3D11_USAGE_DYNAMIC,D3D11_BIND_CONSTANT_BUFFER,D3D11_CPU_ACCESS_WRITE,0,0};ID3D11Device_CreateBuffer(dv,&bd,0,&cbs[slot]);
  if(vs)ID3D11DeviceContext_VSSetConstantBuffers(cx,slot,1,&cbs[slot]);if(ps)ID3D11DeviceContext_PSSetConstantBuffers(cx,slot,1,&cbs[slot]);}
 D3D11_MAPPED_SUBRESOURCE ms;if(SUCCEEDED(ID3D11DeviceContext_Map(cx,(ID3D11Resource*)cbs[slot],0,D3D11_MAP_WRITE_DISCARD,0,&ms))){memcpy(ms.pData,d,n);ID3D11DeviceContext_Unmap(cx,(ID3D11Resource*)cbs[slot],0);}
 if(vs)ID3D11DeviceContext_VSSetConstantBuffers(cx,slot,1,&cbs[slot]);if(ps)ID3D11DeviceContext_PSSetConstantBuffers(cx,slot,1,&cbs[slot]);}

/* ---------- textures ---------- */
typedef struct{ID3D11Texture2D*t;ID3D11ShaderResourceView*srv;ID3D11RenderTargetView*rtv;int w,h,lv,fmt;}DT;static DT*dt;static uint32_t ndt,dtcap;
static ID3D11ShaderResourceView*bound_srv[10];static ID3D11SamplerState*bound_smp[10];
static void srv_forget(void){memset(bound_srv,0,sizeof bound_srv);}
static int tmake(DT*x,int w,int h,int lv,DXGI_FORMAT f,int samples,UINT bind,int mips){D3D11_TEXTURE2D_DESC d={(UINT)w,(UINT)h,(UINT)lv,1,f,{(UINT)samples,0},D3D11_USAGE_DEFAULT,bind,0,mips?D3D11_RESOURCE_MISC_GENERATE_MIPS:0};
 if(FAILED(ID3D11Device_CreateTexture2D(dv,&d,0,&x->t)))return 0;if(bind&D3D11_BIND_SHADER_RESOURCE)ID3D11Device_CreateShaderResourceView(dv,(ID3D11Resource*)x->t,0,&x->srv);
 if(bind&D3D11_BIND_RENDER_TARGET)ID3D11Device_CreateRenderTargetView(dv,(ID3D11Resource*)x->t,0,&x->rtv);x->w=w;x->h=h;x->lv=lv;return 1;}
static void trelease(DT*x){if(x->srv)ID3D11ShaderResourceView_Release(x->srv);if(x->rtv)ID3D11RenderTargetView_Release(x->rtv);if(x->t)ID3D11Texture2D_Release(x->t);memset(x,0,sizeof*x);}
static uint32_t dx_tex_alloc(uint32_t t,int w,int h,int lv,int fmt){if(!t){if(ndt+1>=dtcap){dtcap=dtcap?dtcap*2:4096;dt=realloc(dt,dtcap*sizeof(DT));}t=++ndt;memset(&dt[t],0,sizeof(DT));}
 DT*x=&dt[t];if(x->t&&x->w==w&&x->h==h&&x->lv==lv&&x->fmt==fmt)return t;trelease(x);srv_forget();
 if(!tmake(x,w,h,lv,DXGI_FORMAT_R8G8B8A8_UNORM,1,D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET,lv>1)){fprintf(stderr,"[dx] texture %dx%d failed\n",w,h);memset(x,0,sizeof*x);}x->fmt=fmt;return t;}
static uint8_t*tmp;static size_t tmpn;
static void dx_tex_upload(uint32_t t,int lvl,int w,int h,const void*px,int bgra,int stride){DT*x=&dt[t];if(!x->t)return;if(!stride)stride=w;const uint8_t*s=px;UINT pitch;const void*src;
 if(x->fmt==1||bgra){size_t n=(size_t)w*h*4;if(n>tmpn){tmp=realloc(tmp,n);tmpn=n;}   /* R8 -> rrrr and BGRA -> RGBA (D3D11 views have no swizzle) */
  for(int y=0;y<h;y++){uint8_t*d=tmp+(size_t)y*w*4;if(x->fmt==1){const uint8_t*r=s+(size_t)y*stride;for(int i=0;i<w;i++){uint8_t v=r[i];d[i*4]=d[i*4+1]=d[i*4+2]=d[i*4+3]=v;}}
   else{const uint8_t*r=s+(size_t)y*stride*4;for(int i=0;i<w;i++){d[i*4]=r[i*4+2];d[i*4+1]=r[i*4+1];d[i*4+2]=r[i*4];d[i*4+3]=r[i*4+3];}}}src=tmp;pitch=(UINT)w*4;}
 else{src=s;pitch=(UINT)stride*4;}
 ID3D11DeviceContext_UpdateSubresource(cx,(ID3D11Resource*)x->t,(UINT)lvl,0,src,pitch,0);}
static void dx_tex_mips(uint32_t t){DT*x=&dt[t];if(x->srv&&x->lv>1)ID3D11DeviceContext_GenerateMips(cx,x->srv);}

/* ---------- state ---------- */
static DT efb_c,efb_r;static ID3D11Texture2D*efb_dt;static ID3D11DepthStencilView*efb_dsv;static int efb_dirty,rt_cur;   /* rt_cur 1 = EFB bound */
static ID3D11VertexShader*vs_main,*vs_post;static ID3D11PixelShader*ps_uber[2],*ps_conv,*ps_pres,*ps_menu;static ID3D11InputLayout*il;
static ID3D11RasterizerState*rs_c[3];static ID3D11SamplerState*s_lin;static ID3D11BlendState*bs_off,*bs_menu;static ID3D11DepthStencilState*ds_off;
static ID3D11RenderTargetView*bb_rtv;static UINT bb_w,bb_h;static int presented;
static const D3D11_BLEND BF[11]={D3D11_BLEND_ZERO,D3D11_BLEND_ONE,D3D11_BLEND_SRC_COLOR,D3D11_BLEND_INV_SRC_COLOR,D3D11_BLEND_DEST_COLOR,D3D11_BLEND_INV_DEST_COLOR,
 D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_DEST_ALPHA,D3D11_BLEND_INV_DEST_ALPHA,D3D11_BLEND_BLEND_FACTOR};
static const D3D11_BLEND BA[11]={D3D11_BLEND_ZERO,D3D11_BLEND_ONE,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_DEST_ALPHA,D3D11_BLEND_INV_DEST_ALPHA,
 D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_DEST_ALPHA,D3D11_BLEND_INV_DEST_ALPHA,D3D11_BLEND_BLEND_FACTOR};
static ID3D11BlendState*blend_state(const RState*s){uint32_t k=s->ben?(1u|s->bs<<1|s->bd<<5|s->bas<<9|s->bad<<13|(uint32_t)s->beq<<17|(uint32_t)s->cmask<<18):((uint32_t)s->cmask<<18);
 static struct{uint32_t k;ID3D11BlendState*b;}c[512];uint32_t h=(k*2654435761u)>>23;
 for(int t=0;t<512;t++){uint32_t q=(h+t)&511;if(c[q].b&&c[q].k==k)return c[q].b;if(!c[q].b){D3D11_BLEND_DESC d={0};D3D11_RENDER_TARGET_BLEND_DESC*r=&d.RenderTarget[0];
   r->RenderTargetWriteMask=(UINT8)((s->cmask&1?7:0)|(s->cmask&2?8:0));if(s->ben){r->BlendEnable=1;r->SrcBlend=BF[s->bs];r->DestBlend=BF[s->bd];r->SrcBlendAlpha=BA[s->bas];r->DestBlendAlpha=BA[s->bad];
    r->BlendOp=r->BlendOpAlpha=s->beq?D3D11_BLEND_OP_REV_SUBTRACT:D3D11_BLEND_OP_ADD;}else{r->SrcBlend=r->SrcBlendAlpha=D3D11_BLEND_ONE;r->DestBlend=r->DestBlendAlpha=D3D11_BLEND_ZERO;r->BlendOp=r->BlendOpAlpha=D3D11_BLEND_OP_ADD;}
   ID3D11Device_CreateBlendState(dv,&d,&c[q].b);c[q].k=k;return c[q].b;}}return bs_off;}
static ID3D11DepthStencilState*depth_state(const RState*s){int k=s->zen?(1|(s->zwrite?2:0)|s->zfunc<<2):0;static ID3D11DepthStencilState*c[32];
 if(!c[k]){D3D11_DEPTH_STENCIL_DESC d={0};d.DepthEnable=s->zen;d.DepthWriteMask=s->zwrite?D3D11_DEPTH_WRITE_MASK_ALL:D3D11_DEPTH_WRITE_MASK_ZERO;d.DepthFunc=(D3D11_COMPARISON_FUNC)(s->zfunc+1);ID3D11Device_CreateDepthStencilState(dv,&d,&c[k]);}return c[k];}
static ID3D11SamplerState*sampler(const RSamp*s){uint64_t key=0;memcpy(&key,s,8);key^=(uint64_t)s->maxl<<56;static struct{uint64_t k;ID3D11SamplerState*s;}c[1024];uint32_t hh=(uint32_t)((key*0x9E3779B97F4A7C15ull)>>54);
 for(int t=0;t<1024;t++){uint32_t q=(hh+t)&1023;if(c[q].s&&c[q].k==key)return c[q].s;if(!c[q].s){static const D3D11_TEXTURE_ADDRESS_MODE wr[3]={D3D11_TEXTURE_ADDRESS_CLAMP,D3D11_TEXTURE_ADDRESS_WRAP,D3D11_TEXTURE_ADDRESS_MIRROR};
   D3D11_SAMPLER_DESC d={0};d.Filter=(D3D11_FILTER)((s->min?0x10:0)|(s->mag?0x4:0)|(s->mip==2?0x1:0));d.AddressU=wr[s->ws];d.AddressV=wr[s->wt];d.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
   if(s->mip){d.MinLOD=s->minl/16.f;d.MaxLOD=s->maxl/16.f;d.MipLODBias=s->bias/32.f;}if(s->aniso>1){d.Filter=D3D11_FILTER_ANISOTROPIC;d.MaxAnisotropy=s->aniso>16?16:s->aniso;}d.ComparisonFunc=D3D11_COMPARISON_NEVER;
   ID3D11Device_CreateSamplerState(dv,&d,&c[q].s);c[q].k=key;return c[q].s;}}return s_lin;}

/* ---------- specialized pixel shaders: worker threads ---------- */
typedef struct{uint64_t h;ID3D11PixelShader*ps;volatile LONG st;}SP;static SP sp[8192];static int nsp,sp_on;
typedef struct{SP*e;char*src;}JOB;static JOB jq[16384];static volatile LONG jh,jt;static CRITICAL_SECTION jcs;static CONDITION_VARIABLE jcv;
static SP*sp_slot(uint64_t h){uint32_t q=(uint32_t)(h>>51);for(int t=0;t<8192;t++){SP*c=&sp[(q+t)&8191];if(c->h==h||!c->h)return c;}return 0;}
static DWORD WINAPI worker(void*a){(void)a;for(;;){EnterCriticalSection(&jcs);while(jt==jh)SleepConditionVariableCS(&jcv,&jcs,INFINITE);JOB j=jq[jt&16383];jt++;LeaveCriticalSection(&jcs);
  uint64_t t0=rt_tb();ID3D11PixelShader*p=mk_ps(j.src);free(j.src);{extern uint64_t g_spc_tb;g_spc_tb+=rt_tb()-t0;}j.e->ps=p;InterlockedExchange(&j.e->st,p?2:3);}}
static void dx_spec_start(uint64_t key){(void)key;sp_on=1;fprintf(stderr,"[spec] direct3d\n");}
static void dx_spec_build(uint64_t h,const char*src,int early,int boot){(void)early;(void)boot;if(!sp_on||nsp>=8000)return;SP*e=sp_slot(h);if(!e||(e->h==h&&e->st))return;
 e->h=h;e->st=1;nsp++;EnterCriticalSection(&jcs);if(jh-jt<16384){jq[jh&16383].e=e;jq[jh&16383].src=_strdup(src);jh++;WakeConditionVariable(&jcv);}else e->st=3;LeaveCriticalSection(&jcs);}
static int dx_spec_state(uint64_t h){SP*e=sp_slot(h);if(!e||e->h!=h)return 0;LONG s=e->st;return s==1?0:(int)s;}

/* ---------- init ---------- */
static int bb_make(UINT w,UINT h){if(bb_rtv){ID3D11RenderTargetView_Release(bb_rtv);bb_rtv=0;}ID3D11DeviceContext_OMSetRenderTargets(cx,0,0,0);rt_cur=0;
 if(bb_w&&FAILED(IDXGISwapChain1_ResizeBuffers(sw,0,w,h,DXGI_FORMAT_UNKNOWN,tearing?DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING:0)))return 0;
 ID3D11Texture2D*b;if(FAILED(IDXGISwapChain1_GetBuffer(sw,0,&IID_ID3D11Texture2D,(void**)&b)))return 0;ID3D11Device_CreateRenderTargetView(dv,(ID3D11Resource*)b,0,&bb_rtv);ID3D11Texture2D_Release(b);bb_w=w;bb_h=h;return 1;}
#define HR(x) do{HRESULT h_=(x);if(FAILED(h_)){fprintf(stderr,"[dx] %s failed: %08lx\n",#x,(unsigned long)h_);return 0;}}while(0)
static int dx_init(HWND h,int s,int msaa){hwnd=h;scale=s;EW=640*s;EH=528*s;
 HMODULE dc=LoadLibraryA("d3dcompiler_47.dll");if(!dc||!(pCompile=(pD3DCompile)(void*)GetProcAddress(dc,"D3DCompile"))){fprintf(stderr,"[dx] d3dcompiler_47.dll missing\n");return 0;}
 IDXGIFactory2*f;HR(CreateDXGIFactory1(&IID_IDXGIFactory2,(void**)&f));IDXGIAdapter1*ad=0;
 {IDXGIFactory6*f6;if(SUCCEEDED(IDXGIFactory2_QueryInterface(f,&IID_IDXGIFactory6,(void**)&f6))){IDXGIFactory6_EnumAdapterByGpuPreference(f6,0,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,&IID_IDXGIAdapter1,(void**)&ad);IDXGIFactory6_Release(f6);}}
 {IDXGIFactory5*f5;BOOL t=0;if(SUCCEEDED(IDXGIFactory2_QueryInterface(f,&IID_IDXGIFactory5,(void**)&f5))){if(SUCCEEDED(IDXGIFactory5_CheckFeatureSupport(f5,DXGI_FEATURE_PRESENT_ALLOW_TEARING,&t,sizeof t)))tearing=t;IDXGIFactory5_Release(f5);}}
 D3D_FEATURE_LEVEL fl[2]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0},got;UINT fg=getenv("TVC_DXDEBUG")?D3D11_CREATE_DEVICE_DEBUG:0;
 HRESULT hr=D3D11CreateDevice((IDXGIAdapter*)ad,ad?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,0,fg,fl,2,D3D11_SDK_VERSION,&dv,&got,&cx);
 if(FAILED(hr))hr=D3D11CreateDevice((IDXGIAdapter*)ad,ad?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,0,fg,fl+1,1,D3D11_SDK_VERSION,&dv,&got,&cx);HR(hr);
 {DXGI_ADAPTER_DESC1 ds;IDXGIAdapter1*a2=ad;IDXGIDevice*xd;if(!a2&&SUCCEEDED(ID3D11Device_QueryInterface(dv,&IID_IDXGIDevice,(void**)&xd))){IDXGIDevice_GetAdapter(xd,(IDXGIAdapter**)&a2);IDXGIDevice_Release(xd);}
  char nm[200]="?";if(a2&&SUCCEEDED(IDXGIAdapter1_GetDesc1(a2,&ds)))WideCharToMultiByte(CP_UTF8,0,ds.Description,-1,nm,200,0,0);snprintf(gpu_s,sizeof gpu_s,"%s / Direct3D 11.%d",nm,got==D3D_FEATURE_LEVEL_11_1?1:0);}
 if(SUCCEEDED(ID3D11Device_QueryInterface(dv,&IID_ID3D11Device1,(void**)&dv1))&&SUCCEEDED(ID3D11DeviceContext_QueryInterface(cx,&IID_ID3D11DeviceContext1,(void**)&cx1))){
  D3D11_FEATURE_DATA_D3D11_OPTIONS o={0};ID3D11Device_CheckFeatureSupport(dv,D3D11_FEATURE_D3D11_OPTIONS,&o,sizeof o);cbo=o.ConstantBufferOffsetting&&o.MapNoOverwriteOnDynamicConstantBuffer;}
 {IDXGIDevice1*xd;if(SUCCEEDED(ID3D11Device_QueryInterface(dv,&IID_IDXGIDevice1,(void**)&xd))){IDXGIDevice1_SetMaximumFrameLatency(xd,2);IDXGIDevice1_Release(xd);}}
 RECT r;GetClientRect(hwnd,&r);DXGI_SWAP_CHAIN_DESC1 sd={0};sd.Width=(UINT)(r.right>0?r.right:640);sd.Height=(UINT)(r.bottom>0?r.bottom:480);sd.Format=DXGI_FORMAT_B8G8R8A8_UNORM;sd.SampleDesc.Count=1;
 sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;sd.BufferCount=3;sd.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;sd.Flags=tearing?DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING:0;
 HR(IDXGIFactory2_CreateSwapChainForHwnd(f,(IUnknown*)dv,hwnd,&sd,0,0,&sw));IDXGIFactory2_MakeWindowAssociation(f,hwnd,DXGI_MWA_NO_ALT_ENTER);IDXGIFactory2_Release(f);if(ad)IDXGIAdapter1_Release(ad);
 if(!bb_make(sd.Width,sd.Height))return 0;
 /* EFB */
 {int m=msaa<1?1:msaa;while(m>1){UINT q=0,q2=0;ID3D11Device_CheckMultisampleQualityLevels(dv,DXGI_FORMAT_R8G8B8A8_UNORM,(UINT)m,&q);ID3D11Device_CheckMultisampleQualityLevels(dv,DXGI_FORMAT_D32_FLOAT,(UINT)m,&q2);if(q&&q2)break;m>>=1;}msn=m;}
 if(!tmake(&efb_c,EW,EH,1,DXGI_FORMAT_R8G8B8A8_UNORM,msn,D3D11_BIND_RENDER_TARGET|(msn==1?D3D11_BIND_SHADER_RESOURCE:0),0))return 0;
 if(msn>1&&!tmake(&efb_r,EW,EH,1,DXGI_FORMAT_R8G8B8A8_UNORM,1,D3D11_BIND_SHADER_RESOURCE,0))return 0;
 {D3D11_TEXTURE2D_DESC d={(UINT)EW,(UINT)EH,1,1,DXGI_FORMAT_D32_FLOAT,{(UINT)msn,0},D3D11_USAGE_DEFAULT,D3D11_BIND_DEPTH_STENCIL,0,0};HR(ID3D11Device_CreateTexture2D(dv,&d,0,&efb_dt));HR(ID3D11Device_CreateDepthStencilView(dv,(ID3D11Resource*)efb_dt,0,&efb_dsv));}
 if(!ring_init(&rv,64u<<20,D3D11_BIND_VERTEX_BUFFER)||!ring_init(&ri,32u<<20,D3D11_BIND_INDEX_BUFFER)||(cbo&&!ring_init(&rc,32u<<20,D3D11_BIND_CONSTANT_BUFFER)))return 0;
 /* shaders (cached) */
 InitializeCriticalSection(&ccs);cache_load();
 {uint32_t n;void*b=compile(gx_vs_src(2),0,&n);if(!b)return 0;HR(ID3D11Device_CreateVertexShader(dv,b,n,0,&vs_main));
  D3D11_INPUT_ELEMENT_DESC e[11]={{"TEXCOORD",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0},{"TEXCOORD",1,DXGI_FORMAT_R32G32B32_FLOAT,0,12},{"TEXCOORD",2,DXGI_FORMAT_R8G8B8A8_UNORM,0,24},{"TEXCOORD",3,DXGI_FORMAT_R8G8B8A8_UNORM,0,28},
   {"TEXCOORD",4,DXGI_FORMAT_R32G32B32A32_FLOAT,0,32},{"TEXCOORD",5,DXGI_FORMAT_R32G32B32A32_FLOAT,0,48},{"TEXCOORD",6,DXGI_FORMAT_R32G32B32A32_FLOAT,0,64},{"TEXCOORD",7,DXGI_FORMAT_R32G32B32A32_FLOAT,0,80},
   {"TEXCOORD",8,DXGI_FORMAT_R8G8B8A8_UINT,0,96},{"TEXCOORD",9,DXGI_FORMAT_R8G8B8A8_UINT,0,100},{"TEXCOORD",10,DXGI_FORMAT_R8G8B8A8_UINT,0,104}};
  HR(ID3D11Device_CreateInputLayout(dv,e,11,b,n,&il));free(b);
  b=compile(gx_post_src(2,0),0,&n);if(!b)return 0;HR(ID3D11Device_CreateVertexShader(dv,b,n,0,&vs_post));free(b);}
 ps_uber[0]=mk_ps(gx_fs_src(2,0));ps_uber[1]=mk_ps(gx_fs_src(2,1));ps_conv=mk_ps(gx_post_src(2,1));ps_pres=mk_ps(gx_post_src(2,2));ps_menu=mk_ps(gx_post_src(2,3));
 if(!ps_uber[0]||!ps_uber[1]||!ps_conv||!ps_pres||!ps_menu)return 0;
 /* fixed state */
 {int ff=getenv("TVC_VKFF")!=0;for(int i=0;i<3;i++){D3D11_RASTERIZER_DESC d={D3D11_FILL_SOLID,i==1?D3D11_CULL_FRONT:i==2?D3D11_CULL_BACK:D3D11_CULL_NONE,!ff,0,0,0,TRUE,TRUE,msn>1,FALSE};HR(ID3D11Device_CreateRasterizerState(dv,&d,&rs_c[i]));}}
 {D3D11_SAMPLER_DESC d={0};d.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;d.AddressU=d.AddressV=d.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;d.MaxLOD=0;d.ComparisonFunc=D3D11_COMPARISON_NEVER;HR(ID3D11Device_CreateSamplerState(dv,&d,&s_lin));}
 {D3D11_BLEND_DESC d={0};d.RenderTarget[0].RenderTargetWriteMask=15;d.RenderTarget[0].SrcBlend=d.RenderTarget[0].SrcBlendAlpha=D3D11_BLEND_ONE;d.RenderTarget[0].DestBlend=d.RenderTarget[0].DestBlendAlpha=D3D11_BLEND_ZERO;
  d.RenderTarget[0].BlendOp=d.RenderTarget[0].BlendOpAlpha=D3D11_BLEND_OP_ADD;HR(ID3D11Device_CreateBlendState(dv,&d,&bs_off));
  d.RenderTarget[0].BlendEnable=1;d.RenderTarget[0].DestBlend=D3D11_BLEND_INV_SRC_ALPHA;d.RenderTarget[0].SrcBlendAlpha=D3D11_BLEND_ZERO;d.RenderTarget[0].DestBlendAlpha=D3D11_BLEND_ONE;HR(ID3D11Device_CreateBlendState(dv,&d,&bs_menu));}
 {D3D11_DEPTH_STENCIL_DESC d={0};d.DepthFunc=D3D11_COMPARISON_ALWAYS;HR(ID3D11Device_CreateDepthStencilState(dv,&d,&ds_off));}
 InitializeCriticalSection(&jcs);InitializeConditionVariable(&jcv);
 {SYSTEM_INFO si;GetSystemInfo(&si);int nw=(int)si.dwNumberOfProcessors-2;if(nw<1)nw=1;if(nw>6)nw=6;for(int i=0;i<nw;i++){HANDLE t=CreateThread(0,0,worker,0,0,0);SetThreadPriority(t,THREAD_PRIORITY_BELOW_NORMAL);CloseHandle(t);}}
 {float c[4]={0,0,0,0};ID3D11DeviceContext_ClearRenderTargetView(cx,efb_c.rtv,c);ID3D11DeviceContext_ClearDepthStencilView(cx,efb_dsv,D3D11_CLEAR_DEPTH,1,0);}
 fprintf(stderr,"[dx] %s, msaa %d, tearing %d, cb offsets %d\n",gpu_s,msn,tearing,cbo);return 1;}
static const char*dx_gpu(void){return gpu_s;}

/* ---------- draw ---------- */
static ID3D11PixelShader*cur_ps;static ID3D11VertexShader*cur_vs;static ID3D11BlendState*cur_bs;static float cur_bf=-1;static ID3D11DepthStencilState*cur_ds;static ID3D11RasterizerState*cur_rs;
static D3D11_VIEWPORT cur_vp;static D3D11_RECT cur_sc;static int main_mode;
static void invalidate(void){cur_ps=0;cur_vs=0;cur_bs=0;cur_bf=-1;cur_ds=0;cur_rs=0;cur_vp.Width=-1;cur_sc.right=-1;main_mode=0;memset(bound_smp,0,sizeof bound_smp);srv_forget();}
static void bind_efb(void){if(rt_cur!=1){ID3D11DeviceContext_OMSetRenderTargets(cx,1,&efb_c.rtv,efb_dsv);rt_cur=1;cur_vp.Width=-1;cur_sc.right=-1;}efb_dirty=1;}
static void main_bind(void){if(main_mode)return;UINT st=sizeof(Vtx),of=0;ID3D11DeviceContext_IASetInputLayout(cx,il);ID3D11DeviceContext_IASetPrimitiveTopology(cx,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
 ID3D11DeviceContext_IASetVertexBuffers(cx,0,1,&rv.b,&st,&of);ID3D11DeviceContext_IASetIndexBuffer(cx,ri.b,DXGI_FORMAT_R32_UINT,0);if(cur_vs!=vs_main){ID3D11DeviceContext_VSSetShader(cx,vs_main,0,0);cur_vs=vs_main;}main_mode=1;}
static void dx_draw(const RDraw*d){ID3D11PixelShader*ps=ps_uber[d->s.early];
 if(d->spec){SP*e=sp_slot(d->spec);if(e&&e->h==d->spec&&e->st==2&&e->ps)ps=e->ps;}
 bind_efb();main_bind();
 /* constants: a ring wrap (discard) drops what earlier binds point to, so both blocks are re-sent after one */
 {static int have;static UB last;static uint32_t seen;int nx=d->xf_dirty||!have||rc.gen!=seen,nu=nx||memcmp(&last,d->u,sizeof(UB));
  for(;;){uint32_t g=rc.gen;if(nx)cb_bind(0,d->xf,0x700*4,1,0);if(nu){memcpy(&last,d->u,sizeof(UB));cb_bind(1,d->u,sizeof(UB),1,1);}if(g==rc.gen)break;nx=nu=1;}seen=rc.gen;have=1;}
 if(ps!=cur_ps){ID3D11DeviceContext_PSSetShader(cx,ps,0,0);cur_ps=ps;}
 /* textures t2..t9, samplers s2..s9: only changed slots */
 {ID3D11ShaderResourceView*sv[8];ID3D11SamplerState*sm[8];int lo=8,hi=-1,slo=8,shi=-1;
  for(int n=0;n<8;n++){int on=(d->tmask>>n)&1;DT*t=on&&d->tex[n]&&d->tex[n]<=ndt?&dt[d->tex[n]]:0;sv[n]=t&&t->srv?t->srv:0;sm[n]=on?sampler(&d->smp[n]):s_lin;
   if(sv[n]&&sv[n]!=bound_srv[2+n]){if(n<lo)lo=n;hi=n;}if(sm[n]!=bound_smp[2+n]){if(n<slo)slo=n;shi=n;}}
  if(hi>=lo){ID3D11DeviceContext_PSSetShaderResources(cx,2+lo,hi-lo+1,sv+lo);for(int n=lo;n<=hi;n++)bound_srv[2+n]=sv[n];}
  if(shi>=slo){ID3D11DeviceContext_PSSetSamplers(cx,2+slo,shi-slo+1,sm+slo);for(int n=slo;n<=shi;n++)bound_smp[2+n]=sm[n];}}
 const RState*s=&d->s;
 {D3D11_VIEWPORT vp={d->vp[0]*scale,d->vp[1]*scale,d->vp[2]*scale,d->vp[3]*scale,0,1};if(vp.Height<0){vp.TopLeftY+=vp.Height;vp.Height=-vp.Height;}
  if(memcmp(&vp,&cur_vp,sizeof vp)){ID3D11DeviceContext_RSSetViewports(cx,1,&vp);cur_vp=vp;}}
 {D3D11_RECT r={d->sc[0]*scale,d->sc[1]*scale,d->sc[2]*scale,d->sc[3]*scale};if(r.left<0)r.left=0;if(r.top<0)r.top=0;if(r.right>EW)r.right=EW;if(r.bottom>EH)r.bottom=EH;
  if(memcmp(&r,&cur_sc,sizeof r)){ID3D11DeviceContext_RSSetScissorRects(cx,1,&r);cur_sc=r;}}
 {ID3D11RasterizerState*r=rs_c[s->cull<3?s->cull:0];if(r!=cur_rs){ID3D11DeviceContext_RSSetState(cx,r);cur_rs=r;}}
 {ID3D11DepthStencilState*z=depth_state(s);if(z!=cur_ds){ID3D11DeviceContext_OMSetDepthStencilState(cx,z,0);cur_ds=z;}}
 {ID3D11BlendState*b=blend_state(s);if(b!=cur_bs||s->bconst!=cur_bf){float bf[4]={s->bconst,s->bconst,s->bconst,s->bconst};ID3D11DeviceContext_OMSetBlendState(cx,b,bf,0xFFFFFFFFu);cur_bs=b;cur_bf=s->bconst;}}
 UINT vo=ring_put(&rv,d->vb,d->nv*(uint32_t)sizeof(Vtx),sizeof(Vtx)),io=ring_put(&ri,d->ib,d->ni*4,4);
 ID3D11DeviceContext_DrawIndexed(cx,d->ni,io/4,(INT)(vo/sizeof(Vtx)));}
static void dx_clear(uint32_t rgb,uint32_t a,float z){bind_efb();float c[4]={(rgb&255)/255.f,((rgb>>8)&255)/255.f,((rgb>>16)&255)/255.f,a/255.f};
 ID3D11DeviceContext_ClearRenderTargetView(cx,efb_c.rtv,c);ID3D11DeviceContext_ClearDepthStencilView(cx,efb_dsv,D3D11_CLEAR_DEPTH,z,0);}
static ID3D11ShaderResourceView*efb_src(void){if(msn==1)return efb_c.srv;if(efb_dirty){ID3D11DeviceContext_ResolveSubresource(cx,(ID3D11Resource*)efb_r.t,0,(ID3D11Resource*)efb_c.t,0,DXGI_FORMAT_R8G8B8A8_UNORM);efb_dirty=0;}return efb_r.srv;}
/* fullscreen pass into the bound target */
static void post(ID3D11PixelShader*ps,ID3D11ShaderResourceView*src,const float*rect,const float*prm,float x,float y,float w,float h,ID3D11BlendState*bs){
 main_mode=0;ID3D11DeviceContext_IASetInputLayout(cx,0);ID3D11DeviceContext_IASetPrimitiveTopology(cx,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
 if(cur_vs!=vs_post){ID3D11DeviceContext_VSSetShader(cx,vs_post,0,0);cur_vs=vs_post;}if(cur_ps!=ps){ID3D11DeviceContext_PSSetShader(cx,ps,0,0);cur_ps=ps;}
 float pc[8];memcpy(pc,rect,16);memcpy(pc+4,prm,16);cb_bind(3,pc,32,1,1);
 ID3D11DeviceContext_PSSetShaderResources(cx,0,1,&src);ID3D11DeviceContext_PSSetSamplers(cx,0,1,&s_lin);
 D3D11_VIEWPORT vp={x,y,w,h,0,1};ID3D11DeviceContext_RSSetViewports(cx,1,&vp);D3D11_RECT r={(LONG)(x<0?0:x),(LONG)(y<0?0:y),(LONG)(x+w),(LONG)(y+h)};ID3D11DeviceContext_RSSetScissorRects(cx,1,&r);
 ID3D11DeviceContext_RSSetState(cx,rs_c[0]);ID3D11DeviceContext_OMSetDepthStencilState(cx,ds_off,0);ID3D11DeviceContext_OMSetBlendState(cx,bs,0,0xFFFFFFFFu);
 ID3D11DeviceContext_Draw(cx,3,0);ID3D11ShaderResourceView*nul=0;ID3D11DeviceContext_PSSetShaderResources(cx,0,1,&nul);
 cur_rs=rs_c[0];cur_ds=ds_off;cur_bs=0;cur_vp.Width=-1;cur_sc.right=-1;}
static uint32_t dx_efb_copy(uint32_t t,int x,int y,int w,int h,int mode,int intens,int noalpha){int W=w*scale,H=h*scale;t=dx_tex_alloc(t,W,H,1,0);DT*d=&dt[t];if(!d->rtv)return t;
 if(rt_cur==1&&msn==1){ID3D11DeviceContext_OMSetRenderTargets(cx,0,0,0);}ID3D11ShaderResourceView*src=efb_src();
 ID3D11DeviceContext_OMSetRenderTargets(cx,1,&d->rtv,0);rt_cur=2;srv_forget();
 float rect[4]={x/640.f,y/528.f,w/640.f,h/528.f},prm[4]={(float)mode,(float)intens,(float)noalpha,0};post(ps_conv,src,rect,prm,0,0,(float)W,(float)H,bs_off);return t;}
static uint32_t menu_t;static int mn_w,mn_h;
static void dx_present(int x,int y,int w,int h,int winw,int winh,int dx,int dy,int dw,int dh,int filter,float sharp,const uint32_t*menu,int mw,int mh,int mx,int my,int menu_on){
 if(winw<=0||winh<=0)return;if((UINT)winw!=bb_w||(UINT)winh!=bb_h){if(!bb_make((UINT)winw,(UINT)winh))return;}
 if(menu&&mw&&mh){menu_t=dx_tex_alloc(menu_t,mw,mh,1,0);dx_tex_upload(menu_t,0,mw,mh,menu,1,0);mn_w=mw;mn_h=mh;}
 if(rt_cur==1&&msn==1)ID3D11DeviceContext_OMSetRenderTargets(cx,0,0,0);ID3D11ShaderResourceView*src=efb_src();
 ID3D11DeviceContext_OMSetRenderTargets(cx,1,&bb_rtv,0);rt_cur=2;srv_forget();float bl[4]={0,0,0,1};ID3D11DeviceContext_ClearRenderTargetView(cx,bb_rtv,bl);
 {float rect[4]={x/640.f,y/528.f,w/640.f,h/528.f},prm[4]={(float)filter,sharp,0,0};post(ps_pres,src,rect,prm,(float)dx,(float)dy,(float)dw,(float)dh,bs_off);}
 if(menu_on&&mn_w&&menu_t){float rect[4]={0,0,1,1},prm[4]={0};post(ps_menu,dt[menu_t].srv,rect,prm,(float)mx,(float)my,(float)mn_w,(float)mn_h,bs_menu);}presented=1;}
static void dx_swap(void){if(presented){HRESULT hr=IDXGISwapChain1_Present(sw,0,tearing?DXGI_PRESENT_ALLOW_TEARING:0);presented=0;
  if(hr==DXGI_ERROR_DEVICE_REMOVED||hr==DXGI_ERROR_DEVICE_RESET){static int once;if(!once++)fprintf(stderr,"[dx] device lost %08lx\n",(unsigned long)ID3D11Device_GetDeviceRemovedReason(dv));}}
 else ID3D11DeviceContext_Flush(cx);invalidate();rt_cur=0;}
static int dx_readback(int W,int H,uint8_t*bgr){if((UINT)W!=bb_w||(UINT)H!=bb_h)return 0;ID3D11Texture2D*b,*st;if(FAILED(IDXGISwapChain1_GetBuffer(sw,0,&IID_ID3D11Texture2D,(void**)&b)))return 0;
 D3D11_TEXTURE2D_DESC d;ID3D11Texture2D_GetDesc(b,&d);d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=0;int ok=0;
 if(SUCCEEDED(ID3D11Device_CreateTexture2D(dv,&d,0,&st))){ID3D11DeviceContext_CopyResource(cx,(ID3D11Resource*)st,(ID3D11Resource*)b);D3D11_MAPPED_SUBRESOURCE m;
  if(SUCCEEDED(ID3D11DeviceContext_Map(cx,(ID3D11Resource*)st,0,D3D11_MAP_READ,0,&m))){for(int y=0;y<H;y++){const uint8_t*s=(const uint8_t*)m.pData+(size_t)(H-1-y)*m.RowPitch;uint8_t*o=bgr+(size_t)y*W*3;
    for(int i=0;i<W;i++){o[i*3]=s[i*4];o[i*3+1]=s[i*4+1];o[i*3+2]=s[i*4+2];}}ID3D11DeviceContext_Unmap(cx,(ID3D11Resource*)st,0);ok=1;}ID3D11Texture2D_Release(st);}
 ID3D11Texture2D_Release(b);return ok;}
static void dx_kick(void){ID3D11DeviceContext_Flush(cx);}
const RB rb_dx={"Direct3D 11",dx_init,dx_gpu,dx_tex_alloc,dx_tex_upload,dx_tex_mips,dx_draw,dx_clear,dx_efb_copy,dx_present,dx_swap,dx_readback,dx_spec_start,dx_spec_build,dx_spec_state,dx_kick};
#endif
