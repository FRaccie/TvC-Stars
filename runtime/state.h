#pragma once
/* Rollback save/load state. Memory uses per-4KB-page dirty tracking (DIRTY() in ppc.h) + a shadow copy + per-save undo
   records, so save/load cost scales with pages written per frame. Also captures every guest-thread Ctx, the host fiber
   context + committed stack of every parked fiber, OS scheduler statics, SPRs and the MMIO register backing.
   Call only from the game thread at a fixed code point (the frame-loop top), never from inside an interrupt. */
#include <stdint.h>
struct Ctx;
int  state_save(void);          /* returns a save id (monotonic); keeps the last STATE_SLOTS saves */
int  state_load(int id);        /* 0 ok; -1 id no longer available, -2 the current fiber differs from the save, -3 a guest thread fiber was created or freed since the save (-2/-3: refused, nothing restored) */
void state_frame_top(struct Ctx*c); /* frame-top hook: TVC_STATETEST self-test / TVC_STATEPROF measurements */
#define STATE_SLOTS 64
