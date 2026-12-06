#pragma once
/* Dev boot shortcuts (off by default; nothing here changes behaviour unless requested):
     TVC_QUICKVS=<p1a>,<p1b>,<p2a>,<p2b>[,stage]  boot straight into a Versus fight (game type 2, P1 vs P2, both human)
     TVC_SKIPINTRO=1                               skip boot logo, logos, opening movie and title: land on the main menu
   Characters: 3-letter code (ryu, chu, gac, ...), alias (ken, chunli, ...) or number, see quickvs.c. A giant (gld, ptx)
   fights alone: give "-" as its partner. Stage: number (1..15, see quickvs.c) or "r" for random; default 1.
   quickvs_request() is the API for netplay: call it on both peers at the same frame; it is applied deterministically
   from the guest's own scene transition code (see quickvs.c). */
#include <stdint.h>
struct Ctx;
typedef struct{int chr[2][2];int stage;}QuickVs;  /* chr[side][0]=point, chr[side][1]=partner (0 = none, giants only) */
int quickvs_parse(const char*s,QuickVs*q);        /* 1 on success; prints the reason on failure */
void quickvs_request(const QuickVs*q);            /* go to a Versus fight as soon as the front end allows */
int quickvs_pending(void);
void quickvs_init(void);                          /* reads TVC_QUICKVS / TVC_SKIPINTRO */
void quickvs_frame_top(struct Ctx*c);             /* from rt_frame_top (top of the scene runner's frame loop) */
void rt_scene_apply(struct Ctx*c);                /* generated code: entry of tvc_SceneApply (PAL 8006C9C0) */
