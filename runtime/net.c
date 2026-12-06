/* Online (delay-based) netplay. Both sides run the deterministic mode (TVC_DET) from boot; every game frame (pad read)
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
#define NET_VER 1
#define DELAY_DEF 3
enum{P_HELLO=1,P_WELCOME,P_FILE,P_FILEACK,P_GO,P_INPUT,P_BYE,P_PUNCH};
int g_net;            /* 0 off, 1 host, 2 guest */
const char*g_nand="nand";
static SOCKET sk=INVALID_SOCKET;static struct sockaddr_in peer;static int delay=DELAY_DEF,peer_ok;
static uint64_t loc[1<<16],rem[1<<16];static uint8_t haverem[1<<16];static uint32_t remmax;  /* ring by frame */
static uint64_t hl[64],hr[64];static uint32_t hlf[64],hrf[64];static volatile int desync;
/* identity = game executable (main.dol) + protocol version; builds made with other compilers are accepted (the periodic hash catches any real difference) */
static uint64_t exe_hash(const char*root){char p[MAX_PATH];snprintf(p,MAX_PATH,"%s/sys/main.dol",root);FILE*f=fopen(p,"rb");uint64_t h=1469598103934665603ull;if(!f)return 0;
 static uint8_t b[1<<16];size_t n;while((n=fread(b,1,sizeof b,f))>0)for(size_t i=0;i<n;i++){h^=b[i];h*=1099511628211ull;}fclose(f);return h;}
static int sendp(const void*b,int n){return sendto(sk,(const char*)b,n,0,(struct sockaddr*)&peer,sizeof peer);}
static int recvp(void*b,int n,int ms,struct sockaddr_in*from){fd_set s;FD_ZERO(&s);FD_SET(sk,&s);struct timeval tv={ms/1000,(ms%1000)*1000};if(select(0,&s,0,0,&tv)<=0)return 0;
 struct sockaddr_in a;int al=sizeof a;int r=recvfrom(sk,(char*)b,n,0,(struct sockaddr*)&a,&al);if(r>0&&from)*from=a;return r;}
/* ---- room code: IPv4 + port, 48 bits, base32 (no 0/O/1/I), XOR-scrambled; it hides the address from casual view only ---- */
static const char*B32="23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
static void mkcode(uint32_t ip,uint16_t port,char*o){uint64_t v=((uint64_t)ip<<16|port)^0x5A3C96E1B27Dull;v&=0xFFFFFFFFFFFFull;char t[11];for(int i=9;i>=0;i--){t[i]=B32[v&31];v>>=5;}
 sprintf(o,"%.5s-%.5s",t,t+5);}
static int rdcode(const char*s,uint32_t*ip,uint16_t*port){uint64_t v=0;int n=0;for(;*s;s++){char c=*s;if(c>='a'&&c<='z')c-=32;if(c=='-'||c==' ')continue;const char*p=strchr(B32,c);if(!p)return 0;v=v<<5|(uint64_t)(p-B32);n++;}
 if(n!=10)return 0;v^=0x5A3C96E1B27Dull;v&=0xFFFFFFFFFFFFull;*ip=(uint32_t)(v>>16);*port=(uint16_t)v;return 1;}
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
  if(rdcode(l,&ip,&pt)){punch_to.sin_family=AF_INET;punch_to.sin_port=htons(pt);punch_to.sin_addr.s_addr=htonl(ip);InterlockedExchange(&punch_ok,1);printf("[online] Conectando con tu rival...\n");}
  else printf("[online] Ese codigo no es valido, revisalo y vuelve a escribirlo:\n");}return 0;}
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
typedef struct{uint8_t t;uint32_t frame;uint8_t n;uint64_t in[8];uint32_t hf;uint64_t h;}PInput;   /* inputs for frames frame-n+1..frame */
#pragma pack(pop)
extern int cfg_lang,cfg_widescreen,cfg_p2;
static void fail(const char*m){fprintf(stdout,"\n[online] %s\n",m);fflush(stdout);MessageBoxA(0,m,"TvC online",MB_ICONERROR);ExitProcess(3);}
/* called from main() before the machine starts; returns 1 if a netplay session was set up */
int net_init(int argc,char**argv,const char*root){int mode=0;const char*arg=0;
 for(int i=1;i<argc;i++){if(!strcmp(argv[i],"--host")){mode=1;if(i+1<argc&&argv[i+1][0]!='-')arg=argv[++i];}else if(!strcmp(argv[i],"--join")&&i+1<argc){mode=2;arg=argv[++i];}else if(!strcmp(argv[i],"--delay")&&i+1<argc)delay=atoi(argv[++i]);}
 if(!mode)return 0;sf_init();if(delay<1)delay=1;if(delay>8)delay=8;
 WSADATA w;WSAStartup(MAKEWORD(2,2),&w);sk=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);uint64_t eh=exe_hash(root)^(uint64_t)NET_VER*0x9E3779B97F4A7C15ull;setvbuf(stdout,0,_IONBF,0);
 if(mode==1){uint16_t port=(uint16_t)(arg?atoi(arg):7777);struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons(port);if(bind(sk,(struct sockaddr*)&a,sizeof a))fail("No se pudo abrir el puerto UDP (¿ya hay otra partida abierta?).");
  printf("[online] Abriendo el puerto %u en el router (UPnP)...\n",port);UPA u={port,0,0};HANDLE t=CreateThread(0,0,upnp_th,&u,0,0);WaitForSingleObject(t,8000);
  uint32_t ext=0;uint16_t eport=port;{uint32_t sip;uint16_t sp;if(stun_map(&sip,&sp)){ext=htonl(sip);eport=sp;}else{if(u.ok&&u.ext&&u.ext!=INADDR_NONE)ext=u.ext;printf("[online] AVISO: no llega respuesta de internet; el cortafuegos o el antivirus pueden estar bloqueando tvc.exe.\n");}}
  uint32_t li=local_ip();char code[16],lcode[16];mkcode(ntohl(ext),eport,code);mkcode(ntohl(li),port,lcode);
  printf("\n  ==========================================\n   Codigo de sala:  %s   (copiado)\n   En tu misma red local usa:  %s\n  ==========================================\n\n[online] Esperando al rival...\n\n   Si en unos segundos no conecta, tu rival vera un\n   \"codigo de respuesta\": escribelo aqui y pulsa Intro.\n\n",ext?code:"(sin IP publica)",lcode);clip(ext?code:lcode);
  CloseHandle(CreateThread(0,0,read_reply,0,0,0));
  uint8_t b[1500];struct sockaddr_in f;for(;;){if(punch_ok){uint8_t pk=P_PUNCH;sendto(sk,(const char*)&pk,1,0,(struct sockaddr*)&punch_to,sizeof punch_to);}int n=recvp(b,sizeof b,200,&f);if(n>=(int)sizeof(PHello)&&b[0]==P_HELLO){PHello*h=(PHello*)b;peer=f;
    if(h->ver!=NET_VER||h->exe!=eh){uint8_t by=P_BYE;sendp(&by,1);printf("[online] El rival tiene otra version del juego o del port. Rechazado.\n");continue;}break;}}
  printf("[online] Rival conectado. Enviando partida guardada...\n");
  uint8_t*fb[2]={0,0};int fs[2];for(int i=0;i<2;i++)fs[i]=rdf(root,g_nand,SF[i],&fb[i]);
  PWelcome wm={P_WELCOME,NET_VER,(uint8_t)delay,(uint8_t)cfg_lang,(uint8_t)cfg_widescreen,{(uint32_t)fs[0],(uint32_t)fs[1]}};
  for(int i=0;i<2;i++)wrf(root,SF[i],fb[i],fs[i]);
  /* welcome, then each 1 KB chunk until acked */
  for(int k=0;k<50;k++){sendp(&wm,sizeof wm);int n=recvp(b,sizeof b,200,0);if(n>0&&b[0]==P_FILEACK)break;}
  for(int i=0;i<2;i++)for(uint32_t o=0;o<(uint32_t)fs[i];o+=1024){PFile pf={P_FILE,(uint8_t)i,o,(uint16_t)((uint32_t)fs[i]-o<1024?(uint32_t)fs[i]-o:1024)};memcpy(pf.d,fb[i]+o,pf.n);
    for(int k=0;;k++){if(k>100)fail("Se perdio la conexion al enviar la partida guardada.");sendp(&pf,6+2+pf.n+0);int n=recvp(b,sizeof b,150,0);if(n>=6&&b[0]==P_FILEACK&&b[1]==i&&*(uint32_t*)(b+2)==o)break;}}
  for(int k=0;k<20;k++){uint8_t g=P_GO;sendp(&g,1);int n=recvp(b,sizeof b,100,0);if(n>0&&b[0]==P_GO)break;}
 }else{uint32_t ip;uint16_t port;char hs[64];if(strchr(arg,'.')){snprintf(hs,64,"%s",arg);char*c=strchr(hs,':');port=c?(uint16_t)atoi(c+1):7777;if(c)*c=0;ip=ntohl(inet_addr(hs));}
  else if(!rdcode(arg,&ip,&port))fail("Codigo de sala no valido.");
  peer.sin_family=AF_INET;peer.sin_port=htons(port);peer.sin_addr.s_addr=htonl(ip);struct sockaddr_in a={0};a.sin_family=AF_INET;bind(sk,(struct sockaddr*)&a,sizeof a);
  {uint32_t sip;uint16_t sp;char rc[16];if(stun_map(&sip,&sp)){mkcode(sip,sp,rc);clip(rc);
    printf("\n  ==========================================\n   Tu codigo de respuesta:  %s   (copiado)\n   Si no conecta solo, pasaselo al anfitrion\n   para que lo escriba en su ventana.\n  ==========================================\n\n",rc);}
   else printf("\n[online] AVISO: no se pudo obtener tu codigo de respuesta (no llega respuesta de internet).\n         Causa probable: el cortafuegos o el antivirus bloquean tvc.exe. Permitelo y vuelve a intentarlo.\n\n");}
  printf("[online] Conectando con la sala (se reintenta durante 5 minutos)...\n");PHello h={P_HELLO,NET_VER,eh};uint8_t b[1500];PWelcome wm;int got=0;
  for(int k=0;k<1500&&!got;k++){sendp(&h,sizeof h);int n=recvp(b,sizeof b,200,0);if(n>0&&b[0]==P_BYE)fail("El anfitrion tiene otra version del juego o del port.");if(n>=(int)sizeof wm&&b[0]==P_WELCOME){memcpy(&wm,b,sizeof wm);got=1;}}
  if(!got)fail("No se pudo conectar. Comprueba el codigo y que el anfitrion este esperando.");
  delay=wm.delay;cfg_lang=wm.lang;cfg_widescreen=wm.wide;uint8_t*fb[2]={malloc(wm.sz[0]+1),malloc(wm.sz[1]+1)};uint32_t have[2]={0,0};
  printf("[online] Recibiendo partida guardada del anfitrion...\n");
  for(int k=0;;k++){int n=recvp(b,sizeof b,3000,0);if(n<=0)fail("Se perdio la conexion al recibir la partida guardada.");
   if(b[0]==P_WELCOME){uint8_t ak[6]={P_FILEACK,0xFF};sendp(ak,6);continue;}
   if(b[0]==P_FILE){PFile*pf=(PFile*)b;if(pf->file<2&&pf->off+pf->n<=wm.sz[pf->file]){memcpy(fb[pf->file]+pf->off,pf->d,pf->n);if(pf->off+pf->n>have[pf->file])have[pf->file]=pf->off+pf->n;}uint8_t ak[6]={P_FILEACK,pf->file};memcpy(ak+2,&pf->off,4);sendp(ak,6);}
   if(b[0]==P_GO&&have[0]>=wm.sz[0]&&have[1]>=wm.sz[1]){uint8_t g=P_GO;for(int i=0;i<5;i++)sendp(&g,1);break;}}
  for(int i=0;i<2;i++)wrf(root,SF[i],fb[i],(int)wm.sz[i]);}
 g_net=mode;peer_ok=1;g_nand="nand_online";cfg_p2=1;_putenv("TVC_DET=1");
 u_long nb=1;ioctlsocket(sk,FIONBIO,&nb);printf("[online] Conectado. Retardo %d fotogramas. Eres el jugador %d.\n",delay,mode);return 1;}
/* ---- per-frame exchange (CPU thread, at the game's read of pad 0) ---- */
static void pump(void){uint8_t b[1500];for(;;){struct sockaddr_in f;int al=sizeof f;int n=recvfrom(sk,(char*)b,sizeof b,0,(struct sockaddr*)&f,&al);if(n<=0)break;
 if(b[0]==P_INPUT&&n>=(int)sizeof(PInput)){PInput*p=(PInput*)b;for(int i=0;i<p->n&&i<8;i++){uint32_t fr=p->frame-i;if(fr>p->frame)break;rem[fr&0xFFFF]=p->in[i];haverem[fr&0xFFFF]=1;if(fr>remmax)remmax=fr;}
  if(p->hf){hr[(p->hf/120)&63]=p->h;hrf[(p->hf/120)&63]=p->hf;}}
 else if(b[0]==P_BYE){MessageBoxA(0,"El rival ha salido de la partida.","TvC online",MB_ICONINFORMATION);ExitProcess(0);}}}
static uint32_t lastsent;static uint32_t hf_last;static uint64_t h_last;
static void send_inputs(uint32_t upto){PInput p={P_INPUT,upto,8};for(int i=0;i<8;i++){uint32_t fr=upto-i;p.in[i]=(fr<=upto)?loc[fr&0xFFFF]:0;}p.hf=hf_last;p.h=h_last;sendp(&p,sizeof p);}
/* f = game frame; local = this machine's pad (h<<32|l); returns pads for P1/P2 */
void net_frame(uint32_t f,uint64_t local,uint64_t*p1,uint64_t*p2){
 /* local input captured now is used at frame f+delay; frames < delay use neutral input */
 if(f==1)for(int i=1;i<=delay;i++){loc[i&0xFFFF]=0;}
 loc[(f+delay)&0xFFFF]=local;lastsent=f+delay;send_inputs(lastsent);
 if(f%120==0){const uint64_t*m=(const uint64_t*)MP(0x80000000u);uint64_t h=1469598103934665603ull;for(uint32_t i=0;i<(24u<<20)/8;i++){h^=m[i];h*=1099511628211ull;}hl[(f/120)&63]=h;hlf[(f/120)&63]=f;hf_last=f;h_last=h;}
 uint32_t t0=GetTickCount();int k=0;
 while(f>delay&&!(haverem[f&0xFFFF]&&remmax>=f)){pump();if(haverem[f&0xFFFF]&&remmax>=f)break;if(++k%50==0)send_inputs(lastsent);Sleep(0);
  if(GetTickCount()-t0>10000){MessageBoxA(0,"Se ha perdido la conexion con el rival.","TvC online",MB_ICONERROR);ExitProcess(0);}}
 {static uint32_t wt,wn,w5;uint32_t d=GetTickCount()-t0;wt+=d;if(d>=5)w5++;if(++wn%600==0){fprintf(stderr,"[online] f=%u wait avg %.2fms >=5ms:%u\n",f,wt/600.0,w5);wt=0;w5=0;}}
 pump();uint64_t r=f>delay?rem[f&0xFFFF]:0,l=loc[f&0xFFFF];haverem[(f-delay*4)&0xFFFF]=0;
 {uint32_t s=(f/120)&63;if(hlf[s]==hrf[s]&&hlf[s]&&hl[s]!=hr[s]&&!desync){desync=1;fprintf(stderr,"[online] DESYNC at frame %u\n",hlf[s]);}}
 if(g_net==1){*p1=l;*p2=r;}else{*p1=r;*p2=l;}}
int net_desync(void){return desync;}
void net_quit(void){if(g_net&&sk!=INVALID_SOCKET){uint8_t by=P_BYE;for(int i=0;i<3;i++)sendp(&by,1);}}
