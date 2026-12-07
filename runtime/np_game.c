/* The TvC side of the netplay seam (netplay.h sections 1-2): BattleGame-shaped save/load/advance/hash over state.c, det.c
   and the frame-top hook, with the session on its own host stack so Advance is a plain call. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "ppc.h"
#include "det.h"
#include "state.h"
#include "netplay.h"

#define MODE_ADDR 0x80478594u
#define STATE_LAYOUT 4                 /* bump when state.c's save contents change (4: guest threads on os.c stack switching) */

/* ---- checksums: on checkpoint frames (every TVC_NET_HASHN-th frame, default 4) one 1 MB chunk of guest RAM, round-robin
   over MEM1 (24) + MEM2 (64): two machines on the same frames compare all of RAM every 88 checkpoints for ~0.07 ms per
   checkpoint. Saves of other frames (resim saves included) take no checksum: HashSlot is 0 for them ---- */
static uint64_t hmem(const uint8_t*p,size_t n,uint64_t seed){uint64_t a=0x9E3779B97F4A7C15ull^seed,b=0xC2B2AE3D27D4EB4Full,c=0x165667B19E3779F9ull,d=0x27D4EB2F165667C5ull;
 const uint64_t*w=(const uint64_t*)p;for(size_t i=0;i+4<=n/8;i+=4){a=(a^w[i])*0x100000001B3ull;b=(b^w[i+1])*0x100000001B3ull;c=(c^w[i+2])*0x100000001B3ull;d=(d^w[i+3])*0x100000001B3ull;}
 return a^(b*31)^(c*1031)^(d*65537);}
int tvc_np_hash_every(void){static int n;if(!n){const char*e=getenv("TVC_NET_HASHN");n=e&&atoi(e)>0?atoi(e):4;}return n;}
int tvc_np_is_checkpoint(int frame){return frame%tvc_np_hash_every()==0;}
int tvc_np_chunk_of(int frame){return (frame/tvc_np_hash_every())%88;}
uint32_t tvc_np_chunk_addr(int i){return i<24?0x80000000u+(uint32_t)i*0x100000u:0x90000000u+(uint32_t)(i-24)*0x100000u;}
uint64_t tvc_np_checkpoint_hash(int f){int i=tvc_np_chunk_of(f);return hmem(MP(tvc_np_chunk_addr(i)),0x100000,(uint64_t)f*0x9E3779B1u+(uint64_t)i);}

const char*tvc_np_build_id(void){static char id[64];if(!id[0]){uint64_t h=hmem(MP(0x80004000u),0x003FC000u,0);   /* main.dol text/data as loaded */
  snprintf(id,sizeof id,"tvc-dol%016llx-state%d",(unsigned long long)h,STATE_LAYOUT);}return id;}

/* ---- slots ---- */
typedef struct{int used,frame,id;uint64_t hash;}Slot;
static Slot*slot;static int nslot;static const char*failure;static uint32_t loadable_mask=1u<<2;
int tvc_np_prepare_slots(int n,const char**why){if(n<1||n>STATE_SLOTS-2){if(why)*why="slot count must be 1..STATE_SLOTS-2 (state.c keeps 64 saves)";return 0;}
 free(slot);slot=calloc((size_t)n,sizeof*slot);nslot=n;failure=0;return 1;}
int tvc_np_save(int s,int frame){if(s<0||s>=nslot){failure="save: bad slot";return 0;}
 int id=state_save();slot[s].used=1;slot[s].frame=frame;slot[s].id=id;slot[s].hash=tvc_np_is_checkpoint(frame)?tvc_np_checkpoint_hash(frame):0;return 1;}
int tvc_np_load(int s){if(s<0||s>=nslot||!slot[s].used){failure="load: slot empty or invalidated by an earlier load";return 0;}
 int r=state_load(slot[s].id);if(r==-2){failure="load refused: a different guest thread is running than at the save";return 0;}
 if(r==-3){failure="load refused: a guest thread was created or ended since the save";return 0;}
 if(r<0){failure="load failed: save no longer held by state.c";return 0;}
 for(int i=0;i<nslot;i++)if(slot[i].used&&slot[i].id>slot[s].id)slot[i].used=0;   /* state.c dropped every newer save */
 return 1;}
int tvc_np_slot_frame(int s){return s>=0&&s<nslot&&slot[s].used?slot[s].frame:-1;}
uint64_t tvc_np_hash_slot(int s,TvcNpHashScope scope){(void)scope;return s>=0&&s<nslot&&slot[s].used?slot[s].hash:0;}
int tvc_np_inputs_ignored(void){return 0;}
uint32_t tvc_np_scene_mode(void){return ld32(MODE_ADDR);}
void tvc_np_set_loadable_modes(uint32_t m){loadable_mask=m;}
int tvc_np_loadable(void){uint32_t m=ld32(MODE_ADDR);return m<32&&((loadable_mask>>m)&1);}
void tvc_np_after_frame(void){}
const char*tvc_np_state_failure(void){return failure;}
void tvc_np_clear_failure(void){failure=0;}
void tvc_np_local_input(TvcNpPad*o){uint32_t hi,lo=TVC_NP_NEUTRAL_LO;
 if(!det_script_hi(0,&hi)){void si_local_pad(uint32_t*,uint32_t*);si_local_pad(&hi,&lo);}o->hi=hi;o->lo=lo;}

/* ---- the inversion: session stack <-> guest parked at a frame top (os.c side stack, the same stack switching as the
   guest threads) ---- */
void*os_side_new(void(*fn)(void*),void*arg,size_t size);void os_side_enter(void*s);void os_side_leave(void*s);
static void*sess;static void(*sess_main)(void*);static void*sess_user;static int attached;
static void sess_entry(void*p){(void)p;sess_main(sess_user);
 fprintf(stderr,"[np] session main returned: detaching\n");tvc_np_detach();}
void tvc_np_attach(void(*m)(void*),void*u){sess_main=m;sess_user=u;attached=1;}
void tvc_np_detach(void){attached=0;g_np=0;g_resim=0;for(;;)os_side_leave(sess);}   /* never resumed */
void np_frame_top(void){           /* det.c rt_frame_top, on the guest thread */
 if(!attached)return;
 if(!sess){sess=os_side_new(sess_entry,0,4u<<20);if(!sess){fprintf(stderr,"[np] session stack alloc failed\n");attached=0;g_np=0;return;}}
 os_side_enter(sess);}void tvc_np_advance(const TvcNpFrameInputs*in,TvcNpPass pass){
 det_set_input(0,in->machine[0].hi,in->machine[0].lo);det_set_input(1,in->machine[1].hi,in->machine[1].lo);
 g_resim=pass!=TVC_NP_LIVE;
 os_side_leave(sess);                /* the guest runs one frame and switches back at its next frame top */
 g_resim=0;}
