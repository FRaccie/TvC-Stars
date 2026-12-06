/* Dev boot shortcuts: TVC_QUICKVS (straight into a Versus fight) and TVC_SKIPINTRO (straight to the main menu).

   Scene system (PAL STKP08):
     80478594/80478598  current scene mode/submode (3 = front end, sub = screen; 2/1 = fight; 6/0 = movie player)
     tvc_SceneRequest 8006C9A0(mode,sub,fade,flag): stores the next scene in 803EFF58/803EFF5C (+fade 803EFF7C,
                       flag byte 803EFF78). The current scene's frame loop (tvc_SceneRun 80074524) runs until
                       8047859C goes negative (the front-end scene script sets it when it finishes), then
     tvc_SceneApply   8006C9C0: copies the request into the mode/submode and the boot state machine runs the new scene.
   Game setup block g_GameSetup at 803EBBD8 (0x2B0 bytes, kept across scenes):
     +0x04 803EBBDC     game type: 0 Arcade, 2 Versus (set by the main menu's Versus entry), 14 boot/attract, ...
     +0x18 803EBBF0     4 slots of 0x3C bytes: slot0 P1 point, slot1 P2 point, slot2 P1 partner, slot3 P2 partner
            slot+0x1C   character id (0 = none), slot+0x20 colour (the game bumps it when the same character
                        is already used by an earlier slot), slot+0x28 1 = CPU controlled, 0 = human,
                        slot+0x30 set to 3 by character select (2 at boot)
     +0x11C 803EBCF4    stage id (0x12 = random, resolved by tvc_FightSetupInit 8006D584 via 8014CA08(1,15))
   803EFFE4/803EFFE8: "P1/P2 joined" (P1 when Start is pressed on the title, P2 when Versus is chosen).
   The main menu's Versus entry writes game type 2, clears the 4 CPU flags, sets 803EFFE8 and requests 3/1
   (character select); character select writes the 4 slots and requests 2/1. quickvs writes the same values and
   requests 2/1 itself, so the fight is entered through the game's own scene transition and is a normal Versus fight.

   Front-end order on boot: 3/9 boot logo + safety screen -> 3/10 save check/load -> 3/12 company logos ->
   3/19 opening movie setup -> 6/0 movie player (fn_80075AF4; next scene from 803F008C..) -> 3/17 title -> 3/21 main menu.

   Determinism: everything is applied at guest-defined points (scene frame top / scene apply) chosen by the guest
   scene state and frame counts only, so det-mode runs stay identical. Host-side state here is only the pending
   request and the per-scene frame counter, which only matter in the front end (not part of rollback). */
#include "ppc.h"
#include "quickvs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MODE      0x80478594u
#define SUB       0x80478598u
#define SCENE_END 0x8047859Cu   /* < 0: the current scene's frame loop exits after this frame */
#define REQ_MODE  0x803EFF58u
#define REQ_SUB   0x803EFF5Cu
#define REQ_FLAG  0x803EFF78u   /* byte */
#define REQ_FADE  0x803EFF7Cu
#define GAMETYPE  0x803EBBDCu
#define SLOTS     0x803EBBF0u
#define SLOT_SZ   0x3Cu
#define STAGE     0x803EBCF4u
#define JOINED    0x803EFFE4u   /* [2] */
#define GT_VERSUS 2
#define STAGE_RANDOM 0x12

/* Character ids = index into the 3-letter resource code table at 805639B0 (4 bytes each) (id 0 "cmn" = none). */
static const struct{const char*code,*alias;}CHR[]={
 {"cmn",0},{"gac","ken"},{"cas","casshan"},{"tek","tekkaman"},{"pol","polimar"},{"yat","yatterman1"},{"dro","doronjo"},
 {"ipa","ippatsuman"},{"jun","jun"},{"ts2","blade"},{"krs","karas"},{"gld","goldlightan"},{"ryu","ryu"},{"chu","chunli"},
 {"bat","batsu"},{"mor","morrigan"},{"alx","alex"},{"vjo","viewtifuljoe"},{"roc","volnutt"},{"rol","roll"},{"sak","saki"},
 {"yuk","soki"},{"ptx","ptx40a"},{"tk1",0},{"tk2",0},{"tk3",0},{"tkb",0},{"joe","condor"},{"ya2","yatterman2"},
 {"zer","zero"},{"fra","frank"}};
#define NCHR ((int)(sizeof CHR/sizeof CHR[0]))
static int giant(int id){return id==11||id==22;}   /* Gold Lightan, PTX-40A: fight without a partner */

static int chr_id(const char*s,int n){
 while(n>0&&(*s==' '))s++,n--;while(n>0&&s[n-1]==' ')n--;
 if(n==0||(n==1&&*s=='-'))return 0;
 if(*s>='0'&&*s<='9'){int v=atoi(s);return v>0&&v<NCHR?v:-1;}
 for(int i=1;i<NCHR;i++){if((int)strlen(CHR[i].code)==n&&!_strnicmp(s,CHR[i].code,n))return i;
  if(CHR[i].alias&&(int)strlen(CHR[i].alias)==n&&!_strnicmp(s,CHR[i].alias,n))return i;}
 return -1;}

int quickvs_parse(const char*s,QuickVs*q){
 const char*f[6];int n[6],k=0;memset(q,0,sizeof*q);q->stage=1;
 while(k<6){f[k]=s;const char*e=strchr(s,',');n[k]=e?(int)(e-s):(int)strlen(s);k++;if(!e)break;s=e+1;}
 if(k<4){fprintf(stderr,"[quickvs] need p1a,p1b,p2a,p2b[,stage]\n");return 0;}
 for(int p=0;p<2;p++)for(int j=0;j<2;j++){int id=chr_id(f[p*2+j],n[p*2+j]);
  if(id<0){fprintf(stderr,"[quickvs] unknown character '%.*s'\n",n[p*2+j],f[p*2+j]);return 0;}q->chr[p][j]=id;}
 for(int p=0;p<2;p++){
  if(!q->chr[p][0]){q->chr[p][0]=q->chr[p][1];q->chr[p][1]=0;}
  if(!q->chr[p][0]){fprintf(stderr,"[quickvs] P%d has no character\n",p+1);return 0;}
  if(giant(q->chr[p][0])||giant(q->chr[p][1])){
   if(q->chr[p][1])fprintf(stderr,"[quickvs] P%d: giants fight alone, partner ignored\n",p+1);
   if(giant(q->chr[p][1]))q->chr[p][0]=q->chr[p][1];
   q->chr[p][1]=0;}
  else if(!q->chr[p][1]){fprintf(stderr,"[quickvs] P%d needs two characters (only giants fight alone)\n",p+1);return 0;}
  else if(q->chr[p][0]==q->chr[p][1]){fprintf(stderr,"[quickvs] P%d picked the same character twice\n",p+1);return 0;}}
 if(k>=5){const char*t=f[4];if(*t=='r'||*t=='R')q->stage=STAGE_RANDOM;else{int v=atoi(t);
  if(v<1||v>15){fprintf(stderr,"[quickvs] stage must be 1..15 or r\n");return 0;}q->stage=v;}}
 return 1;}

static QuickVs req;static int pending,skipintro,qlog,inited,via_menu;static uint32_t lm=~0u,ls=~0u,nfr;
void quickvs_request(const QuickVs*q){req=*q;pending=1;}
int quickvs_pending(void){return pending;}

void quickvs_init(void){if(inited)return;inited=1;
 const char*e=getenv("TVC_SKIPINTRO");skipintro=e&&*e&&*e!='0';
 qlog=getenv("TVC_QVSLOG")!=0;via_menu=getenv("TVC_QUICKVS_MENU")!=0;   /* test aid: enter only from the main menu (netplay lobby path) */
 e=getenv("TVC_QUICKVS");if(e&&*e){QuickVs q;if(quickvs_parse(e,&q)){quickvs_request(&q);skipintro=1;}}
 if(pending)fprintf(stderr,"[quickvs] P1 %s/%s vs P2 %s/%s stage %d\n",CHR[req.chr[0][0]].code,CHR[req.chr[0][1]].code,
  CHR[req.chr[1][0]].code,CHR[req.chr[1][1]].code,req.stage);
 if(skipintro)fprintf(stderr,"[quickvs] skipping intro\n");}

static void scene_request(uint32_t m,uint32_t s){st32(REQ_MODE,m);st32(REQ_SUB,s);st8(REQ_FLAG,0);st32(REQ_FADE,0xFF);}

/* the Versus setup the main menu + character select would leave behind */
static int g_qvs_used;static void write_setup(const QuickVs*q){g_qvs_used=1;
 st32(GAMETYPE,GT_VERSUS);
 int ids[4]={q->chr[0][0],q->chr[1][0],q->chr[0][1],q->chr[1][1]};
 for(int i=0;i<4;i++){uint32_t s=SLOTS+i*SLOT_SZ;int col=0;
  if(ids[i])for(int j=0;j<i;j++)if(ids[j]==ids[i])col++;
  st32(s+0x1C,(uint32_t)ids[i]);st32(s+0x20,(uint32_t)col);st32(s+0x28,0);st32(s+0x30,3);}
 st32(STAGE,(uint32_t)q->stage);st32(JOINED,1);st32(JOINED+4,1);
 fprintf(stderr,"[quickvs] Versus setup written (game type %d), entering the fight\n",GT_VERSUS);}

/* what entering the company logos (3/12) does to the setup block (boot leaves game type 14 = attract): skipped scenes */
static void logos_reset(void){
 st32(GAMETYPE,0);for(int i=0;i<4;i++)st32(SLOTS+i*SLOT_SZ+0x28,1);
 static const uint32_t z[]={0x803EBD04u,0x803EBD10u,0x803EBD1Cu,0x803EBD40u,0x803EBD4Cu};for(int i=0;i<5;i++)st32(z[i],0);}
/* title screen side effects of P1 pressing Start: P1 human + joined, character slots cleared */
static void title_joined(void){
 for(int i=0;i<4;i++)st32(SLOTS+i*SLOT_SZ+0x1C,0);
 st32(SLOTS+0*SLOT_SZ+0x28,0);st32(SLOTS+2*SLOT_SZ+0x28,0);st32(JOINED,1);}

void rt_scene_apply(Ctx*c){(void)c;quickvs_init();
 int32_t m=(int32_t)ld32(REQ_MODE),s=(int32_t)ld32(REQ_SUB);
 if(qlog)fprintf(stderr,"[quickvs] scene apply %d/%d -> %d/%d\n",(int)ld32(MODE),(int)ld32(SUB),m,s);
 if(m!=3)return;
 if(pending&&!via_menu&&(s==12||s==17||s==21)){if(s==12)logos_reset();write_setup(&req);pending=0;scene_request(2,1);return;}
 /* company logos (3/12) -> opening movie setup (3/19) -> movie player (6/0) -> title (3/17): go to the title directly.
    (6/0 cannot be entered alone: 3/19 sets up which movie it plays and where it goes next.) */
 if(skipintro&&s==12){logos_reset();scene_request(3,17);}}

/* fighter object for a slot (mirrors 80057D18: object lists at 803CA3B8.., node+0 = object, object+4 = slot) */
static int okp(uint32_t a){return (a>=0x80000000u&&a<0x81800000u)||(a>=0x90000000u&&a<0x94000000u);}
static uint32_t fighter(int slot){for(int k=0;k<4;k++){uint32_t l=ld32(0x803CA3B8u+4*k);if(!okp(l))continue;int g=0;
  for(uint32_t n=ld32(l+0xC);okp(n)&&g<64;n=ld32(n+0xC),g++){uint32_t o=ld32(n);if(okp(o)&&(int)ld32(o+4)==slot)return o;}}
 return 0;}

void quickvs_frame_top(Ctx*c){(void)c;quickvs_init();
 if(qlog&&ld32(MODE)==2&&(nfr%60)==0){fprintf(stderr,"[quickvs] f+%u",nfr);   /* RE/test aid: fighter life (obj+0x28 / +0x24) */
  for(int i=0;i<4;i++){uint32_t o=fighter(i);if(o)fprintf(stderr," s%d=%08X life %d/%d",i,o,(int)ld32(o+0x28),(int)ld32(o+0x24));}fputc('\n',stderr);}
 uint32_t m=ld32(MODE),s=ld32(SUB);if(m!=lm||s!=ls){lm=m;ls=s;nfr=0;
  if(m==2&&(qlog||g_qvs_used))fprintf(stderr,"[quickvs] fight %d/%d: game type %d (%s), P1 %d/%d vs P2 %d/%d, stage %d\n",(int)m,(int)s,(int)ld32(GAMETYPE),ld32(GAMETYPE)==GT_VERSUS?"Versus":"not Versus",
   (int)ld32(SLOTS+0x1C),(int)ld32(SLOTS+2*SLOT_SZ+0x1C),(int)ld32(SLOTS+SLOT_SZ+0x1C),(int)ld32(SLOTS+3*SLOT_SZ+0x1C),(int)ld32(STAGE));}else nfr++;
 if((int32_t)ld32(REQ_MODE)>=0)return;                 /* a transition is already pending */
 /* boot logo / safety screen: end it once it has run a few frames (its init is done) and go on to the save check */
 if(skipintro&&m==3&&s==9&&nfr==30){scene_request(3,10);st32(SCENE_END,0xFFFFFFFFu);return;}
 /* title: it cannot be skipped as a scene (it loads the main menu's resources, e.g. menu_wide_2d.arc), so let it run
    60 frames, then end it as if P1 had pressed Start */
 if(skipintro&&m==3&&s==17&&nfr==60){title_joined();scene_request(3,21);st32(SCENE_END,0xFFFFFFFFu);return;}
 /* idle on the main menu (e.g. a netplay lobby match was agreed): leave it for the fight */
 if(pending&&m==3&&s==21&&nfr>=2){write_setup(&req);pending=0;scene_request(2,1);st32(SCENE_END,0xFFFFFFFFu);}
}
