/* fork: upstream online off. Built instead of runtime/net.c and runtime/lobby.cpp when the CMake option
   TVC_UPSTREAM_ONLINE is OFF (the default in this fork): online play is provided by TvC Ember Netplay, a separate project.
   Same symbols as the two upstream files, doing nothing: no sockets, no lobby, no firewall rule, no UPnP/STUN,
   no --host/--join/--match command line, saves always in "nand". See docs/FORK.md, "Upstream online play (switched off)". */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
int g_net;                   /* always 0: never a netplay session */
const char*g_nand="nand";
int net_init(int argc,char**argv,const char*root){(void)root;
 for(int i=1;i<argc;i++)if(!strcmp(argv[i],"--host")||!strcmp(argv[i],"--join")||!strcmp(argv[i],"--match")){
  fprintf(stderr,"[online] %s ignored: this build has no built-in online play (use TvC Ember Netplay)\n",argv[i]);break;}
 return 0;}
void net_frame(uint32_t f,uint64_t local,uint64_t*p1,uint64_t*p2){(void)f;*p1=local;*p2=0;}
int net_desync(void){return 0;}
void net_quit(void){}
uint64_t net_key(void){return 0;}
int lobby_is_open(void){return 0;}
void lobby_open(void){}
void lobby_nav(int vk){(void)vk;}
const uint32_t*lobby_frame(int winw,int winh,int*pw,int*ph,int*px,int*py){(void)winw;(void)winh;(void)pw;(void)ph;(void)px;(void)py;return 0;}
