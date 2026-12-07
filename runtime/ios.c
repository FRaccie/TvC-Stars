#include <windows.h>
/* IOS HLE at the IPC request level. Disc = virtual partition built from extracted DATA/{sys,files}. */
#include "ppc.h"
#include <stdio.h>
#include <stdlib.h>
/* NAND title directory from the disc's game ID (STKP -> 53544b50 PAL, STKE -> 53544b45 NTSC-U, STKJ -> 53544b4a NTSC-J) */
static char g_title[48];const char*ios_title_dir(void){if(!g_title[0])snprintf(g_title,sizeof g_title,"/title/00010000/%08x/data",ld32(0x80000000u));return g_title;}
static char g_root[1024];
extern const char*g_nand;
/* ---------- virtual disc ---------- */
typedef struct{uint64_t off;uint32_t size;char path[512];}VFile;
static VFile*vf;static int nvf;
static void vf_add(uint64_t off,uint32_t size,const char*p){vf=realloc(vf,(nvf+1)*sizeof(VFile));vf[nvf].off=off;vf[nvf].size=size;snprintf(vf[nvf].path,512,"%s",p);nvf++;}
static uint8_t*rd(const char*p,long*n){FILE*f=fopen(p,"rb");if(!f)return 0;fseek(f,0,SEEK_END);*n=ftell(f);fseek(f,0,SEEK_SET);uint8_t*b=malloc(*n);fread(b,1,*n,f);fclose(f);return b;}
static uint32_t be32(const uint8_t*p){return (uint32_t)p[0]<<24|p[1]<<16|p[2]<<8|p[3];}
static void fst_walk(const uint8_t*f,const char*st,uint32_t*i,uint32_t end,const char*dir){
 while(*i<end){const uint8_t*e=f+*i*12;const char*nm=st+(be32(e)&0xFFFFFF);char p[512];snprintf(p,512,"%s/%s",dir,nm);
  if(e[0]){uint32_t nx=be32(e+8);(*i)++;fst_walk(f,st,i,nx,p);}else{vf_add((uint64_t)be32(e+4)<<2,be32(e+8),p);(*i)++;}}}
void ios_init(const char*root){snprintf(g_root,sizeof g_root,"%s",root);char p[1024],fd[1024];long n;
 snprintf(p,1024,"%s/sys/boot.bin",root);uint8_t*b=rd(p,&n);vf_add(0,0x440,p);
 uint32_t dol=be32(b+0x420),fst=be32(b+0x424)<<2,fsz=be32(b+0x428)<<2;free(b);
 snprintf(p,1024,"%s/sys/bi2.bin",root);vf_add(0x440,0x2000,p);
 snprintf(p,1024,"%s/sys/apploader.img",root);rd(p,&n);vf_add(0x2440,(uint32_t)n,p);
 snprintf(p,1024,"%s/sys/main.dol",root);rd(p,&n);vf_add((uint64_t)dol<<2,(uint32_t)n,p);
 snprintf(p,1024,"%s/sys/fst.bin",root);uint8_t*f=rd(p,&n);vf_add(fst,fsz,p);
 uint32_t cnt=be32(f+8),i=1;snprintf(fd,1024,"%s/files",root);fst_walk(f,(const char*)f+cnt*12,&i,cnt,fd);free(f);
 fprintf(stderr,"[ios] virtual disc: %d files\n",nvf);
 {const char*dirs[]={ios_title_dir(),"/title/00000001/00000002/data","/tmp","/shared2/sys"};
  for(int i=0;i<4;i++){char hp[1024];snprintf(hp,1024,"%s/../%s%s",root,g_nand,dirs[i]);for(char*q=hp+3;;q++){if(*q=='/'||*q=='\\'||!*q){char c=*q;*q=0;CreateDirectoryA(hp,0);*q=c;if(!c)break;}}}}
 {void cfg_write_sysconf(const char*);char sp[1024];snprintf(sp,1024,"%s/../%s/shared2/sys/SYSCONF",root,g_nand);cfg_write_sysconf(sp);}}
static FILE*cf;static int cfi=-1;
uint64_t g_di_tb;uint64_t rt_tb(void);static void disc_read_(uint64_t off,uint32_t len,uint32_t dst);static void disc_read(uint64_t off,uint32_t len,uint32_t dst){uint64_t t0=rt_tb();disc_read_(off,len,dst);g_di_tb+=rt_tb()-t0;}static void disc_read_(uint64_t off,uint32_t len,uint32_t dst){dirty_range(dst,len);memset(MP(dst),0,len);
 for(int i=0;i<nvf;i++){uint64_t a=vf[i].off,b=a+vf[i].size;if(b<=off||a>=off+len)continue;
  uint64_t s=off>a?off:a,e=(off+len)<b?(off+len):b;if(cfi!=i){if(cf)fclose(cf);cf=fopen(vf[i].path,"rb");cfi=i;if(getenv("TVC_FILES"))fprintf(stderr,"[file] %s\n",vf[i].path+strlen(vf[i].path)-40>vf[i].path?vf[i].path+strlen(vf[i].path)-40:vf[i].path);}
  {void vid_read(const char*,uint64_t);vid_read(vf[i].path,s-a);}if(!cf){fprintf(stderr,"[di] missing %s\n",vf[i].path);continue;}_fseeki64(cf,(int64_t)(s-a),SEEK_SET);{void st_touch(uint32_t,uint32_t);st_touch(dst+(uint32_t)(s-off),(uint32_t)(e-s));}fread(MP(dst+(uint32_t)(s-off)),1,(size_t)(e-s),cf);}}
/* ---------- devices ---------- */
enum{D_NONE,D_ES,D_FS,D_STM_IMM,D_STM_EV,D_DI,D_FILE,D_OTHER};
typedef struct{int type;char name[64];FILE*f;}Fd;static Fd fds[32];
static int open_fd(int t,const char*n){for(int i=0;i<32;i++)if(!fds[i].type){fds[i].type=t;snprintf(fds[i].name,64,"%s",n);return i;}return -22;}
#define V(p) ((p)|0x80000000u)
static int dev_open(const char*path,uint32_t mode){
 static const struct{const char*n;int t;}k[]={{"/dev/es",D_ES},{"/dev/fs",D_FS},{"/dev/stm/immediate",D_STM_IMM},{"/dev/stm/eventhook",D_STM_EV},{"/dev/di",D_DI}};
 for(unsigned i=0;i<sizeof k/sizeof k[0];i++)if(!strcmp(path,k[i].n))return open_fd(k[i].t,path);
 if(!strncmp(path,"/dev/",5)){fprintf(stderr,"[ios] open unknown device %s -> -6\n",path);return -6;}
 char hp[1024];snprintf(hp,1024,"%s/../%s%s",g_root,g_nand,path);FILE*f=fopen(hp,(mode&2)?"r+b":"rb");
 if(!f){fprintf(stderr,"[ios] nand open %s (mode %u) -> ENOENT\n",path,mode);return -106;}
 int fd=open_fd(D_FILE,path);if(fd>=0)fds[fd].f=f;return fd;}
static int di_ioctl(uint32_t req,uint32_t cmd,uint32_t in,uint32_t inl,uint32_t out,uint32_t outl){(void)inl;(void)outl;if(getenv("TVC_DILOG"))fprintf(stderr,"[di] %02X in=%08X out=%08X len=%X off=%X\n",cmd,in,out,in?ld32(V(in)+4):0,in?ld32(V(in)+8):0);
 switch(cmd){
 case 0x70:disc_read(0,0x20,V(out));return 1;                                   /* ReadDiskID */
 case 0x71:disc_read((uint64_t)ld32(V(in)+8)<<2,ld32(V(in)+4),V(out));return 1;   /* Read */
 case 0x8D:disc_read((uint64_t)ld32(V(in)+8)<<2,ld32(V(in)+4),V(out));return 1;   /* UnencryptedRead */
 case 0x88:if(out)st32(V(out),0);return 1;                                       /* GetCoverStatus */
 case 0x7A:if(out)st32(V(out),0);return 1;                                       /* GetCoverRegister */
 case 0x86:case 0x8A:case 0x12:case 0xE3:case 0x95:return 1;
 case 0xE0:if(out)st32(V(out),0);return 1;                                       /* RequestError */
 }
 fprintf(stderr,"[di] ioctl %02X in=%08X/%X out=%08X/%X\n",cmd,in,inl,out,outl);(void)req;return 1;}
static int es_ioctlv(uint32_t cmd,uint32_t nin,uint32_t nio,uint32_t vec){(void)nin;
 uint32_t o=nio?V(ld32(vec+8*nin)):0;
 switch(cmd){
 case 0x20:if(o){st32(o,0x00010000);st32(o+4,ld32(0x80000000u));}return 0;       /* GetTitleID */
 case 0x1D:if(o){dirty_range(o,64);strcpy((char*)MP(o),ios_title_dir());}return 0;  /* GetDataDir */
 }
 fprintf(stderr,"[es] ioctlv %02X in=%u io=%u\n",cmd,nin,nio);return 0;}
#include <windows.h>
static void hpath(char*o,const char*p){snprintf(o,1024,"%s/../%s%s",g_root,g_nand,p);}
static int fs_ioctl(uint32_t cmd,uint32_t in,uint32_t out){char hp[1024];
 switch(cmd){
 case 0x02:if(out){static const uint32_t st[7]={0x4000,0x5DEC,0x1DD4,0x10,0x2F0,0x146B,0x394};for(int i=0;i<7;i++)st32(V(out)+4*i,st[i]);}return 0;                                    /* GetStats */
 case 0x03:case 0x09:{const char*p=(const char*)MP(V(in)+6);hpath(hp,p);fprintf(stderr,"[fs] create %s\n",p);
  if(GetFileAttributesA(hp)!=INVALID_FILE_ATTRIBUTES)return -105;
  if(cmd==0x03)return CreateDirectoryA(hp,0)?0:-106;FILE*f=fopen(hp,"wb");if(!f)return -106;fclose(f);return 0;}
 case 0x05:return 0;                                                                       /* SetAttr */
 case 0x06:{const char*p=(const char*)MP(V(in));hpath(hp,p);DWORD a=GetFileAttributesA(hp);if(a==INVALID_FILE_ATTRIBUTES)return -106;
  if(out){DIRTYN(V(out),0x4C);uint8_t*o=MP(V(out));memset(o,0,0x4C);o[2]=0x10;o[3]=0x00;memcpy(o+6,p,strlen(p)<63?strlen(p):63);o[0x46]=3;o[0x47]=3;o[0x48]=1;}return 0;}
 case 0x07:{hpath(hp,(const char*)MP(V(in)));fprintf(stderr,"[fs] delete %s\n",(const char*)MP(V(in)));if(RemoveDirectoryA(hp)||DeleteFileA(hp))return 0;return -106;}
 case 0x08:{char h2[1024];hpath(hp,(const char*)MP(V(in)));hpath(h2,(const char*)MP(V(in)+64));DeleteFileA(h2);return MoveFileA(hp,h2)?0:-106;}
 }
 fprintf(stderr,"[fs] ioctl %X\n",cmd);return 0;}
static int fs_ioctlv(uint32_t cmd,uint32_t nin,uint32_t nio,uint32_t vec){char hp[1024];
 uint32_t v0=V(ld32(vec));
 if(cmd==0x04){hpath(hp,(const char*)MP(v0));strcat(hp,"/*");WIN32_FIND_DATAA fd;HANDLE h=FindFirstFileA(hp,&fd);uint32_t n=0,max=nin>1?ld32(V(ld32(vec+8))):0;
  uint32_t names=nin>1?V(ld32(vec+8*nin)):0,cnt=V(ld32(vec+8*(nin+nio-1)));char*o=names?(char*)MP(names):0;
  if(h==INVALID_HANDLE_VALUE)return -106;
  do{if(!strcmp(fd.cFileName,".")||!strcmp(fd.cFileName,".."))continue;if(o&&n<max){size_t l=strlen(fd.cFileName);dirty_range(names+(uint32_t)(o-(char*)MP(names)),(uint32_t)l+1);memcpy(o,fd.cFileName,l+1);o+=l+1;}n++;}while(FindNextFileA(h,&fd));
  FindClose(h);st32(cnt,o?(n<max?n:max):n);return 0;}
 if(getenv("TVC_FSLOG"))fprintf(stderr,"[fs] ioctlv %X\n",cmd);
 if(cmd==0x0C){if(nio>=2){st32(V(ld32(vec+8*nin)),16);st32(V(ld32(vec+8*nin+8)),4);}return 0;}
 fprintf(stderr,"[fs] ioctlv %X\n",cmd);return 0;}
uint32_t g_ios_nreq,g_ios_ndisc,g_ios_nnand;const char*ios_last_file(void){return cfi>=0&&cfi<nvf?vf[cfi].path:"";}   /* request counters (synctest reports disc/NAND traffic inside rollback windows) */
int ios_request(uint32_t r){
 g_ios_nreq++;{uint32_t c0=ld32(r),f0=ld32(r+8);if(c0==6&&f0<32&&fds[f0].type==D_DI&&(ld32(r+12)==0x71||ld32(r+12)==0x8D))g_ios_ndisc++;if(c0>=1&&c0<=5&&(c0==1||(f0<32&&fds[f0].type==D_FILE)))g_ios_nnand++;}
 uint32_t cmd=ld32(r),fd=ld32(r+8),a0=ld32(r+12),a1=ld32(r+16),a2=ld32(r+20),a3=ld32(r+24),a4=ld32(r+28);int res=0;
 Fd*F=(fd<32)?&fds[fd]:0;
 switch(cmd){
 case 1:res=dev_open((const char*)MP(V(a0)),a1);fprintf(stderr,"[ios] open %s -> %d\n",(const char*)MP(V(a0)),res);{extern volatile int g_save_seen;if(strstr((const char*)MP(V(a0)),"backup.bin"))g_save_seen=1;}break;
 case 2:if(F){if(F->f)fclose(F->f);memset(F,0,sizeof*F);}break;
 case 3:if(F&&F->f){dirty_range(V(a0),a1);void st_touch(uint32_t,uint32_t);st_touch(V(a0),a1);res=(int)fread(MP(V(a0)),1,a1,F->f);}else res=-4;break;
 case 4:if(F&&F->f)res=(int)fwrite(MP(V(a0)),1,a1,F->f);else res=-4;break;
 case 5:if(F&&F->f){fseek(F->f,(int32_t)a0,a1);res=(int)ftell(F->f);}else res=-4;break;
 case 6:
  if(F&&F->type==D_DI){di_ioctl(r,a0,a1,a2,a3,a4);res=1;break;}
  if(F&&F->type==D_FS){res=fs_ioctl(a0,a1,a3);if(res||getenv("TVC_FSLOG"))fprintf(stderr,"[fs] %X -> %d\n",a0,res);break;}
  if(F&&F->type==D_STM_EV)return 0; /* event hook: reply only on power/reset events */
  fprintf(stderr,"[ios] ioctl %s %X in=%X/%X out=%X/%X\n",F?F->name:"?",a0,a1,a2,a3,a4);break;
 case 7:
  if(F&&F->type==D_ES){res=es_ioctlv(a0,a1,a2,V(a3));break;}
  if(F&&F->type==D_DI&&a0==0x8B){res=1;break;}
  if(F&&F->type==D_FS){res=fs_ioctlv(a0,a1,a2,V(a3));break;}                                   /* OpenPartition */
  fprintf(stderr,"[ios] ioctlv %s %X in=%u io=%u\n",F?F->name:"?",a0,a1,a2);break;
 default:fprintf(stderr,"[ios] cmd %u\n",cmd);res=-4;
 }
 st32(r+4,(uint32_t)res);st32(r+8,cmd);st32(r,8);return 1;}
