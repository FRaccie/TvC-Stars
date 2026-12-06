/* TvC Stars lobby server: room list, match making, NAT introduction and relay fallback (UDP, one file).
   Build:  Linux   cc -O2 -o tvc_lobby lobby_server.c
           Windows cc -O2 -o tvc_lobby.exe lobby_server.c -lws2_32
   Run:    ./tvc_lobby [port]   (default 27450)
   Players only see rooms made by the same game executable + protocol version. Matches are played peer to peer
   (rollback in the game); the server only introduces the two players and relays when a direct path is impossible. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <winsock2.h>
typedef int socklen_t;
static uint64_t now_ms(void){return GetTickCount64();}
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <sys/time.h>
#define closesocket close
static uint64_t now_ms(void){struct timeval t;gettimeofday(&t,0);return (uint64_t)t.tv_sec*1000+t.tv_usec/1000;}
#endif
#include "../../runtime/lobby_proto.h"

typedef struct{int used;uint32_t id;struct sockaddr_in a;uint64_t key;char name[LB_NAME];uint64_t seen;int hosting;}Pl;
typedef struct{int used;uint64_t token,key;uint64_t made,seen;struct sockaddr_in a[2];uint32_t lan[2];uint16_t lanp[2];int have[2];char name[2][LB_NAME];}Mt;
#define MAXP 4096
#define MAXM 2048
static Pl pl[MAXP];static Mt mt[MAXM];static uint32_t next_id=1;static int sk;

static int same(const struct sockaddr_in*a,const struct sockaddr_in*b){return a->sin_addr.s_addr==b->sin_addr.s_addr&&a->sin_port==b->sin_port;}
static void tx(const struct sockaddr_in*to,const void*b,int n){sendto(sk,(const char*)b,n,0,(const struct sockaddr*)to,sizeof*to);}
static Pl*find_pl(const struct sockaddr_in*a){for(int i=0;i<MAXP;i++)if(pl[i].used&&same(&pl[i].a,a))return &pl[i];return 0;}
static Pl*pl_id(uint32_t id){for(int i=0;i<MAXP;i++)if(pl[i].used&&pl[i].id==id)return &pl[i];return 0;}
static Mt*find_mt(uint64_t tok){for(int i=0;i<MAXM;i++)if(mt[i].used&&mt[i].token==tok)return &mt[i];return 0;}
static uint64_t rnd64(void){uint64_t r=0;for(int i=0;i<4;i++)r=(r<<16)^(uint64_t)(rand()&0xFFFF);return r^now_ms()*0x9E3779B97F4A7C15ull;}

static void send_rooms(Pl*p){LbRooms r;memset(&r,0,sizeof r);r.t=S_ROOMS;int n=0;
 for(int i=0;i<MAXP&&n<LB_MAXROOMS;i++)if(pl[i].used&&pl[i].hosting&&pl[i].key==p->key&&&pl[i]!=p){r.r[n].id=pl[i].id;memcpy(r.r[n].name,pl[i].name,LB_NAME);n++;}
 r.n=(uint8_t)n;tx(&p->a,&r,(int)(sizeof r-sizeof r.r+n*sizeof r.r[0]));}

int main(int argc,char**argv){
#ifdef _WIN32
 WSADATA w;WSAStartup(MAKEWORD(2,2),&w);
#endif
 int port=argc>1?atoi(argv[1]):LB_PORT;srand((unsigned)time(0));
 sk=(int)socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);struct sockaddr_in a;memset(&a,0,sizeof a);a.sin_family=AF_INET;a.sin_port=htons((uint16_t)port);
 if(bind(sk,(struct sockaddr*)&a,sizeof a)){perror("bind");return 1;}
 printf("tvc lobby on udp %d\n",port);fflush(stdout);
 uint8_t b[1600];uint64_t last_gc=now_ms();
 for(;;){
  fd_set s;FD_ZERO(&s);FD_SET(sk,&s);struct timeval tv={1,0};
  if(select(sk+1,&s,0,0,&tv)>0){struct sockaddr_in f;socklen_t fl=sizeof f;int n=(int)recvfrom(sk,(char*)b,sizeof b,0,(struct sockaddr*)&f,&fl);
   if(n>=1){uint64_t t=now_ms();Pl*p=find_pl(&f);
    switch(b[0]){
    case C_HELLO:if(n>=(int)sizeof(LbHello)){LbHello*h=(LbHello*)b;if(!p){for(int i=0;i<MAXP;i++)if(!pl[i].used){p=&pl[i];break;}}
      if(!p)break;memset(p,0,sizeof*p);p->used=1;p->id=next_id++;p->a=f;p->key=h->key;memcpy(p->name,h->name,LB_NAME);p->name[LB_NAME-1]=0;p->seen=t;
      LbWelcome wm={S_WELCOME,p->id,f.sin_addr.s_addr,f.sin_port};tx(&f,&wm,sizeof wm);
      printf("+ %u %s %s:%u\n",p->id,p->name,inet_ntoa(f.sin_addr),ntohs(f.sin_port));}break;
    case C_LIST:if(p){p->seen=t;send_rooms(p);}break;
    case C_HOST:if(p){p->seen=t;p->hosting=1;}break;
    case C_UNHOST:if(p){p->seen=t;p->hosting=0;}break;
    case C_KEEP:if(p)p->seen=t;break;
    case C_LEAVE:if(p)p->used=0;break;
    case C_JOIN:if(p&&n>=(int)sizeof(LbJoin)){LbJoin*j=(LbJoin*)b;Pl*h=pl_id(j->room);p->seen=t;
      if(!h||!h->hosting||h->key!=p->key){uint8_t e=S_GONE;tx(&f,&e,1);break;}
      Mt*m=0;for(int i=0;i<MAXM;i++)if(!mt[i].used){m=&mt[i];break;}if(!m)break;
      memset(m,0,sizeof*m);m->used=1;m->token=rnd64();m->key=p->key;m->made=m->seen=t;memcpy(m->name[0],h->name,LB_NAME);memcpy(m->name[1],p->name,LB_NAME);
      LbMatch mh={S_MATCH,m->token,1,{0}},mg={S_MATCH,m->token,2,{0}};memcpy(mh.peer,p->name,LB_NAME);memcpy(mg.peer,h->name,LB_NAME);
      for(int k=0;k<3;k++){tx(&h->a,&mh,sizeof mh);tx(&f,&mg,sizeof mg);}
      printf("match %s vs %s\n",h->name,p->name);h->hosting=0;}break;
    /* after both games restart in online mode: introduce them */
    case C_MHELLO:if(n>=(int)sizeof(LbMHello)){LbMHello*h=(LbMHello*)b;Mt*m=find_mt(h->token);if(!m||h->role<1||h->role>2)break;int r=h->role-1;
      m->a[r]=f;m->lan[r]=h->lan;m->lanp[r]=h->lanp;m->have[r]=1;m->seen=t;
      if(m->have[0]&&m->have[1])for(int k=0;k<2;k++){LbPeer pp={S_PEER,m->a[1-k].sin_addr.s_addr,m->a[1-k].sin_port,m->lan[1-k],m->lanp[1-k]};tx(&m->a[k],&pp,sizeof pp);}
      else{uint8_t wt=S_WAIT;tx(&f,&wt,1);}}break;
    case C_RELAY:if(n>(int)sizeof(LbRelayHdr)){LbRelayHdr*h=(LbRelayHdr*)b;Mt*m=find_mt(h->token);if(!m||!m->have[0]||!m->have[1])break;
      int r=same(&f,&m->a[0])?0:same(&f,&m->a[1])?1:-1;if(r<0)break;m->seen=t;
      uint8_t o[1600];o[0]=S_RELAY;memcpy(o+1,b+sizeof(LbRelayHdr),n-sizeof(LbRelayHdr));tx(&m->a[1-r],o,1+n-(int)sizeof(LbRelayHdr));}break;
    }}}
  uint64_t t=now_ms();if(t-last_gc>2000){last_gc=t;
   for(int i=0;i<MAXP;i++)if(pl[i].used&&t-pl[i].seen>LB_TIMEOUT_MS){printf("- %u %s\n",pl[i].id,pl[i].name);pl[i].used=0;}
   for(int i=0;i<MAXM;i++)if(mt[i].used&&t-mt[i].seen>60000)mt[i].used=0;fflush(stdout);}
 }
}
