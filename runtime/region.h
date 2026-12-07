#pragma once
#include <stdint.h>
/* region-specific guest addresses (see region.c) */
typedef struct{
 const char*id,*name;
 uint32_t tv_format;     /* low memory 0x800000CC: 0 NTSC, 1 PAL */
 uint8_t country;        /* SYSCONF IPL.SADR country code */
 uint32_t idle[9];       /* functions that count as idle in the CPU-usage meter (OS idle/wait loops) */
 uint32_t pad_cfg[2];    /* factory default fight button tables (si.c pad_cfg_fix) */
 uint32_t mode;          /* scene state struct: mode at +0x14, submode at +0x18 (TVC_MODELOG) */
 int lang;               /* fixed SYSCONF IPL.LNG (0 Japanese), -1: tvc.ini 'language' */
 uint32_t main_menu;     /* pointer to the main-menu object (cursor id at +0x224; 12 = Nintendo Wi-Fi Connection), si.c */
 uint32_t in_dump;       /* word printed by the TVC_INPUT 'M' memory dump (debug) */
 uint64_t lbl_src[6];    /* xxh64 of the 512x128 menu label textures SHOP, OPTIONS, GALLERY, TIME ATTACK, VERSUS, ARCADE (hires.c) */
 uint64_t lbl_wfc;       /* xxh64 of the 'Nintendo Wi-Fi Connection' label; 0: unknown, the label is not renamed (the lobby opens with F2) */
}Region;
extern const Region*g_region;
void region_init(void);
