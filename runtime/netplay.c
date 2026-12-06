/* Test session over the netplay seam (netplay.h section 3): UDP peer-to-peer, input delay, prediction, rollback,
   redundant inputs, time sync, checksum exchange. Stands in for Ember's helper + GGPO; uses only tvc_np_* for the game. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#include "ppc.h"
#include "det.h"
#include "state.h"
#include "netplay.h"
#include "hrtime.h"

int g_np;
#define MODE_ADDR 0x80478594u
#define RING 512                       /* frames of input/save/hash history (>> delay + max rollback) */
#define MAXIN 120                      /* inputs per packet */
#define NHASH 4                        /* confirmed-frame checksums per packet */
#define FRAME_MS (1000.0/60.0)
#define NEU_HI TVC_NP_NEUTRAL_HI
#define NEU_LO TVC_NP_NEUTRAL_LO

/* ---------------- config ---------------- */
static int c_on=-1,c_port=7000,c_side=0,c_delay=2,c_rb=8,c_timeout=10,c_lag,c_jit,c_loss,c_exit=-1;
static char c_peer[128]="127.0.0.1:7001",c_rbmodes[16]="2",c_log[260]="netplay.log";
static uint32_t rbmask;static int nslot;
static int ini_net(void){char p[MAX_PATH];GetModuleFileNameA(0,p,MAX_PATH);char*s=strrchr(p,'\\');if(s)strcpy(s+1,"tvc.ini");FILE*f=fopen(p,"r");if(!f)return 0;
 char l[256];int on=0;while(fgets(l,sizeof l,f))if(!strncmp(l,"net=",4))on=atoi(l+4)!=0;fclose(f);return on;}
/* online play (net.c, --host/--join, g_net) and this test session are mutually exclusive: online wins */
int np_wanted(void){if(c_on<0){const char*e=getenv("TVC_NET");c_on=e?(*e&&*e!='0'):ini_net();extern int g_net;if(c_on&&g_net){fprintf(stderr,"[net] TVC_NET / net=1 ignored: online play (--host/--join) is active\n");c_on=0;}}return c_on;}
int np_cfg(const char*k,const char*v){if(strncmp(k,"net",3))return 0;const char*r=k+3;
 if(!*r){if(!getenv("TVC_NET"))c_on=atoi(v)!=0;return 1;}if(*r!='.')return 0;r++;
 if(!strcmp(r,"port"))c_port=atoi(v);else if(!strcmp(r,"peer"))snprintf(c_peer,sizeof c_peer,"%s",v);else if(!strcmp(r,"side"))c_side=atoi(v)?1:0;
 else if(!strcmp(r,"delay"))c_delay=atoi(v);else if(!strcmp(r,"rollback"))c_rb=atoi(v);else if(!strcmp(r,"rbmodes"))snprintf(c_rbmodes,sizeof c_rbmodes,"%s",v);
 else if(!strcmp(r,"timeout"))c_timeout=atoi(v);else return 0;return 1;}
static void envi(const char*n,int*d){const char*e=getenv(n);if(e&&*e)*d=atoi(e);}
static void envs(const char*n,char*d,size_t sz){const char*e=getenv(n);if(e&&*e)snprintf(d,sz,"%s",e);}

/* ---------------- log / time ---------------- */
static FILE*lf;
static void nlog(const char*fmt,...){char b[1024];va_list a;va_start(a,fmt);vsnprintf(b,sizeof b,fmt,a);va_end(a);fprintf(stderr,"[net] %s\n",b);if(lf){fprintf(lf,"%s\n",b);fflush(lf);}}
static double qpf;static double now_ms(void){LARGE_INTEGER q;QueryPerformanceCounter(&q);if(!qpf){LARGE_INTEGER f;QueryPerformanceFrequency(&f);qpf=(double)f.QuadPart/1000.0;}return q.QuadPart/qpf;}
static void sleep_until(double t){hr_wait_until(t);}   /* high-resolution timer + spin (hrtime.c): no 15.6 ms oversleep in the background */

/* ---------------- wire format ---------------- */
#define MAGIC 0x4E435654u              /* "TVCN" */
#define PVER 2                         /* 2: checksums on checkpoint frames only (TVC_NET_HASHN) */
enum{P_HELLO=1,P_INPUT=2,P_PING=3,P_PONG=4};
#pragma pack(push,1)
typedef struct{uint32_t magic;uint8_t type,side;uint16_t ver;}Hdr;
typedef struct{Hdr h;uint32_t nonce;uint8_t got;uint8_t delay,rb,hashn;uint64_t memhash;}Hello;
typedef TvcNpPad In;
typedef struct{int32_t f;uint64_t h;}HashE;
typedef struct{Hdr h;int32_t frame,ack,ahead_milli,start;uint16_t count,nhash;}InHdr;   /* + In[count] + HashE[nhash] */
typedef struct{Hdr h;double t;}Ping;
#pragma pack(pop)

/* ---------------- socket + network thread ---------------- */
static SOCKET sock=INVALID_SOCKET;static struct sockaddr_in peer;static CRITICAL_SECTION cs,qcs;static HANDLE in_ev;   /* set when remote input arrives */
#define QMAX 2048
typedef struct{double due;int len;uint8_t d[1400];}QP;static QP*q;static int qn;
static uint32_t rng=0x12345678u;static uint32_t xr(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static uint64_t n_sent,n_drop,n_recv,b_sent;
static void raw_send(const void*d,int n){sendto(sock,(const char*)d,n,0,(struct sockaddr*)&peer,sizeof peer);n_sent++;b_sent+=(uint64_t)n;}
static void np_send(const void*d,int n){
 if(!c_lag&&!c_jit&&!c_loss){raw_send(d,n);return;}
 EnterCriticalSection(&qcs);
 if(c_loss&&(int)(xr()%10000)<c_loss*100){n_drop++;LeaveCriticalSection(&qcs);return;}
 if(qn<QMAX&&n<=1400){QP*p=&q[qn++];p->due=now_ms()+c_lag+(c_jit?(double)(xr()%(uint32_t)(c_jit*100+1))/100.0:0);p->len=n;memcpy(p->d,d,n);}
 LeaveCriticalSection(&qcs);}
static void flush_q(void){if(!qn)return;double t=now_ms();EnterCriticalSection(&qcs);
 for(int i=0;i<qn;){if(q[i].due<=t){raw_send(q[i].d,q[i].len);q[i]=q[--qn];}else i++;}LeaveCriticalSection(&qcs);}

/* shared with the network thread (cs) */
static In rin[RING];static volatile int peer_hashn,remote_last=-1,peer_ack=-1,got_input,peer_hello,peer_got,peer_side=-1,peer_delay;
static volatile uint64_t peer_memhash;static HashE rh[RING];
static int peer_frame=-1;static double peer_frame_t,peer_ahead,rtt=-1,rtt_min=1e9,rtt_max,last_recv;
static Hdr mkhdr(int t){Hdr h;h.magic=MAGIC;h.type=(uint8_t)t;h.side=(uint8_t)c_side;h.ver=PVER;return h;}
static void on_packet(const uint8_t*d,int n){if(n<(int)sizeof(Hdr))return;const Hdr*h=(const Hdr*)d;if(h->magic!=MAGIC||h->ver!=PVER)return;
 double t=now_ms();n_recv++;
 if(h->type==P_PING&&n>=(int)sizeof(Ping)){Ping p=*(const Ping*)d;p.h=mkhdr(P_PONG);np_send(&p,sizeof p);return;}
 EnterCriticalSection(&cs);last_recv=t;
 if(h->type==P_PONG&&n>=(int)sizeof(Ping)){double r=t-((const Ping*)d)->t;rtt=rtt<0?r:rtt*0.9+r*0.1;if(r<rtt_min)rtt_min=r;if(r>rtt_max)rtt_max=r;}
 else if(h->type==P_HELLO&&n>=(int)sizeof(Hello)){const Hello*m=(const Hello*)d;peer_hello=1;peer_side=h->side;peer_delay=m->delay;peer_hashn=m->hashn;peer_memhash=m->memhash;if(m->got)peer_got=1;}
 else if(h->type==P_INPUT&&n>=(int)sizeof(InHdr)){const InHdr*m=(const InHdr*)d;
  if(n>=(int)(sizeof(InHdr)+m->count*sizeof(In)+m->nhash*sizeof(HashE))){
   const In*in=(const In*)(m+1);const HashE*he=(const HashE*)(in+m->count);got_input=1;
   if(m->ack>peer_ack)peer_ack=m->ack;
   if(m->frame>=peer_frame){peer_frame=m->frame;peer_frame_t=t;peer_ahead=m->ahead_milli/1000.0;}
   for(int i=0;i<m->count;i++){int f=m->start+i;if(f<=remote_last)continue;if(f!=remote_last+1)break;rin[f%RING]=in[i];remote_last=f;}
   for(int i=0;i<m->nhash;i++)if(he[i].f>=0)rh[he[i].f%RING]=he[i];SetEvent(in_ev);}}
 LeaveCriticalSection(&cs);}
static DWORD WINAPI np_thread(LPVOID p){(void)p;SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);double next_ping=0;uint8_t b[2048];
 for(;;){fd_set rf;FD_ZERO(&rf);FD_SET(sock,&rf);struct timeval tv={0,1000};
  if(select(0,&rf,0,0,&tv)>0)for(;;){struct sockaddr_in a;int al=sizeof a;int n=recvfrom(sock,(char*)b,sizeof b,0,(struct sockaddr*)&a,&al);
   if(n<0){if(WSAGetLastError()==WSAEWOULDBLOCK)break;continue;}
   if(a.sin_addr.s_addr==peer.sin_addr.s_addr&&a.sin_port==peer.sin_port)on_packet(b,n);}
  flush_q();
  double t=now_ms();if(t>=next_ping){Ping pg;pg.h=mkhdr(P_PING);pg.t=t;np_send(&pg,sizeof pg);next_ping=t+200;}}
 return 0;}

static void session_main(void*);
void np_init(void){
 if(!g_det||!np_wanted())return;
 envi("TVC_NET_PORT",&c_port);envs("TVC_NET_PEER",c_peer,sizeof c_peer);envi("TVC_NET_SIDE",&c_side);c_side=c_side?1:0;envi("TVC_NET_DELAY",&c_delay);
 envi("TVC_NET_ROLLBACK",&c_rb);envs("TVC_NET_RBMODES",c_rbmodes,sizeof c_rbmodes);envi("TVC_NET_TIMEOUT",&c_timeout);envi("TVC_NET_LAG",&c_lag);envi("TVC_NET_JITTER",&c_jit);
 envi("TVC_NET_LOSS",&c_loss);envi("TVC_NET_EXITFRAME",&c_exit);envs("TVC_NET_LOG",c_log,sizeof c_log);
 if(c_delay<0)c_delay=0;if(c_delay>30)c_delay=30;if(c_rb<0)c_rb=0;if(c_rb>STATE_SLOTS-8)c_rb=STATE_SLOTS-8;if(c_timeout<1)c_timeout=1;
 rbmask=0;for(const char*s=c_rbmodes;*s;s++)if(*s>='0'&&*s<='9')rbmask|=1u<<(*s-'0');
 lf=fopen(c_log,"w");
 WSADATA w;if(WSAStartup(MAKEWORD(2,2),&w)){nlog("WSAStartup failed: netplay off");return;}
 char host[128];snprintf(host,sizeof host,"%s",c_peer);char*col=strrchr(host,':');int pport=7001;if(col){*col=0;pport=atoi(col+1);}
 memset(&peer,0,sizeof peer);peer.sin_family=AF_INET;peer.sin_port=htons((u_short)pport);
 if(inet_pton(AF_INET,host,&peer.sin_addr)!=1){struct addrinfo hi,*ai=0;memset(&hi,0,sizeof hi);hi.ai_family=AF_INET;hi.ai_socktype=SOCK_DGRAM;
  if(getaddrinfo(host,0,&hi,&ai)||!ai){nlog("cannot resolve peer '%s': netplay off",host);return;}peer.sin_addr=((struct sockaddr_in*)ai->ai_addr)->sin_addr;freeaddrinfo(ai);}
 sock=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(sock==INVALID_SOCKET){nlog("socket() failed: netplay off");return;}
 struct sockaddr_in me;memset(&me,0,sizeof me);me.sin_family=AF_INET;me.sin_port=htons((u_short)c_port);
 /* a loopback peer binds loopback only (no firewall prompt, no outside traffic) */
 me.sin_addr.s_addr=((ntohl(peer.sin_addr.s_addr)>>24)==127)?htonl(INADDR_LOOPBACK):htonl(INADDR_ANY);
 if(bind(sock,(struct sockaddr*)&me,sizeof me)){nlog("bind port %d failed (%d): netplay off",c_port,WSAGetLastError());closesocket(sock);return;}
 u_long nb=1;ioctlsocket(sock,FIONBIO,&nb);
 {DWORD x=0,br=0;WSAIoctl(sock,_WSAIOW(IOC_VENDOR,12)/*SIO_UDP_CONNRESET*/,&x,sizeof x,0,0,&br,0,0);}
 {int sz=1<<20;setsockopt(sock,SOL_SOCKET,SO_RCVBUF,(const char*)&sz,sizeof sz);}
 InitializeCriticalSection(&cs);InitializeCriticalSection(&qcs);in_ev=CreateEventA(0,FALSE,FALSE,0);q=calloc(QMAX,sizeof(QP));rng^=(uint32_t)(c_port*2654435761u)^(uint32_t)c_side;
 timeBeginPeriod(1);
 extern int cfg_p2;cfg_p2=1;                    /* both pads connected on both sides */
 g_det_script_direct=0;                         /* TVC_DETINPUT becomes the local player's input */
 {const char*why=0;nslot=c_rb+c_delay+8;if(nslot>STATE_SLOTS-2)nslot=STATE_SLOTS-2;if(!tvc_np_prepare_slots(nslot,&why)){nlog("prepare_slots refused: %s: netplay off",why);return;}}
 tvc_np_set_loadable_modes(rbmask);
 g_np=1;
 for(int i=0;i<RING;i++)rh[i].f=-1;
 CreateThread(0,0,np_thread,0,0,0);
 tvc_np_attach(session_main,0);
 nlog("session: side %d (P%d), port %d -> peer %s:%d, delay %d, rollback %d (modes %s), timeout %ds, sim lag %d jitter %d loss %d%%",
  c_side,c_side+1,c_port,host,pport,c_delay,c_rb,c_rbmodes,c_timeout,c_lag,c_jit,c_loss);}

int np_pad(int ch,uint32_t*hi,uint32_t*lo){if(!g_np)return 0;(void)ch;*hi=NEU_HI;*lo=NEU_LO;return 1;}

/* ---------------- session (runs on the seam's session fiber; the guest is parked at the top of frame `cur`) ---------------- */
int tvc_np_chunk_of(int frame);uint32_t tvc_np_chunk_addr(int i);
static uint64_t hmem(const uint8_t*p,size_t n,uint64_t seed){uint64_t a=0x9E3779B97F4A7C15ull^seed,b=0xC2B2AE3D27D4EB4Full,c=0x165667B19E3779F9ull,d=0x27D4EB2F165667C5ull;
 const uint64_t*w=(const uint64_t*)p;for(size_t i=0;i+4<=n/8;i+=4){a=(a^w[i])*0x100000001B3ull;b=(b^w[i+1])*0x100000001B3ull;c=(c^w[i+2])*0x100000001B3ull;d=(d^w[i+3])*0x100000001B3ull;}
 return a^(b*31)^(c*1031)^(d*65537);}
static In lin[RING],used[RING];static int cmp_f[RING];
typedef struct{int f,valid;uint64_t h;}LH;static LH lh[RING];
static int cur,last_verified=-1,local_last=-1,first_desync=-1;
static uint32_t last_mode=~0u;
static double my_ahead,sync_avg;static int since_stall;
/* stats */
static uint64_t st_rb,st_rbfr,st_rbmax,st_rbfail,st_pred,st_wait,st_stall,st_stallfr,st_cmp,st_bad,st_fresh,st_save;
static double st_waitms,st_rbms,st_rbms_max,st_savems,st_stallms,st_slowms,t_prev_top;static uint64_t st_slow;
static uint32_t hist_all[101],hist_fight[101];static double ft_max_all,ft_max_fight,ft_sum_fight;static uint64_t ft_n_fight;
static uint64_t win_rb,win_rbfr;static double win_ftmax;

static int rl_get(void){EnterCriticalSection(&cs);int r=remote_last;LeaveCriticalSection(&cs);return r;}

static void send_input(void){uint8_t b[1400];InHdr*m=(InHdr*)b;m->h=mkhdr(P_INPUT);
 EnterCriticalSection(&cs);int ack=remote_last,pa=peer_ack;LeaveCriticalSection(&cs);
 int start=pa+1;if(start<local_last-RING/2)start=local_last-RING/2;int cnt=local_last-start+1;if(cnt>MAXIN)cnt=MAXIN;if(cnt<0)cnt=0;
 m->frame=cur;m->ack=ack;m->ahead_milli=(int32_t)(my_ahead*1000);m->start=start;m->count=(uint16_t)cnt;
 In*in=(In*)(m+1);for(int i=0;i<cnt;i++)in[i]=lin[(start+i)%RING];
 HashE*he=(HashE*)(in+cnt);int nh=0,top=last_verified+1<cur?last_verified+1:cur;
 for(int f=top;f>=0&&f>top-16&&nh<NHASH;f--){LH*e=&lh[f%RING];if(e->valid&&e->f==f){he[nh].f=f;he[nh].h=e->h;nh++;}}
 m->nhash=(uint16_t)nh;np_send(b,(int)(sizeof(InHdr)+cnt*sizeof(In)+nh*sizeof(HashE)));}

/* compare checksums of frames whose state is final here: every input before the frame confirmed and simulated */
static void compare_hashes(void){int top=last_verified+1<cur?last_verified+1:cur;
 for(int f=top;f>=0&&f>top-RING/2;f--){if(cmp_f[f%RING]==f+1)continue;LH*e=&lh[f%RING];if(!(e->valid&&e->f==f))continue;
  EnterCriticalSection(&cs);HashE r=rh[f%RING];LeaveCriticalSection(&cs);if(r.f!=f)continue;
  cmp_f[f%RING]=f+1;st_cmp++;
  if(r.h!=e->h){st_bad++;if(st_bad<=40)nlog("checksum mismatch frame %d chunk %d",f,tvc_np_chunk_of(f));if(first_desync<0||f<first_desync){first_desync=f;int i=tvc_np_chunk_of(f);
   nlog("DESYNC at session frame %d: RAM chunk %d (%08X..+1MB) local %016llx remote %016llx (mode now %d)",f,i,tvc_np_chunk_addr(i),(unsigned long long)e->h,(unsigned long long)r.h,(int)tvc_np_scene_mode());}}}}

/* Save(slot,f) at the top of f, and the checkpoint checksum on checkpoint frames (np_game.c). A frame whose remote input
   is already confirmed (f <= rl, the same rl snapshot its inputs_for uses) can never be mispredicted, so no rollback can
   target it: its save is skipped (the next save's undo record covers its writes; TVC_NET_SAVEALL=1 saves every frame) */
int tvc_np_is_checkpoint(int frame);uint64_t tvc_np_checkpoint_hash(int f);int tvc_np_hash_every(void);
static int c_saveall=-1;static uint64_t st_saveskip;
static void save_frame(int f,int rl){LH*e=&lh[f%RING];e->valid=0;
 if(c_saveall<0){const char*v=getenv("TVC_NET_SAVEALL");c_saveall=v&&*v&&*v!='0';}
 int s=f%nslot,ck=tvc_np_is_checkpoint(f);
 if(f>rl||c_saveall){double t0=now_ms();tvc_np_save(s,f);st_savems+=now_ms()-t0;st_save++;if(ck){e->h=tvc_np_hash_slot(s,TVC_NP_HASH_PEERS);e->f=f;e->valid=1;}}
 else{st_saveskip++;if(ck){e->h=tvc_np_checkpoint_hash(f);e->f=f;e->valid=1;}}}
/* frame f's inputs: local + received remote, or the prediction (repeat the newest received remote input) */
static TvcNpFrameInputs inputs_for(int f,int rl){In r;
 if(f<=rl)r=rin[f%RING];else{st_pred++;if(rl>=0)r=rin[rl%RING];else{r.hi=NEU_HI;r.lo=NEU_LO;}}
 used[f%RING]=r;TvcNpFrameInputs in;in.machine[c_side]=lin[f%RING];in.machine[1-c_side]=r;return in;}
/* first frame < cur whose remote input is now known and differs from the one simulated */
static int find_mispredict(int rl){int hi=cur-1<rl?cur-1:rl;
 for(int f=last_verified+1;f<=hi;f++){if(used[f%RING].hi!=rin[f%RING].hi||used[f%RING].lo!=rin[f%RING].lo)return f;last_verified=f;}return -1;}

/* GGPO's rollback: Load(state before g), then Advance g..cur-1 again (Resim) re-saving each; back at the top of cur */
static void rollback_to(int g){int s=g%nslot;
 if(tvc_np_slot_frame(s)!=g||!tvc_np_load(s)){const char*why=tvc_np_state_failure();
  nlog("cannot roll back to frame %d (%s; mode %d): accepting the misprediction, expect a desync",g,tvc_np_slot_frame(s)!=g?"no save of that frame":why?why:"?",(int)tvc_np_scene_mode());
  tvc_np_clear_failure();st_rbfail++;used[g%RING]=rin[g%RING];last_verified=g;return;}
 double t0=now_ms();int depth=cur-g;extern uint64_t g_gx_drain_tb;uint64_t dr0=g_gx_drain_tb;st_rb++;st_rbfr+=(uint64_t)depth;if((uint64_t)depth>st_rbmax)st_rbmax=(uint64_t)depth;win_rb++;win_rbfr+=(uint64_t)depth;
 for(int f=g+1;f<=cur;f++)lh[f%RING].valid=0;
 last_verified=g-1;
 int rl=rl_get();   /* one snapshot for the resim: save decisions and inputs agree */
 for(int f=g;f<cur;f++){if(f>g)save_frame(f,rl);TvcNpFrameInputs in=inputs_for(f,rl);tvc_np_advance(&in,TVC_NP_RESIM);}
 double d=now_ms()-t0;st_rbms+=d;if(d>st_rbms_max)st_rbms_max=d;
 if(st_rb<=200)nlog("rollback at %d to %d (depth %d, mode %d): resim %.1f ms (GX drain %.1f ms)",cur,g,depth,(int)tvc_np_scene_mode(),d,(g_gx_drain_tb-dr0)/60750.0);}

static void finish(void){
 double t=now_ms()+1500;while(now_ms()<t){send_input();compare_hashes();Sleep(10);}   /* linger so the peer gets our last inputs */
 compare_hashes();
 nlog("exit at session frame %d",cur);
 #define PCT(h,p) ({uint64_t tot=0,acc=0;int r_=100;for(int i=0;i<=100;i++)tot+=h[i];for(int i=0;i<=100;i++){acc+=h[i];if(acc*100>=tot*(p)){r_=i;break;}}r_;})
 nlog("SUMMARY frames %llu | rollbacks %llu, resim frames %llu (avg %.2f, max %llu), failed %llu | predicted frames %llu | saves %llu avg %.3f ms, skipped (confirmed) %llu",
  (unsigned long long)st_fresh,(unsigned long long)st_rb,(unsigned long long)st_rbfr,st_rb?(double)st_rbfr/st_rb:0.0,(unsigned long long)st_rbmax,(unsigned long long)st_rbfail,
  (unsigned long long)st_pred,(unsigned long long)st_save,st_save?st_savems/st_save:0.0,(unsigned long long)st_saveskip);
 nlog("SUMMARY rollback cost (load+resim) avg %.2f ms max %.2f ms | waits %llu (%.0f ms) | time-sync stalls %llu (%llu frames, %.0f ms), slowed frames %llu (%.0f ms) | rtt avg %.1f min %.1f max %.1f ms",
  st_rb?st_rbms/st_rb:0.0,st_rbms_max,(unsigned long long)st_wait,st_waitms,(unsigned long long)st_stall,(unsigned long long)st_stallfr,st_stallms,(unsigned long long)st_slow,st_slowms,rtt,rtt_min,rtt_max);
 nlog("SUMMARY frame time all: p50 %d p99 %d max %.1f ms | fight (mode 2, %llu frames): avg %.2f p50 %d p99 %d max %.1f ms",
  PCT(hist_all,50),PCT(hist_all,99),ft_max_all,(unsigned long long)ft_n_fight,ft_n_fight?ft_sum_fight/ft_n_fight:0.0,PCT(hist_fight,50),PCT(hist_fight,99),ft_max_fight);
 nlog("SUMMARY checksums compared %llu, mismatched %llu, first desync frame %d | packets sent %llu (%llu KB) dropped(sim) %llu recv %llu",
  (unsigned long long)st_cmp,(unsigned long long)st_bad,first_desync,(unsigned long long)n_sent,(unsigned long long)(b_sent/1024),(unsigned long long)n_drop,(unsigned long long)n_recv);
 if(lf)fflush(lf);fflush(stderr);ExitProcess(0);}

static int handshake(void){
 uint64_t mh=hmem(MP(0x80000000u),0x01800000,0);   /* MEM1 at the first frame top: catches different save data / settings */
 nlog("build %s; waiting for peer (session frame 0, MEM1 hash %016llx)",tvc_np_build_id(),(unsigned long long)mh);
 double t0=now_ms(),last=-1e9,lastmsg=t0;uint32_t nonce=xr();
 for(;;){EnterCriticalSection(&cs);int ph=peer_hello,pg=peer_got,gi=got_input;LeaveCriticalSection(&cs);
  if(ph&&(pg||gi))break;
  double t=now_ms();if(t-last>=50){Hello h;memset(&h,0,sizeof h);h.h=mkhdr(P_HELLO);h.nonce=nonce;h.got=(uint8_t)ph;h.delay=(uint8_t)c_delay;h.rb=(uint8_t)c_rb;h.hashn=(uint8_t)tvc_np_hash_every();h.memhash=mh;np_send(&h,sizeof h);last=t;}
  if(t-lastmsg>5000){nlog("still waiting for peer...");lastmsg=t;}
  if(t-t0>60000.0+c_timeout*1000.0){nlog("no peer after %.0f s: netplay disabled",(t-t0)/1000);return 0;}
  Sleep(1);}
 for(int i=0;i<3;i++){Hello h;memset(&h,0,sizeof h);h.h=mkhdr(P_HELLO);h.nonce=nonce;h.got=1;h.delay=(uint8_t)c_delay;h.rb=(uint8_t)c_rb;h.hashn=(uint8_t)tvc_np_hash_every();h.memhash=mh;np_send(&h,sizeof h);}
 if(peer_side==c_side)nlog("WARNING: both sides are side %d (P%d): set net.side differently on each instance",c_side,c_side+1);
 if(peer_hashn!=tvc_np_hash_every())nlog("WARNING: peer checksums every %d frames, we every %d (TVC_NET_HASHN): no checksum comparisons",peer_hashn,tvc_np_hash_every());
 if(peer_memhash!=mh)nlog("WARNING: peer MEM1 hash at session start differs (%016llx): different save data / settings / build -> desync expected",(unsigned long long)peer_memhash);
 nlog("connected after %.1f s (peer side %d, peer delay %d)",(now_ms()-t0)/1000,peer_side,peer_delay);
 EnterCriticalSection(&cs);last_recv=now_ms();LeaveCriticalSection(&cs);det_pace_reset();return 1;}

static void stats_window(void){
 EnterCriticalSection(&cs);int rl=remote_last;double r=rtt;LeaveCriticalSection(&cs);
 nlog("f=%d mode=%d remote=%d rtt=%.1fms ahead=%.2f sync=%.2f | rb %llu (+%llu, %llu fr) maxdepth %llu fail %llu | waits %llu %.0fms stalls %llu slowed %llu (%.0fms) | ft max %.1fms | hash cmp %llu bad %llu",
  cur,(int)tvc_np_scene_mode(),rl,r,my_ahead,sync_avg,(unsigned long long)st_rb,(unsigned long long)win_rb,(unsigned long long)win_rbfr,(unsigned long long)st_rbmax,(unsigned long long)st_rbfail,
  (unsigned long long)st_wait,st_waitms,(unsigned long long)st_stall,(unsigned long long)st_slow,st_slowms,win_ftmax,(unsigned long long)st_cmp,(unsigned long long)st_bad);
 win_rb=win_rbfr=0;win_ftmax=0;}

/* peer gone: play on alone, remote pad neutral */
static void play_offline(const char*why){nlog("%s: peer gone, continuing offline (remote pad neutral)",why);
 for(;;){In l;tvc_np_local_input(&l);TvcNpFrameInputs in;in.machine[c_side]=l;in.machine[1-c_side].hi=NEU_HI;in.machine[1-c_side].lo=NEU_LO;
  if(c_exit>=0&&cur>=c_exit)finish();tvc_np_advance(&in,TVC_NP_LIVE);cur++;}}

/* one outer frame: the guest is parked at the top of `cur` (fresh) */
static double t_adv,pf_wait0,pf_rb0,pf_stall0,pf_save,pf_misc,pf_pre;static uint64_t adv_dr0,adv_gx0;extern uint64_t g_gx_drain_tb,g_gx_tb;static int n_slowlog;
static void step(void){
 double t=now_ms();if(cur>0){double ft=t-t_prev_top;
  if(ft>50&&n_slowlog<300){n_slowlog++;nlog("slow frame %d (mode %d): %.1f ms = guest frame %.1f + session %.1f (wait %.1f, rollback %.1f, stall %.1f; before save %.1f, save %.1f, send+hash %.1f; guest: GX drain %.1f, GX parse %.1f)",cur-1,(int)tvc_np_scene_mode(),ft,t-t_adv,t_adv-t_prev_top,
   st_waitms-pf_wait0,st_rbms-pf_rb0,st_stallms-pf_stall0,pf_pre,pf_save,pf_misc,(g_gx_drain_tb-adv_dr0)/60750.0,(g_gx_tb-adv_gx0)/60750.0);}   /* diagnostics: where a long frame went */
  pf_wait0=st_waitms;pf_rb0=st_rbms;pf_stall0=st_stallms;int b=ft<0?0:ft>100?100:(int)ft;hist_all[b]++;if(ft>ft_max_all)ft_max_all=ft;if(ft>win_ftmax)win_ftmax=ft;
  if(tvc_np_scene_mode()==2){hist_fight[b]++;ft_sum_fight+=ft;ft_n_fight++;if(ft>ft_max_fight)ft_max_fight=ft;}}
 t_prev_top=t;st_fresh++;
 if(cur==0)for(int f=0;f<c_delay;f++){lin[f].hi=NEU_HI;lin[f].lo=NEU_LO;}
 tvc_np_local_input(&lin[(cur+c_delay)%RING]);local_last=cur+c_delay;
 {uint32_t m=tvc_np_scene_mode();if(m!=last_mode){nlog("session frame %d: mode %d sub %d",cur,(int)m,(int)ld32(0x80478598u));last_mode=m;}}
 /* roll back on a misprediction; wait for the remote input this frame needs: a Loadable frame may predict up to c_rb
    frames past the newest remote input, any other frame runs lockstep (needs the remote input of `cur` itself) */
 int waited=0,loadable=0;double tw0=0,last_send=0;
 for(;;){int rl=rl_get();
  int g=find_mispredict(rl);
  if(g>=0){rollback_to(g);continue;}
  loadable=c_rb>0&&tvc_np_loadable();
  if(loadable?(cur-rl<=c_rb):(rl>=cur))break;
  double tn=now_ms();if(!waited){waited=1;st_wait++;tw0=tn;}
  if(tn-last_send>=4){send_input();last_send=tn;}
  EnterCriticalSection(&cs);double lr=last_recv;LeaveCriticalSection(&cs);
  if(tn-lr>c_timeout*1000.0){st_waitms+=tn-tw0;play_offline("timeout");}
  hr_wait_event(in_ev,4.0);}   /* wake as soon as the remote input arrives (re-send every 4 ms meanwhile) */
 if(waited)st_waitms+=now_ms()-tw0;
 /* time sync: estimate how far ahead of the peer we run and give back half the difference (the peer does the same from
    its side) */
 {EnterCriticalSection(&cs);int pf=peer_frame;double pft=peer_frame_t,pa=peer_ahead,r=rtt;LeaveCriticalSection(&cs);
  if(pf>=0&&r>=0){double est=pf+(now_ms()-pft+r/2)/FRAME_MS;my_ahead=cur-est;double d=(my_ahead-pa)/2;sync_avg=sync_avg*0.9+d*0.1;
   /* GGPO-style: give the advantage back gradually by stretching frames a little (<= 2.5 ms each, invisible) through
      the 60 Hz pacer; only a large advantage (a peer hitch) still holds whole frames, and at most 2 per second */
   if(sync_avg>0.2){double ms=sync_avg*FRAME_MS*0.15;if(ms>2.5)ms=2.5;det_pace_slow(ms);st_slow++;st_slowms+=ms;}
   if(loadable&&++since_stall>30&&sync_avg>=4.0){int n=(int)(sync_avg-1.5);if(n>4)n=4;double t0=now_ms();sleep_until(t0+n*FRAME_MS);
    st_stall++;st_stallfr+=(uint64_t)n;st_stallms+=now_ms()-t0;since_stall=0;sync_avg-=n;waited=1;}}}
 {static int tf=-2;if(tf==-2){const char*e=getenv("TVC_NET_TESTDESYNC");tf=e?atoi(e):-1;}   /* test: corrupt one RAM byte here */
  if(cur==tf){int nf=(cur+tvc_np_hash_every()-1)/tvc_np_hash_every()*tvc_np_hash_every();uint32_t a=tvc_np_chunk_addr(tvc_np_chunk_of(nf))+0x80000u;   /* the next checkpoint's chunk */*MP(a)^=0x5A;nlog("TEST: flipped RAM byte %08X at session frame %d",a,cur);}}
 {static int df=-2;static uint32_t da,dn;if(df==-2){const char*e=getenv("TVC_NET_DUMP");df=-1;if(e)sscanf(e,"%d:%x:%x",&df,&da,&dn);}   /* diag: frame:addr:len -> netdump_<frame>.bin */
  if(df>=0&&cur>=df&&cur<df+4){char nm[64];snprintf(nm,sizeof nm,"netdump_%d.bin",cur);FILE*f=fopen(nm,"wb");if(f){fwrite(MP(da),1,dn,f);fclose(f);}}}
 double ts0=now_ms();int rl0=rl_get();save_frame(cur,rl0);double ts1=now_ms();
 TvcNpFrameInputs in=inputs_for(cur,rl0);
 send_input();
 compare_hashes();double ts2=now_ms();pf_save=ts1-ts0;pf_misc=ts2-ts1;pf_pre=ts0-t;
 if(waited)det_pace_reset();
 if(cur>0&&cur%600==0)stats_window();
 if(c_exit>=0&&cur>=c_exit)finish();
 t_adv=now_ms();adv_dr0=g_gx_drain_tb;adv_gx0=g_gx_tb;tvc_np_advance(&in,TVC_NP_LIVE);tvc_np_after_frame();cur++;}

static void session_main(void*u){(void)u;
 if(!handshake()){g_det_script_direct=1;det_clear_input(0);det_clear_input(1);tvc_np_detach();}
 cur=0;for(;;)step();}
