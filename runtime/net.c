/* Online netplay with rollback (GGPO model): the local pad is used DELAY (default 1) frames later and sent at once; the
   remote pad for a frame not received yet is predicted (= its last known value) and the frame runs anyway. When the real
   remote input arrives and differs from the prediction, the state is restored from the snapshot of that frame (st_load) and
   the frames up to the present are run again without being shown (g_noshow). A snapshot is taken every frame (st_save).
   At most MAXPRED frames are run ahead of the last confirmed remote input; beyond that this side waits. Each side reports its
   frame advantage and the one that is ahead slows down a little (os_pace_delay), so neither keeps rolling back. TVC_NORB=1
   (on both machines) = old delay-only mode. Previous description:
   Online (delay-based) netplay. Both sides run the deterministic mode (TVC_DET) from boot; every game frame (pad read)
   the local pad is sent for frame f+DELAY and the remote pad for frame f is awaited, so both machines feed the game the
   same inputs and compute the same match. Host = player 1, guest = player 2.
   Lobby:  tvc.exe <data> --host [port]     prints a room code (copied to the clipboard), maps the UDP port with UPnP
           tvc.exe <data> --join CODE|ip:port
   The host's save (backup.bin/banner.bin), language and aspect are sent to the guest; both play on a copy (nand_online),
   so real saves are untouched. A MEM1 hash is compared every 120 frames to detect desyncs. */
#define COBJMACROS
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <oleauto.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ppc.h"
#include "lobby_proto.h"
#define NET_VER 2
#define DELAY_DEF 1
#define MAXPRED 8
enum{P_HELLO=1,P_WELCOME,P_FILE,P_FILEACK,P_GO,P_INPUT,P_BYE,P_PUNCH};
int g_net;            /* 0 off, 1 host, 2 guest */
const char*g_nand="nand";
static SOCKET sk=INVALID_SOCKET;static struct sockaddr_in peer;static int delay=DELAY_DEF,peer_ok;
static uint64_t loc[1<<16],rem[1<<16];static uint8_t haverem[1<<16];static uint32_t remmax;  /* ring by frame */
static uint32_t peer_ack,conf,checked;static int32_t peer_adv,my_adv;
static uint64_t hl[64],hr[64];static uint32_t hlf[64],hrf[64];static volatile int desync;
/* identity = game executable (main.dol) + protocol version; builds made with other compilers are accepted (the periodic hash catches any real difference) */
static uint64_t exe_hash(const char*root){char p[MAX_PATH];snprintf(p,MAX_PATH,"%s/sys/main.dol",root);FILE*f=fopen(p,"rb");uint64_t h=1469598103934665603ull;if(!f)return 0;
 static uint8_t b[1<<16];size_t n;while((n=fread(b,1,sizeof b,f))>0)for(size_t i=0;i<n;i++){h^=b[i];h*=1099511628211ull;}fclose(f);return h;}
static int relay;static uint64_t m_token;static struct sockaddr_in m_srv;   /* lobby match: relay through the server when no direct path */
static int sendp_(const void*b,int n){if(relay){uint8_t o[1600];LbRelayHdr h={C_RELAY,m_token};memcpy(o,&h,sizeof h);memcpy(o+sizeof h,b,n);return sendto(sk,(const char*)o,(int)sizeof h+n,0,(struct sockaddr*)&m_srv,sizeof m_srv);}
 return sendto(sk,(const char*)b,n,0,(struct sockaddr*)&peer,sizeof peer);}
/* receive one datagram; relayed packets are unwrapped and appear to come from the peer */
static int rxp(void*b,int n,struct sockaddr_in*a){int al=sizeof*a;int r=recvfrom(sk,(char*)b,n,0,(struct sockaddr*)a,&al);
 if(r>0&&relay&&a->sin_addr.s_addr==m_srv.sin_addr.s_addr&&a->sin_port==m_srv.sin_port){if(((uint8_t*)b)[0]!=S_RELAY)return -2;memmove(b,(uint8_t*)b+1,r-1);*a=peer;return r-1;}return r;}
/* test aid: TVC_NETLAG=ms one-way delay (+-25% jitter), TVC_NETLOSS=percent dropped */
typedef struct{DWORD due;int n;uint8_t b[200];}LQ;static LQ lq[1024];static uint32_t lq_w,lq_r;static int lag=-1,loss;
static void lag_flush(void){DWORD now=GetTickCount();while(lq_r!=lq_w&&(int)(now-lq[lq_r&1023].due)>=0){sendp_(lq[lq_r&1023].b,lq[lq_r&1023].n);lq_r++;}}
static int sendp(const void*b,int n){if(lag<0){const char*e=getenv("TVC_NETLAG");lag=e?atoi(e):0;e=getenv("TVC_NETLOSS");loss=e?atoi(e):0;}
 if(loss&&rand()%100<loss)return n;if(!lag||n>200||lq_w-lq_r>=1024)return sendp_(b,n);
 DWORD d=(DWORD)(lag+(rand()%(lag/2+1))-lag/4);DWORD due=GetTickCount()+d;if(lq_w!=lq_r&&(int)(due-lq[(lq_w-1)&1023].due)<0)due=lq[(lq_w-1)&1023].due;   /* keep order */
 LQ*q=&lq[lq_w&1023];q->due=due;q->n=n;memcpy(q->b,b,n);lq_w++;lag_flush();return n;}
static int recvp(void*b,int n,int ms,struct sockaddr_in*from){fd_set s;FD_ZERO(&s);FD_SET(sk,&s);struct timeval tv={ms/1000,(ms%1000)*1000};if(select(0,&s,0,0,&tv)<=0)return 0;
 struct sockaddr_in a;int r=rxp(b,n,&a);if(r==-2)return 0;if(r>0&&from)*from=a;return r;}
/* ---- room code: IPv4 + port, 48 bits, base32 (no 0/O/1/I), XOR-scrambled; it hides the address from casual view only ---- */
static const char*B32="23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
static void mkcode(uint32_t ip,uint16_t port,char*o){uint64_t v=((uint64_t)ip<<16|port)^0x5A3C96E1B27Dull;v&=0xFFFFFFFFFFFFull;char t[11];for(int i=9;i>=0;i--){t[i]=B32[v&31];v>>=5;}
 sprintf(o,"%.5s-%.5s",t,t+5);}
static int rdcode(const char*s,uint32_t*ip,uint16_t*port){uint64_t v=0;int n=0;for(;*s;s++){char c=*s;if(c>='a'&&c<='z')c-=32;if(c=='-'||c==' ')continue;const char*p=strchr(B32,c);if(!p)return 0;v=v<<5|(uint64_t)(p-B32);n++;}
 if(n!=10)return 0;v^=0x5A3C96E1B27Dull;v&=0xFFFFFFFFFFFFull;*ip=(uint32_t)(v>>16);*port=(uint16_t)v;return 1;}
void net_mkcode(uint32_t ip,uint16_t port,char*o){mkcode(ip,port,o);}int net_rdcode(const char*s,uint32_t*ip,uint16_t*port){return rdcode(s,ip,port);}
/* ---- UPnP port mapping through Windows' NATUPnP COM object (hnetcfg); interfaces declared by hand (not in MinGW) ---- */
typedef struct ISPM ISPM;typedef struct ISPMC ISPMC;typedef struct IUNAT IUNAT;
typedef struct{HRESULT(STDMETHODCALLTYPE*qi)(void*,REFIID,void**);ULONG(STDMETHODCALLTYPE*ar)(void*);ULONG(STDMETHODCALLTYPE*rl)(void*);void*d[4];
 HRESULT(STDMETHODCALLTYPE*get_ExternalIPAddress)(ISPM*,BSTR*);}ISPMV;struct ISPM{ISPMV*v;};
typedef struct{HRESULT(STDMETHODCALLTYPE*qi)(void*,REFIID,void**);ULONG(STDMETHODCALLTYPE*ar)(void*);ULONG(STDMETHODCALLTYPE*rl)(void*);void*d[4];void*ne,*item,*count;
 HRESULT(STDMETHODCALLTYPE*Remove)(ISPMC*,long,BSTR);HRESULT(STDMETHODCALLTYPE*Add)(ISPMC*,long,BSTR,long,BSTR,VARIANT_BOOL,BSTR,ISPM**);}ISPMCV;struct ISPMC{ISPMCV*v;};
typedef struct{HRESULT(STDMETHODCALLTYPE*qi)(void*,REFIID,void**);ULONG(STDMETHODCALLTYPE*ar)(void*);ULONG(STDMETHODCALLTYPE*rl)(void*);void*d[4];
 HRESULT(STDMETHODCALLTYPE*get_StaticPortMappingCollection)(IUNAT*,ISPMC**);}IUNATV;struct IUNAT{IUNATV*v;};
static const GUID CLSID_UPNPNAT={0xAE1E00AA,0x3FD5,0x403C,{0x8A,0x27,0x2B,0xBD,0xC3,0x0C,0xD0,0xE1}};
static const GUID IID_IUPNPNAT={0xB171C812,0xCC76,0x485A,{0x94,0xD8,0xB6,0xB3,0xA2,0x79,0x4E,0x99}};
static uint32_t local_ip(void){SOCKET s=socket(AF_INET,SOCK_DGRAM,0);struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons(53);a.sin_addr.s_addr=inet_addr("8.8.8.8");
 uint32_t r=0;if(connect(s,(struct sockaddr*)&a,sizeof a)==0){int l=sizeof a;getsockname(s,(struct sockaddr*)&a,&l);r=a.sin_addr.s_addr;}closesocket(s);return r;}   /* no packet is sent */
typedef struct{uint16_t port;uint32_t ext;int ok;}UPA;
static DWORD WINAPI upnp_th(void*p){UPA*u=p;CoInitializeEx(0,COINIT_MULTITHREADED);IUNAT*n=0;ISPMC*c=0;ISPM*m=0;
 if(SUCCEEDED(CoCreateInstance(&CLSID_UPNPNAT,0,CLSCTX_ALL,&IID_IUPNPNAT,(void**)&n))&&n&&SUCCEEDED(n->v->get_StaticPortMappingCollection(n,&c))&&c){
  uint32_t li=local_ip();WCHAR ws[32];struct in_addr ia;ia.s_addr=li;MultiByteToWideChar(CP_ACP,0,inet_ntoa(ia),-1,ws,32);
  BSTR pr=SysAllocString(L"UDP"),cl=SysAllocString(ws),de=SysAllocString(L"TvC online");c->v->Remove(c,u->port,pr);
  if(SUCCEEDED(c->v->Add(c,u->port,pr,u->port,cl,VARIANT_TRUE,de,&m))&&m){BSTR ip=0;if(SUCCEEDED(m->v->get_ExternalIPAddress(m,&ip))&&ip){char a[64];WideCharToMultiByte(CP_ACP,0,ip,-1,a,64,0,0);u->ext=inet_addr(a);SysFreeString(ip);}u->ok=1;}
  SysFreeString(pr);SysFreeString(cl);SysFreeString(de);}
 return 0;}
static void upnp_unmap(uint16_t port){CoInitializeEx(0,COINIT_MULTITHREADED);IUNAT*n=0;ISPMC*c=0;if(SUCCEEDED(CoCreateInstance(&CLSID_UPNPNAT,0,CLSCTX_ALL,&IID_IUPNPNAT,(void**)&n))&&n&&SUCCEEDED(n->v->get_StaticPortMappingCollection(n,&c))&&c){BSTR pr=SysAllocString(L"UDP");c->v->Remove(c,port,pr);SysFreeString(pr);}}
/* ---- STUN: public address (ip+port as seen from the internet) of our socket; only the request header is sent ---- */
static int stun_one(const char*host,const char*svc,uint32_t*ip,uint16_t*port){struct addrinfo h={0},*r=0;h.ai_family=AF_INET;h.ai_socktype=SOCK_DGRAM;if(getaddrinfo(host,svc,&h,&r)||!r)return 0;
 uint8_t q[20]={0,1,0,0,0x21,0x12,0xA4,0x42};for(int i=8;i<20;i++)q[i]=(uint8_t)rand();int ok=0;
 for(int t=0;t<3&&!ok;t++){sendto(sk,(const char*)q,20,0,r->ai_addr,(int)r->ai_addrlen);uint8_t b[512];struct sockaddr_in f;int n=recvp(b,sizeof b,700,&f);
  if(n<20||b[0]!=1||b[1]!=1)continue;for(int o=20;o+8<=n;){int ty=b[o]<<8|b[o+1],ln=b[o+2]<<8|b[o+3];if(ty==0x20&&ln>=8){*port=(uint16_t)((b[o+6]<<8|b[o+7])^0x2112);*ip=((uint32_t)b[o+8]<<24|b[o+9]<<16|b[o+10]<<8|b[o+11])^0x2112A442u;ok=1;}o+=4+((ln+3)&~3);}}
 freeaddrinfo(r);return ok;}
static int stun_map(uint32_t*ip,uint16_t*port){static const char*S[][2]={{"stun.l.google.com","19302"},{"stun.cloudflare.com","3478"},{"stun1.l.google.com","19302"},{"global.stun.twilio.com","3478"},{"stun.nextcloud.com","443"}};
 for(unsigned i=0;i<sizeof S/sizeof S[0];i++)if(stun_one(S[i][0],S[i][1],ip,port))return 1;return 0;}
/* host: the guest's reply code typed in the console -> we send packets to it so both routers open (UDP hole punching) */
static volatile LONG punch_ok;static struct sockaddr_in punch_to;
static DWORD WINAPI read_reply(void*a){(void)a;char l[128];while(fgets(l,sizeof l,stdin)){uint32_t ip;uint16_t pt;char*e=strpbrk(l,"\r\n");if(e)*e=0;if(!l[0])continue;
  if(rdcode(l,&ip,&pt)){punch_to.sin_family=AF_INET;punch_to.sin_port=htons(pt);punch_to.sin_addr.s_addr=htonl(ip);InterlockedExchange(&punch_ok,1);printf("[online] Connecting to your opponent...\n");}
  else printf("[online] That code is not valid, check it and type it again:\n");}return 0;}
/* ---- save files ---- */
/* the disc's NAND title directory (region game ID, see ios.c) */
static char SF[2][64];static void sf_init(void){const char*ios_title_dir(void);const char*d=ios_title_dir()+1;snprintf(SF[0],64,"%s/backup.bin",d);snprintf(SF[1],64,"%s/banner.bin",d);}
static int rdf(const char*root,const char*sub,const char*rel,uint8_t**b){char p[1024];snprintf(p,1024,"%s/../%s/%s",root,sub,rel);FILE*f=fopen(p,"rb");if(!f)return 0;fseek(f,0,SEEK_END);long n=ftell(f);fseek(f,0,SEEK_SET);*b=malloc(n>0?n:1);fread(*b,1,n,f);fclose(f);return (int)n;}
static void wrf(const char*root,const char*rel,const uint8_t*b,int n){char p[1024];snprintf(p,1024,"%s/../nand_online/%s",root,rel);for(char*q=p+3;*q;q++)if(*q=='/'||*q=='\\'){char c=*q;*q=0;CreateDirectoryA(p,0);*q=c;}
 FILE*f=fopen(p,"wb");if(f){fwrite(b,1,n,f);fclose(f);}}
static void clip(const char*s){if(!OpenClipboard(0))return;EmptyClipboard();size_t n=strlen(s)+1;HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,n);memcpy(GlobalLock(h),s,n);GlobalUnlock(h);SetClipboardData(CF_TEXT,h);CloseClipboard();}
#pragma pack(push,1)
typedef struct{uint8_t t,ver;uint64_t exe;}PHello;
typedef struct{uint8_t t,ver,delay,lang,wide;uint32_t sz[2];}PWelcome;
typedef struct{uint8_t t,file;uint32_t off;uint16_t n;uint8_t d[1024];}PFile;
typedef struct{uint8_t t;uint32_t frame;uint8_t n;uint64_t in[16];uint32_t hf;uint64_t h;uint32_t ack;int32_t adv;}PInput;   /* inputs for frames frame-n+1..frame; ack = last remote frame confirmed here; adv = frame advantage */
#pragma pack(pop)
extern int cfg_lang,cfg_widescreen,cfg_p2;
static void fail(const char*m){fprintf(stdout,"\n[online] %s\n",m);fflush(stdout);MessageBoxA(0,m,"TvC online",MB_ICONERROR);ExitProcess(3);}
/* called from main() before the machine starts; returns 1 if a netplay session was set up */
static char s_root[1024];
uint64_t net_key(void){return exe_hash(s_root)^(uint64_t)NET_VER*0x9E3779B97F4A7C15ull;}
/* --match: both games restarted by the lobby; the server gives each the other's public + LAN address, then both send
   punch packets to both; the first address that answers is used, else the match is relayed through the server */
static void match_connect(const char*server,int role){char h[128];snprintf(h,sizeof h,"%s",server);int port=LB_PORT;char*c=strrchr(h,':');if(c){port=atoi(c+1);*c=0;}
 struct addrinfo hi={0},*r=0;hi.ai_family=AF_INET;hi.ai_socktype=SOCK_DGRAM;if(getaddrinfo(h,0,&hi,&r)||!r)fail("Cannot find the lobby server.");
 m_srv=*(struct sockaddr_in*)r->ai_addr;m_srv.sin_port=htons((uint16_t)port);freeaddrinfo(r);
 struct sockaddr_in a={0};a.sin_family=AF_INET;bind(sk,(struct sockaddr*)&a,sizeof a);int al=sizeof a;getsockname(sk,(struct sockaddr*)&a,&al);
 LbMHello mh={C_MHELLO,m_token,(uint8_t)role,htonl(local_ip()),a.sin_port};LbPeer pp;int got=0;uint8_t b[1500];
 printf("[online] Waiting for your opponent on the server...\n");
 for(int k=0;k<100&&!got;k++){sendto(sk,(const char*)&mh,sizeof mh,0,(struct sockaddr*)&m_srv,sizeof m_srv);int n=recvp(b,sizeof b,300,0);if(n>=(int)sizeof pp&&b[0]==S_PEER){memcpy(&pp,b,sizeof pp);got=1;}}
 if(!got)fail("Your opponent did not connect.");
 struct sockaddr_in cand[2]={{0},{0}};for(int i=0;i<2;i++)cand[i].sin_family=AF_INET;cand[0].sin_addr.s_addr=pp.ip;cand[0].sin_port=pp.port;cand[1].sin_addr.s_addr=pp.lan;cand[1].sin_port=pp.lanp;
 int ok=-1;DWORD t0=GetTickCount();uint8_t pk=P_PUNCH;int force_relay=getenv("TVC_FORCERELAY")!=0;   /* test aid */
 while(!force_relay&&ok<0&&GetTickCount()-t0<4000){for(int i=0;i<2;i++)sendto(sk,(const char*)&pk,1,0,(struct sockaddr*)&cand[i],sizeof cand[i]);
  struct sockaddr_in f;int n=recvp(b,sizeof b,100,&f);if(n>0&&f.sin_addr.s_addr!=m_srv.sin_addr.s_addr){for(int i=0;i<2;i++)if(f.sin_addr.s_addr==cand[i].sin_addr.s_addr&&f.sin_port==cand[i].sin_port)ok=i;if(ok<0){ok=0;cand[0]=f;}}}
 if(ok>=0){peer=cand[ok];for(int i=0;i<5;i++)sendto(sk,(const char*)&pk,1,0,(struct sockaddr*)&peer,sizeof peer);printf("[online] Direct connection to your opponent.\n");}
 else{relay=1;peer=cand[0];printf("[online] No direct connection: the server is used as a relay.\n");}}
int net_init(int argc,char**argv,const char*root){int mode=0;const char*arg=0;snprintf(s_root,sizeof s_root,"%s",root);int matched=0;const char*m_server=0;int lan=0,lport=0;const char*punch=0;
 for(int i=1;i<argc;i++){if(!strcmp(argv[i],"--host")){mode=1;if(i+1<argc&&argv[i+1][0]!='-')arg=argv[++i];}else if(!strcmp(argv[i],"--join")&&i+1<argc){mode=2;arg=argv[++i];}else if(!strcmp(argv[i],"--lan"))lan=1;else if(!strcmp(argv[i],"--lport")&&i+1<argc)lport=atoi(argv[++i]);else if(!strcmp(argv[i],"--punch")&&i+1<argc)punch=argv[++i];else if(!strcmp(argv[i],"--delay")&&i+1<argc)delay=atoi(argv[++i]);else if(!strcmp(argv[i],"--match")&&i+3<argc){m_server=argv[++i];m_token=strtoull(argv[++i],0,16);mode=atoi(argv[++i]);matched=1;if(mode<1||mode>2)mode=0;}}
 if(!mode)return 0;sf_init();if(delay<1)delay=1;if(delay>8)delay=8;
 WSADATA w;WSAStartup(MAKEWORD(2,2),&w);sk=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);uint64_t eh=exe_hash(root)^(uint64_t)NET_VER*0x9E3779B97F4A7C15ull;setvbuf(stdout,0,_IONBF,0);
 if(matched||lan){char lp[MAX_PATH];GetModuleFileNameA(0,lp,MAX_PATH);char*q=strrchr(lp,92);if(q)sprintf(q+1,"online_log_p%d.txt",mode);freopen(lp,"w",stdout);freopen(lp,"a",stderr);setvbuf(stderr,0,_IONBF,0);if(matched)match_connect(m_server,mode);}
 if(mode==1){if(!matched){uint16_t port=(uint16_t)(arg?atoi(arg):7777);struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons(port);if(bind(sk,(struct sockaddr*)&a,sizeof a))fail("Could not open the UDP port (is another match already open?).");
  if(punch){uint32_t ip;uint16_t pt;if(rdcode(punch,&ip,&pt)){punch_to.sin_family=AF_INET;punch_to.sin_port=htons(pt);punch_to.sin_addr.s_addr=htonl(ip);punch_ok=1;}}
  if(!lan){  printf("[online] Opening port %u on the router (UPnP)...\n",port);UPA u={port,0,0};HANDLE t=CreateThread(0,0,upnp_th,&u,0,0);WaitForSingleObject(t,8000);
  uint32_t ext=0;uint16_t eport=port;{uint32_t sip;uint16_t sp;if(stun_map(&sip,&sp)){ext=htonl(sip);eport=sp;}else{if(u.ok&&u.ext&&u.ext!=INADDR_NONE)ext=u.ext;printf("[online] WARNING: no reply from the internet; the firewall or antivirus may be blocking tvc.exe.\n");}}
  uint32_t li=local_ip();char code[16],lcode[16];mkcode(ntohl(ext),eport,code);mkcode(ntohl(li),port,lcode);
  printf("\n  ==========================================\n   Room code:  %s   (copied)\n   On the same local network use:  %s\n  ==========================================\n\n[online] Waiting for the opponent...\n\n   If it does not connect within a few seconds, your opponent\n   will see a \"reply code\": type it here and press Enter.\n\n",ext?code:"(no public IP)",lcode);clip(ext?code:lcode);
  CloseHandle(CreateThread(0,0,read_reply,0,0,0));}}
  uint8_t b[1500];struct sockaddr_in f;for(;;){if(punch_ok){uint8_t pk=P_PUNCH;sendto(sk,(const char*)&pk,1,0,(struct sockaddr*)&punch_to,sizeof punch_to);}int n=recvp(b,sizeof b,200,&f);if(n>=(int)sizeof(PHello)&&b[0]==P_HELLO){PHello*h=(PHello*)b;peer=f;
    if(h->ver!=NET_VER||h->exe!=eh){uint8_t by=P_BYE;sendp(&by,1);printf("[online] The opponent has a different version of the game or the port. Rejected.\n");continue;}break;}}
  printf("[online] Opponent connected. Sending the save data...\n");
  uint8_t*fb[2]={0,0};int fs[2];for(int i=0;i<2;i++)fs[i]=rdf(root,g_nand,SF[i],&fb[i]);
  PWelcome wm={P_WELCOME,NET_VER,(uint8_t)delay,(uint8_t)cfg_lang,(uint8_t)cfg_widescreen,{(uint32_t)fs[0],(uint32_t)fs[1]}};
  for(int i=0;i<2;i++)wrf(root,SF[i],fb[i],fs[i]);
  /* welcome, then each 1 KB chunk until acked */
  for(int k=0;k<50;k++){sendp(&wm,sizeof wm);int n=recvp(b,sizeof b,200,0);if(n>0&&b[0]==P_FILEACK)break;}
  for(int i=0;i<2;i++)for(uint32_t o=0;o<(uint32_t)fs[i];o+=1024){PFile pf={P_FILE,(uint8_t)i,o,(uint16_t)((uint32_t)fs[i]-o<1024?(uint32_t)fs[i]-o:1024)};memcpy(pf.d,fb[i]+o,pf.n);
    for(int k=0;;k++){if(k>100)fail("Connection lost while sending the save data.");sendp(&pf,6+2+pf.n+0);int n=recvp(b,sizeof b,150,0);if(n>=6&&b[0]==P_FILEACK&&b[1]==i&&*(uint32_t*)(b+2)==o)break;}}
  for(int k=0;k<20;k++){uint8_t g=P_GO;sendp(&g,1);int n=recvp(b,sizeof b,100,0);if(n>0&&b[0]==P_GO)break;}
 }else{if(!matched){uint32_t ip;uint16_t port;char hs[64];if(strchr(arg,'.')){snprintf(hs,64,"%s",arg);char*c=strchr(hs,':');port=c?(uint16_t)atoi(c+1):7777;if(c)*c=0;ip=ntohl(inet_addr(hs));}
  else if(!rdcode(arg,&ip,&port))fail("Invalid room code.");
  peer.sin_family=AF_INET;peer.sin_port=htons(port);peer.sin_addr.s_addr=htonl(ip);struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons((uint16_t)lport);if(bind(sk,(struct sockaddr*)&a,sizeof a)){a.sin_port=0;bind(sk,(struct sockaddr*)&a,sizeof a);}
  if(!lan){uint32_t sip;uint16_t sp;char rc[16];if(stun_map(&sip,&sp)){mkcode(sip,sp,rc);clip(rc);
    printf("\n  ==========================================\n   Your reply code:  %s   (copied)\n   If it does not connect by itself, give it to the host\n   to type into their window.\n  ==========================================\n\n",rc);}
   else printf("\n[online] WARNING: could not get your reply code (no reply from the internet).\n         Likely cause: the firewall or antivirus is blocking tvc.exe. Allow it and try again.\n\n");}
  }printf("[online] Connecting to the room (retrying for 5 minutes)...\n");PHello h={P_HELLO,NET_VER,eh};uint8_t b[1500];PWelcome wm;int got=0;
  for(int k=0;k<1500&&!got;k++){sendp(&h,sizeof h);int n=recvp(b,sizeof b,200,0);if(n>0&&b[0]==P_BYE)fail("The host has a different version of the game or the port.");if(n>=(int)sizeof wm&&b[0]==P_WELCOME){memcpy(&wm,b,sizeof wm);got=1;}}
  if(!got)fail("Could not connect. Check the code and that the host is waiting.");
  delay=wm.delay;cfg_lang=wm.lang;cfg_widescreen=wm.wide;uint8_t*fb[2]={malloc(wm.sz[0]+1),malloc(wm.sz[1]+1)};uint32_t have[2]={0,0};
  printf("[online] Receiving the save data from the host...\n");
  for(int k=0;;k++){int n=recvp(b,sizeof b,3000,0);if(n<=0)fail("Connection lost while receiving the save data.");
   if(b[0]==P_WELCOME){uint8_t ak[6]={P_FILEACK,0xFF};sendp(ak,6);continue;}
   if(b[0]==P_FILE){PFile*pf=(PFile*)b;if(pf->file<2&&pf->off+pf->n<=wm.sz[pf->file]){memcpy(fb[pf->file]+pf->off,pf->d,pf->n);if(pf->off+pf->n>have[pf->file])have[pf->file]=pf->off+pf->n;}uint8_t ak[6]={P_FILEACK,pf->file};memcpy(ak+2,&pf->off,4);sendp(ak,6);}
   if(b[0]==P_GO&&have[0]>=wm.sz[0]&&have[1]>=wm.sz[1]){uint8_t g=P_GO;for(int i=0;i<5;i++)sendp(&g,1);break;}}
  for(int i=0;i<2;i++)wrf(root,SF[i],fb[i],(int)wm.sz[i]);}
 g_net=mode;peer_ok=1;g_nand="nand_online";cfg_p2=1;_putenv("TVC_DET=1");
 u_long nb=1;ioctlsocket(sk,FIONBIO,&nb);printf("[online] Connected. Delay %d frames. You are player %d.\n",delay,mode);return 1;}
/* ---- per-frame exchange (CPU thread, at the game's read of pad 0) ---- */
static void pump(void){lag_flush();uint8_t b[1500];for(;;){struct sockaddr_in f;int n=rxp(b,sizeof b,&f);if(n==-2)continue;if(n<=0)break;
 if(b[0]==P_INPUT&&n>=(int)sizeof(PInput)){PInput*p=(PInput*)b;for(int i=0;i<p->n&&i<16;i++){uint32_t fr=p->frame-i;if(fr>p->frame)break;rem[fr&0xFFFF]=p->in[i];haverem[fr&0xFFFF]=1;if(fr>remmax)remmax=fr;}
  if(p->ack>peer_ack)peer_ack=p->ack;peer_adv=p->adv;
  if(p->hf){hr[(p->hf/120)&63]=p->h;hrf[(p->hf/120)&63]=p->hf;}}
 else if(b[0]==P_BYE){MessageBoxA(0,"The opponent left the match.","TvC online",MB_ICONINFORMATION);ExitProcess(0);}}}
static uint32_t lastsent;static uint32_t hf_last;static uint64_t h_last;
static uint64_t pred[1<<16];static int rb_off=-1;static uint32_t resim_to,n_rb,n_rbf,n_stall,n_hok;
static void send_inputs(uint32_t upto){PInput p={P_INPUT,upto,0};uint32_t from=peer_ack+1;if(upto-from>=16||from>upto)from=upto-15;int n=0;
 for(uint32_t fr=upto;n<16;fr--,n++){if(fr<from||fr>upto)break;p.in[n]=loc[fr&0xFFFF];}p.n=(uint8_t)n;p.hf=hf_last;p.h=h_last;p.ack=conf;p.adv=my_adv;sendp(&p,sizeof p);}
static uint64_t mem_hash(void){const uint64_t*m=(const uint64_t*)MP(0x80000000u);uint64_t h=1469598103934665603ull;for(uint32_t i=0;i<(24u<<20)/8;i++){h^=m[i];h*=1099511628211ull;}return h;}
static void advance_conf(void){while(haverem[(conf+1)&0xFFFF]&&conf+1<=remmax)conf++;}
/* f = game frame; local = this machine's pad (h<<32|l); returns pads for P1/P2 */
void net_frame(uint32_t f,uint64_t local,uint64_t*p1,uint64_t*p2){
 extern volatile int g_noshow;int st_save(uint32_t);void st_load(uint32_t);int st_have(uint32_t);void os_pace_delay(uint64_t);
 if(rb_off<0){rb_off=getenv("TVC_NORB")!=0;if(!conf)conf=(uint32_t)delay;}   /* frames 1..delay: neutral on both sides */
 if(f==1)for(int i=1;i<=delay;i++){loc[i&0xFFFF]=0;rem[i&0xFFFF]=0;haverem[i&0xFFFF]=1;}
 /* new frame (not a resimulation): its local input goes out now */
 if(f+delay>lastsent){loc[(f+delay)&0xFFFF]=local;lastsent=f+delay;}
 send_inputs(lastsent);pump();advance_conf();
 if(rb_off){   /* delay-only: wait for the real remote input of this frame */
  uint32_t t0=GetTickCount();int k=0;while(conf<f){pump();advance_conf();if(conf>=f)break;if(++k%50==0)send_inputs(lastsent);Sleep(0);
   if(GetTickCount()-t0>10000){MessageBoxA(0,"Lost the connection to the opponent.","TvC online",MB_ICONERROR);ExitProcess(0);}}}
 else{
  /* a prediction proved wrong: go back to the first wrong frame and run again up to here */
  if(f>resim_to){uint32_t top=conf<f-1?conf:f-1,bad=0;for(uint32_t fr=checked+1;fr<=top;fr++)if(pred[fr&0xFFFF]!=rem[fr&0xFFFF]){bad=fr;break;}
   if(bad){if(st_have(bad)){checked=bad-1;resim_to=f;n_rb++;n_rbf+=f-bad;g_noshow=1;st_load(bad);}   /* does not return */
    else{fprintf(stderr,"[online] rollback to %u impossible (snapshot gone)\n",bad);desync=1;}}
   checked=top>checked?top:checked;}
  /* too far ahead of the confirmed input: wait (the other side is late or packets are lost) */
  if(f>conf+MAXPRED){uint32_t t0=GetTickCount();int k=0;n_stall++;while(f>conf+MAXPRED){pump();advance_conf();if(f<=conf+MAXPRED)break;if(++k%50==0)send_inputs(lastsent);Sleep(1);
    if(GetTickCount()-t0>10000){MessageBoxA(0,"Lost the connection to the opponent.","TvC online",MB_ICONERROR);ExitProcess(0);}}
   os_pace_delay((uint64_t)(GetTickCount()-t0)*60750);}   /* the wait is not made up by running fast afterwards */
  st_save(f);   /* returns 1 when a rollback comes back here: the loop below then uses the corrected inputs */
  if(f>=resim_to)g_noshow=0;}
 /* remote input for this frame: real if known, else predicted = last known */
 uint64_t r;if(haverem[f&0xFFFF]&&f<=remmax)r=rem[f&0xFFFF];else{uint32_t lk=conf;r=rem[lk&0xFFFF];}pred[f&0xFFFF]=r;
 uint64_t l=loc[f&0xFFFF];haverem[(f+32768)&0xFFFF]=0;
 /* desync check on confirmed frames only (state at the start of frame F depends on inputs < F) */
 if(f%120==0&&f<=conf+1&&!g_noshow){uint64_t h=mem_hash();hl[(f/120)&63]=h;hlf[(f/120)&63]=f;hf_last=f;h_last=h;}
 {uint32_t s2=(f/120)&63;static uint32_t hok_f;if(hlf[s2]==hrf[s2]&&hlf[s2]&&hl[s2]==hr[s2]&&hok_f!=hlf[s2]){hok_f=hlf[s2];n_hok++;}
 if(hlf[s2]==hrf[s2]&&hlf[s2]&&hl[s2]!=hr[s2]&&!desync){desync=1;fprintf(stderr,"[online] DESYNC at frame %u\n",hlf[s2]);}}
 /* time sync: frame advantage = remote frame (estimated) - local frame; the side that is ahead slows down */
 if(!g_noshow){my_adv=(int32_t)(remmax-delay)-(int32_t)f;static int32_t acc;static uint32_t na;acc+=peer_adv-my_adv;
  if(++na==60){float d=acc/120.f;acc=0;na=0;if(d>=1.f){if(d>4.f)d=4.f;os_pace_delay((uint64_t)(d*1013000.0));}   /* ~1 frame of timebase per frame of advantage */
   static uint32_t lg;if(f-lg>=600){lg=f;fprintf(stderr,"[online] f=%u conf=%u rollbacks %u (%u frames) stalls %u adv %.1f hash ok %u\n",f,conf,n_rb,n_rbf,n_stall,d,n_hok);n_rb=n_rbf=n_stall=0;}}}
 if(g_net==1){*p1=l;*p2=r;}else{*p1=r;*p2=l;}}
int net_desync(void){return desync;}
void net_quit(void){if(g_net&&sk!=INVALID_SOCKET){uint8_t by=P_BYE;for(int i=0;i<3;i++)sendp(&by,1);}}
