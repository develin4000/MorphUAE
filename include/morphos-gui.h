/*
->==========================================<-
->= MorphUAE - (c) Copyright 2026 OnyxSoft =<-
->==========================================<-
->= Version  : 1.3                         =<-
->= File     : morphos-gui.h               =<-
->= Author   : Stefan Blixth               =<-
->= Compiled : 2026-10-15                  =<-
->==========================================<-
*/

#ifndef MORPHOSGUI_H_
#define MORPHOSGUI_H_

static Object *but_use = NULL;
static Object *but_save = NULL;
static Object *but_saveuse = NULL;
static Object *but_cancel = NULL;

static Object *but_gen_reset = NULL;
static Object *but_ocs_reset = NULL;
static Object *but_ecs_reset = NULL;
static Object *but_aga_reset = NULL;
static Object *but_cus_reset = NULL;

static Object *but_gen_machine = NULL;
static Object *but_gen_sound = NULL;
static Object *but_gen_channels = NULL;
static Object *but_gen_frequency = NULL;
static Object *but_gen_latency = NULL;
static Object *but_gen_joy0 = NULL;
static Object *but_gen_joy1 = NULL;
static Object *but_gen_floppynum = NULL;
static Object *but_gen_floppyspd = NULL;
static Object *but_gen_language = NULL;
static Object *but_gen_resolution = NULL;
static Object *but_gen_blitter = NULL;
static Object *but_gen_sprite = NULL;
static Object *but_gen_framerate = NULL;
static Object *but_gen_renderer = NULL;
static Object *but_gen_resetmode = NULL;
static Object *but_gen_mousedrv = NULL;     // absolute_mouse
static Object *but_gen_magicmouse = NULL;   // magic_mouse
static Object *but_gen_magiccursor = NULL;  // magic_mousecursor

static Object *but_tmp_joy0 = NULL;
static Object *but_tmp_joy1 = NULL;

static Object *but_ocs_chipmem = NULL;
static Object *but_ocs_fastmem = NULL;
static Object *but_ocs_speed = NULL;

static Object *but_ecs_mode = NULL;
static Object *but_ecs_chipmem = NULL;
static Object *but_ecs_fastmem = NULL;
static Object *but_ecs_speed = NULL;

static Object *but_aga_fastmem = NULL;
static Object *but_aga_speed = NULL;

static Object *but_cus_cpu = NULL;
static Object *but_cus_speed = NULL;
static Object *but_cus_jit = NULL;
static Object *but_cus_jitmem = NULL;
static Object *chk_cus_jitfpu = NULL;   // JIT FPU on/off
static Object *but_cus_chipset = NULL;
static Object *but_cus_chipmem = NULL;
static Object *but_cus_fastmem = NULL;
static Object *but_cus_zorromem = NULL;
static Object *but_cus_rtgmem = NULL;
static Object *but_cus_ppccard = NULL;  // PPC card (ppcboard.c)
static Object *but_cus_ppcmem = NULL;   // its memory

static const char *Pages[]   = { "General", "OCS", "ECS", "AGA", "Custom", NULL };


// Enumerated Objects...
enum
{
   ID_MENU_ABOUT = 1,
   ID_BUT_USE,
   ID_BUT_SAVE,
   ID_BUT_SAVEUSE,
   ID_BUT_CANCEL,
   ID_BUT_GEN_RESET,
   ID_BUT_OCS_RESET,
   ID_BUT_ECS_RESET,
   ID_BUT_AGA_RESET,
   ID_BUT_CUS_RESET,
   ID_PRFS_OCS_KICKSTART,
   ID_PRFS_OCS_KICKSTARTKEY,
   ID_PRFS_ECS_KICKSTART,
   ID_PRFS_ECS_KICKSTARTKEY,
   ID_PRFS_AGA_KICKSTART,
   ID_PRFS_AGA_KICKSTARTKEY,
   ID_PRFS_CUS_KICKSTART,
   ID_PRFS_CUS_KICKSTARTKEY,
   ID_PRFS_GEN_MACHINE,
   ID_PRFS_GEN_SOUND,
   ID_PRFS_GEN_CHANNELS,
   ID_PRFS_GEN_FREQUENCY,
   ID_PRFS_GEN_JOY0,
   ID_PRFS_GEN_JOY1,
   ID_PRFS_GEN_FLOPPY,
   ID_PRFS_GEN_BLITTER,
   ID_PRFS_GEN_SPRITE,
   ID_PRFS_GEN_RESETMODE,
   ID_PRFS_OCS_CHIPMEM,
   ID_PRFS_OCS_FASTMEM,
   ID_PRFS_ECS_MODE,
   ID_PRFS_ECS_CHIPMEM,
   ID_PRFS_ECS_FASTMEM,
   ID_PRFS_AGA_FASTMEM,
   ID_PRFS_CUS_USEVHD1,
   ID_PRFS_CUS_HARDDISK1,
   ID_PRFS_CUS_USEVHD2,
   ID_PRFS_CUS_HARDDISK2,
   ID_PRFS_CUS_CPU,
   ID_PRFS_CUS_SPEED,
   ID_PRFS_CUS_JIT,
   ID_PRFS_CUS_CHIPSET,
   ID_PRFS_CUS_CHIPMEM,
   ID_PRFS_CUS_FASTMEM,
   ID_PRFS_CUS_ZORROMEM,
   ID_PRFS_CUS_DEVNAME1,
   ID_PRFS_CUS_VOLNAME1,
   ID_PRFS_CUS_DEVNAME2,
   ID_PRFS_CUS_VOLNAME2,
   ID_PRFS_GEN_FRAMERATE,
   ID_PRFS_GEN_LANGUAGE,
   ID_PRFS_GEN_FLOPPYNUM,
   ID_PRFS_GEN_RESOLUTION,
   ID_PRFS_GEN_RENDERER,
   ID_PRFS_GEN_LATENCY,
   ID_PRFS_GEN_SSHOTDIR,
   ID_PRFS_GEN_MAGICMOUSE,
   ID_PRFS_GEN_MAGICCURSOR,
   ID_PRFS_CUS_RTGMEM,
   ID_PRFS_GEN_BSDSOCKET,
   ID_PRFS_CUS_JITMEM,
   ID_PRFS_OCS_SPEED,   // New IDs must be appended here so saved prefs keep their IDs
   ID_PRFS_ECS_SPEED,
   ID_PRFS_AGA_SPEED,
   ID_PRFS_CUS_JITFPU,
   ID_PRFS_GEN_NATIVECODE,
   ID_PRFS_CUS_PPCCARD,
   ID_PRFS_CUS_PPCMEM,
   ID_PRFS_CUS_HDCONTROLLER,  // Hardfiles page (Custom)
   ID_PRFS_CUS_USEHDF1,
   ID_PRFS_CUS_HDF1,
   ID_PRFS_CUS_HDFDEV1,
   ID_PRFS_CUS_HDFRO1,
   ID_PRFS_CUS_HDFBOOT1,
   ID_PRFS_CUS_HDFSECS1,
   ID_PRFS_CUS_HDFSURF1,
   ID_PRFS_CUS_HDFRES1,
   ID_PRFS_CUS_HDFBLK1,
   ID_PRFS_CUS_USEHDF2,
   ID_PRFS_CUS_HDF2,
   ID_PRFS_CUS_HDFDEV2,
   ID_PRFS_CUS_HDFRO2,
   ID_PRFS_CUS_HDFBOOT2,
   ID_PRFS_CUS_HDFSECS2,
   ID_PRFS_CUS_HDFSURF2,
   ID_PRFS_CUS_HDFRES2,
   ID_PRFS_CUS_HDFBLK2
};


static char *cyc_gen_machine[]    = { "OCS", "ECS", "AGA", "Custom", NULL };
static char *cyc_gen_frequency[]  = { "11025 Hz", "22050 Hz", "44100 Hz", "48000 Hz", "System Default", NULL };
static char *cyc_gen_latency[]    = { "50ms","60ms","70ms","80ms","90ms","100ms","110ms","120ms","130ms","140ms","150ms", NULL};
static char *cyc_list_renderer[]  = { "WritePixelArray", "Overlay", "TinyGL", NULL};
static char *cyc_list_floppynum[] = { "1", "2", "3", "4", NULL};
static Object *gen_sshotdir_str = NULL;   // (Path string)
static Object *chk_gen_bsdsocket = NULL;  // bsdsocket.library emulation
static Object *chk_gen_nativecode = NULL; // uaenative.library (native code)
static Object *chk_gen_magicmouse = NULL; // Magic mouse
APTR gen_sshotdir;

APTR cyc_ocs_kickstart, cyc_ocs_kickstartkey;
static Object *ocs_kickstart_str = NULL;  // (Path string)
static Object *ocs_kickstartkey_str = NULL;  // (Path string)

static char *cyc_ocs_chipmem[]  = { "0.5 Mb", "1 Mb", NULL };
static char *cyc_ocs_fastmem[]  = { "0 Mb", "1 Mb", "2 Mb", "4 Mb", "8 Mb", NULL };

APTR cyc_ecs_kickstart, cyc_ecs_kickstartkey;
static Object *ecs_kickstart_str = NULL;  // (Path string)
static Object *ecs_kickstartkey_str = NULL;  // (Path string)

static char *cyc_ecs_mode[]  = { "ECS Agnus", "ECS Denise", "Full ECS", NULL };
static char *cyc_ecs_chipmem[]  = { "1 Mb", "2 Mb", NULL };
static char *cyc_ecs_fastmem[]  = { "0 Mb", "1 Mb", "2 Mb", "4 Mb", "8 Mb", NULL };

APTR cyc_aga_kickstart, cyc_aga_kickstartkey;
static Object *aga_kickstart_str = NULL;  // (Path string)
static Object *aga_kickstartkey_str = NULL;  // (Path string)

static char *cyc_aga_fastmem[]  = { "0 Mb", "1 Mb", "2 Mb", "4 Mb", "8 Mb", NULL };

APTR cyc_cus_kickstart, cyc_cus_kickstartkey, cyc_cus_harddisk1, chk_harddisk1, cyc_cus_harddisk2, chk_harddisk2;
APTR grp_cus_harddisk1, grp_cus_harddisk2;
static Object *cus_kickstart_str = NULL;  // (Path string)
static Object *cus_kickstartkey_str = NULL;  // (Path string)
static Object *cus_harddisk1_str = NULL;   // (Path string)
static Object *cus_harddisk2_str = NULL;   // (Path string)
static Object *cus_devname1_str = NULL;
static Object *cus_volname1_str = NULL;
static Object *cus_devname2_str = NULL;
static Object *cus_volname2_str = NULL;

static char *cyc_cus_cpu[]  = { "68020", "68020+FPU", "68040", "68060", NULL };
static char *cyc_cus_chipset[]  = { "OCS", "ECS", "AGA",  NULL };
static char *cyc_cus_chipmem[]  = { "0.5 Mb", "1 Mb", "2 Mb", NULL };
static char *cyc_cus_fastmem[]  = { "0 Mb", "1 Mb", "2 Mb", "4 Mb", "8 Mb", NULL };
static char *cyc_cus_zorromem[]  = { "0 Mb", "1 Mb", "2 Mb", "4 Mb", "8 Mb", "16 Mb", "32 Mb", "64 Mb", "128 Mb", "256 Mb", NULL };
static char *cyc_cus_rtgmem[]    = { "0 Mb", "1 Mb", "2 Mb", "4 Mb", "8 Mb", "16 Mb", "32 Mb", NULL };
/* In PPC_CARD_* order; [0] is localized at start. */
static char *cyc_cus_ppccard[]   = { "None", "CyberStorm PPC", "Blizzard PPC", NULL };
static char *cyc_cus_ppcmem[]    = { "32 Mb", "64 Mb", "128 Mb", "256 Mb", NULL };

/* Hardfiles page. The controller cycle is in HDCTRL_* order; only uaehf.device
 * is emulated so far, so the cycle stays disabled until IDE (Gayle) exists. */
#define HDCTRL_UAEHF  0
#define HDCTRL_A1200  1
#define HDCTRL_A4000  2
#define HDF_SLOTS     2
static char *cyc_cus_hdcontroller[] = { "uaehf.device", "A1200 IDE (Gayle)", "A4000 IDE", NULL };
static Object *but_cus_hdcontroller = NULL;
static Object *chk_cus_hdf[HDF_SLOTS];       /* use this hardfile */
static Object *pop_cus_hdf[HDF_SLOTS];       /* file requester */
static Object *cus_hdf_str[HDF_SLOTS];       /* .hdf path */
static Object *grp_cus_hdf[HDF_SLOTS];       /* device name, read-only, boot priority */
static Object *grp_cus_hdfgeo[HDF_SLOTS];    /* geometry */
static Object *cus_hdfdev_str[HDF_SLOTS];
static Object *chk_cus_hdfro[HDF_SLOTS];
static Object *cus_hdfboot_str[HDF_SLOTS];
static Object *cus_hdfsecs_str[HDF_SLOTS];
static Object *cus_hdfsurf_str[HDF_SLOTS];
static Object *cus_hdfres_str[HDF_SLOTS];
static Object *cus_hdfblk_str[HDF_SLOTS];

#endif /* MORPHOSGUI_H_ */
