#pragma once
/* Deterministic mode (TVC_DET=1): guest-visible time is virtual, all interrupt sources run on the CPU thread,
   and input is sampled at deterministic points. Off by default: nothing here changes behaviour unless TVC_DET is set. */
#include <stdint.h>
struct Ctx;
extern volatile int g_det;                /* 1 when TVC_DET is set (os.c; set by det_init, also forced by online play and the netplay test session) */
extern int g_resim;  /* 1 while rolling back: skip drawing/presenting and don't pace */
int rt_draw_begin(void);                  /* generated code, start of a draw section: 1 = skip it (g_resim) */
void rt_draw_end(void);                   /* generated code, end of a draw section (idempotent) */
uint32_t det_idle_frozen(void);           /* diagnostics: OS idles inside a draw section (should stay 0) */
void det_init(void);                      /* main, after cfg_load and net_init (online play sets TVC_DET=1) */
uint64_t det_now(void);                   /* virtual timebase (60.75 MHz ticks): g_vt, or the frozen value inside a draw section */
void det_resched(void);                   /* recompute g_vt_evt (next VI / 1 ms tick / decrementer) after any of them changed */
uint64_t det_mftb(void);                  /* guest mftb read: advances virtual time by one tick */
void det_poll(void);                      /* from rt_poll: run due events (POLL advanced g_vt inline) */
void det_idle(void);                      /* from rt_idle: jump virtual time to the next event */
void rt_frame_top(struct Ctx*c);          /* top of the scene runner's per-frame loop (PAL 80074EE0) */
/* per-frame input override for netplay: hi/lo are the SI pad words (see si.c pad_state); clear to use live/scripted input */
void det_set_input(int port,uint32_t hi,uint32_t lo);
void det_clear_input(int port);
int det_get_input(int port,uint32_t*hi,uint32_t*lo);
/* det clock state; save/restore together with guest RAM + CPU/fiber state when rolling back.
   NOTE: hardware register state (SI/DSP/IPC/GX PE statics in si.c/hw.c/gx.c) is NOT included here. */
typedef struct{uint64_t vt,next_vi,next_ms,vi_no;uint32_t irq,ms_acc;}DetState;   /* irq: g_irq (pending interrupt check) */
void det_state_get(DetState*s);
void det_state_set(const DetState*s);
int det_nolive(void);                    /* TVC_DETNOLIVE or TVC_NOPADS: ignore real pads/keyboard (for reproducible tests) */
/* netplay support */
extern int g_det_script_direct;          /* 1 (default): TVC_DETINPUT/TVC_DETINPUT2 drive the pads directly; netplay sets 0 */
int det_script_hi(int port,uint32_t*hi);  /* scripted pad word for the current virtual VI (0 if no script for that port) */
void det_pace_reset(void);               /* rebase the 60 Hz pacer after a netplay wait/stall */
void det_pace_slow(double ms);           /* netplay time sync: delay the next 60 Hz frame target by ms (small, gradual slowdowns) */
