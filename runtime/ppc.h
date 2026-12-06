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
/* rollback dirty tracking: one byte per 4KB physical page (MEM1 0x00000000-, MEM2 0x10000000-; cached/uncached mirrors share). */
extern uint8_t g_dirty[0x20000];
#define DIRTY(a) (g_dirty[((uint32_t)(a)&0x1FFFFFFFu)>>12]=1)
#define DIRTYN(a,n) (DIRTY(a),DIRTY((uint32_t)(a)+(n)-1))   /* n <= 4096 only: marks the first and last page */
static inline void dirty_range(uint32_t a,uint32_t n){if(!n)return;uint32_t p=(a&0x1FFFFFFFu)>>12,e=((a+n-1)&0x1FFFFFFFu)>>12;for(;p<=e;p++)g_dirty[p]=1;}  /* any length (DMA, file/disc reads) */
static inline uint32_t ld32(uint32_t a){if(ISIO(a))return mmio_r(a,4);uint32_t v;memcpy(&v,MP(a),4);return __builtin_bswap32(v);}
static inline uint32_t ld16(uint32_t a){if(ISIO(a))return mmio_r(a,2);uint16_t v;memcpy(&v,MP(a),2);return __builtin_bswap16(v);}
static inline uint32_t ld8(uint32_t a){if(ISIO(a))return mmio_r(a,1);return *MP(a);}
static inline void st32(uint32_t a,uint32_t v){if(ISIO(a)){mmio_w(a,v,4);return;}DIRTYN(a,4);v=__builtin_bswap32(v);memcpy(MP(a),&v,4);}
static inline void st16(uint32_t a,uint32_t v){if(ISIO(a)){mmio_w(a,v,2);return;}DIRTYN(a,2);uint16_t x=__builtin_bswap16((uint16_t)v);memcpy(MP(a),&x,2);}
static inline void st8(uint32_t a,uint32_t v){if(ISIO(a)){mmio_w(a,v,1);return;}DIRTY(a);*MP(a)=(uint8_t)v;}
static inline void dcbz32(uint32_t a){a&=~31u;DIRTY(a);memset(MP(a),0,32);}
static inline uint64_t fbits(double d){uint64_t u;memcpy(&u,&d,8);return u;}
static inline double bitsf(uint64_t u){double d;memcpy(&d,&u,8);return d;}
static inline double ldf32(uint32_t a){uint32_t u=ld32(a);float f;memcpy(&f,&u,4);return f;}
static inline double ldf64(uint32_t a){uint64_t u;memcpy(&u,MP(a),8);return bitsf(__builtin_bswap64(u));}
static inline void stf32(uint32_t a,float f){uint32_t u;memcpy(&u,&f,4);st32(a,u);}
static inline void stf64(uint32_t a,double d){uint64_t u=__builtin_bswap64(fbits(d));DIRTYN(a,8);memcpy(MP(a),&u,8);}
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
void rt_call(Ctx*c,uint32_t addr);void rt_callx(Ctx*c,uint32_t addr,uint32_t site);
void rt_fallthrough(Ctx*c,uint32_t addr);
void rt_unimpl(Ctx*c,uint32_t addr,uint32_t w);
extern volatile int g_irq;void rt_poll(Ctx*c);void os_set_dec(uint32_t v);uint32_t os_get_dec(void);
#define POLL if(__builtin_expect(g_irq,0))rt_poll(c)
void rt_sc(Ctx*c);void rt_rfi(Ctx*c);
uint32_t rt_mftb(Ctx*c,int spr);
uint32_t rt_mfspr(Ctx*c,int spr);
void rt_mtspr(Ctx*c,int spr,uint32_t v);
#include "funcs.h"
