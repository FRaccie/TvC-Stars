/* tvc.ini (next to the exe): key=value. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "region.h"
int cfg_renderer=1,cfg_scale=2,cfg_fullscreen=0,cfg_widescreen=1,cfg_lang=1,cfg_vsync=1,cfg_aniso=4,cfg_msaa=4,cfg_outline=100,cfg_p2=1,cfg_filter=1,cfg_sharp=50,cfg_hires=1,cfg_dumptex=0,cfg_refresh=1,cfg_bfi=0;
char cfg_lobby[128],cfg_name[16];   /* online lobby server (host[:port]) and the name shown to other players */
void cfg_load(void){setvbuf(stderr,0,_IONBF,0);char p[MAX_PATH];GetModuleFileNameA(0,p,MAX_PATH);char*s=strrchr(p,'\\');if(s)strcpy(s+1,"tvc.ini");FILE*f=fopen(p,"r");
 if(!f){f=fopen(p,"w");if(f){fprintf(f,"; TvC native port settings\n; renderer: 1 Vulkan, 2 DirectX 11, 0 OpenGL (fallback)\nrenderer=1\nscale=2\nfullscreen=0\nwidescreen=1\n; language: 1 English, 3 German, 4 French, 5 Spanish, 6 Italian\nlanguage=1\nvsync=1\n; refresh=1: switch 144/165 Hz displays to 120 Hz while playing. 0 = keep the display as is (smooth with G-Sync/FreeSync)\nrefresh=1\n; anisotropic filtering 1,2,4,8,16\naniso=4\n; antialiasing samples 1,2,4,8\nmsaa=4\n; character outline thickness in percent of original look (0 = raw)\noutline=100\n; player 2 controller (2nd XInput pad + numpad) 1 on, 0 off\np2=1\n; screen filter: 0 none, 1 sharpen (CAS), 2 CRT scanlines\nfilter=1\n; sharpen strength 0-100\nsharpness=50\n; HD texture packs (Dolphin format) in textures\\ next to the exe; dumptex=1 dumps game textures to dump\\\nhires=1\ndumptex=0\n; controls: pN.pad = XInput pad index (-1 none); pN.key.<button> = key (A-Z 0-9 UP DOWN LEFT RIGHT ENTER SPACE SHIFT CTRL ALT NUM0-NUM9 NUMADD NUMDEC F1-F12 NONE)\n; pN.pad.<button> = A B X Y LB RB LT RT START BACK LS RS UP DOWN LEFT RIGHT NONE ; buttons: up down left right a b x y z l r start\np1.pad=0\np1.key.a=A\np1.key.b=S\np1.key.x=D\np1.key.y=F\np1.key.z=Q\np1.key.l=W\np1.key.r=E\np1.key.start=ENTER\np2.pad=1\np2.key.a=NUM1\np2.key.b=NUM2\np2.key.x=NUM3\np2.key.y=NUM0\np2.key.start=NUMADD\n; DirectInput/PlayStation pads: pN.joy = index (0,1..; -1 off). pN.joy.<button> = B1..B32 POVUP POVDOWN POVLEFT POVRIGHT (default Classic-style PS layout: a=B3 circle, b=B2 cross, x=B4 triangle, y=B1 square, z=B5, l=B7, r=B6/B8, start=B10)\np1.joy=-1\np2.joy=-1\n");fclose(f);}return;}
 char l[256];while(fgets(l,sizeof l,f)){{char*e=strpbrk(l,"\r\n");if(!strncmp(l,"lobby=",6)){if(e)*e=0;snprintf(cfg_lobby,sizeof cfg_lobby,"%s",l+6);continue;}if(!strncmp(l,"online_name=",12)){if(e)*e=0;snprintf(cfg_name,sizeof cfg_name,"%s",l+12);continue;}}char k[64],sv[64];int v;if(l[0]==';'||sscanf(l,"%63[^=]=%63s",k,sv)!=2)continue;{int si_cfg(const char*,const char*);if(si_cfg(k,sv))continue;}{int np_cfg(const char*,const char*);if(np_cfg(k,sv))continue;}v=atoi(sv);
  if(!strcmp(k,"scale"))cfg_scale=v<1?1:v>8?8:v;else if(!strcmp(k,"fullscreen"))cfg_fullscreen=v;else if(!strcmp(k,"widescreen"))cfg_widescreen=v;
  else if(!strcmp(k,"language"))cfg_lang=v;else if(!strcmp(k,"vsync"))cfg_vsync=v;else if(!strcmp(k,"aniso"))cfg_aniso=v;else if(!strcmp(k,"msaa"))cfg_msaa=v;else if(!strcmp(k,"renderer"))cfg_renderer=v;else if(!strcmp(k,"outline"))cfg_outline=v;else if(!strcmp(k,"p2"))cfg_p2=v;else if(!strcmp(k,"filter"))cfg_filter=v;else if(!strcmp(k,"sharpness"))cfg_sharp=v;else if(!strcmp(k,"hires"))cfg_hires=v;else if(!strcmp(k,"pads")){extern int cfg_padicons;cfg_padicons=!strcmp(sv,"ps")?1:!strcmp(sv,"switch")?2:!strcmp(sv,"xbox")?0:(sv[0]>='0'&&sv[0]<='2')?sv[0]-'0':-1;}else if(!strcmp(k,"dumptex"))cfg_dumptex=v;else if(!strcmp(k,"refresh"))cfg_refresh=v;else if(!strcmp(k,"bfi"))cfg_bfi=v;}fclose(f);
#ifdef TVC_UPSTREAM_ONLINE   /* fork: upstream online off (no online_name written to tvc.ini) */
 if(!cfg_name[0]){char p2[MAX_PATH];GetModuleFileNameA(0,p2,MAX_PATH);char*q=strrchr(p2,'\\');if(q)strcpy(q+1,"tvc.ini");snprintf(cfg_name,sizeof cfg_name,"Player%04u",(unsigned)(GetTickCount()*2654435761u>>20)%10000);
  FILE*w=fopen(p2,"a");if(w){fprintf(w,"; name shown in the online lobby (max 15 characters)\nonline_name=%s\n",cfg_name);fclose(w);}}
#endif
 {const char*e=getenv("TVC_MSAA");if(e)cfg_msaa=atoi(e);e=getenv("TVC_SCALE");if(e)cfg_scale=atoi(e);}}
/* rewrite one key=value line of tvc.ini (appended when missing) */
void cfg_set_str(const char*key,const char*val){char p[MAX_PATH];GetModuleFileNameA(0,p,MAX_PATH);char*s=strrchr(p,'\\');if(s)strcpy(s+1,"tvc.ini");
 FILE*f=fopen(p,"rb");char*buf=0;long n=0;if(f){fseek(f,0,SEEK_END);n=ftell(f);fseek(f,0,SEEK_SET);buf=malloc(n+1);n=(long)fread(buf,1,n,f);buf[n]=0;fclose(f);}
 FILE*o=fopen(p,"wb");if(!o){free(buf);return;}size_t kl=strlen(key);int done=0;char*q=buf;
 while(q&&*q){char*e=strchr(q,'\n');size_t ln=e?(size_t)(e-q+1):strlen(q);if(!done&&!strncmp(q,key,kl)&&q[kl]=='='){fprintf(o,"%s=%s\n",key,val);done=1;}else fwrite(q,1,ln,o);q+=ln;}
 if(!done){if(n&&buf[n-1]!='\n')fputc('\n',o);fprintf(o,"%s=%s\n",key,val);}fclose(o);free(buf);}
void cfg_set(const char*key,int val){char v[16];snprintf(v,16,"%d",val);cfg_set_str(key,v);}
/* Minimal Wii SYSCONF so the SC library reports language / aspect / video settings. */
static unsigned char sc[0x4000];static int sn,soff;static unsigned short offs[64];
static void item(int type,const char*name,const void*d,int len){int nl=(int)strlen(name);offs[sn++]=(unsigned short)soff;sc[soff++]=(unsigned char)((type<<5)|(nl-1));memcpy(sc+soff,name,nl);soff+=nl;
 if(type==1){sc[soff++]=(unsigned char)((len-1)>>8);sc[soff++]=(unsigned char)(len-1);}else if(type==2)sc[soff++]=(unsigned char)(len-1);memcpy(sc+soff,d,len);soff+=len;}
void cfg_write_sysconf(const char*path){
 unsigned char b;unsigned char l4[4]={0};unsigned char sadr[0x1007]={0};unsigned char nik[0x16]={0};unsigned char pc[0x4A]={0};
 const char*names[]={"IPL.AR","IPL.LNG","IPL.PGS","IPL.E60","IPL.SND","IPL.SSV","IPL.CB","IPL.SADR","IPL.NIK","IPL.PC","BT.BAR","BT.SENS","BT.SPKV","BT.MOT","IPL.IDL","IPL.CD","IPL.EULA","IPL.UPT"};(void)names;
 int n=18;soff=4+2+2*(n+1);sn=0;
 b=(unsigned char)cfg_widescreen;item(3,"IPL.AR",&b,1);b=(unsigned char)(g_region->lang>=0?g_region->lang:cfg_lang);item(3,"IPL.LNG",&b,1);b=1;item(3,"IPL.PGS",&b,1);b=1;item(3,"IPL.E60",&b,1);
 b=1;item(3,"IPL.SND",&b,1);b=0;item(3,"IPL.SSV",&b,1);item(5,"IPL.CB",l4,4);sadr[0]=g_region->country;item(1,"IPL.SADR",sadr,0x1007);
 nik[0]=0;nik[1]='T';item(2,"IPL.NIK",nik,0x16);pc[0]=0x80;item(2,"IPL.PC",pc,0x4A);b=0;item(3,"BT.BAR",&b,1);unsigned char sens[4]={0,0,0,3};item(5,"BT.SENS",sens,4);
 b=0x58;item(3,"BT.SPKV",&b,1);b=1;item(3,"BT.MOT",&b,1);unsigned char idl[2]={0,1};item(2,"IPL.IDL",idl,2);b=1;item(7,"IPL.CD",&b,1);b=1;item(7,"IPL.EULA",&b,1);
 unsigned char upt=0;item(3,"IPL.UPT",&upt,1);offs[sn]=(unsigned short)soff;
 memcpy(sc,"SCv0",4);sc[4]=(unsigned char)(sn>>8);sc[5]=(unsigned char)sn;for(int i=0;i<=sn;i++){sc[6+2*i]=offs[i]>>8;sc[7+2*i]=offs[i]&255;}
 memcpy(sc+0x4000-4,"SCed",4);
 char dir[1024];strcpy(dir,path);for(char*q=dir+3;*q;q++)if(*q=='/'||*q=='\\'){char c=*q;*q=0;CreateDirectoryA(dir,0);*q=c;}
 FILE*f=fopen(path,"wb");if(f){fwrite(sc,1,sizeof sc,f);fclose(f);}}
