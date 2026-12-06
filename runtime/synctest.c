/* GGPO-style rollback sync test (TVC_SYNCTEST=<depth>, needs TVC_DET=1). Called from state_frame_top at every frame top.
   Every frame: state_save() + checksum of the resulting state (guest RAM pages, incrementally re-hashed from the pages the save
   found changed, + the deterministic part of the misc snapshot: hw/si/gx/os/det statics, guest thread contexts, SPRs, MMIO).
   The first time a frame is reached its checksum (+ per-page hashes, changed page contents, misc bytes) is recorded.
   Rollback: state_load() an earlier frame; the game loop then resimulates "naturally" (the hook is reached again at each frame
   top) and every resimulated frame's checksum is compared with the first-pass record. Input replays because scripted input is a
   function of the virtual VI number (in DetState) and det_set_input overrides are part of the snapshot.
   Env:
     TVC_SYNCTEST=<d>        rollback depth (1..60). Fixed mode: after every new frame, roll back d frames (GGPO SyncTest).
     TVC_SYNCTEST_RANDOM=1   random mode: after a new frame, with probability 1/EVERY roll back a random depth 1..d.
     TVC_SYNCTEST_EVERY=<k>  fixed mode: roll back only every k-th new frame; random mode: probability 1/k (default 1).
     TVC_SYNCTEST_START=<n>  start after n frame tops (default: first frame top with mode==2, VS fight).
     TVC_SYNCTEST_CROSS=1    allow rollback across scene-loop boundaries (mode change / stack pointer change); default off.
     TVC_SYNCTEST_FULL=<n>   full RAM rehash every n new frames to catch guest RAM writes that bypass dirty tracking (300).
     TVC_SYNCTEST_VERIFYLOAD=1  full RAM rehash right after every load, compared with the recorded hashes of that frame.
     TVC_SYNCTEST_SEED=<n>   random seed.
     TVC_SYNCTEST_RESIM=1    resimulated frames run with g_resim set, as netplay resim frames do (renderer off; combine with
                             TVC_RESIMDRAW=1, the netplay default, or the skipped draws diverge).
     TVC_SYNCTEST_NPORDER=1  netplay order: the rollback is taken at the top of a new frame before that frame is saved (as
                             netplay.c step() does), so the load also undoes the pages written since the newest save.
   Output: synctest.txt (events, mismatches with byte dumps), synctest_cost.txt (cost summary, rewritten periodically). */
#include "ppc.h"
#include "state.h"
#include "det.h"
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

#define PG 4096u
#define NP (0x01800000u/PG+0x04000000u/PG)          /* tracked pages: MEM1 24 MB + MEM2 64 MB */
#define R 128                                        /* per-frame record ring (> STATE_SLOTS) */
#define MAXD 60
static inline uint32_t pidx(uint32_t a){a&=0x1FFFFFFFu;return a<0x01800000u?a>>12:0x01800000u/PG+((a-0x10000000u)>>12);}
static inline uint32_t paddr(uint32_t i){return i<0x01800000u/PG?0x80000000u+i*PG:0x90000000u+(i-0x01800000u/PG)*PG;}
static uint64_t hbytes(const uint8_t*p,size_t n){uint64_t a=0x9E3779B97F4A7C15ull,b=0xC2B2AE3D27D4EB4Full,c=0x165667B19E3779F9ull,d=0x27D4EB2F165667C5ull;size_t i=0;
 const uint64_t*w=(const uint64_t*)p;for(;i+4<=n/8;i+=4){a=(a^w[i])*0x100000001B3ull;b=(b^w[i+1])*0x100000001B3ull;c=(c^w[i+2])*0x100000001B3ull;d=(d^w[i+3])*0x100000001B3ull;}
 for(i*=8;i<n;i++)a=(a^p[i])*0x100000001B3ull;uint64_t h=a^(b*31)^(c*1031)^(d*65537)^n;h^=h>>31;h*=0x9E3779B97F4A7C15ull;return h^(h>>29);}
static inline uint64_t pmix(uint32_t i,uint64_t h){uint64_t x=h^((uint64_t)i*0xD6E8FEB86659FD93ull);x^=x>>32;x*=0x9E3779B97F4A7C15ull;return x^(x>>29);}
static double now_ms(void){static double k;LARGE_INTEGER q;if(!k){LARGE_INTEGER f;QueryPerformanceFrequency(&f);k=1000.0/f.QuadPart;}QueryPerformanceCounter(&q);return q.QuadPart*k;}

typedef struct{uint8_t*d;size_t n,cap;}Buf;
static void bput(Buf*b,const void*s,size_t n){if(b->n+n>b->cap){size_t c=b->cap?b->cap:65536;while(c<b->n+n)c*=2;b->d=realloc(b->d,c);b->cap=c;}memcpy(b->d+b->n,s,n);b->n+=n;}

typedef struct{int frame,id,first;uint64_t cs,ram,misc;uint32_t mode,sub,gsp;uint64_t hsp;uint32_t disc,nand,ipc_inflight;uint64_t vi;
 Buf misc_copy;Buf pages;   /* first pass: misc core bytes + (addr, 4 KB) of every page that changed at this save */
}Rec;
static Rec frec[R];
static uint64_t*Hc,*Hring[R],*Hfirst[R],tot,totring[R];   /* per-page hashes: current, per frame (any pass), first pass */
static int on=-1,depth,rnd,every=1,cross,full=300,verifyload,start=-1,resimflag,nporder,np_done=-1;static uint32_t seed=12345;
static int started,fm,maxf=-1,resim_left,rb_from,rb_to,rb_depth,rb_bad,boundary,hook_calls;
static FILE*o;static double t_last,t_load0;
/* stats */
static struct{uint64_t n;double sum,max;}sv,hs,fr,ld[MAXD+1],rs[MAXD+1];
static uint64_t n_rb,n_rb_m2,n_mis,n_mis_frames,n_m2_frames,n_frames,n_rb_disc,n_rb_ipc,n_rb_nand,n_mis_disc,n_ld_fail[4],n_nodirty,n_verify_bad,n_boundary_skip;
static int maxd_seen;
static void st(void*s_,double v){struct{uint64_t n;double sum,max;}*s=s_;s->n++;s->sum+=v;if(v>s->max)s->max=v;}
static uint32_t xr(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}

void state_newest_changed(void(*cb)(uint32_t addr));uint32_t state_newest_misc(const uint8_t**p);const char*state_misc_group(uint32_t off,uint32_t*goff);
extern uint32_t g_ios_ndisc,g_ios_nnand;uint32_t hw_ipc_inflight(void);

static Rec*cur_first;   /* when set, changed pages are copied into it */
static void on_changed(uint32_t a){uint32_t i=pidx(a);uint64_t h=hbytes(MP(a),PG);tot-=pmix(i,Hc[i]);Hc[i]=h;tot+=pmix(i,h);
 if(cur_first){bput(&cur_first->pages,&a,4);bput(&cur_first->pages,MP(a),PG);}}

/* OSPanic (8024361C) ends in the PPCHalt loop at 801CBFE8 with file/line/message still in r28/r30/r29: report it */
static DWORD WINAPI panic_watch(LPVOID p){(void)p;extern volatile uint32_t g_lastfn;extern Ctx*g_curc;int n=0;
 for(;;){Sleep(250);if(g_lastfn!=0x801CBFE8u){n=0;continue;}if(++n!=8)continue;Ctx*q=g_curc;if(!q||!o)continue;
  char f[96]={0},m[160]={0};uint32_t fa=q->r[28],ma=q->r[29];if(fa>=0x80000000u&&fa<0x81800000u)memcpy(f,MP(fa),95);if(ma>=0x80000000u&&ma<0x81800000u)memcpy(m,MP(ma),159);
  for(char*s=m;*s;s++)if(*s=='\n')*s=' ';
  fprintf(o,"OSPANIC (game halted) at synctest frame %d (maxf %d, resim_left %d, last rollback %d -> %d): %s:%u: %s | r6..r8 %08X %08X %08X\n  bt:",fm,maxf,resim_left,rb_from,rb_to,f,q->r[30],m,ld32(q->r[1]+8+24),ld32(q->r[1]+8+28),ld32(q->r[1]+8+32));
  uint32_t sp=q->r[1];for(int k=0;k<16&&sp>0x80000000u&&sp<0x94000000u;k++){fprintf(o," %08X",ld32(sp+4));sp=ld32(sp);}fputc('\n',o);fflush(o);}}
static void init(void){
 const char*e=getenv("TVC_SYNCTEST");depth=e?atoi(e):0;on=depth>0&&g_det;if(!on){if(depth>0)fprintf(stderr,"[synctest] needs TVC_DET=1\n");return;}
 if(depth>MAXD)depth=MAXD;if(depth>STATE_SLOTS-3)depth=STATE_SLOTS-3;
 rnd=(e=getenv("TVC_SYNCTEST_RANDOM"))&&*e!='0';if((e=getenv("TVC_SYNCTEST_EVERY"))&&atoi(e)>0)every=atoi(e);cross=(e=getenv("TVC_SYNCTEST_CROSS"))&&*e!='0';
 if((e=getenv("TVC_SYNCTEST_FULL")))full=atoi(e);verifyload=(e=getenv("TVC_SYNCTEST_VERIFYLOAD"))&&*e!='0';if((e=getenv("TVC_SYNCTEST_START")))start=atoi(e);
 if((e=getenv("TVC_SYNCTEST_SEED")))seed=(uint32_t)strtoul(e,0,0)|1;
 resimflag=(e=getenv("TVC_SYNCTEST_RESIM"))&&*e!='0';nporder=(e=getenv("TVC_SYNCTEST_NPORDER"))&&*e!='0';
 o=fopen("synctest.txt","w");CreateThread(0,0,panic_watch,0,0,0);Hc=calloc(NP,8);for(int i=0;i<R;i++){Hring[i]=malloc(NP*8);Hfirst[i]=malloc(NP*8);}
 fprintf(o,"synctest: %s depth %d every %d cross %d full %d verifyload %d start %d seed %u resim %d nporder %d\n",rnd?"random":"fixed",depth,every,cross,full,verifyload,start,seed,resimflag,nporder);
 if(resimflag&&!getenv("TVC_RESIMDRAW"))fprintf(o,"WARNING: TVC_SYNCTEST_RESIM without TVC_RESIMDRAW=1: resim frames skip the draw and are expected to diverge\n");
 fflush(o);}

static void full_hash(uint64_t*out){for(uint32_t i=0;i<NP;i++)out[i]=hbytes(MP(paddr(i)),PG);}

static void write_cost(void){FILE*f=fopen("synctest_cost.txt","w");if(!f)return;
 fprintf(f,"frames: %llu new (first-pass) frames, %llu in mode 2; rollbacks %llu (%llu in mode 2), max depth %d\n",(unsigned long long)n_frames,(unsigned long long)n_m2_frames,(unsigned long long)n_rb,(unsigned long long)n_rb_m2,maxd_seen);
 fprintf(f,"mismatches: %llu rollbacks with divergence, %llu frames diverged; %llu load failures (-1:%llu -2:%llu -3:%llu), %llu skipped at scene boundary; pages changed without dirty mark: %llu; load verify failures: %llu\n",
  (unsigned long long)n_mis,(unsigned long long)n_mis_frames,(unsigned long long)(n_ld_fail[1]+n_ld_fail[2]+n_ld_fail[3]),(unsigned long long)n_ld_fail[1],(unsigned long long)n_ld_fail[2],(unsigned long long)n_ld_fail[3],(unsigned long long)n_boundary_skip,(unsigned long long)n_nodirty,(unsigned long long)n_verify_bad);
 fprintf(f,"rollbacks spanning disc reads: %llu (with divergence %llu), spanning NAND requests: %llu, starting with an IPC reply in flight: %llu\n",(unsigned long long)n_rb_disc,(unsigned long long)n_mis_disc,(unsigned long long)n_rb_nand,(unsigned long long)n_rb_ipc);
 fprintf(f,"state_save: avg %.3f ms max %.3f ms (n=%llu); synctest hashing overhead avg %.3f ms max %.3f ms\n",sv.n?sv.sum/sv.n:0,sv.max,(unsigned long long)sv.n,hs.n?hs.sum/hs.n:0,hs.max);
 fprintf(f,"normal frame (hook to hook, no load in between): avg %.2f ms max %.2f ms (n=%llu)\n",fr.n?fr.sum/fr.n:0,fr.max,(unsigned long long)fr.n);
 fprintf(f,"depth  n     load avg/max ms    load+resim avg/max ms   resim per frame avg ms\n");
 for(int d=1;d<=MAXD;d++)if(ld[d].n)fprintf(f,"%5d %5llu  %7.3f %7.3f      %9.2f %9.2f      %7.2f\n",d,(unsigned long long)ld[d].n,ld[d].sum/ld[d].n,ld[d].max,rs[d].n?rs[d].sum/rs[d].n:0,rs[d].max,rs[d].n?rs[d].sum/rs[d].n/d:0);
 fclose(f);}

/* diagnosis of a mismatching frame: pages + misc bytes vs the first pass */
static const uint8_t*first_page(int f,uint32_t a){for(int g=f;g>f-R&&g>=0;g--){Rec*r=&frec[g%R];if(r->frame!=g||!r->first)return 0;
  for(size_t k=0;k<r->pages.n;k+=4+PG){uint32_t x;memcpy(&x,r->pages.d+k,4);if(x==a)return r->pages.d+k+4;}}return 0;}
static void dump_page_diff(uint32_t a,const uint8_t*A,const uint8_t*B){int runs=0;
 for(uint32_t off=0;off<PG&&runs<12;){if(A[off]==B[off]){off++;continue;}uint32_t s=off&~3u,e=s;while(e<PG&&e<s+32&&memcmp(A+e,B+e,4))e+=4;if(e==s)e=s+4;
  fprintf(o,"    %08X: first",a+s);for(uint32_t k=s;k<e;k+=4)fprintf(o," %02X%02X%02X%02X",A[k],A[k+1],A[k+2],A[k+3]);fprintf(o,"  now");for(uint32_t k=s;k<e;k+=4)fprintf(o," %02X%02X%02X%02X",B[k],B[k+1],B[k+2],B[k+3]);fputc('\n',o);
  runs++;off=e;}
 if(runs>=12)fprintf(o,"    ...\n");}
static void diagnose(int f,Rec*r,uint64_t ram,uint64_t misc){
 int np=0;for(uint32_t i=0;i<NP;i++)if(Hc[i]!=Hfirst[f%R][i])np++;
 fprintf(o,"  ram %s, misc %s; %d pages differ:",ram==r->ram?"same":"DIFF",misc==r->misc?"same":"DIFF",np);
 int k=0;for(uint32_t i=0;i<NP&&k<64;i++)if(Hc[i]!=Hfirst[f%R][i]){fprintf(o," %08X",paddr(i));k++;}fputc('\n',o);
 k=0;for(uint32_t i=0;i<NP&&k<6;i++)if(Hc[i]!=Hfirst[f%R][i]){const uint8_t*A=first_page(f,paddr(i));k++;
  if(!A){fprintf(o,"   page %08X: first-pass content not in the record ring\n",paddr(i));continue;}fprintf(o,"   page %08X:\n",paddr(i));dump_page_diff(paddr(i),A,MP(paddr(i)));}
 if(misc!=r->misc){const uint8_t*m;uint32_t n=state_newest_misc(&m),n0=(uint32_t)r->misc_copy.n;if(n!=n0)fprintf(o,"  misc size %u vs first %u\n",n,n0);
  int c=0;for(uint32_t off=0;off<n&&off<n0&&c<24;off+=4){if(!memcmp(m+off,r->misc_copy.d+off,4))continue;uint32_t go;const char*g=state_misc_group(off,&go);uint32_t a,b;memcpy(&a,r->misc_copy.d+off,4);memcpy(&b,m+off,4);
   fprintf(o,"   misc %-12s +%-6u (abs %u): first %08X now %08X\n",g,go,off,a,b);c++;}}
 fflush(o);}

static void record_first(int f,Rec*r,uint64_t ram,uint64_t misc,const uint8_t*m,uint32_t mn){r->first=1;r->cs=ram^misc*3;r->ram=ram;r->misc=misc;r->misc_copy.n=0;bput(&r->misc_copy,m,mn);memcpy(Hfirst[f%R],Hc,NP*8);}

/* roll back d frames from the new frame fm (fixed or random depth); 1 if a load was done (the caller returns: the game then
   resimulates from the loaded frame and the hook is reached again at its next frame top) */
static int rollback(uint32_t mode,uint32_t sub,int pre){int d=0;
 if(rnd){if(xr()%(uint32_t)every==0)d=1+(int)(xr()%(uint32_t)depth);}else if(fm%every==0)d=depth;
 if(d>fm)d=fm;
 if(d>0&&!cross&&fm-d<boundary){n_boundary_skip++;d=fm-boundary;}
 if(d<=0)return 0;
 int T=fm-d;Rec*t=&frec[T%R];
 double tl=now_ms();int rr=state_load(t->id);double tl1=now_ms();
 if(rr<0){n_ld_fail[-rr]++;if(n_ld_fail[-rr]<20){fprintf(o,"frame %d: state_load(frame %d, id %d) -> %d%s (mode %d sub %d)\n",fm,T,t->id,rr,rr==-2?" (current fiber differs from the one at save)":rr==-3?" (guest thread fiber created/freed since the save)":"",(int)mode,(int)sub);fflush(o);}return 0;}
 n_rb++;if(mode==2)n_rb_m2++;if(d>maxd_seen)maxd_seen=d;st(&ld[d],tl1-tl);t_load0=tl;
 int disc=0,nand=0;for(int g=T+1;g<=fm-pre;g++){disc+=frec[g%R].disc;nand+=frec[g%R].nand;}if(disc)n_rb_disc++;if(nand)n_rb_nand++;if(t->ipc_inflight)n_rb_ipc++;
 if(disc||nand||t->ipc_inflight){static int nl;if(nl++<40){fprintf(o,"frame %d: rollback %d frames across %d disc reads, %d NAND requests, %u IPC replies in flight at target\n",fm,d,disc,nand,t->ipc_inflight);fflush(o);}}
 memcpy(Hc,Hring[T%R],NP*8);tot=totring[T%R];
 if(verifyload){uint64_t*X=malloc(NP*8);full_hash(X);int bad=0;for(uint32_t i=0;i<NP;i++)if(X[i]!=Hc[i]){if(bad<16)fprintf(o,"frame %d: after load to %d page %08X differs from the recorded state\n",fm,T,paddr(i));bad++;Hc[i]=X[i];}
  if(bad){n_verify_bad+=bad;tot=0;for(uint32_t i=0;i<NP;i++)tot+=pmix(i,Hc[i]);fflush(o);}free(X);}
 rb_from=fm;rb_to=T;rb_depth=d;rb_bad=0;resim_left=d;fm=T+1;t_last=0;if(resimflag)g_resim=1;
 if(n_rb%200==0)write_cost();
 return 1;}

void synctest_frame_top(Ctx*c){
 if(on<0)init();if(!on)return;hook_calls++;
 uint32_t mode=ld32(0x80478594u),sub=ld32(0x80478598u);
 if(!started){if(start>=0?hook_calls<start:mode!=2)return;started=1;
  /* baseline: hash all RAM once; from here pages are re-hashed when a save finds them changed */
  state_save();full_hash(Hc);tot=0;for(uint32_t i=0;i<NP;i++)tot+=pmix(i,Hc[i]);fm=0;
  fprintf(o,"start at hook call %d (mode %d sub %d)\n",hook_calls,(int)mode,(int)sub);fflush(o);}
 double t0=now_ms();int was_new=fm>maxf;
 if(was_new&&!resim_left&&t_last>0)st(&fr,t0-t_last);
 /* scene-loop boundary: rollback must not cross a re-entry of the scene runner (host + guest stack differ) */
 uint64_t hsp=(uint64_t)(uintptr_t)__builtin_frame_address(0);uint32_t gsp=c->r[1];
 if(fm>0){Rec*p=&frec[(fm-1)%R];if(p->frame==fm-1&&(p->mode!=mode||p->gsp!=gsp||p->hsp!=hsp)){if(fm>maxf){fprintf(o,"frame %d: boundary mode %d->%d sub %d->%d gsp %08X->%08X hsp %llx->%llx\n",fm,(int)p->mode,(int)mode,(int)p->sub,(int)sub,p->gsp,gsp,(unsigned long long)p->hsp,(unsigned long long)hsp);fflush(o);}boundary=fm;}
  else if(p->frame==fm-1&&p->sub!=sub&&fm>maxf){fprintf(o,"frame %d: mode %d sub %d->%d\n",fm,(int)mode,(int)p->sub,(int)sub);fflush(o);}}
 /* netplay order: roll back before this new frame is saved (once per new frame) */
 if(nporder&&was_new&&!resim_left&&np_done!=fm){np_done=fm;if(rollback(mode,sub,1))return;}
 /* save + checksum */
 double ts=now_ms();int id=state_save();double ts1=now_ms();st(&sv,ts1-ts);
 Rec*r=&frec[fm%R];
 if(was_new){r->frame=fm;r->first=0;r->pages.n=0;cur_first=r;}else cur_first=0;
 state_newest_changed(on_changed);cur_first=0;
 const uint8_t*m;uint32_t mn=state_newest_misc(&m);uint64_t misc=hbytes(m,mn),ram=tot;
 if(full>0&&was_new&&fm%full==0){uint64_t*T=malloc(NP*8);full_hash(T);int bad=0;
  for(uint32_t i=0;i<NP;i++)if(T[i]!=Hc[i]){if(bad<16)fprintf(o,"frame %d: page %08X changed without dirty mark\n",fm,paddr(i));bad++;tot-=pmix(i,Hc[i]);Hc[i]=T[i];tot+=pmix(i,T[i]);}
  if(bad){n_nodirty+=bad;fflush(o);}ram=tot;free(T);}
 DetState ds;det_state_get(&ds);
 if(was_new){record_first(fm,r,ram,misc,m,mn);maxf=fm;n_frames++;if(mode==2)n_m2_frames++;
  static uint32_t ld_,ln_;r->disc=g_ios_ndisc-ld_;r->nand=g_ios_nnand-ln_;ld_=g_ios_ndisc;ln_=g_ios_nnand;
  /* scene timeline: log when the disc file being read changes (KO / round / results assets show up here) */
  {const char*ios_last_file(void);static char lf[512];const char*p=ios_last_file();if(r->disc&&strcmp(p,lf)){snprintf(lf,sizeof lf,"%s",p);const char*q=strstr(lf,"/files/");fprintf(o,"frame %d vi %llu: disc file %s\n",fm,(unsigned long long)ds.vi_no,q?q+7:lf);fflush(o);}}}
 else{ /* resimulated frame: compare with the first pass */
  if(ram!=r->ram||misc!=r->misc){
   if(!rb_bad){n_mis++;fprintf(o,"MISMATCH frame %d (resim frame %d of %d; rollback %d -> %d, vi %llu, mode %d sub %d)\n",fm,fm-rb_to,rb_depth,rb_from,rb_to,(unsigned long long)ds.vi_no,(int)mode,(int)sub);
    diagnose(fm,r,ram,misc);
    int disc=0;for(int g=rb_to+1;g<=rb_from;g++)disc+=frec[g%R].disc;if(disc)n_mis_disc++;}
   rb_bad++;n_mis_frames++;record_first(fm,r,ram,misc,m,mn);   /* re-baseline so later checks test new divergence only */
   r->pages.n=0;cur_first=r;state_newest_changed(on_changed);cur_first=0;}
 }
 r->id=id;r->mode=mode;r->sub=sub;r->gsp=gsp;r->hsp=hsp;r->vi=ds.vi_no;r->ipc_inflight=hw_ipc_inflight();memcpy(Hring[fm%R],Hc,NP*8);totring[fm%R]=tot;
 st(&hs,now_ms()-ts1);
 if(resim_left&&--resim_left==0){double dt=now_ms()-t_load0;st(&rs[rb_depth],dt);if(resimflag)g_resim=0;
  if(rb_bad){fprintf(o,"  rollback %d -> %d: %d of %d resimulated frames diverged\n",rb_from,rb_to,rb_bad,rb_depth);fflush(o);}}
 /* decide on a rollback (only right after a new frame, so the game always advances) */
 if(was_new&&!nporder&&rollback(mode,sub,0))return;
 if(was_new&&n_frames%300==0){write_cost();fprintf(o,"frame %d: mode %d sub %d vi %llu, %llu rollbacks, %llu mismatches\n",fm,(int)mode,(int)sub,(unsigned long long)ds.vi_no,(unsigned long long)n_rb,(unsigned long long)n_mis);fflush(o);}
 t_last=now_ms();fm++;}
