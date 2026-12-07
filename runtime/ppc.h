#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
typedef struct{double ps0,ps1;}FPR;
typedef struct Ctx{uint32_t r[32];FPR f[32];uint8_t cr[32];uint32_t lr,ctr,ca,so,xer,msr,fpscr,gqr[8];}Ctx;
typedef void(*Fn)(Ctx*);
typedef struct{uint32_t addr;Fn fn;}FnEntry;
extern uint8_t*g_mem;extern volatile uint32_t g_lastfn;
#define MP(a) (g_mem+(uint32_t)(a))
uint32_t mmio_r(uint32_t a,int sz);void mmio_w(uint32_t a,uint32_t v,int sz);
#define ISIO(a) __builtin_expect(((uint32_t)(a)>>25)==0x66,0)
/* rollback dirty tracking: one byte per 256-byte physical block (MEM1 0x00000000-, MEM2 0x10000000-; cached/uncached mirrors
   share); state.c reads the 16 block bytes of a 4KB page as one vector */
#define DIRTY_SHIFT 8
extern uint8_t g_dirty[0x20000000u>>DIRTY_SHIFT];
#define DIRTY(a) (g_dirty[((uint32_t)(a)&0x1FFFFFFFu)>>DIRTY_SHIFT]=1)
#define DIRTYN(a,n) (DIRTY(a),DIRTY((uint32_t)(a)+(n)-1))   /* n <= 256 only: marks the first and last block */
static inline void dirty_range(uint32_t a,uint32_t n){if(!n)return;uint32_t p=(a&0x1FFFFFFFu)>>DIRTY_SHIFT,e=((a+n-1)&0x1FFFFFFFu)>>DIRTY_SHIFT;for(;p<=e;p++)g_dirty[p]=1;}  /* any length (DMA, file/disc reads) */
/* guest memory access with an explicit host base m (generated code passes a local copy of g_mem: a store through guest
   memory then can't make the compiler reload the g_mem global) */
static inline uint32_t ld32b(uint8_t*m,uint32_t a){if(ISIO(a))return mmio_r(a,4);uint32_t v;memcpy(&v,m+a,4);return __builtin_bswap32(v);}
static inline uint32_t ld16b(uint8_t*m,uint32_t a){if(ISIO(a))return mmio_r(a,2);uint16_t v;memcpy(&v,m+a,2);return __builtin_bswap16(v);}
static inline uint32_t ld8b(uint8_t*m,uint32_t a){if(ISIO(a))return mmio_r(a,1);return m[a];}
static inline void st32b(uint8_t*m,uint32_t a,uint32_t v){if(ISIO(a)){mmio_w(a,v,4);return;}DIRTYN(a,4);v=__builtin_bswap32(v);memcpy(m+a,&v,4);}
static inline void st16b(uint8_t*m,uint32_t a,uint32_t v){if(ISIO(a)){mmio_w(a,v,2);return;}DIRTYN(a,2);uint16_t x=__builtin_bswap16((uint16_t)v);memcpy(m+a,&x,2);}
static inline void st8b(uint8_t*m,uint32_t a,uint32_t v){if(ISIO(a)){mmio_w(a,v,1);return;}DIRTY(a);m[a]=(uint8_t)v;}
static inline void dcbz32b(uint8_t*m,uint32_t a){a&=~31u;DIRTY(a);memset(m+a,0,32);}
static inline uint64_t fbits(double d){uint64_t u;memcpy(&u,&d,8);return u;}
static inline double bitsf(uint64_t u){double d;memcpy(&d,&u,8);return d;}
static inline double ldf32b(uint8_t*m,uint32_t a){uint32_t u=ld32b(m,a);float f;memcpy(&f,&u,4);return f;}
static inline double ldf64b(uint8_t*m,uint32_t a){uint64_t u;memcpy(&u,m+a,8);return bitsf(__builtin_bswap64(u));}
static inline void stf32b(uint8_t*m,uint32_t a,float f){uint32_t u;memcpy(&u,&f,4);st32b(m,a,u);}
static inline void stf64b(uint8_t*m,uint32_t a,double d){uint64_t u=__builtin_bswap64(fbits(d));DIRTYN(a,8);memcpy(m+a,&u,8);}
static inline uint32_t ld32(uint32_t a){return ld32b(g_mem,a);}
static inline uint32_t ld16(uint32_t a){return ld16b(g_mem,a);}
static inline uint32_t ld8(uint32_t a){return ld8b(g_mem,a);}
static inline void st32(uint32_t a,uint32_t v){st32b(g_mem,a,v);}
static inline void st16(uint32_t a,uint32_t v){st16b(g_mem,a,v);}
static inline void st8(uint32_t a,uint32_t v){st8b(g_mem,a,v);}
static inline void dcbz32(uint32_t a){dcbz32b(g_mem,a);}
static inline double ldf32(uint32_t a){return ldf32b(g_mem,a);}
static inline double ldf64(uint32_t a){return ldf64b(g_mem,a);}
static inline void stf32(uint32_t a,float f){stf32b(g_mem,a,f);}
static inline void stf64(uint32_t a,double d){stf64b(g_mem,a,d);}
static inline uint32_t rotl(uint32_t x,uint32_t n){n&=31;return n?(x<<n)|(x>>(32-n)):x;}
static inline void cmps(Ctx*c,int f,int32_t a,int32_t b){uint8_t*p=c->cr+f*4;p[0]=a<b;p[1]=a>b;p[2]=a==b;p[3]=c->so;}
static inline void cmpu(Ctx*c,int f,uint32_t a,uint32_t b){uint8_t*p=c->cr+f*4;p[0]=a<b;p[1]=a>b;p[2]=a==b;p[3]=c->so;}
static inline void rec(Ctx*c,uint32_t v){cmps(c,0,(int32_t)v,0);}
static inline void fcmp(Ctx*c,int f,double a,double b){uint8_t*p=c->cr+f*4;p[0]=a<b;p[1]=a>b;p[2]=a==b;p[3]=(a!=a)||(b!=b);}
static inline uint32_t srawi(Ctx*c,uint32_t v,uint32_t n){int32_t s=(int32_t)v;if(n>31){c->ca=s<0;return (uint32_t)(s>>31);}
 c->ca=(s<0)&&(n&&(v&((1u<<n)-1)));return (uint32_t)(s>>n);}
static inline uint32_t divw(uint32_t a,uint32_t b){int32_t x=(int32_t)a,y=(int32_t)b;if(!y||(x==INT32_MIN&&y==-1))return x<0?0xFFFFFFFFu:0;return (uint32_t)(x/y);}
static inline double fctiw(Ctx*c,double d,int trunc){int32_t v;(void)c;if(d!=d)v=INT32_MIN;else if(d>=2147483647.0)v=INT32_MAX;
 else if(d<-2147483648.0)v=INT32_MIN;else v=(int32_t)(trunc?d:nearbyint(d));return bitsf(0xFFF8000000000000ull|(uint32_t)v);}
static inline uint32_t cr_get(Ctx*c){uint32_t v=0;for(int i=0;i<32;i++)v|=(uint32_t)c->cr[i]<<(31-i);return v;}
static inline void cr_set(Ctx*c,uint32_t v,uint32_t m){for(int i=0;i<32;i++)if(m&(0x80>>(i/4)))c->cr[i]=(v>>(31-i))&1;}
static inline uint32_t xer_get(Ctx*c){return (c->xer&0x1FFFFFFF)|(c->so<<31)|(c->ca<<29);}
static inline void xer_set(Ctx*c,uint32_t v){c->xer=v;c->so=v>>31;c->ca=(v>>29)&1;}
void psq_ld(Ctx*c,int fd,uint32_t ea,int w,int i);
void psq_st(Ctx*c,int fs,uint32_t ea,int w,int i);
/* ---- generated code (emit.py) helpers ----
   Function header: void f_XXXXXXXX(Ctx*RC_RESTRICT c){MEMBASE;...
   RC_RESTRICT: the Ctx is only reached through c while a generated function runs (callees get c; os.c delivers interrupts
   on the c passed to rt_poll), so guest-memory stores can't alias it and the compiler may keep guest registers in host
   registers between calls. MEMBASE: local copy of g_mem used by LD32/ST32/... The build-time switches RC_NORESTRICT,
   RC_GLOBALMEM and RC_NOPSQINLINE (e.g. -DRC_NORESTRICT in CMAKE_C_FLAGS) restore the previous code generation. */
#ifndef RC_NORESTRICT
#define RC_RESTRICT restrict
#else
#define RC_RESTRICT
#endif
#ifndef RC_GLOBALMEM
#define MEMBASE uint8_t*const RCM=g_mem
#else
#define MEMBASE (void)0
#define RCM g_mem
#endif
#define LD32(a) ld32b(RCM,a)
#define LD16(a) ld16b(RCM,a)
#define LD8(a) ld8b(RCM,a)
#define ST32(a,v) st32b(RCM,a,v)
#define ST16(a,v) st16b(RCM,a,v)
#define ST8(a,v) st8b(RCM,a,v)
#define DCBZ32(a) dcbz32b(RCM,a)
#define LDF32(a) ldf32b(RCM,a)
#define LDF64(a) ldf64b(RCM,a)
#define STF32(a,f) stf32b(RCM,a,f)
#define STF64(a,d) stf64b(RCM,a,d)
/* psq_l/psq_st: inline the float (unquantized) case, which runtime.c ldq/stq handle as plain 32-bit float loads/stores for
   GQR types 0-3; integer types 4-7 go to the out-of-line quantizer. ea is always a local variable in generated code. */
#ifndef RC_NOPSQINLINE
#define PSQ_LD(c,fd,ea,w,i) do{if(!((c)->gqr[i]&0x40000u)){double t0_=LDF32(ea);(c)->f[fd].ps0=t0_;(c)->f[fd].ps1=(w)?1.0:LDF32((ea)+4);}\
 else psq_ld(c,fd,ea,w,i);}while(0)
#define PSQ_ST(c,fs,ea,w,i) do{if(!((c)->gqr[i]&4u)){STF32(ea,(float)(c)->f[fs].ps0);if(!(w))STF32((ea)+4,(float)(c)->f[fs].ps1);}\
 else psq_st(c,fs,ea,w,i);}while(0)
#else
#define PSQ_LD psq_ld
#define PSQ_ST psq_st
#endif
void rt_call(Ctx*c,uint32_t addr);void rt_callx(Ctx*c,uint32_t addr,uint32_t site);
void rt_fallthrough(Ctx*c,uint32_t addr);
void rt_unimpl(Ctx*c,uint32_t addr,uint32_t w);
extern volatile int g_irq;void rt_poll(Ctx*c);void os_set_dec(uint32_t v);uint32_t os_get_dec(void);
extern volatile int g_det;extern uint64_t g_vt,g_vt_evt;
/* det mode: virtual time ticks per POLL (back-edge). 1 = the rate the rollback/netplay work was validated with (a fight frame
   fits well inside one virtual VI); every machine in a session must use the same value. */
#define VT_K 1
#define POLL if(__builtin_expect(g_irq|(g_det&&(g_vt+=VT_K)>=g_vt_evt),0))rt_poll(c)
void rt_sc(Ctx*c);void rt_rfi(Ctx*c);
uint32_t rt_mftb(Ctx*c,int spr);
uint32_t rt_mfspr(Ctx*c,int spr);
void rt_mtspr(Ctx*c,int spr,uint32_t v);
#include "funcs.h"
