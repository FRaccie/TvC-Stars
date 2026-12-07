/* Per-region guest addresses. The recompiled code (gen/) is built from one main.dol; gen/game.h names its game ID and
   the disc in juego\DATA must match it. PAL STKP08 is the reference, NTSC-U STKE08 and NTSC-J STKJ08 addresses come from tools/regionmap.py. */
#include <windows.h>
#include "ppc.h"
#include "region.h"
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const Region regions[]={
 {"STKP08","PAL",1,0x6E,
  {0x80247330u,0x80242FB4u,0x80247328u,0x8024B3FCu,0x801F97E0u,0x80242F58u,0x80247344u,0x80242714u,0x802426E8u},
  {0x80369120u,0x80369170u},0x80478580u,-1,
  0x804770A4u,0x80428F18u,{0x0cbb3b694168627full,0x6abfcecc4a353217ull,0x8ffad430060af502ull,0xaa856a97e4dbe5bbull,0xb3520426c789894full,0xc0d8778cb9bc38b3ull},0x600632f877af0dc2ull},
 {"STKE08","NTSC-U",0,0x31,
  {0x802472F4u,0x80242F78u,0x802472ECu,0x8024B3C0u,0x801F97A4u,0x80242F1Cu,0x80247308u,0x802426D8u,0x802426ACu},
  {0x80368CE0u,0x80368D30u},0x80478180u,-1,
  0x80476CA4u,0x80428B18u,{0x0cbb3b694168627full,0x6abfcecc4a353217ull,0x8ffad430060af502ull,0xaa856a97e4dbe5bbull,0xb3520426c789894full,0xc0d8778cb9bc38b3ull},0x600632f877af0dc2ull},
 {"STKJ08","NTSC-J",0,0x01,
  {0x8024729Cu,0x80242F20u,0x80247294u,0x8024B368u,0x801F974Cu,0x80242EC4u,0x802472B0u,0x80242680u,0x80242654u},
  {0x80368820u,0x80368870u},0x80474000u,0,
  0x80472B24u,0x80424998u,{0},0},
};
const Region*g_region=&regions[0];
/* call after boot.bin is loaded at 0x80000000 (disc header: game ID) */
void region_init(void){char id[7];memcpy(id,MP(0x80000000u),6);id[6]=0;
 if(strcmp(id,TVC_GAME_ID)){char m[512];snprintf(m,sizeof m,"The game data in the DATA folder is %s, but tvc.exe was built for %s.\nReinstall, or rebuild with build.bat using that DATA folder.",id,TVC_GAME_ID);
  fprintf(stderr,"FATAL: %s\n",m);fflush(stderr);MessageBoxA(0,m,"TvC Stars",MB_ICONERROR);exit(1);}
 for(unsigned i=0;i<sizeof regions/sizeof regions[0];i++)if(!strcmp(regions[i].id,id))g_region=&regions[i];
 fprintf(stderr,"[region] %s (%s)\n",g_region->id,g_region->name);
#ifdef TVC_UPSTREAM_ONLINE   /* fork: upstream online off */
 if(!g_region->lbl_wfc)fprintf(stderr,"[region] %s: main-menu ONLINE ROLLBACK entry not available (label textures of this region unknown); open the online lobby with F2\n",g_region->id);
#endif
}
