#pragma once
/* TvC netplay: the game-side seam (np_game.c) and a test session over it (netplay.c).

   ==== 1. The seam: tvc_np_* (np_game.c) =====================================================================
   Shaped like Ember's BattleGame (sfxt::netplay::BattleGame) so an Ember RollbackSession / GGPO port can drive TvC
   through a thin C++ adapter that forwards each virtual to the function below:

     BattleGame                    TvC seam                          maps onto
     BuildId()                     tvc_np_build_id()                 main.dol + runtime build hash
     PrepareSlots(n,why)           tvc_np_prepare_slots(n,&why)      slot table over state.c's 64-save undo chain
     Save(slot,frame)              tvc_np_save(slot,frame)           state_save() at a frame top (+ checksum)
     Load(slot)                    tvc_np_load(slot)                 state_load(); newer slots become invalid
     Advance(inputs,pass)          tvc_np_advance(&in,pass)          det_set_input both pads, g_resim, run ONE guest frame
     InputsIgnored()               tvc_np_inputs_ignored()           0 (TvC reads pads in every scene)
     Loadable()                    tvc_np_loadable()                 scene mode at 80478594 in the loadable set (default {2})
     HashSlot(slot,scope)          tvc_np_hash_slot(slot,scope)      checksum taken right after the save
     AfterFrame()                  tvc_np_after_frame()              nothing yet (no presentation catch-up needed)
     StateFailure()                tvc_np_state_failure()            latched reason (load refused / failed, slot invalid)
   Local input (what the session passes to GGPO's add_local_input): tvc_np_local_input().

   ==== 2. The inversion (the main thing a RollbackSession port needs) =======================================
   In SFxT the host calls the session once per outer frame and the session calls Advance() as a function. In TvC the
   recompiled guest owns the loop: its scene runner (f_80074524, PAL 80074EE0) calls rt_frame_top() at the top of every
   frame and there is no "run one frame" function to call. The seam turns this back into the GGPO shape with a host fiber:

     guest fiber (CPU thread)                         session fiber (tvc_np_attach'd main, runs GGPO/RollbackSession)
     ... game frame F-1 ...
     rt_frame_top -> np_frame_top: SwitchToFiber --> session code runs with the guest PARKED at the top of frame F:
                                                       Save(slot,F), Load(slot), checksums, network waits, ...
                                                       Advance(inputs F,pass): set pads, SwitchToFiber(guest) ---+
     <------------------------------------------------------------------------------------------------------------+
     ... game frame F runs (pads latched at its VIs) ...
     rt_frame_top -> SwitchToFiber --> ----------------> Advance returns: the guest is parked at the top of F+1.

   So "the state the next frame starts from" is always "the guest parked at a frame top", Save/Load/hash are only ever
   called there, and a rollback is Load(slot of G) followed by Advance(G..now-1, Resim) as plain calls, exactly like
   GGPO's load_game_state + advance_frame callbacks. A port can run ggpo_* calls (and therefore all GGPO callbacks) on the
   session fiber unchanged. Rules:
   - Every tvc_np_* call except tvc_np_attach/local_input is made on the session fiber (never on another thread).
   - Advance may take longer than one frame of wall time when the guest leaves the frame loop (boot mode 0, mode 4):
     it returns at the next frame top. The pads keep the last Advance's inputs meanwhile, so give those frames inputs
     both machines agree on (only confirmed inputs outside Loadable() frames).
   - Input timing: the pad words set by Advance(F) are latched by SI at the next VI(s) and read by PADRead in frame F
     (or F+1 when the VI comes after PADRead); either way they only affect states after the top of F, so the state
     saved at the top of F is the GGPO "state before input F".
   - tvc_np_load invalidates every slot saved after the loaded one (state.c keeps one undo chain, not independent
     snapshots). GGPO re-saves those frames before it could load them, so this matches its usage.
   - The session fiber must never return: when the session ends, call tvc_np_detach() (the guest then runs on its own).

   Rollback hazards found with this seam (keep in mind when touching the runtime):
   - Every host write into guest RAM must mark ALL its pages dirty (dirty_range in ppc.h; DIRTYN only marks the first
     and last page). A page written without it is not recorded by state_save; the next load reverts it to an older
     image while the other machine keeps the write (found as a VS-fight desync after the first rollback: disc data
     streamed into a MEM2 heap block, fixed in ios.c).
   - Host-side statics the guest can observe must be in a *_state_blobs() list (state.c ext_blobs).
   - The checkpoint hash covers raw RAM, so render-only bytes that legitimately differ after a skip-draw resim would
     show as mismatches; exclude them from the Peers scope if skip-draw ever leaves RAM different.

   ==== 3. The test session (netplay.c) ========================================================================
   A minimal UDP peer-to-peer session written against the seam, standing in for Ember's helper + GGPO: input delay,
   prediction (repeat last input), rollback on misprediction, redundant input sending, time sync, checksum exchange.
   Session frame F = the F-th frame top since the session started (the first frame top after boot is F=0 on both
   sides; boot before it is input-free and deterministic). Frames whose state is not Loadable() run lockstep (wait for
   the remote input), so menus, character select and disc loads work over the session too.
   Its symbols are np_* / g_np; the delay-based online play in net.c (tvc.exe --host/--join, g_net, net_init) is a separate
   feature. The two are mutually exclusive: with --host/--join active, TVC_NET / net=1 is ignored (np_wanted).

   Config (env overrides tvc.ini):   env                 tvc.ini        default
     enable                          TVC_NET=1           net=1          off   (forces deterministic mode)
     local UDP port                  TVC_NET_PORT        net.port       7000
     remote host:port                TVC_NET_PEER        net.peer       127.0.0.1:7001
     local player side (0=P1,1=P2)   TVC_NET_SIDE        net.side       0
     input delay (frames)            TVC_NET_DELAY       net.delay      2
     max rollback (frames, 0=lockstep) TVC_NET_ROLLBACK  net.rollback   8
     loadable scene modes            TVC_NET_RBMODES     net.rbmodes    2   (digits, e.g. 23)
     disconnect timeout (s)          TVC_NET_TIMEOUT     net.timeout    10
   Test-only: TVC_NET_LAG=ms (one-way, added on send), TVC_NET_JITTER=ms (+0..ms random), TVC_NET_LOSS=percent (send drop),
   TVC_NET_EXITFRAME=N (exit at session frame N after a short linger), TVC_NET_LOG=file (default netplay.log). */
#include <stdint.h>

/* ---- seam types: one machine's input = the two SI pad words (si.c pad_state encoding), 8 bytes = the GGPO input ---- */
typedef struct{uint32_t hi,lo;}TvcNpPad;
typedef struct{TvcNpPad machine[2];}TvcNpFrameInputs;     /* by player: machine[0] -> pad port 0 (P1), [1] -> port 1 (P2) */
typedef enum{TVC_NP_LIVE,TVC_NP_RESIM,TVC_NP_CHECK}TvcNpPass;
typedef enum{TVC_NP_HASH_LOCAL,TVC_NP_HASH_PEERS}TvcNpHashScope;
#define TVC_NP_NEUTRAL_HI 0x00808080u
#define TVC_NP_NEUTRAL_LO 0x80800000u

const char*tvc_np_build_id(void);
int  tvc_np_prepare_slots(int slots,const char**why);     /* 1 ok; 0 refused (*why) */
int  tvc_np_save(int slot,int frame);                     /* 1 ok; 0 failed (tvc_np_state_failure) */
int  tvc_np_load(int slot);                               /* 1 ok; 0 refused/failed (tvc_np_state_failure) */
void tvc_np_advance(const TvcNpFrameInputs*in,TvcNpPass pass);
int  tvc_np_inputs_ignored(void);
int  tvc_np_loadable(void);
uint64_t tvc_np_hash_slot(int slot,TvcNpHashScope scope);
int  tvc_np_slot_frame(int slot);                         /* frame the slot holds, -1 if empty/invalid */
void tvc_np_after_frame(void);
const char*tvc_np_state_failure(void);
void tvc_np_clear_failure(void);                          /* harness only: continue after a logged failure */
void tvc_np_local_input(TvcNpPad*out);                    /* local player's pad: TVC_DETINPUT script, else live pad (p1 bindings) */
uint32_t tvc_np_scene_mode(void);                         /* diagnostics: scene mode word */
void tvc_np_set_loadable_modes(uint32_t mask);            /* bit m: scene mode m is Loadable() */
/* driver: run `main` on a session fiber entered at the next frame top with the guest parked there; never returns */
void tvc_np_attach(void(*main)(void*),void*user);
void tvc_np_detach(void);                                 /* from the session fiber: give the guest back for good */

/* ---- test session (netplay.c) ---- */
extern int g_np;                 /* 1 while the frame-top hook is attached */
int  np_wanted(void);            /* det_init: TVC_NET env or net=1 in tvc.ini */
int  np_cfg(const char*k,const char*v); /* tvc.ini keys net / net.* */
void np_init(void);              /* si_init (after cfg_load): open socket, start the network thread, attach */
int  np_pad(int ch,uint32_t*hi,uint32_t*lo); /* si.c pad_state: neutral pad outside the session (no live input) */
void np_frame_top(void);         /* det.c rt_frame_top -> np_game.c: switch to the session fiber */
