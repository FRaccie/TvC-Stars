#include "ppc.h"
#include "region.h"
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
uint8_t*g_mem;volatile uint32_t g_lastfn;
static uint32_t w_addr;static int w_hits;
static void w_arm(void){DWORD o;VirtualProtect(MP(w_addr),1,PAGE_READWRITE|PAGE_GUARD,&o);}
static DWORD g_cpu_tid; /* only the guest CPU thread: GL drivers raise and handle their own AVs on other threads */
static LONG WINAPI veh(EXCEPTION_POINTERS*e){
 if(w_addr&&e->ExceptionRecord->ExceptionCode==0x80000001u){uint64_t a=e->ExceptionRecord->ExceptionInformation[1];uint32_t g=(uint32_t)(a-(uint64_t)g_mem);
  if(e->ExceptionRecord->ExceptionInformation[0]==1&&g>=w_addr&&g<w_addr+24&&w_hits<40){extern Ctx*g_curc;w_hits++;fprintf(stderr,"[watch] write %08X in f_%08X lr=%08X\n",g,g_lastfn,g_curc?g_curc->lr:0);if(g==w_addr&&g_curc){{extern int g_curfi;fprintf(stderr,"  fiber=%d sp=%08X regs:",g_curfi,g_curc->r[1]);}for(int i=0;i<13;i++)fprintf(stderr," %08X",g_curc->r[i]);fprintf(stderr," | r29-31 %08X %08X %08X\n",g_curc->r[29],g_curc->r[30],g_curc->r[31]);uint32_t sp=g_curc->r[1];fprintf(stderr,"  stk:");for(int i=0;i<10;i++){sp=ld32(sp);if(sp<0x80000000u||sp>=0x94000000u)break;fprintf(stderr," %08X",ld32(sp+4));}fprintf(stderr,"\n");}}
  e->ContextRecord->EFlags|=0x100;return EXCEPTION_CONTINUE_EXECUTION;}
 if(w_addr&&e->ExceptionRecord->ExceptionCode==EXCEPTION_SINGLE_STEP){w_arm();return EXCEPTION_CONTINUE_EXECUTION;}
if(e->ExceptionRecord->ExceptionCode==EXCEPTION_ACCESS_VIOLATION&&GetCurrentThreadId()==g_cpu_tid){uint64_t a=e->ExceptionRecord->ExceptionInformation[1];
 fprintf(stderr,"ACCESS VIOLATION guest=%08X (%s) in f_%08X\n",(uint32_t)(a-(uint64_t)g_mem),e->ExceptionRecord->ExceptionInformation[0]?"write":"read",g_lastfn);{void os_dump(void);os_dump();extern Ctx*g_curc;if(g_curc){Ctx*q=g_curc;fprintf(stderr,"r3=%08X r4=%08X r5=%08X r30=%08X r31=%08X lr=%08X\n",q->r[3],q->r[4],q->r[5],q->r[30],q->r[31],q->lr);}}fflush(stderr);ExitProcess(2);}return EXCEPTION_CONTINUE_SEARCH;}
extern const FnEntry g_fn_table[];extern const unsigned g_fn_count;
static uint32_t g_spr[1024];uint32_t*rt_spr_regs(void){return g_spr;}
static void fatal(const char*m,uint32_t a){fprintf(stderr,"FATAL: %s %08X\n",m,a);fflush(stderr);exit(1);}
static Fn rt_lookup_bs(uint32_t a){unsigned lo=0,hi=g_fn_count;while(lo<hi){unsigned m=(lo+hi)/2;if(g_fn_table[m].addr<a)lo=m+1;else hi=m;}
 return (lo<g_fn_count&&g_fn_table[lo].addr==a)?g_fn_table[lo].fn:0;}
/* indirect calls (bctrl/blrl: virtual calls, task callbacks) resolve through a direct-mapped table, one slot per code word
   between the first and the last function start (~8 MB reserved, only touched pages get committed) */
static Fn*fn_map;static uint32_t fn_lo,fn_n;
static void fn_map_init(void){fn_lo=g_fn_table[0].addr;fn_n=((g_fn_table[g_fn_count-1].addr-fn_lo)>>2)+1;fn_map=calloc(fn_n,sizeof(Fn));
 if(!fn_map){fn_n=0;return;}for(unsigned i=0;i<g_fn_count;i++)fn_map[(g_fn_table[i].addr-fn_lo)>>2]=g_fn_table[i].fn;}
Fn rt_lookup(uint32_t a){
#ifndef RT_LOOKUP_BSEARCH
 if(__builtin_expect(!fn_map,0))fn_map_init();uint32_t d=a-fn_lo;if(!(d&3)&&(d>>2)<fn_n)return fn_map[d>>2];
#endif
 return rt_lookup_bs(a);}
void rt_call(Ctx*c,uint32_t a){Fn f=rt_lookup(a);if(!f){fprintf(stderr,"in f_%08X lr=%08X ",g_lastfn,c->lr);fatal("call to unknown address",a);}f(c);}
void rt_callx(Ctx*c,uint32_t a,uint32_t site){Fn f=rt_lookup(a);if(!f){fprintf(stderr,"site %08X r13=%08X r3=%08X ",site,c->r[13],c->r[3]);fatal("indirect call to unknown address",a);}f(c);}
void rt_fallthrough(Ctx*c,uint32_t a){rt_call(c,a);}
void rt_unimpl(Ctx*c,uint32_t a,uint32_t w){(void)c;fprintf(stderr,"unimpl insn %08X @",w);fatal("",a);}
void rt_sc(Ctx*c){(void)c;}
void rt_rfi(Ctx*c){uint32_t t=g_spr[26]|0x80000000u;c->msr=g_spr[27];if(t==(c->lr|0x80000000u))return;rt_call(c,t);}
#include "det.h"
/* det mode: a TBL read advances virtual time by one tick (spin-waits on mftb make progress), TBU does not */
uint32_t rt_mftb(Ctx*c,int spr){(void)c;uint64_t rt_gtb(void);uint64_t tb=g_det&&spr!=269?det_mftb():rt_gtb();return spr==269?(uint32_t)(tb>>32):(uint32_t)tb;}
uint32_t rt_mfspr(Ctx*c,int s){(void)c;if(s==920)return g_spr[920]&~0x0F000000u;return g_spr[s&1023];}
void rt_mtspr(Ctx*c,int s,uint32_t v){(void)c;if(s==923&&(v&2)){uint32_t u=g_spr[922],mem=(u&0xFFFFFFE0u),lc=(v&0xFFFFFFE0u),n=((u&31)<<2)|((v>>2)&3);if(!n)n=128;uint8_t*m=MP((mem&0x1FFFFFFFu)|0x80000000u),*l=MP(0xE0000000u|(lc&0x3FFF));if(v&0x10)memcpy(l,m,n*32);else{dirty_range((mem&0x1FFFFFFFu)|0x80000000u,n*32);memcpy(m,l,n*32);}v&=~2u;}g_spr[s&1023]=v;}
/* paired-single quantization (GQR) */
static const float dq[64]={1,1.0f/2,1.0f/4,1.0f/8,1.0f/16,1.0f/32,1.0f/64,1.0f/128,1.0f/256,1.0f/512,1.0f/1024,1.0f/2048,1.0f/4096,1.0f/8192,1.0f/16384,1.0f/32768,
 1.0f/65536,1.0f/131072,1.0f/262144,1.0f/524288,1.0f/1048576,1.0f/2097152,1.0f/4194304,1.0f/8388608,1.0f/16777216,1.0f/33554432,1.0f/67108864,1.0f/134217728,1.0f/268435456,1.0f/536870912,1.0f/1073741824,1.0f/2147483648.0f,
 4294967296.0f,2147483648.0f,1073741824,536870912,268435456,134217728,67108864,33554432,16777216,8388608,4194304,2097152,1048576,524288,262144,131072,65536,32768,16384,8192,4096,2048,1024,512,256,128,64,32,16,8,4,2};
static double ldq(uint32_t ea,int t,int sc){switch(t){case 4:return (float)(uint8_t)ld8(ea)*dq[sc];case 5:return (float)(uint16_t)ld16(ea)*dq[sc];
 case 6:return (float)(int8_t)ld8(ea)*dq[sc];case 7:return (float)(int16_t)ld16(ea)*dq[sc];default:return ldf32(ea);}}
void psq_ld(Ctx*c,int fd,uint32_t ea,int w,int i){uint32_t g=c->gqr[i];int t=(g>>16)&7,sc=(g>>24)&63;int sz=(t==4||t==6)?1:(t==5||t==7)?2:4;
 c->f[fd].ps0=ldq(ea,t,sc);c->f[fd].ps1=w?1.0:ldq(ea+sz,t,sc);}
static void stq(uint32_t ea,int t,int sc,double v){float f=(float)v*(t>=4?(1.0f/dq[sc]):1.0f);
 switch(t){case 4:st8(ea,f<0?0:f>255?255:(uint8_t)f);break;case 5:st16(ea,f<0?0:f>65535?65535:(uint16_t)f);break;
 case 6:st8(ea,(uint8_t)(int8_t)(f<-128?-128:f>127?127:f));break;case 7:st16(ea,(uint16_t)(int16_t)(f<-32768?-32768:f>32767?32767:f));break;default:stf32(ea,(float)v);}}
void psq_st(Ctx*c,int fs,uint32_t ea,int w,int i){uint32_t g=c->gqr[i];int t=g&7,sc=(g>>8)&63;int sz=(t==4||t==6)?1:(t==5||t==7)?2:4;
 stq(ea,t,sc,c->f[fs].ps0);if(!w)stq(ea+sz,t,sc,c->f[fs].ps1);}
/* memory + DOL loading */
typedef PVOID(WINAPI*VA2)(HANDLE,PVOID,SIZE_T,ULONG,ULONG,void*,ULONG);
typedef PVOID(WINAPI*MV3)(HANDLE,HANDLE,PVOID,ULONG64,SIZE_T,ULONG,ULONG,void*,ULONG);
static void map_region(MV3 mv,uint32_t gaddr,HANDLE sec,uint32_t size){
 if(!VirtualFree(g_mem+gaddr,size,MEM_RELEASE|0x00000002/*MEM_PRESERVE_PLACEHOLDER*/))fatal("split placeholder",gaddr);
 if(!mv(sec,GetCurrentProcess(),g_mem+gaddr,0,size,0x00004000/*MEM_REPLACE_PLACEHOLDER*/,PAGE_READWRITE,0,0))fatal("map view",gaddr);}
static void mem_init(void){HMODULE k=LoadLibraryA("kernelbase.dll");VA2 va2=(VA2)GetProcAddress(k,"VirtualAlloc2");MV3 mv3=(MV3)GetProcAddress(k,"MapViewOfFile3");
 if(!va2||!mv3)fatal("need Windows 10 1803+",0);
 g_mem=va2(0,0,0x100000000ull,MEM_RESERVE|0x00040000/*MEM_RESERVE_PLACEHOLDER*/,PAGE_NOACCESS,0,0);if(!g_mem)fatal("reserve",0);
 struct{uint32_t a,b,size;}R[]={{0x80000000u,0xC0000000u,0x01800000},{0x90000000u,0xD0000000u,0x04000000},{0xCC000000u,0,0x01010000},{0xE0000000u,0,0x4000},{0,0,0x01800000}};
 HANDLE mem1=0;
 for(int i=0;i<5;i++){HANDLE h=(i==4)?mem1:CreateFileMappingA(INVALID_HANDLE_VALUE,0,PAGE_READWRITE,0,R[i].size,0);if(i==0)mem1=h;
  map_region(mv3,R[i].a,h,R[i].size);if(R[i].b)map_region(mv3,R[i].b,h,R[i].size);}}
static uint32_t be(const uint8_t*p){return (uint32_t)p[0]<<24|p[1]<<16|p[2]<<8|p[3];}
static uint32_t load_dol(const char*path){FILE*f=fopen(path,"rb");if(!f)fatal("cannot open main.dol",0);fseek(f,0,SEEK_END);long n=ftell(f);fseek(f,0,SEEK_SET);
 uint8_t*d=malloc(n);fread(d,1,n,f);fclose(f);memset(MP(be(d+216)),0,be(d+220));for(int i=0;i<18;i++){uint32_t o=be(d+i*4),a=be(d+72+i*4),s=be(d+144+i*4);if(s)memcpy(MP(a),d+o,s);}
uint32_t e=be(d+224);free(d);return e;}
Ctx*g_mainc;extern uint32_t g_dec_sets,g_dec_fires;extern uint32_t g_wgp_bytes,g_frames,g_draws;extern Ctx*g_curc;extern int g_curfi;uint32_t hw_intsr(void);uint32_t g_ipc_ctrl_dbg(void);
static DWORD WINAPI wd(LPVOID p){(void)p;static uint32_t ka[4096],kn[4096];for(;;){memset(ka,0,sizeof ka);memset(kn,0,sizeof kn);
 for(int t=0;t<2000;t++){Sleep(1);{static int ml=-1;static uint32_t lm=~0u,ls=~0u;if(ml<0)ml=getenv("TVC_MODELOG")!=0;if(ml&&g_frames){uint32_t m=ld32(g_region->mode+0x14),s=ld32(g_region->mode+0x18);if(m!=lm||s!=ls){lm=m;ls=s;fprintf(stderr,"[mode] %u/%u frames=%u\n",m,s,g_frames);}}}uint32_t f=(getenv("WD_LR")&&g_curc)?g_curc->lr:g_lastfn,h=(f*2654435761u)>>20;for(int j=0;j<4096;j++){uint32_t k=(h+j)&4095;if(ka[k]==f||!ka[k]){ka[k]=f;kn[k]++;break;}}}
 {extern HANDLE g_cpu_th;static ULONGLONG lc;static DWORD lw;ULONG64 cy;FILETIME a1,a2,k,u;GetThreadTimes(g_cpu_th,&a1,&a2,&k,&u);ULONGLONG c=((ULONGLONG)u.dwHighDateTime<<32|u.dwLowDateTime)+((ULONGLONG)k.dwHighDateTime<<32|k.dwLowDateTime);DWORD w=GetTickCount();if(lw){static ULONGLONG lp;FILETIME b1,b2,pk,pu;GetProcessTimes(GetCurrentProcess(),&b1,&b2,&pk,&pu);ULONGLONG pc=((ULONGLONG)pu.dwHighDateTime<<32|pu.dwLowDateTime)+((ULONGLONG)pk.dwHighDateTime<<32|pk.dwLowDateTime);fprintf(stderr,"[cpu] busy %.0f%% process %.0f%%\n",(c-lc)/100.0/(double)(w-lw),(pc-lp)/100.0/(double)(w-lw));lp=pc;}lc=c;lw=w;(void)cy;}{void ipc_dump(void);ipc_dump();void os_dec_dump(void);if(getenv("TVC_DECLOG"))os_dec_dump();}{uint64_t gx_backlog(void);extern uint32_t g_npresent,g_dl_hit,g_dl_miss,g_gx_forced,nvt;{extern volatile uint32_t g_au_under,g_au_drop,g_au_push;static uint32_t lu,ld,lp;fprintf(stderr,"[au] pushed %u underrun %u dropped %u\n",g_au_push-lp,g_au_under-lu,g_au_drop-ld);lu=g_au_under;ld=g_au_drop;lp=g_au_push;}fprintf(stderr,"[wd] vktex %u forced %u dl copy %u/%u gx backlog %lluKB presents %u\n",nvt,g_gx_forced,g_dl_hit,g_dl_miss,(unsigned long long)(gx_backlog()>>10),g_npresent);}fprintf(stderr,"[wd] fiber %d lr=%08X intsr=%X ipc=%X gx=%uKB frames=%u draws=%u dec=%u/%u top:",g_curfi,g_curc?g_curc->lr:0,hw_intsr(),g_ipc_ctrl_dbg(),g_wgp_bytes>>10,g_frames,g_draws,g_dec_sets,g_dec_fires);
 {static int nt=-1;if(nt<0){const char*e=getenv("WD_TOP");nt=e?atoi(e):6;}for(int r=0;r<nt;r++){int bi=0;for(int k=1;k<4096;k++)if(kn[k]>kn[bi])bi=k;if(!kn[bi])break;fprintf(stderr," %08X:%u",ka[bi],kn[bi]);kn[bi]=0;}}fprintf(stderr,"\n");if(getenv("TVC_DUMP")){void os_dump(void);os_dump();extern Ctx*g_curc;if(g_curc){Ctx*q=g_curc;fprintf(stderr,"r3=%08X r4=%08X r5=%08X r30=%08X r31=%08X lr=%08X\n",q->r[3],q->r[4],q->r[5],q->r[30],q->r[31],q->lr);}}}}
static uint32_t load_file(const char*dir,const char*name,uint32_t addr){char p[1024];snprintf(p,sizeof p,"%s/%s",dir,name);FILE*f=fopen(p,"rb");if(!f)fatal(name,0);
 fseek(f,0,SEEK_END);long n=ftell(f);fseek(f,0,SEEK_SET);fread(MP(addr),1,n,f);fclose(f);return (uint32_t)n;}
static void setup_lowmem(const char*sys){
 load_file(sys,"boot.bin",0x80000000u);memset(MP(0x80000020u),0,0xE0);
 /* FST below bi2.bin (0x817FE000). PAL/NTSC-U FSTs fit in 0x6000 bytes at 0x817F8000; a bigger one (NTSC-J: 0x79F0) moves down and ArenaHi follows */
 uint32_t fst=0x817F8000u,fsz;{char p[1024];snprintf(p,sizeof p,"%s/fst.bin",sys);FILE*f=fopen(p,"rb");if(f){fseek(f,0,SEEK_END);long n=ftell(f);fclose(f);if(fst+(uint32_t)n>0x817FE000u)fst=(0x817FE000u-(uint32_t)n)&~0x1Fu;}}
 fsz=load_file(sys,"fst.bin",fst);load_file(sys,"bi2.bin",0x817FE000u);
 static const uint32_t kv[][2]={{0x80000018,0x5D1C9EA3},{0x80000020,0x0D15EA5E},{0x80000024,1},{0x80000028,0x01800000},{0x8000002C,0x23},
  {0x80000030,0},{0x80000034,0x817F8000},{0x800000CC,1},{0x800000F0,0x01800000},{0x800000F4,0x817FE000},{0x800000F8,0x0E7BE2C0},{0x800000FC,0x2B73A840},
  {0x80003100,0x01800000},{0x80003104,0x01800000},{0x80003108,0x01800000},{0x8000310C,0},{0x80003110,0x817F8000},{0x80003118,0x04000000},{0x8000311C,0x04000000},
  {0x80003120,0x93600000},{0x80003124,0x90000800},{0x80003128,0x935E0000},{0x80003130,0x935E0000},{0x80003134,0x93600000},{0x80003138,0x11},
  {0x80003140,0x00371F07},{0x80003144,0x00062507},{0x80003158,0x0000FF16},{0x8000315C,0x80000000},{0x80003188,0x00371F07}};
 for(unsigned i=0;i<sizeof kv/sizeof kv[0];i++)st32(kv[i][0],kv[i][1]);
 st32(0x80000034,fst);st32(0x80003110,fst);   /* ArenaHi / MEM1 arena end = FST start */
 st32(0x80000038,fst);st32(0x8000003C,fsz);memcpy(MP(0x80003180u),MP(0x80000000u),4);region_init();st32(0x800000CC,g_region->tv_format);}
/* scheduling: the guest CPU and GX threads join MMCSS "Games" and the process runs above normal, so background apps
   (browser, animated wallpaper) do not push frames past the VI. TVC_NOPRIO disables. */
void rt_game_prio(int proc){if(getenv("TVC_NOPRIO"))return;if(proc)SetPriorityClass(GetCurrentProcess(),ABOVE_NORMAL_PRIORITY_CLASS);
 typedef HANDLE(WINAPI*AV)(const char*,DWORD*);static AV av;static int ld;if(!ld){ld=1;HMODULE m=LoadLibraryA("avrt.dll");if(m)av=(AV)GetProcAddress(m,"AvSetMmThreadCharacteristicsA");}
 DWORD ix=0;if(av)av("Games",&ix);}
/* ask hybrid-GPU systems for the dedicated GPU (NVIDIA Optimus / AMD switchable) */
__declspec(dllexport) DWORD NvOptimusEnablement=1;__declspec(dllexport) int AmdPowerXpressRequestHighPerformance=1;
/* Windows per-app graphics preference = high performance; relaunch once if it was just set */
static void gpu_pref(void){if(getenv("TVC_NOGPUPREF")||getenv("TVC_GPUREL"))return;wchar_t exe[1024];if(!GetModuleFileNameW(0,exe,1024))return;
 const wchar_t*key=L"Software\\Microsoft\\DirectX\\UserGpuPreferences";wchar_t cur[256];DWORD sz=sizeof cur;
 if(RegGetValueW(HKEY_CURRENT_USER,key,exe,RRF_RT_REG_SZ,0,cur,&sz)==ERROR_SUCCESS&&wcsstr(cur,L"GpuPreference=2;"))return;
 const wchar_t*v=L"GpuPreference=2;";if(RegSetKeyValueW(HKEY_CURRENT_USER,key,exe,REG_SZ,v,(DWORD)((wcslen(v)+1)*2))!=ERROR_SUCCESS)return;
 fprintf(stderr,"[gpu] preferencia de alto rendimiento guardada, reiniciando\n");SetEnvironmentVariableA("TVC_GPUREL","1");
 STARTUPINFOW si={sizeof si};si.dwFlags=STARTF_USESTDHANDLES;si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);si.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
 PROCESS_INFORMATION pi;if(!CreateProcessW(exe,GetCommandLineW(),0,0,TRUE,0,0,0,&si,&pi))return;WaitForSingleObject(pi.hProcess,INFINITE);DWORD rc=0;GetExitCodeProcess(pi.hProcess,&rc);ExitProcess(rc);}
/* RE aid (TVC_MODELOG=1): log changes of the top-level scene mode/submode to modelog.txt (PAL 800DE144 dispatcher, struct at 80478580; region.c mode) */
static DWORD WINAPI modelog(LPVOID p){(void)p;FILE*f=fopen("modelog.txt","w");if(!f)return 0;uint32_t lm=~0u,ls=~0u;DWORD t0=GetTickCount();
 for(;;){Sleep(5);uint32_t m=ld32(g_region->mode+0x14),s=ld32(g_region->mode+0x18);if(m!=lm||s!=ls){fprintf(f,"%8.3fs frame %6u  mode %d  sub %d\n",(GetTickCount()-t0)/1000.0,g_frames,(int32_t)m,(int32_t)s);fflush(f);lm=m;ls=s;}}}
/* RE aid (build with TVC_FRAMEPROF_BUILD=1, run with TVC_FRAMEPROF=1): per call site in the scene runner's frame loop,
   average GX FIFO bytes, draw calls and time per fight frame (mode 2). Writes frameprof.txt every 300 fight frames. */
uint64_t rt_tb(void);
void rt_prof_call(Ctx*c,uint32_t site,uint32_t callee,Fn f){static int on=-1;if(on<0){const char*e=getenv("TVC_FRAMEPROF");on=e?(atoi(e)==2?2:1):0;}
 extern int g_resim;if(!on||ld32(0x80478594u)!=2||(on==2&&!g_resim)){f(c);return;}   /* TVC_FRAMEPROF=2: rollback resim frames only */
 static struct{uint32_t site,callee,n;uint64_t bytes,draws,tb;}t[128];static int nt;static uint32_t frames;
 uint32_t b0=g_wgp_bytes,d0=g_draws;uint64_t t0=rt_tb();f(c);uint64_t dt=rt_tb()-t0;
 int i=0;while(i<nt&&t[i].site!=site)i++;if(i==nt){if(nt==128)return;t[nt].site=site;t[nt].callee=callee;nt++;}
 t[i].n++;t[i].bytes+=(uint32_t)(g_wgp_bytes-b0);t[i].draws+=(uint32_t)(g_draws-d0);t[i].tb+=dt;
 if(site==0x800751D0u&&++frames%(on==2?24:300)==0){FILE*o=fopen("frameprof.txt","w");if(!o)return;
  fprintf(o,"fight frames: %u   (per-frame averages over calls made while mode==2)\n  site      callee      calls/frame  GX bytes  draws     usec\n",frames);
  for(int k=0;k<nt;k++){double fr=(double)frames;fprintf(o,"  %08X  f_%08X  %11.2f  %8.0f  %5.1f  %7.1f\n",t[k].site,t[k].callee,t[k].n/fr,t[k].bytes/fr,t[k].draws/fr,t[k].tb/fr/60.75);}
  fclose(o);}}
#ifdef TVC_PGO_GEN
/* instrumented build (cmake -DTVC_PGO=gen): the game ends with ExitProcess/TerminateProcess, which skip the atexit profile
   writer, so tvc-<pid>.profraw is rewritten with the counters so far every 5 s (merge them with llvm-profdata) */
void __llvm_profile_set_filename(const char*);int __llvm_profile_write_file(void);
static DWORD WINAPI pgo_writer(LPVOID p){(void)p;for(;;){Sleep(5000);__llvm_profile_write_file();}}
#endif
/* The disc's sys folder. Play.bat passes it; with no argument (tvc.exe started by double-click or from a shortcut) look
   where Play.bat looks, next to tvc.exe: game\DATA\sys, then juego\DATA\sys, and run from that folder as Play.bat does;
   else the old sys\ in the current folder. Missing main.dol: a message box naming the places looked at (and the log line). */
static wchar_t g_sys_tried[3][MAX_PATH+32];static int g_sys_ntried;
static void sys_tried(const wchar_t*dir){wchar_t p[MAX_PATH+32],f[MAX_PATH+32];_snwprintf(p,MAX_PATH+32,L"%ls\\main.dol",dir);p[MAX_PATH+31]=0;
 if(!GetFullPathNameW(p,MAX_PATH+32,f,0))wcscpy(f,p);if(g_sys_ntried<3)wcscpy(g_sys_tried[g_sys_ntried++],f);}
static const char*find_sys(int argc,char**argv){
 if(argc>1){wchar_t w[MAX_PATH];if(MultiByteToWideChar(CP_ACP,0,argv[1],-1,w,MAX_PATH))sys_tried(w);return argv[1];}
 wchar_t d[MAX_PATH];DWORD n=GetModuleFileNameW(0,d,MAX_PATH);wchar_t*s=n&&n<MAX_PATH?wcsrchr(d,L'\\'):0;
 if(s){*s=0;static const wchar_t*const cw[2]={L"game\\DATA\\sys",L"juego\\DATA\\sys"};static const char*const ca[2]={"game/DATA/sys","juego/DATA/sys"};
  for(int i=0;i<2;i++){wchar_t p[MAX_PATH+32];_snwprintf(p,MAX_PATH+32,L"%ls\\%ls",d,cw[i]);p[MAX_PATH+31]=0;sys_tried(p);
   if(GetFileAttributesW(g_sys_tried[g_sys_ntried-1])!=INVALID_FILE_ATTRIBUTES&&SetCurrentDirectoryW(d))return ca[i];}}
 sys_tried(L"sys");return "sys";}
static void no_main_dol(void){fprintf(stderr,"FATAL: cannot open main.dol %08X\n",0);
 wchar_t m[2048];int k=_snwprintf(m,2048,L"TvC Stars cannot find the game data (main.dol).\n\nLooked for:\n");
 for(int i=0;i<g_sys_ntried&&k>0&&k<2048;i++){fprintf(stderr,"  looked for %ls\n",g_sys_tried[i]);int r=_snwprintf(m+k,2048-k,L"  %ls\n",g_sys_tried[i]);k=r<0?2048:k+r;}
 if(k>0&&k<2048)_snwprintf(m+k,2048-k,L"\nStart the game with Play.bat (TvC Ember: Play_TvC_Ember.bat or the launcher), or reinstall: the extracted game data goes in game\\DATA next to tvc.exe.");
 m[2047]=0;fflush(stderr);MessageBoxW(0,m,L"TvC Stars",MB_ICONERROR);exit(1);}
HANDLE g_cpu_th;int main(int argc,char**argv){const char*sys=find_sys(argc,argv);{HANDLE e=GetStdHandle(STD_ERROR_HANDLE);DWORD t=e&&e!=INVALID_HANDLE_VALUE?GetFileType(e):0;if(t!=FILE_TYPE_DISK&&t!=FILE_TYPE_PIPE&&freopen("ultimo_log.txt","w",stderr))setvbuf(stderr,0,_IOLBF,1024);}   /* always keep a log (freezes/crashes reported by players) */
#ifdef TVC_PGO_GEN
 __llvm_profile_set_filename("tvc-%p.profraw");CreateThread(0,0,pgo_writer,0,0,0);
#endif
gpu_pref();{struct{ULONG v,mask,state;}s={1,0x1|0x4,0};/* EXECUTION_SPEED|IGNORE_TIMER_RESOLUTION: never throttle */
 typedef BOOL(WINAPI*SPI)(HANDLE,int,void*,DWORD);SPI f=(SPI)(void*)GetProcAddress(GetModuleHandleA("kernel32.dll"),"SetProcessInformation");if(f&&!f(GetCurrentProcess(),4/*ProcessPowerThrottling*/,&s,sizeof s))fprintf(stderr,"[os] power throttling opt-out failed\n");}
 {const char*e=getenv("TVC_ERRLOG");if(e&&*e)freopen(e,"w",stderr);}   /* stderr to a file without a redirecting parent (test launchers) */{void hr_init(void);hr_init();}g_cpu_tid=GetCurrentThreadId();rt_game_prio(1);DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&g_cpu_th,0,0,DUPLICATE_SAME_ACCESS);CreateThread(0,0,wd,0,0,0);setvbuf(stdout,0,_IONBF,0);AddVectoredExceptionHandler(1,veh);mem_init();char dp[1024];snprintf(dp,sizeof dp,"%s/main.dol",sys);if(GetFileAttributesA(dp)==INVALID_FILE_ATTRIBUTES)no_main_dol();uint32_t e=load_dol(dp);setup_lowmem(sys);if(getenv("TVC_MODELOG"))CreateThread(0,0,modelog,0,0,0);{const char*w=getenv("TVC_WATCH");if(w){w_addr=(uint32_t)strtoul(w,0,16);w_arm();}}
 void os_init(void);void os_set_main_ctx(Ctx*);void ios_init(const char*);char root[1024];snprintf(root,sizeof root,"%s/..",sys);{void cfg_load(void);cfg_load();}{int net_init(int,char**,const char*);net_init(argc,argv,root);}   /* online (--host/--join) sets TVC_DET=1: det_init comes after it */det_init();ios_init(root);os_init();{void si_init(void);si_init();void r_init(void);{void gx_start(void);gx_start();}}
 static Ctx c;memset(&c,0,sizeof c);os_set_main_ctx(&c);g_mainc=&c;printf("entry %08X, %u functions\n",e,g_fn_count);rt_call(&c,e);printf("returned from entry\n");return 0;}

/* OS idle loop (SelectThread, no runnable thread): instead of spinning a core at 100%, spin briefly then sleep until an
   interrupt source sets g_irq (timer thread ticks every 1 ms, other sources wake us with WakeByAddressSingle). */
#include <synchapi.h>
uint64_t rt_tb(void);
void rt_idle(void){if(g_det){det_idle();return;}static int off=-1;if(off<0)off=getenv("TVC_NOIDLE")!=0;if(off)return;uint64_t t=rt_tb();
 while(!g_irq){if(rt_tb()-t<3000){YieldProcessor();continue;}int z=0;WaitOnAddress((volatile void*)&g_irq,&z,sizeof z,1);}}
void rt_wake(void){if(g_det)return;WakeByAddressSingle((void*)&g_irq);}   /* det: sources set g_irq on the CPU thread, rt_poll runs at the next POLL */
