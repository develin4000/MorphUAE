/*
  * UAE - The Un*x Amiga Emulator
  *
  * Amiga interface
  *
  * Copyright 1996,1997,1998 Samuel Devulder.
  * Copyright 2003-2007 Richard Drummond
  *
  * MorphOS (MUI) Magic User Interface - MorphUAE
  * Copyright 2025-2026 Stefan Blixth, OnyxSoft
  *
  * Camera SVG Vector :
  * (c) Diemen Design
  * https://www.svgrepo.com/svg/443599/camera
  *
  * Joystick SVG Vector
  * (c) Bootstrap
  * https://www.svgrepo.com/svg/344949/joystick
  *
  * Arrow Clockwise SVG Vector
  * (c) Bootstrap
  * https://www.svgrepo.com/svg/344397/arrow-clockwise
  *
  * Arrows Fullscreen SVG Vector
  * (c) Bootstrap
  * https://www.svgrepo.com/svg/344427/arrows-fullscreen
  *
  * Resume SVG Vector
  * (c) radix-ui
  * https://www.svgrepo.com/svg/361583/resume
  *
  * About SVG Vector
  * (c) Siemens
  * https://www.svgrepo.com/svg/486929/about
  *
  * Restore SVG Vector
  * (c) Sanity.io
  * https://www.svgrepo.com/svg/459104/restore
  *
  * Joystick SVG Vector
  * (c) Sanity.io
  * https://www.svgrepo.com/svg/459075/joystick
  *
  * Mouse SVG Vector
  * (c) Konstantin Filatov
  * https://www.svgrepo.com/svg/521761/mouse
  *
  */

#define CATCOMP_ARRAY
#define CATCOMP_NUMBERS

//#define USE_INPUTHANDLER

#include "sysconfig.h"
#include "sysdeps.h"

/****************************************************************************/

#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/system.h>

#include <dos/dos.h>
#include <dos/dosextens.h>

#include <graphics/gfxbase.h>
#include <graphics/displayinfo.h>

#include <libraries/asl.h>
#include <intuition/intuitionbase.h>
#include <intuition/pointerclass.h>
#include <devices/rawkeycodes.h>
#include <libraries/gadtools.h>
#include <libraries/locale.h>

/****************************************************************************/

# include <proto/intuition.h>
# include <proto/graphics.h>
# include <proto/layers.h>
# include <proto/exec.h>
# include <proto/dos.h>
# include <proto/asl.h>
# include <proto/icon.h>
# include <proto/utility.h>
# include <proto/muimaster.h>
# include <libraries/mui.h>
# include <proto/utility.h>
# include <proto/locale.h>

#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/multimedia.h>
#include <classes/multimedia/video.h>
#include <classes/multimedia/metadata.h>
//#include <proto/auxcore.h>

/****************************************************************************/

#include <ctype.h>
#include <signal.h>

/****************************************************************************/

#include "uae.h"
#include "options.h"
#include "custom.h"
#include "xwin.h"
#include "drawing.h"
#include <devices/input.h>
#include <devices/inputevent.h>
#include "inputdevice.h"
#include "keyboard.h"
#include "keybuf.h"
#include "gui.h"
#include "debug.h"
#include "hotkeys.h"
#include "version.h"
#include "savestate.h"
#include "filesys.h"
#include "ppcboard.h"

#include <gfx-icons.h>
#include <gfx-logo.h>
#include <morphos-gui.h>
#include <morphuae_locale.h>
#include "morphos-overlay.h"
#include "morphos-tinygl.h"
#include "picasso96.h"
#include "morphos-p96.h"

#define RENDER_MODE_SURFACE 0
#define RENDER_MODE_OVERLAY 1
#define RENDER_MODE_TINYGL  2

// MCC Classes
#include <mui/Rawimage_mcc.h>
#include <LEDmcc.h>

#define STRNAME     "MorphUAE"
#define STRVERSION  "2"
#define STRREVISION "1"

#define DATE        __AMIGADATE__
#define VSTRING     STRVERSION"."STRREVISION " ("DATE") "
#define MVERSTAG    "$VER: " STRNAME " " VSTRING
#define ABOUTSTR    "\n" STRNAME " " VSTRING "\n"

/****************************************************************************/

extern xcolnr xcolors[4096];
/****************************************************************************/
/*
 * prototypes & global vars
 */

struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase       *GfxBase = NULL;
struct Library       *IconBase = NULL;
struct Library       *UtilityBase = NULL;
struct Library       *LayersBase = NULL;
struct Library       *AslBase = NULL;
struct Library       *CyberGfxBase = NULL;
struct Library       *CGXVideoBase = NULL;
struct Library       *MUIMasterBase = NULL;
struct Library       *RawFilterBase = NULL;
struct Library       *MemoryStreamBase = NULL;
struct Library       *FileOutputBase = NULL;
struct Library       *LocaleBase = NULL;
//struct Library       *AuxCoreBase = NULL;

struct vidbuf_description *tmp_gfxinfo;
int tmp_line_no;
int tmp_first_line;
int tmp_last_line;
BOOL uae_restarted = FALSE;
int valid_kick = 0;
ULONG lock;
UBYTE *tmpdata = NULL;

APTR buffer;
BOOL UseOverscan = FALSE;
BOOL FirstConfig = TRUE;

static char *floppy_dir[4];
BOOL adfstate[4];
static char last_adf[4][256];
char titlestr[256];
STRPTR sshotval;
char sshotstr[1024];
int sshotcntr = 1;

#define ISETTINGSNUM 28
#define SSETTINGSNUM 28

long set_ints[ISETTINGSNUM];
char set_strs[SSETTINGSNUM][1024];   /* path gadgets take up to 1023 characters */

#define ASF_HEADER  0x41534620     // ASF

int xdiff, ydiff, xstart, ystart;
BOOL fscheck = FALSE;

static int init_colors(void);
static int dummy_lock (struct vidbuf_description *gfxinfo);
static void dummy_unlock (struct vidbuf_description *gfxinfo);
static void flush_clear_screen_gfxlib (struct vidbuf_description *gfxinfo);
static void dummy_flush_screen (struct vidbuf_description *gfxinfo, int first_line, int last_line);

static void flush_line_cgx (struct vidbuf_description *gfxinfo, int line_no);
static void flush_block_cgx (struct vidbuf_description *gfxinfo, int first_line, int last_line);

char *get_last_adf(int devnum);

#ifdef USEDEBUG
   #include <clib/debug_protos.h>
   #define debug_print(args...) { KPrintF((CONST_STRPTR)args); }
#else
   #define debug_print(...)
#endif

#define MyKeyString(contents, maxlen, controlchar, id, weight)\
   StringObject,\
      StringFrame,\
      MUIA_ControlChar    , controlchar,\
      MUIA_String_MaxLen  , maxlen,\
      MUIA_String_Contents, contents,\
      MUIA_Weight, weight,\
      MUIA_ObjectID, id,\
      MUIA_UserData, id,\
      End

#define MyIntString(contents, id, weight)\
   StringObject,\
      StringFrame,\
      MUIA_String_Accept  , "-0123456789",\
      MUIA_String_MaxLen  , 8,\
      MUIA_String_Contents, contents,\
      MUIA_Weight, weight,\
      MUIA_ObjectID, id,\
      MUIA_UserData, id,\
      End

#define MyPopString(contents, id)\
   StringObject,\
      StringFrame,\
      MUIA_String_Contents, contents,\
      MUIA_ObjectID, id,\
      MUIA_UserData, id,\
      End

#define NOPROF __attribute__((no_instrument_function))

#define MUI_HOOK(n, y, z) \
   static LONG n##_GATE(void); \
   static LONG n##_GATE2(struct Hook *h, y, z); \
   static const struct EmulLibEntry n = { TRAP_LIB, 0, (void (*)(void))n##_GATE }; \
   static LONG NOPROF n##_GATE(void) { return (n##_GATE2((void *)REG_A0, (void *)REG_A2, (void *)REG_A1)); } \
   static const struct Hook n##_hook = { { 0, 0}, (void *)&n, (void *)&n##_GATE2 }; \
   static LONG n##_GATE2(struct Hook *h, y, z)

#ifndef MUIA_Window_Frontdrop
   #define MUIA_Window_Frontdrop 0x80426411
#endif

// Function borrowed from Ambient sources... and adjusted slightly
APTR MUICreateCheckbox(ULONG defstate, ULONG id)
{
   APTR checkbox;

   checkbox = MUI_NewObject(MUIC_Image, MUIA_Frame, MUIV_Frame_ImageButton,
                            MUIA_Background , MUII_ButtonBack,
                            MUIA_Image_FreeVert, TRUE,
                            MUIA_InputMode, MUIV_InputMode_Toggle,
                            MUIA_Image_Spec, MUII_CheckMark,
                            MUIA_Selected, defstate,
                            MUIA_ShowSelState, FALSE,
                            MUIA_ObjectID, id,
                            MUIA_UserData, id,
                            TAG_DONE);
   return(checkbox);
}


/* Compiler specific stuff */

#define REG(x)

#ifndef DISPATCHER
#define DISPATCHER(Name) \
static ULONG Name##_Dispatcher(void); \
struct EmulLibEntry GATE ##Name##_Dispatcher = { TRAP_LIB, 0, (void (*)(void)) Name##_Dispatcher }; \
static ULONG Name##_Dispatcher(void) { struct IClass *cl=(struct IClass*)REG_A0; Msg msg=(Msg)REG_A1; Object *obj=(Object*)REG_A2;
#define DISPATCHER_REF(Name) &GATE##Name##_Dispatcher
#define DISPATCHER_END }
#endif

#ifndef MAKE_ID
 #define MAKE_ID(a,b,c,d) ((ULONG) (a)<<24 | (ULONG) (b)<<16 | (ULONG) (c)<<8 | (ULONG) (d))
#endif

// Global variables and defines...
// Size and Style defines...

static Object *app             = NULL;  // MUI-Application object
static Object *win_main        = NULL;  // MUI-Window object
static Object *win_settings    = NULL;  // Window object
static Object *win_about       = NULL;  // Window object
static Object *obj_rendermcc   = NULL;  // Render object
struct Object *btn_settings    = NULL;
struct Object *btn_camera      = NULL;
struct Object *btn_reset       = NULL;
struct Object *btn_ioport0     = NULL;
struct Object *btn_ioport1     = NULL;
struct Object *btn_eject       = NULL;
struct Object *btn_fullscreen  = NULL;
struct Object *btn_renderer    = NULL;
struct Object *btn_pauseresume = NULL;
struct Object *btn_about       = NULL;
struct Object *grp_toolbar     = NULL;

#ifdef USE_SAVESTATE
struct Object *btn_savestate   = NULL;
#endif

struct DiskObject *morphuae_icon = NULL;
struct Locale *MorphUAE_Locale;
static struct Catalog *MorphUAE_Catalog;
struct Window *twnd = NULL;

// Render object, for the magic mouse host pointer warp (setmouseactivexy)
static struct RenderData *mm_data = NULL;
static Object *mm_obj = NULL;

static STRPTR cyc_list_jport[8];
static STRPTR cyc_list_sndout[5];
static STRPTR cyc_list_sndchan[4];
static STRPTR cyc_list_floppy[4];
static STRPTR cyc_list_resolution[3];
static STRPTR cyc_list_blits[3];
static STRPTR cyc_list_sprites[5];
static STRPTR cyc_list_frames[4];
static STRPTR cyc_list_reset[3];
static STRPTR cyc_list_jit[5];
static STRPTR cyc_list_jitmem[4];
static STRPTR cyc_list_speed[3];
static STRPTR cyc_list_keys[8];
//static STRPTR cyc_list_magicmouse[3];
static STRPTR cyc_list_magiccursor[4];

static STRPTR SubPagesGen[5];
static STRPTR SubPagesOCS[4];
static STRPTR SubPagesECS[5];
static STRPTR SubPagesAGA[4];
static STRPTR SubPagesCUS[8];

#define DEFAULT_GFX_WIDTH    640
#define DEFAULT_GFX_HEIGHT   512
#define OVERSCAN_GFX_WIDTH   720
#define OVERSCAN_GFX_HEIGHT  568

#define DEFAULT_NTSC_WIDTH   640
#define DEFAULT_NTSC_HEIGHT  400
#define OVERSCAN_NTSC_WIDTH  720
#define OVERSCAN_NTSC_HEIGHT 480

struct RenderData
{
   BOOL Active;
   BOOL InitOK;
   BOOL showpointer;
   BOOL FullScreen;
   BOOL DisplayTransition;
   BOOL ToolBar;
   BOOL Iconified;
   struct Window *window;
   struct Screen *screen, *ogscreen;
   ULONG modeid;

   /* Events */
   struct MUI_EventHandlerNode eh;

#ifdef USE_INPUTHANDLER
   struct MUI_InputHandlerNode ih;
   unsigned int TriggerTime;
#endif

   struct BitMap *BitMap;
   uae_u8 *Buffer;
   BOOL LiveResize;
   int PixelFormat;
   int XOffset,YOffset;
   unsigned long render_state;
   WORD   WinWidth;
   WORD   WinHeight;
   WORD   ScrWidth;
   WORD   ScrHeight;
   WORD   FSReqWidth;    /* size the fullscreen screen was requested for */
   WORD   FSReqHeight;
   int    Depth;
   WORD   LeftEdge;
   WORD   TopEdge;
   /* The window's size when switching to fullscreen, and the display's
    * (source) size then: the window gets it back when switching back, if the
    * display has the same size (the overlay and TinyGL renderers let the
    * window have any size, and MUI's default is not the one it had). */
   WORD   SavedWidth, SavedHeight;      /* the render area's */
   LONG   SavedSourceWidth, SavedSourceHeight;
   /* The window is reopened after fullscreen: Render_Askminmax gives the
    * saved size as the area's default, so that MUI opens the window at it
    * with the toolbar laid out (resizing the window after it opened left an
    * empty band under the toolbar, 2026-12-10).  Until Render_Show. */
   BOOL   RestorePending;
   /* Then the area's limits are lifted again (a relayout at the next
    * Render_Set, outside MUI's own layout), the window keeping its size. */
   BOOL   RelaxPending;
   unsigned int MouseX;
   unsigned int MouseY;
   unsigned int OldX;
   unsigned int OldY;
   BOOL   P96Clear;
};

// Set when MorphUAE_P96Present() requested a partial Picasso96 redraw;
// a redraw requested by MUI itself always redraws the whole frame.
static BOOL p96_present_pending = FALSE;

// Source size the CGXVideo VLayer was created for.
static LONG overlay_src_width = 0;
static LONG overlay_src_height = 0;

// The frame shown by the render object: either the native UAE display
// (data->Buffer / gfxvidinfo) or the Picasso96 RTG display (morphos-p96.c),
// which is always 32-bit ARGB.
struct RenderSource
{
   const UBYTE *buffer;
   int pixel_format;
   int width, height;
   int pitch, pixbytes;
};

static void Render_GetSource(struct RenderData *data, struct RenderSource *src)
{
#ifdef PICASSO96
   if (MorphP96_IsActive())
   {
      src->buffer       = MorphP96_Buffer();
      src->pixel_format = PIXFMT_ARGB32;
      src->width        = MorphP96_Width();
      src->height       = MorphP96_Height();
      src->pitch        = MorphP96_Pitch();
      src->pixbytes     = 4;
      return;
   }
#endif
   src->buffer       = data->Buffer;
   src->pixel_format = data->PixelFormat;
   src->width        = gfxvidinfo.width;
   src->height       = gfxvidinfo.height;
   src->pitch        = gfxvidinfo.rowbytes;
   src->pixbytes     = gfxvidinfo.pixbytes;
}

static LONG Render_SourceWidth(void)
{
#ifdef PICASSO96
   if (MorphP96_IsActive())
      return MorphP96_Width() > 0 ? MorphP96_Width() : 1;
#endif
   return (gfxvidinfo.width > 0) ? gfxvidinfo.width : 1;
}

static LONG Render_SourceHeight(void)
{
#ifdef PICASSO96
   if (MorphP96_IsActive())
      return MorphP96_Height() > 0 ? MorphP96_Height() : 1;
#endif
   return (gfxvidinfo.height > 0) ? gfxvidinfo.height : 1;
}


#define SERIALNUMBER            (1)
#define TAGBASE_DEVELIN         (TAG_USER | (SERIALNUMBER<<16))
#define MUIV_HKTriggerQuit      (TAGBASE_DEVELIN | 0x0001)
#define MUIV_HKTriggerResetS    (TAGBASE_DEVELIN | 0x0002)
#define MUIV_HKTriggerResetH    (TAGBASE_DEVELIN | 0x0003)

#define MUIA_Initializing_Gfx   (TAGBASE_DEVELIN | 0x0004)
#define MUIA_Cleanup_Gfx        (TAGBASE_DEVELIN | 0x0005)
#define MUIA_Pointer_State      (TAGBASE_DEVELIN | 0x0006)
#define MUIA_Render_State       (TAGBASE_DEVELIN | 0x0007)

// Initial setup...
#define MUIV_Iconified          (TAGBASE_DEVELIN | 0x0008)
#define MUIV_UnIconified        (TAGBASE_DEVELIN | 0x0009)
#define MUIV_InitGraphics       (TAGBASE_DEVELIN | 0x000a)
#define MUIV_InitColours        (TAGBASE_DEVELIN | 0x000b)
#define MUIV_CleanupGraphics    (TAGBASE_DEVELIN | 0x000c)

// Mouse pointers...
#define MUIV_ShowPointer        (TAGBASE_DEVELIN | 0x000d)
#define MUIV_HidePointer        (TAGBASE_DEVELIN | 0x000e)

// Render flushes...
#define MUIV_FlushLineCGX       (TAGBASE_DEVELIN | 0x000f)
#define MUIV_FlushBlockCGX      (TAGBASE_DEVELIN | 0x0010)
#define MUIV_ScreenShoot        (TAGBASE_DEVELIN | 0x0011)
#define MUIV_FlushClearScreen   (TAGBASE_DEVELIN | 0x0012)
#define MUIV_FlushScreenOverlay (TAGBASE_DEVELIN | 0x0038)
#define MUIV_FlushPicasso       (TAGBASE_DEVELIN | 0x0039)

#define MUIA_Floppy_Hotkey      (TAGBASE_DEVELIN | 0x0013)

#define MUIV_HKTriggerFloppy0   0
#define MUIV_HKTriggerFloppy1   1
#define MUIV_HKTriggerFloppy2   2
#define MUIV_HKTriggerFloppy3   3
#define MUIV_HKTriggerEjectAll  4

#define MUIA_Reset_Type         (TAGBASE_DEVELIN | 0x0019)
#define MUIV_Reset_Soft         0
#define MUIV_Reset_Hard         1
#define MUIV_Reset_UserSelect   2
#define MUIV_Reset_Menu         3

/* The toolbar's renderer button: 0-2 = RENDER_MODE_*, or the menu. */
#define MUIA_Renderer_Type      (TAGBASE_DEVELIN | 0x0043)
#define MUIV_Renderer_Menu      3

#define MUIA_Display_Type       (TAGBASE_DEVELIN | 0x001e)
#define MUIV_Display_Window     0
#define MUIV_Display_Screen     1
#define MUIV_Display_Toggle     2

#define MUIA_Toolbar_Active     (TAGBASE_DEVELIN | 0x0022)
#define MUIV_Toolbar_Off        0
#define MUIV_Toolbar_On         1
#define MUIV_Toolbar_Toggle     2

#define MUIA_Control_UAE        (TAGBASE_DEVELIN | 0x0026)
#define MUIV_Control_UAE_Pause  0
#define MUIV_Control_UAE_Resume 1
#define MUIV_Control_UAE_Toggle 2

#define MUIA_Settings_Adjust    (TAGBASE_DEVELIN | 0x002a)
#define MUIV_Reset_All          0
#define MUIV_Reset_General      1
#define MUIV_Reset_OCS          2
#define MUIV_Reset_ECS          3
#define MUIV_Reset_AGA          4
#define MUIV_Reset_Custom       5
#define MUIV_Settings_Use       6
#define MUIV_Settings_SaveUse   7
#define MUIV_Settings_Save      8
#define MUIV_Settings_Cancel    9
#define MUIV_Settings_Window    10
#define MUIV_Settings_Hardfiles 11   /* update the Hardfiles page's disabled gadgets */

#define MUIA_Runtime_Port0     (TAGBASE_DEVELIN | 0x0035)
#define MUIA_Runtime_Port1     (TAGBASE_DEVELIN | 0x0036)

#ifdef USE_SAVESTATE
#define MUIA_Savestate         (TAGBASE_DEVELIN | 0x0037)
#define MUIV_Savestate_Menu    0
#define MUIV_Savestate_Load    1
#define MUIV_Savestate_Save    2
#endif

#define MUIA_IOPort0           (TAGBASE_DEVELIN | 0x0040)
#define MUIA_IOPort1           (TAGBASE_DEVELIN | 0x0041)
#define MUIV_IOPorts_Menu      0
#define MUIV_IOPorts_Mouse     1
#define MUIV_IOPorts_Joy0      2
#define MUIV_IOPorts_Joy1      3
#define MUIV_IOPorts_Key1      4
#define MUIV_IOPorts_Key2      5
#define MUIV_IOPorts_Key3      6
#define MUIV_IOPorts_CD32      7

#define ASL_LOAD_IMAGEFILE     0
#define ASL_SAVE_SAVESTATE     1


#define MUIM_Mouse_Trigger    (TAGBASE_DEVELIN | 0x0042)

#define ASL_LOAD_SAVESTATE     2
// Global variable...
static struct MUI_CustomClass *render_mcc = NULL; // Our Render MCC

BOOL check_asf_header(char *filename)
{
   FILE *fp;
   unsigned long fsize, identity;

   //Check if the file dropped to the window is a savestate file (.uss)
   if (fp = fopen(filename, "rb"))
   {
      fsize = fread(&identity, 4, 1, fp);
      fclose(fp);
      debug_print("%s (%d) ASF Header - %s (%x)\n", __func__, __LINE__, (identity == ASF_HEADER) ? "Found" : " NOT Found", identity);
      if (identity == ASF_HEADER)
         return TRUE;
   }
   return FALSE;
}


MUI_HOOK(AppMsg, APTR obj, struct AppMessage **x)
{
   struct WBArg *ap;
   struct AppMessage *amsg = *x;
   int i;
   static char buf[256];
   char *b=buf;


   for (ap=amsg->am_ArgList,i=0;i<amsg->am_NumArgs;i++,ap++)
   {
      NameFromLock(ap->wa_Lock,buf,sizeof(buf));
      set_floppy_dir((i < 4) ? i : 0, buf);
      AddPart(buf,ap->wa_Name,sizeof(buf));

      if (check_asf_header(b)) // Found a valid ASF Savestate file...
      {
         savestate_initsave(b, 1);
         savestate_state = STATE_DORESTORE;
         break;
      }

      set_last_adf((i < 4) ? i : 0, ap->wa_Name, TRUE);

      debug_print("%s (%d) - Attched file %s to DF%d\n", __func__, __LINE__, b, i);

      strcpy (changed_prefs.df[(i < 4) ? i : 0], b); // Attach image to DFx: as default...
      set_disk_state((i < 4) ? i : 0, TRUE);
      set_window_title();
   }

   return(0);
}

MUI_HOOK(StrObjFunc, Object *pop, Object *str)
{
   char *x,*s;
   int i;

   get(str, MUIA_String_Contents, &s);

   for (i=0;;i++)
   {
      DoMethod(pop, MUIM_List_GetEntry, i, &x);
      if (!x)
      {
         set(pop, MUIA_List_Active, MUIV_List_Active_Off);
      break;
      }
      else if (!stricmp(x,s))
      {
         set(pop, MUIA_List_Active, i);
         break;
      }
   }
   return(TRUE);
}

MUI_HOOK(ObjStrFunc, Object *pop, Object *str)
{
   char *x;
   DoMethod(pop, MUIM_List_GetEntry, MUIV_List_GetEntry_Active, &x);
   set(str, MUIA_String_Contents, x);
   return 0;
}

MUI_HOOK(WindowFunc, Object *pop, Object *win)
{
   set(win, MUIA_Window_DefaultObject, pop);
   set(win, MUIA_Window_ID, 27);
   return 0;
}


// Stores and recalls last used file path and ADF files used in the ASL requesters...
void free_floppy_dir(void)
{
   int dcntr;
   debug_print("%s (%d)\n", __func__, __LINE__);

   for(dcntr = 0; dcntr < 4; dcntr++)
   {
      if (floppy_dir[dcntr])
      {
         free(floppy_dir[dcntr]);
         floppy_dir[dcntr] = 0;
      }
   }
}

char *get_floppy_dir(int devnum)
{
   debug_print("%s (%d)\n", __func__, __LINE__);

   if (!floppy_dir[devnum])
   {
      static int done = 0;
      unsigned int len;

      if (!done)
      {
         done = 1;
         atexit(free_floppy_dir);
      }

      floppy_dir[devnum] = my_strdup ("PROGDIR:Floppies");
   }
   return floppy_dir[devnum];
}

void set_floppy_dir(int devnum, char *path)
{
   debug_print("%s (%d) PP = %s\n", __func__, __LINE__, path);

   if (floppy_dir[devnum])
   {
      free(floppy_dir[devnum]);
      floppy_dir[devnum] = 0;
   }

   if (path)
   {
      unsigned int len = strlen (path);
      if (len)
      {
         floppy_dir[devnum] = malloc (len + 1);
         if (floppy_dir[devnum])
            strcpy (floppy_dir[devnum], path);
      }
   }
}

void free_last_adf(void)
{
   int dcntr;
   debug_print("%s (%d)\n", __func__, __LINE__);

   for(dcntr = 0; dcntr < 4; dcntr++)
      if (strlen(last_adf[dcntr]))
         strcpy(last_adf[dcntr], "");
}

char *get_last_adf(int devnum)
{
   debug_print("%s (%d)\n", __func__, __LINE__);

   if (!strlen(last_adf[devnum]))
      strcpy(last_adf[devnum], "");

   return last_adf[devnum];
}

void set_last_adf(int devnum, char *adf, BOOL sethelp)
{
   debug_print("%s (%d) - DEVNum = %d ; SetHelp = %d, ADF-File = %s\n", __func__, __LINE__, devnum, sethelp, adf);

   if (strlen(adf))
   {
      strcpy(last_adf[devnum], adf);

      if (sethelp)
         SetAttrs(obj_LEDmcc[devnum], MUIA_ShortHelp, last_adf[devnum], TAG_DONE);
   }
}


void set_disk_state(int devnum, BOOL dstate)
{
   adfstate[(devnum < 4) ? devnum : 0] = dstate;
}

BOOL get_disk_state(int devnum)
{
   return adfstate[(devnum < 4) ? devnum : 0];
}

void clear_disk_state(void)
{
   for (int cptr = 0; cptr < 4; cptr++)
      adfstate[cptr] = FALSE;
}

void manage_disk_state(int devnum, char *imgstr)
{
   debug_print("%s (%d) - DEVNum = %d - FP = %s\n", __func__, __LINE__, devnum, imgstr);

   set_floppy_dir(devnum, "PROGDIR:Floppies/");
   set_last_adf(devnum, FilePart(imgstr), TRUE);
   set_disk_state(devnum, TRUE);
}

void fetch_current_settings(void)
{
   LONG ival = 0;
   STRPTR sval;
   unsigned int scntr = 0;
   unsigned int strcntr = 0;

   debug_print("%s (%d)\n", __func__, __LINE__);

   // General Tab
   get(but_gen_machine, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(chk_gen_bsdsocket, MUIA_Selected, &ival);
   set_ints[scntr++] = ival;
   get(chk_gen_nativecode, MUIA_Selected, &ival);
   set_ints[scntr++] = ival;

   // OCS Tab
   GetAttr(MUIA_String_Contents, ocs_kickstart_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, ocs_kickstartkey_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   get(but_ocs_chipmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_ocs_fastmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_ocs_speed, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;

   // ECS Tab
   GetAttr(MUIA_String_Contents, ecs_kickstart_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, ecs_kickstartkey_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   get(but_ecs_chipmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_ecs_fastmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_ecs_speed, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;

   // AGA Tab
   GetAttr(MUIA_String_Contents, aga_kickstart_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, aga_kickstartkey_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   get(but_aga_fastmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_aga_speed, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;

   // Custom Tab
   GetAttr(MUIA_String_Contents, cus_kickstart_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, cus_kickstartkey_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   get(but_cus_chipmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_cus_fastmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_cus_zorromem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_cus_rtgmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_cus_ppccard, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_cus_ppcmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_cus_cpu, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_cus_jit, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(but_cus_jitmem, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   get(chk_cus_jitfpu, MUIA_Selected, &ival);
   set_ints[scntr++] = ival;
   get(chk_harddisk1, MUIA_Selected, &ival);
   set_ints[scntr++] = ival;
   get(chk_harddisk2, MUIA_Selected, &ival);
   set_ints[scntr++] = ival;
   GetAttr(MUIA_String_Contents, cus_harddisk1_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, cus_devname1_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, cus_volname1_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, cus_harddisk2_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, cus_devname2_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);
   GetAttr(MUIA_String_Contents, cus_volname2_str, (ULONG *)&sval);
   strcpy (set_strs[strcntr++], sval);

   // Custom Tab, Hardfiles page
   get(but_cus_hdcontroller, MUIA_Cycle_Active, &ival);
   set_ints[scntr++] = ival;
   for (int h = 0; h < HDF_SLOTS; h++)
   {
      Object *strs[7] = { cus_hdf_str[h], cus_hdfdev_str[h], cus_hdfboot_str[h], cus_hdfsecs_str[h],
                          cus_hdfsurf_str[h], cus_hdfres_str[h], cus_hdfblk_str[h] };
      get(chk_cus_hdf[h], MUIA_Selected, &ival);
      set_ints[scntr++] = ival;
      get(chk_cus_hdfro[h], MUIA_Selected, &ival);
      set_ints[scntr++] = ival;
      for (int k = 0; k < 7; k++)
      {
         GetAttr(MUIA_String_Contents, strs[k], (ULONG *)&sval);
         strcpy (set_strs[strcntr++], sval);
      }
   }

}

BOOL compare_settings(void)
{
   LONG ival = 0;
   STRPTR sval;
   unsigned int scntr = 0;
   unsigned int strcntr = 0;

   debug_print("%s (%d)\n", __func__, __LINE__);

   // General Tab
   get(but_gen_machine, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(chk_gen_bsdsocket, MUIA_Selected, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(chk_gen_nativecode, MUIA_Selected, &ival);
   if (set_ints[scntr++] != ival) return TRUE;

   // OCS Tab
   GetAttr(MUIA_String_Contents, ocs_kickstart_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;

   GetAttr(MUIA_String_Contents, ocs_kickstartkey_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   get(but_ocs_chipmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_ocs_fastmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_ocs_speed, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;

   // ECS Tab
   GetAttr(MUIA_String_Contents, ecs_kickstart_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   GetAttr(MUIA_String_Contents, ecs_kickstartkey_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   get(but_ecs_chipmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_ecs_fastmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_ecs_speed, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;

   // AGA Tab
   GetAttr(MUIA_String_Contents, aga_kickstart_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   GetAttr(MUIA_String_Contents, aga_kickstartkey_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   get(but_aga_fastmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_aga_speed, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;

   // Custom Tab
   GetAttr(MUIA_String_Contents, cus_kickstart_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   GetAttr(MUIA_String_Contents, cus_kickstartkey_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   get(but_cus_chipmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_cus_fastmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_cus_zorromem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_cus_rtgmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_cus_ppccard, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_cus_ppcmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_cus_cpu, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_cus_jit, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(but_cus_jitmem, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(chk_cus_jitfpu, MUIA_Selected, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(chk_harddisk1, MUIA_Selected, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   get(chk_harddisk2, MUIA_Selected, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   GetAttr(MUIA_String_Contents, cus_harddisk1_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   GetAttr(MUIA_String_Contents, cus_devname1_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   GetAttr(MUIA_String_Contents, cus_volname1_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   GetAttr(MUIA_String_Contents, cus_harddisk2_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   GetAttr(MUIA_String_Contents, cus_devname2_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
   GetAttr(MUIA_String_Contents, cus_volname2_str, (ULONG *)&sval);
   if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;

   // Custom Tab, Hardfiles page
   get(but_cus_hdcontroller, MUIA_Cycle_Active, &ival);
   if (set_ints[scntr++] != ival) return TRUE;
   for (int h = 0; h < HDF_SLOTS; h++)
   {
      Object *strs[7] = { cus_hdf_str[h], cus_hdfdev_str[h], cus_hdfboot_str[h], cus_hdfsecs_str[h],
                          cus_hdfsurf_str[h], cus_hdfres_str[h], cus_hdfblk_str[h] };
      get(chk_cus_hdf[h], MUIA_Selected, &ival);
      if (set_ints[scntr++] != ival) return TRUE;
      get(chk_cus_hdfro[h], MUIA_Selected, &ival);
      if (set_ints[scntr++] != ival) return TRUE;
      for (int k = 0; k < 7; k++)
      {
         GetAttr(MUIA_String_Contents, strs[k], (ULONG *)&sval);
         if (strcmp(set_strs[strcntr++], sval) != 0) return TRUE;
      }
   }


   return FALSE;
}

/*=----------------------------- Locale_Open()--------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
BOOL Locale_Open( char *catname, ULONG version, ULONG revision)
{
   if ( (LocaleBase = (struct Library *)OpenLibrary("locale.library", 0)) )
   {
      if ( (MorphUAE_Locale = OpenLocale(NULL)) )
      {
         if ( (MorphUAE_Catalog = OpenCatalogA(MorphUAE_Locale, catname, TAG_DONE)) )
         {
            if (MorphUAE_Catalog->cat_Version == version && MorphUAE_Catalog->cat_Revision == revision)
            {
               return(TRUE);
            }

            CloseCatalog(MorphUAE_Catalog);
            MorphUAE_Catalog = NULL;
         }

         CloseLocale(MorphUAE_Locale);
         MorphUAE_Locale = NULL;
      }
      CloseLibrary(LocaleBase);
   }

   return(FALSE);
}
/*=*/

/*=----------------------------- Locale_Close()-------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
void Locale_Close(void)
{
   if (LocaleBase)
   {
      if (MorphUAE_Catalog)
      {
         CloseCatalog(MorphUAE_Catalog);
         MorphUAE_Catalog = NULL;
      }

      if (MorphUAE_Locale)
      {
         CloseLocale(MorphUAE_Locale);
         MorphUAE_Locale = NULL;
      }


      CloseLibrary(LocaleBase);
      LocaleBase = NULL;
   }
}
/*=*/

/*=----------------------------- Locale_GetString()---------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
STRPTR Locale_GetString( long id )
{
   STRPTR defstr;
   LONG strnum;

   strnum = CatCompArray[id].cca_ID;
   defstr = CatCompArray[id].cca_Str;

   if (MorphUAE_Catalog && LocaleBase)
      return GetCatalogStr(MorphUAE_Catalog, strnum, defstr);
   else
      return defstr;
}
/*=*/


void set_window_title(void)
{
   long mpos;

   NewRawDoFmt("MorphUAE [%s] %s%s", NULL, titlestr, (uae_get_cfgtype() == UAE_CFGTYPE_OCS ? "OCS" :
                                                      uae_get_cfgtype() == UAE_CFGTYPE_ECS ? "ECS" :
                                                      uae_get_cfgtype() == UAE_CFGTYPE_AGA ? "AGA" :
                                                      uae_get_cfgtype() == UAE_CFGTYPE_CUS ? "Custom" : ""),
                                                      get_disk_state(0) ? " - " : "",
                                                      get_disk_state(0) ? get_last_adf(0) : "");
   set(win_main, MUIA_Window_Title, titlestr);
}


/*=----------------------------- IOPort helpers ------------------------------*
 *                                                                            *
 * Port selection index, shared by the settings cycle gadget and the toolbar  *
 * popup menu (MUIA_Runtime_Port0/1):                                         *
 *   0 = Mouse, 1 = Joystick 0, 2 = Joystick 1,                               *
 *   3 = Keyboard 1, 4 = Keyboard 2, 5 = Keyboard 3,                          *
 *   6 = CD32 Joypad (host joystick 1 with CD32 pad emulation)                *
 *----------------------------------------------------------------------------*/
static const unsigned char *ioport_image(LONG sel)
{
   switch (sel)
   {
      case 0  : return gfx_mouse;
      case 1  : return gfx_joystick0;
      case 2  : return gfx_joystick1;
      case 3  : return gfx_keyboard1;
      case 4  : return gfx_keyboard2;
      case 5  : return gfx_keyboard3;
      case 6  : return gfx_joypad;
      default : return gfx_mouse;
   }
}

static int ioport_jsem(LONG sel)
{
   switch (sel)
   {
      case 0  : return JSEM_MICE;
      case 1  : return JSEM_JOYS;
      case 2  : return JSEM_JOYS+1;
      case 3  : return JSEM_KBDLAYOUT;
      case 4  : return JSEM_KBDLAYOUT+1;
      case 5  : return JSEM_KBDLAYOUT+2;
      case 6  : return JSEM_JOYS+1;
      default : return JSEM_NONE;
   }
}

static int ioport_is_cd32pad(LONG sel)
{
   return sel == 6;
}

/* The selection (0-6 as above) a port's settings stand for, -1 if none. */
static LONG ioport_selection(int jport, int cd32pad)
{
   LONG sel;

   if (cd32pad)
      return 6;
   for (sel = 0; sel <= 5; ++sel)
      if (ioport_jsem(sel) == jport)
         return sel;
   return -1;
}

/* The toolbar's port menu, the port's current choice ticked (item n is
 * selection n - 1). */
static Object *ioport_menu(LONG current)
{
   static const ULONG titles[7] = { MSG_CYC_JPORT_0, MSG_CYC_JPORT_1, MSG_CYC_JPORT_2,
                                    MSG_CYC_KEYB_1, MSG_CYC_KEYB_2, MSG_CYC_KEYB_3, MSG_CYC_CD32PAD };
   Object *item[7];
   LONG i;

   for (i = 0; i < 7; ++i)
      item[i] = MenuitemObject, MUIA_UserData, i + 1, MUIA_Menuitem_Title, Locale_GetString(titles[i]),
                   MUIA_Menuitem_Checkit, TRUE, MUIA_Menuitem_Checked, current == i,
                   MUIA_Menuitem_Exclude, 0x7F & ~(1 << i), End;
   return MenustripObject,
      Child, MenuObject,
         Child, item[0], Child, item[1], Child, item[2], Child, item[3],
         Child, item[4], Child, item[5], Child, item[6],
      End,
   End;
}


/*=----------------------------- Populate_Strings() --------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
void Populate_Strings(void)
{
      cyc_list_jport[0] = Locale_GetString(MSG_CYC_JPORT_0);
      cyc_list_jport[1] = Locale_GetString(MSG_CYC_JPORT_1);
      cyc_list_jport[2] = Locale_GetString(MSG_CYC_JPORT_2);
      cyc_list_jport[3] = Locale_GetString(MSG_CYC_KEYB_1);
      cyc_list_jport[4] = Locale_GetString(MSG_CYC_KEYB_2);
      cyc_list_jport[5] = Locale_GetString(MSG_CYC_KEYB_3);
      cyc_list_jport[6] = Locale_GetString(MSG_CYC_CD32PAD);

      cyc_list_sndout[0] = Locale_GetString(MSG_CYC_SOUNDOUT_0);
      cyc_list_sndout[1] = Locale_GetString(MSG_CYC_SOUNDOUT_1);
      cyc_list_sndout[2] = Locale_GetString(MSG_CYC_SOUNDOUT_2);
      cyc_list_sndout[3] = Locale_GetString(MSG_CYC_SOUNDOUT_3);

      cyc_list_sndchan[0] = Locale_GetString(MSG_CYC_SOUNDCHAN_0);
      cyc_list_sndchan[1] = Locale_GetString(MSG_CYC_SOUNDCHAN_1);
      cyc_list_sndchan[2] = Locale_GetString(MSG_CYC_SOUNDCHAN_2);

      cyc_list_floppy[0] = Locale_GetString(MSG_CYC_FLOPPY_0);
      cyc_list_floppy[1] = Locale_GetString(MSG_CYC_FLOPPY_1);
      cyc_list_floppy[2] = Locale_GetString(MSG_CYC_FLOPPY_2);

      cyc_list_resolution[0] = Locale_GetString(MSG_CYC_RESOLUTION_0);
      cyc_list_resolution[1] = Locale_GetString(MSG_CYC_RESOLUTION_1);

      cyc_list_blits[0] = Locale_GetString(MSG_CYC_BLITS_0);
      cyc_list_blits[1] = Locale_GetString(MSG_CYC_BLITS_1);

      cyc_list_sprites[0] = Locale_GetString(MSG_CYC_SPRITES_0);
      cyc_list_sprites[1] = Locale_GetString(MSG_CYC_SPRITES_1);
      cyc_list_sprites[2] = Locale_GetString(MSG_CYC_SPRITES_2);
      cyc_list_sprites[3] = Locale_GetString(MSG_CYC_SPRITES_3);

      cyc_list_frames[0] = Locale_GetString(MSG_CYC_FRAMER_0);
      cyc_list_frames[1] = Locale_GetString(MSG_CYC_FRAMER_1);
      cyc_list_frames[2] = Locale_GetString(MSG_CYC_FRAMER_2);

      cyc_list_reset[0] = Locale_GetString(MSG_CYC_RESET_0);
      cyc_list_reset[1] = Locale_GetString(MSG_CYC_RESET_1);

      cyc_list_jit[0] = Locale_GetString(MSG_CYC_JIT_0);
      cyc_list_jit[1] = Locale_GetString(MSG_CYC_JIT_1);
      cyc_list_jit[2] = Locale_GetString(MSG_CYC_JIT_2);
      cyc_list_jit[3] = Locale_GetString(MSG_CYC_JIT_3);

      cyc_list_jitmem[0] = Locale_GetString(MSG_CYC_JITMEM_0);
      cyc_list_jitmem[1] = Locale_GetString(MSG_CYC_JITMEM_1);
      cyc_list_jitmem[2] = Locale_GetString(MSG_CYC_JITMEM_2);

      cyc_list_speed[0] = Locale_GetString(MSG_CYC_SPEED_0);   // Real
      cyc_list_speed[1] = Locale_GetString(MSG_CYC_SPEED_1);   // Max

      cyc_list_keys[0] = Locale_GetString(MSG_CYC_KEYS_0);
      cyc_list_keys[1] = Locale_GetString(MSG_CYC_KEYS_1);
      cyc_list_keys[2] = Locale_GetString(MSG_CYC_KEYS_2);
      cyc_list_keys[3] = Locale_GetString(MSG_CYC_KEYS_3);
      cyc_list_keys[4] = Locale_GetString(MSG_CYC_KEYS_4);
      cyc_list_keys[5] = Locale_GetString(MSG_CYC_KEYS_5);
      cyc_list_keys[6] = Locale_GetString(MSG_CYC_KEYS_6);

      cyc_cus_ppccard[0] = Locale_GetString(MSG_CYC_SOUNDOUT_0); // "None"

      //cyc_list_magicmouse[0] = Locale_GetString(MSG_CYC_MAGICMOUSE_0);
      //cyc_list_magicmouse[1] = Locale_GetString(MSG_CYC_MAGICMOUSE_1);

      cyc_list_magiccursor[0] = Locale_GetString(MSG_CYC_MAGICCURSOR_0);
      cyc_list_magiccursor[1] = Locale_GetString(MSG_CYC_MAGICCURSOR_1);
      cyc_list_magiccursor[2] = Locale_GetString(MSG_CYC_MAGICCURSOR_2);

      SubPagesGen[0] = Locale_GetString(MSG_SETTINGS_SOUNDTITLE);
      SubPagesGen[1] = Locale_GetString(MSG_SETTINGS_IOTITLE);
      SubPagesGen[2] = Locale_GetString(MSG_SETTINGS_GFXTITLE);
      SubPagesGen[3] = Locale_GetString(MSG_SETTINGS_MISC);

      SubPagesOCS[0] = Locale_GetString(MSG_SETTINGS_KICKSTART_TITLE);
      SubPagesOCS[1] = Locale_GetString(MSG_SETTINGS_MEMTITLE);
      SubPagesOCS[2] = Locale_GetString(MSG_SETTINGS_CPU_TITLE);

      SubPagesECS[0] = Locale_GetString(MSG_SETTINGS_KICKSTART_TITLE);
      SubPagesECS[1] = Locale_GetString(MSG_SETTINGS_MEMTITLE);
      SubPagesECS[2] = Locale_GetString(MSG_SETTINGS_CHIPSET_TITLE);
      SubPagesECS[3] = Locale_GetString(MSG_SETTINGS_CPU_TITLE);

      SubPagesAGA[0] = Locale_GetString(MSG_SETTINGS_KICKSTART_TITLE);
      SubPagesAGA[1] = Locale_GetString(MSG_SETTINGS_MEMTITLE);
      SubPagesAGA[2] = Locale_GetString(MSG_SETTINGS_CPU_TITLE);

      SubPagesCUS[0] = Locale_GetString(MSG_SETTINGS_KICKSTART_TITLE);
      SubPagesCUS[1] = Locale_GetString(MSG_SETTINGS_MEMTITLE);
      SubPagesCUS[2] = Locale_GetString(MSG_SETTINGS_CHIPSET_TITLE);
      SubPagesCUS[3] = Locale_GetString(MSG_SETTINGS_CPU_TITLE);
      SubPagesCUS[4] = Locale_GetString(MSG_SETTINGS_HARDDISK_TITLE);
      SubPagesCUS[5] = Locale_GetString(MSG_SETTINGS_HARDFILE_TITLE);
      SubPagesCUS[6] = Locale_GetString(MSG_SETTINGS_MISC);
}
/*=*/

/*=------------------------- update_hardfile_gadgets() ------------------------*
 * The Hardfiles page: a slot's gadgets follow its checkbox; the device name  *
 * is only used with uaehf.device (an IDE drive is Kickstart's scsi.device).   *
 * Set in this order: a group's MUIA_Disabled also sets its children's.       *
 *----------------------------------------------------------------------------*/
void update_hardfile_gadgets(void)
{
   LONG ctrl = HDCTRL_UAEHF, on = 0;

   if (!but_cus_hdcontroller)
      return;
   get(but_cus_hdcontroller, MUIA_Cycle_Active, &ctrl);
   for (int h = 0; h < HDF_SLOTS; h++)
   {
      get(chk_cus_hdf[h], MUIA_Selected, &on);
      set(pop_cus_hdf[h], MUIA_Disabled, !on);
      set(grp_cus_hdf[h], MUIA_Disabled, !on);
      set(grp_cus_hdfgeo[h], MUIA_Disabled, !on || ctrl != HDCTRL_UAEHF);
      set(cus_hdfdev_str[h], MUIA_Disabled, !on || ctrl != HDCTRL_UAEHF);
      set(cus_hdfboot_str[h], MUIA_Disabled, !on || ctrl != HDCTRL_UAEHF);
   }
}
/*=*/

/*=----------------------------- reset_tab() ---------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
void reset_tab(unsigned int tab)
{
   debug_print("%s (%d)\n", __func__, __LINE__);

   switch (tab)
   {
      case ID_BUT_GEN_RESET :
      {
         set(but_gen_machine, MUIA_Cycle_Active, 2);          // AGA
         set(but_gen_sound, MUIA_Cycle_Active, 2);            // Normal
         set(but_gen_channels, MUIA_Cycle_Active, 1);         // Stereo
         set(but_gen_frequency, MUIA_Cycle_Active, 3);        // 3 = 48000Hz 4 = System Default
         set(but_gen_latency, MUIA_Cycle_Active, 5);          // 100ms
         set(but_gen_joy0, MUIA_Cycle_Active, 0);             // Mouse
         set(but_gen_joy1, MUIA_Cycle_Active, 2);             // Joy1
         set(but_gen_floppynum, MUIA_Cycle_Active, 3);        // 4 Floppys
         set(but_gen_floppyspd, MUIA_Cycle_Active, 0);        // Normal
         set(but_gen_language, MUIA_Cycle_Active, 0);         // US / UK (Default)
         //set(but_gen_mousedrv, MUIA_Cycle_Active, 0);         // Virtual mouse driver off
         set(but_gen_magicmouse, MUIA_Cycle_Active, 1);       // Magic mouse on
         set(but_gen_magiccursor, MUIA_Cycle_Active, 1);      // Amiga pointer
         set(but_gen_resolution, MUIA_Cycle_Active, 0);       // Standard
         set(but_gen_blitter, MUIA_Cycle_Active, 0);          // Off - Check this!
         set(but_gen_sprite, MUIA_Cycle_Active, 3);           // Full - Check this!
         set(but_gen_framerate, MUIA_Cycle_Active, 0);        // Every one
         set(but_gen_renderer, MUIA_Cycle_Active, 0);         // 0 = WPA, 1 = Overlay, 2 = TinyGL
         set(but_gen_resetmode, MUIA_Cycle_Active, 0);        // Soft!
         set(chk_gen_magicmouse, MUIA_Selected, TRUE);        // Magic Mouse enabled
         set(gen_sshotdir_str, MUIA_String_Contents, "Ram:"); // Default Screenshot folder - Ram:
      }  break;

      case ID_BUT_OCS_RESET :
      {
         set(ocs_kickstart_str, MUIA_String_Contents, "PROGDIR:Kickstarts/Kick1.rom");
         set(ocs_kickstartkey_str, MUIA_String_Contents, "PROGDIR:Kickstarts/rom.key");
         set(but_ocs_chipmem, MUIA_Cycle_Active, 0);   // 0,5Mb
         set(but_ocs_fastmem, MUIA_Cycle_Active, 0);   // 0 Mb
         set(but_ocs_speed, MUIA_Cycle_Active, 0);     // Real
      }  break;

      case ID_BUT_ECS_RESET :
      {
         set(ecs_kickstart_str, MUIA_String_Contents, "PROGDIR:Kickstarts/Kick2.rom");
         set(ecs_kickstartkey_str, MUIA_String_Contents, "PROGDIR:Kickstarts/rom.key");
         set(but_ecs_mode, MUIA_Cycle_Active, 0);      // ECS Agnus
         set(but_ecs_chipmem, MUIA_Cycle_Active, 1);   // 2 Mb
         set(but_ecs_fastmem, MUIA_Cycle_Active, 0);   // 0 Mb
         set(but_ecs_speed, MUIA_Cycle_Active, 0);     // Real
      }  break;

      case ID_BUT_AGA_RESET :
      {
         set(aga_kickstart_str, MUIA_String_Contents, "PROGDIR:Kickstarts/Kick3.rom");
         set(aga_kickstartkey_str, MUIA_String_Contents, "PROGDIR:Kickstarts/rom.key");
         set(but_aga_fastmem, MUIA_Cycle_Active, 4);   // 8 Mb
         set(but_aga_speed, MUIA_Cycle_Active, 0);     // Real
      }  break;

      case ID_BUT_CUS_RESET :
      {
         set(cus_kickstart_str, MUIA_String_Contents, "PROGDIR:Kickstarts/Kick3.rom");
         set(cus_kickstartkey_str, MUIA_String_Contents, "PROGDIR:Kickstarts/rom.key");
         set(chk_harddisk1, MUIA_Selected, FALSE);
         set(cus_harddisk1_str, MUIA_String_Contents, "PROGDIR:Harddisks/");
         set(cus_devname1_str, MUIA_String_Contents, "DH0");
         set(cus_volname1_str, MUIA_String_Contents, "System");
         set(chk_harddisk2, MUIA_Selected, FALSE);
         set(cus_harddisk2_str, MUIA_String_Contents, "PROGDIR:Harddisks/");
         set(cus_devname2_str, MUIA_String_Contents, "DH1");
         set(cus_volname2_str, MUIA_String_Contents, "Work");
         // Hardfiles page: off, uaehf.device, RDB geometry (0/0/0/512)
         set(but_cus_hdcontroller, MUIA_Cycle_Active, HDCTRL_UAEHF);
         for (int h = 0; h < HDF_SLOTS; h++)
         {
            set(chk_cus_hdf[h], MUIA_Selected, FALSE);
            set(cus_hdf_str[h], MUIA_String_Contents, "PROGDIR:Hardfiles/");
            set(cus_hdfdev_str[h], MUIA_String_Contents, h == 0 ? "DH2" : "DH3");
            set(chk_cus_hdfro[h], MUIA_Selected, FALSE);
            set(cus_hdfboot_str[h], MUIA_String_Contents, h == 0 ? "0" : "-1");
            set(cus_hdfsecs_str[h], MUIA_String_Contents, "0");
            set(cus_hdfsurf_str[h], MUIA_String_Contents, "0");
            set(cus_hdfres_str[h], MUIA_String_Contents, "0");
            set(cus_hdfblk_str[h], MUIA_String_Contents, "512");
         }
         update_hardfile_gadgets();
         set(but_cus_cpu, MUIA_Cycle_Active, 1);      // 68020+FPU
         set(but_cus_jit, MUIA_Cycle_Active, 0);      // Off
         set(but_cus_jitmem, MUIA_Cycle_Active, 0);   // Safe
         set(chk_cus_jitfpu, MUIA_Selected, TRUE);    // FPU instructions compiled
         set(but_cus_chipset, MUIA_Cycle_Active, 2);  // AGA
         set(but_cus_chipmem, MUIA_Cycle_Active, 2);  // 2 Mb
         set(but_cus_fastmem, MUIA_Cycle_Active, 4);  // 8 Mb
         set(but_cus_zorromem, MUIA_Cycle_Active, 5); // 16 Mb
         set(but_cus_rtgmem, MUIA_Cycle_Active, 0);   // No RTG board
         set(but_cus_ppccard, MUIA_Cycle_Active, 0);  // No PPC card
         set(but_cus_ppcmem, MUIA_Cycle_Active, 1);   // 64 Mb
         set(chk_gen_bsdsocket, MUIA_Selected, FALSE);  // No bsdsocket.library emulation (Misc page)
         set(chk_gen_nativecode, MUIA_Selected, FALSE); // No uaenative.library (Misc page)
      }  break;
   } 
}
/*=*/

/*=----------------------------- reset_all() ---------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
void reset_all(void)
{
   debug_print("%s (%d)\n", __func__, __LINE__);

   reset_tab(ID_BUT_GEN_RESET);
   reset_tab(ID_BUT_OCS_RESET);
   reset_tab(ID_BUT_ECS_RESET);
   reset_tab(ID_BUT_AGA_RESET);
   reset_tab(ID_BUT_CUS_RESET);
}
/*=*/

/*=----------------------------- setup_specific() ----------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
void setup_specific(int conf)
{
   STRPTR ks, ksk, vhd, devn, voln;
   LONG val;
   BPTR fh = 0;

   debug_print("%s (%d) - Setup_specific - Value = %d\n", __func__, __LINE__, conf);

   // Only the Custom configuration has a Picasso96 board and a PPC card.
   changed_prefs.gfxmem_size = 0;
   changed_prefs.ppc_card = PPC_CARD_NONE;
   // ...and IDE drives (the Hardfiles page).
   changed_prefs.cs_ide = IDE_NONE;
   changed_prefs.ide_path[0][0] = changed_prefs.ide_path[1][0] = 0;
   changed_prefs.ide_readonly[0] = changed_prefs.ide_readonly[1] = 0;

   // Only the Custom configuration with JIT enabled uses the JIT. A restart
   // via "Use" keeps the previous prefs, so clear what the JIT setup below
   // changes, or it would carry over to OCS/ECS/AGA (or Custom with JIT off).
   // Values match default_prefs() in cfgfile.c.
   changed_prefs.cachesize = 0;           // JIT off
   changed_prefs.cpu_compatible = 1;      // Default; the JIT setup sets it to 0

   free_mountinfo(currprefs.mountinfo);

   if (conf == UAE_CFGTYPE_OCS) // OCS
   {
      GetAttr(MUIA_String_Contents, ocs_kickstart_str, (ULONG *)&ks);
      GetAttr(MUIA_String_Contents, ocs_kickstartkey_str, (ULONG *)&ksk);
      changed_prefs.chipset_mask = 0;

      get(but_ocs_chipmem, MUIA_Cycle_Active, &val);
      changed_prefs.chipmem_size = (val == 0 ? 0x80000 : 0x100000);

      get(but_ocs_fastmem, MUIA_Cycle_Active, &val);
      changed_prefs.fastmem_size = (val == 0 ? 0 :
                                    val == 1 ? 0x100000 :
                                    val == 2 ? 0x200000 :
                                    val == 3 ? 0x400000 : 0x800000);

      changed_prefs.cpu_level = 0;   // 68000
      changed_prefs.address_space_24 = 1;
      get(but_ocs_speed, MUIA_Cycle_Active, &val);
      changed_prefs.m68k_speed = (val == 0 ? 0 : -1);  // 0 = Real, -1 = Max
   }
   else if (conf == UAE_CFGTYPE_ECS) // ECS
   {
      GetAttr(MUIA_String_Contents, ecs_kickstart_str, (ULONG *)&ks);
      GetAttr(MUIA_String_Contents, ecs_kickstartkey_str, (ULONG *)&ksk);
      get(but_ecs_mode, MUIA_Cycle_Active, &val);
      changed_prefs.chipset_mask = (val == 0 ? 1 : val == 1 ? 2 : 3);

      get(but_ecs_chipmem, MUIA_Cycle_Active, &val);
      changed_prefs.chipmem_size = (val == 0 ? 0x100000 : 0x200000);

      get(but_ecs_fastmem, MUIA_Cycle_Active, &val);
      changed_prefs.fastmem_size = (val == 0 ? 0 :
                                    val == 1 ? 0x100000 :
                                    val == 2 ? 0x200000 :
                                    val == 3 ? 0x400000 : 0x800000);

      changed_prefs.cpu_level = 0;   // 68000
      changed_prefs.address_space_24 = 1;
      get(but_ecs_speed, MUIA_Cycle_Active, &val);
      changed_prefs.m68k_speed = (val == 0 ? 0 : -1);  // 0 = Real, -1 = Max
   }
   else if (conf == UAE_CFGTYPE_AGA) // AGA
   {
      GetAttr(MUIA_String_Contents, aga_kickstart_str, (ULONG *)&ks);
      GetAttr(MUIA_String_Contents, aga_kickstartkey_str, (ULONG *)&ksk);
      changed_prefs.chipset_mask = 7;

      changed_prefs.chipmem_size = 0x200000;

      get(but_aga_fastmem, MUIA_Cycle_Active, &val);
      changed_prefs.fastmem_size = (val == 0 ? 0 :
                                    val == 1 ? 0x100000 :
                                    val == 2 ? 0x200000 :
                                    val == 3 ? 0x400000 : 0x800000);

      changed_prefs.cpu_level = 2;  // 68EC020 without FPU, like an A1200
      changed_prefs.address_space_24 = 1;
      get(but_aga_speed, MUIA_Cycle_Active, &val);
      changed_prefs.m68k_speed = (val == 0 ? 0 : -1);  // 0 = Real, -1 = Max
   }
   else // Custom
   {
      GetAttr(MUIA_String_Contents, cus_kickstart_str, (ULONG *)&ks);
      GetAttr(MUIA_String_Contents, cus_kickstartkey_str, (ULONG *)&ksk);

      get(chk_harddisk1, MUIA_Selected, &val);
      if (val)
      {
         debug_print("%s (%d) - CHK-Harddisk 1 - ACTIVE\n", __func__, __LINE__);
         GetAttr(MUIA_String_Contents, cus_harddisk1_str, (ULONG *)&vhd);
         GetAttr(MUIA_String_Contents, cus_devname1_str, (ULONG *)&devn);
         GetAttr(MUIA_String_Contents, cus_volname1_str, (ULONG *)&voln);
         add_filesys_unit(currprefs.mountinfo, devn, voln, vhd, 0, 0, 0, 0, 0, 0, 0, 0);
      }
      else
         debug_print("%s (%d) - CHK-Harddisk 1 - INACTIVE\n", __func__, __LINE__);

      get(chk_harddisk2, MUIA_Selected, &val);
      if (val)
      {
            debug_print("%s (%d) - CHK-Harddisk 2 - ACTIVE\n", __func__, __LINE__);
            GetAttr(MUIA_String_Contents, cus_harddisk2_str, (ULONG *)&vhd);
            GetAttr(MUIA_String_Contents, cus_devname2_str, (ULONG *)&devn);
            GetAttr(MUIA_String_Contents, cus_volname2_str, (ULONG *)&voln);
            add_filesys_unit(currprefs.mountinfo, devn, voln, vhd, 0, 0, 0, 0, 0, 0, 0, 0);
      }
      else
            debug_print("%s (%d) - CHK-Harddisk 2 - INACTIVE\n", __func__, __LINE__);

      // Hardfiles page: .hdf files through uaehf.device (geometry 0/0/0 means
      // the hardfile has its own partition table, an RDB), or as the master
      // and slave drive of the A600/A1200 or A4000 IDE (gayle.c), which
      // Kickstart's scsi.device drives: those need an RDB.
      get(but_cus_hdcontroller, MUIA_Cycle_Active, &val);
      changed_prefs.cs_ide = (val == HDCTRL_A1200 ? IDE_A600A1200 : val == HDCTRL_A4000 ? IDE_A4000 : IDE_NONE);
      for (int h = 0; h < HDF_SLOTS; h++)
      {
         STRPTR path, dev, tmps;
         LONG ro, boot, secs, surf, res, blk;
         const char *err;

         get(chk_cus_hdf[h], MUIA_Selected, &val);
         if (!val)
            continue;
         GetAttr(MUIA_String_Contents, cus_hdf_str[h], (ULONG *)&path);
         if (changed_prefs.cs_ide != IDE_NONE)
         {
            get(chk_cus_hdfro[h], MUIA_Selected, &ro);
            strncpy(changed_prefs.ide_path[h], path ? (char *)path : "", sizeof changed_prefs.ide_path[h] - 1);
            changed_prefs.ide_path[h][sizeof changed_prefs.ide_path[h] - 1] = 0;
            changed_prefs.ide_readonly[h] = ro ? 1 : 0;
            write_log("Hardfile %d '%s' (IDE %s%s)\n", h + 1, changed_prefs.ide_path[h],
                      h ? "slave" : "master", ro ? ", read-only" : "");
            continue;
         }
         GetAttr(MUIA_String_Contents, cus_hdfdev_str[h], (ULONG *)&dev);
         get(chk_cus_hdfro[h], MUIA_Selected, &ro);
         GetAttr(MUIA_String_Contents, cus_hdfboot_str[h], (ULONG *)&tmps); boot = atoi(tmps);
         GetAttr(MUIA_String_Contents, cus_hdfsecs_str[h], (ULONG *)&tmps); secs = atoi(tmps);
         GetAttr(MUIA_String_Contents, cus_hdfsurf_str[h], (ULONG *)&tmps); surf = atoi(tmps);
         GetAttr(MUIA_String_Contents, cus_hdfres_str[h], (ULONG *)&tmps); res = atoi(tmps);
         GetAttr(MUIA_String_Contents, cus_hdfblk_str[h], (ULONG *)&tmps); blk = atoi(tmps);
         if (blk <= 0)
            blk = 512;
         if (boot < -128) boot = -128;
         if (boot > 127) boot = 127;
         /* volname NULL = a hardfile, not a drawer */
         err = add_filesys_unit(currprefs.mountinfo, (dev && *dev) ? (char *)dev : NULL, NULL, path,
                                ro ? 1 : 0, secs, surf, res, blk, boot, NULL, 0);
         if (err)
            write_log("Hardfile %d '%s': %s\n", h + 1, path, err);
         else
            write_log("Hardfile %d '%s' (%s, %d/%d/%d/%d, boot priority %d%s)\n", h + 1, path,
                      (secs || surf || res) ? "geometry" : "RDB", (int)secs, (int)surf, (int)res, (int)blk,
                      (int)boot, ro ? ", read-only" : "");
      }

      get(but_cus_chipset, MUIA_Cycle_Active, &val);
      changed_prefs.chipset_mask = (val == 0 ? 0 : val == 1 ? 3 : 7);

      // cpu_level 2 = 68020 without FPU, 3 = 68020 + 68881/68882 FPU,
      // 4 = 68040, 6 = 68060 (the 68040/060 FPU is built in).
      // All use 32-bit addresses.
      get(but_cus_cpu, MUIA_Cycle_Active, &val);
      changed_prefs.cpu_level = (val == 0 ? 2 :
                                 val == 1 ? 3 :
                                 val == 2 ? 4 : 6);
      changed_prefs.address_space_24 = 0;

      changed_prefs.m68k_speed = -1;

      get(but_cus_jit, MUIA_Cycle_Active, &val);
      if (val > 0)
      {
         changed_prefs.m68k_speed = -1;        // Set the speed to Max, overrides the other settings...
         changed_prefs.cpu_compatible = 0;
         changed_prefs.cpu_cycle_exact = 0;
         changed_prefs.blitter_cycle_exact = 0;
         // Cycle entries: 1 = 4 Mb, 2 = 8 Mb, 3 = 16 Mb (value is in KB)
         changed_prefs.cachesize = (val == 1 ? 4096 :
                                    val == 2 ? 8192 : 16384);
         changed_prefs.comp_hardflush = 0;        // Soft flush: keep translated blocks that did not change on a 68k cache clear
         changed_prefs.comp_constjump = 1;
         // JIT memory access: 0 = Safe (indirect: every access through the memory bank handlers),
         // 1 = Fast (indirectKS: direct RAM access, Kickstart ROM code stays indirect),
         // 2 = Fastest (direct: all code accesses RAM directly).
         // Direct access is only compiled for instructions that touched plain RAM while the
         // block was recorded; a wrong guess lands in a scratch buffer (see memory.c).
         get(but_cus_jitmem, MUIA_Cycle_Active, &val);
         {
            int trust = (val == 2 ? 0 : val == 1 ? 2 : 1);
            changed_prefs.comptrustbyte = trust;
            changed_prefs.comptrustword = trust;
            changed_prefs.comptrustlong = trust;
         }
         changed_prefs.compoptim = 1;
      }
      // JIT FPU: compile FPU instructions (only used with the JIT and a 68020+FPU/68040 CPU)
      get(chk_cus_jitfpu, MUIA_Selected, &val);
      changed_prefs.comp_fpu = val ? 1 : 0;

      get(but_cus_chipmem, MUIA_Cycle_Active, &val);
      changed_prefs.chipmem_size = (val == 0 ? 0x80000 :
                                 val == 1 ? 0x100000 : 0x200000);

      get(but_cus_fastmem, MUIA_Cycle_Active, &val);
      changed_prefs.fastmem_size = (val == 0 ? 0 :
                                    val == 1 ? 0x100000 :
                                    val == 2 ? 0x200000 :
                                    val == 3 ? 0x400000 : 0x800000);

      get(but_cus_zorromem, MUIA_Cycle_Active, &val);
      changed_prefs.z3fastmem_size = (val == 0 ? 0 :
                                      val == 1 ? 0x100000 :
                                      val == 2 ? 0x200000 :
                                      val == 3 ? 0x400000 :
                                      val == 4 ? 0x800000 :
                                      val == 5 ? 0x1000000 :
                                      val == 6 ? 0x2000000 :
                                      val == 7 ? 0x4000000 :
                                      val == 8 ? 0x8000000 : 0x10000000);

      get(but_cus_rtgmem, MUIA_Cycle_Active, &val);
      changed_prefs.gfxmem_size = (val == 0 ? 0 : (0x100000 << (val - 1)));  // 1-32 Mb

      // PPC card: the cycle is in PPC_CARD_* order; 32-256 Mb of memory.
      get(but_cus_ppccard, MUIA_Cycle_Active, &val);
      changed_prefs.ppc_card = (int)val;
      get(but_cus_ppcmem, MUIA_Cycle_Active, &val);
      changed_prefs.ppc_mem_size = 0x2000000 << val;

      // Zorro III RAM and the Picasso96 (uaegfx) board live above 16 Mb, so
      // they need a full 32-bit 68020+ address space.
      if (changed_prefs.z3fastmem_size || changed_prefs.gfxmem_size)
         changed_prefs.address_space_24 = 0;
   }

   // Check if the selected Kickstart is really present, otherwise use AROS ROM replacement...
   if( fh = Open(ks, MODE_OLDFILE) )
   {
      strcpy(changed_prefs.romfile, ks);
      strcpy(changed_prefs.keyfile, ksk);
      uae_set_usearosrom(UAE_AROSROM_NO);
      Close(fh);
   }
   else
   {
      uae_set_usearosrom(UAE_AROSROM_YES);
      strcpy(changed_prefs.romfile,"PROGDIR:Kickstarts/aros/aros-rom.bin");
      strcpy(changed_prefs.romextfile,"PROGDIR:Kickstarts/aros/aros-ext.bin");
   }

   uae_set_cfgtype(conf);
}
/*=*/

/*=----------------------------- setup_generic() -----------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/

void setup_generic(void)
{
   LONG mpos, spos, jpos, val;
   int fcnt;
   int clicfg = UAE_CFGTYPE_DEFAULT;

   debug_print("%s (%d)\n", __func__, __LINE__);

   if (!uae_get_oldconfig())
   {
      get(but_gen_machine, MUIA_Cycle_Active, &mpos);

      if (FirstConfig)
      {
         clicfg = uae_get_cfgtype();    // Incase we have got a cfg parameter from commandline, we should override the GUI-settings with it...

         if (clicfg == UAE_CFGTYPE_DEFAULT)
         {
            setup_specific(mpos);
         }
         else
         {
            /* -ocs/-ecs/-aga/-custom (or the OCS/ECS/AGA/CUSTOM tooltypes):
             * show it in the machine gadget too, because every later
             * setup_generic() (graphics_init() right after this, each
             * restart, Use) takes the machine from that gadget. Without
             * this the command line choice was replaced at once. The
             * cycle entries are in UAE_CFGTYPE_* order. */
            nnset(but_gen_machine, MUIA_Cycle_Active, clicfg);
            setup_specific(clicfg);
         }

         FirstConfig = FALSE;
      }
      else
         setup_specific(mpos);

      // Sound
      get(but_gen_sound, MUIA_Cycle_Active, &spos);
      changed_prefs.produce_sound = spos;
      get(but_gen_channels, MUIA_Cycle_Active, &spos);
      changed_prefs.sound_stereo = spos;
      get(but_gen_frequency, MUIA_Cycle_Active, &spos);
      changed_prefs.sound_freq = (spos == 0 ? 11025 : spos == 1 ? 22055 : spos == 2 ? 44100 : spos == 3 ? 48000 : get_soundfreq());

      get(but_gen_latency, MUIA_Cycle_Active, &spos);
      changed_prefs.sound_latency = (spos == 0 ? 50 :
                                     spos == 1 ? 60 :
                                     spos == 2 ? 70 :
                                     spos == 3 ? 80 :
                                     spos == 4 ? 90 :
                                     spos == 5 ? 100 :
                                     spos == 6 ? 110 :
                                     spos == 7 ? 120 :
                                     spos == 8 ? 130 :
                                     spos == 9 ? 140 : 150);
      // IO Devices...
      get(but_gen_joy0, MUIA_Cycle_Active, &jpos);
      set(btn_ioport0, MUIA_Rawimage_Data, ioport_image(jpos));
      changed_prefs.jport0 = ioport_jsem(jpos);
      changed_prefs.jport0_cd32pad = ioport_is_cd32pad(jpos);

      get(but_gen_joy1, MUIA_Cycle_Active, &jpos);
      set(btn_ioport1, MUIA_Rawimage_Data, ioport_image(jpos));
      changed_prefs.jport1 = ioport_jsem(jpos);
      changed_prefs.jport1_cd32pad = ioport_is_cd32pad(jpos);
      get(but_gen_floppynum, MUIA_Cycle_Active, &jpos);
      changed_prefs.nr_floppies = jpos+1;

      for (fcnt = 0; fcnt < 4; fcnt++)
      {
         changed_prefs.dfxtype[fcnt] = (fcnt <= jpos) ? 0 : -1;
         set(obj_LEDmcc[fcnt], MUIA_ShowMe, (fcnt <= jpos) ? TRUE : FALSE);
      }

      get(but_gen_floppyspd, MUIA_Cycle_Active, &jpos);
      changed_prefs.floppy_speed = (jpos == 0 ? 100 : jpos == 1 ? 500 : 1000);
      get(but_gen_language, MUIA_Cycle_Active, &jpos);
      changed_prefs.keyboard_lang = jpos;

      // Graphics...
      get(but_gen_blitter, MUIA_Cycle_Active, &val);
      changed_prefs.immediate_blits = val;
      get(but_gen_sprite, MUIA_Cycle_Active, &val);
      changed_prefs.collision_level = val;
      get(but_gen_framerate, MUIA_Cycle_Active, &val);
      changed_prefs.gfx_framerate = val+1;
      get(but_gen_renderer, MUIA_Cycle_Active, &val);
      changed_prefs.amiga_use_overlay = (val > RENDER_MODE_TINYGL) ? RENDER_MODE_SURFACE : (int)val;

      // Misc...
      get(chk_gen_bsdsocket, MUIA_Selected, &val);
      changed_prefs.socket_emu = val ? 1 : 0;
      get(chk_gen_nativecode, MUIA_Selected, &val);
      changed_prefs.native_code = val ? 1 : 0;

      changed_prefs.input_tablet = TABLET_MOUSEHACK;
      get(chk_gen_magicmouse, MUIA_Selected, &val);
      if (val)
      {
         changed_prefs.input_tablet = TABLET_MOUSEHACK;
         changed_prefs.input_mouse_untrap |= MOUSEUNTRAP_MAGIC;
      }
      else
      {
         changed_prefs.input_tablet = TABLET_OFF;
         changed_prefs.input_mouse_untrap &= ~MOUSEUNTRAP_MAGIC;
      }

      get(but_gen_magiccursor, MUIA_Cycle_Active, &jpos);
      changed_prefs.input_magic_mouse_cursor = (jpos <= MAGICMOUSE_HOST_ONLY) ? (int)jpos : MAGICMOUSE_BOTH;

   }
}
/*=*/

/*=----------------------------- OpenFileReq () ------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
void OpenFileReq(char reqtype, UBYTE unit)
{
   struct FileRequester *freq;
   char tmpstr[100];
   static char buf[256];
   char *b=buf;
   
   debug_print("%s (%d)\n", __func__, __LINE__);

   if ((AslBase = OpenLibrary("asl.library", 37L)))
   {
      if (reqtype == ASL_LOAD_IMAGEFILE)
      {
         sprintf(tmpstr, Locale_GetString(MSG_INSERT_IMAGE), unit);

         ULONG filetags[] = {ASLFR_TitleText, tmpstr, ASLFR_DoPatterns, TRUE, ASLFR_InitialPattern, "#?(.adf|.dms)", ASLFR_PopToFront, TRUE, ASLFR_InitialDrawer, get_floppy_dir(unit), ASLFR_InitialFile, get_last_adf(unit), TAG_DONE};
         freq = (struct FileRequester *) AllocAslRequest(ASL_FileRequest, (struct TagItem*)&filetags);
      }
      else if (reqtype == ASL_SAVE_SAVESTATE)
      {
         ULONG filetags[] = {ASLFR_TitleText, Locale_GetString(MSG_SAVESTATE_SAVE), ASLFR_DoPatterns, TRUE, ASLFR_InitialPattern, "#?(.uss)", ASLFR_PopToFront, TRUE, ASLFR_InitialDrawer, "PROGDIR:Savestate/", TAG_DONE};
         freq = (struct FileRequester *) AllocAslRequest(ASL_FileRequest, (struct TagItem*)&filetags);
      }
      else // reqtype == ASL_LOAD_SAVESTATE
      {
         ULONG filetags[] = {ASLFR_TitleText, Locale_GetString(MSG_SAVESTATE_LOAD), ASLFR_DoPatterns, TRUE, ASLFR_InitialPattern, "#?(.uss)", ASLFR_PopToFront, TRUE, ASLFR_InitialDrawer, "PROGDIR:Savestate/", TAG_DONE};
         freq = (struct FileRequester *) AllocAslRequest(ASL_FileRequest, (struct TagItem*)&filetags);
      }

      if (freq)
      {
         if (AslRequest(freq, NULL))
         {
            if (strcmp(freq->fr_File, "") != 0)
            {
               if (reqtype == ASL_LOAD_IMAGEFILE)
               {
                  strcpy(buf, freq->fr_Drawer);
                  set_floppy_dir(unit, buf);
                  set_last_adf(unit, freq->fr_File, TRUE);
                  AddPart(buf, freq->fr_File, sizeof(buf));
                  strcpy (changed_prefs.df[unit], b);
                  set_disk_state(unit, TRUE);
                  set_window_title();
               }
               else if (reqtype == ASL_SAVE_SAVESTATE)
               {
                  strcpy(buf, freq->fr_Drawer);
                  AddPart(buf, freq->fr_File, sizeof(buf));
                  savestate_initsave(b, 1);
                  save_state(b, "Description");
               }
               else // reqtype == ASL_LOAD_SAVESTATE
               {
                  strcpy(buf, freq->fr_Drawer);
                  AddPart(buf, freq->fr_File, sizeof(buf));
                  savestate_initsave(b, 1);
                  savestate_state = STATE_DORESTORE;
               }
            }
         }
            
         FreeAslRequest(freq);
      }

      CloseLibrary(AslBase);
      AslBase = NULL;
   }
   else
      debug_print("%s (%d)\n", __func__, __LINE__);
}
/*=*/

/*=----------------------------- Save_Reggae() -------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
BOOL Save_Reggae(char *fname, UBYTE *imgdata, WORD width, WORD height, WORD depth)
{
   Object *saver, *output, *memory_stream, *video_filter, *pngencoder;
   QUAD slen = width * height * depth;
   BOOL retval = FALSE;

   debug_print("%s (%d)\n", __func__, __LINE__);

   if (memory_stream = NewObject(NULL, "memory.stream", MMA_StreamHandle, (IPTR)imgdata, MMA_StreamLength, &slen, TAG_END))
   {
      if (video_filter = NewObject(NULL, "rawvideo.filter", MMA_Video_Width, width, MMA_Video_Height, height, TAG_END))
      {
         MediaSetPort(video_filter, 1, MMA_Port_Format, MMFC_VIDEO_ARGB32);

         if (MediaConnectTagList(memory_stream, 0, video_filter, 0, NULL))
         {
            if (saver = MediaBuildFromArgsTagList("PNG", video_filter, 1, TAG_END))
            {
               if (output = NewObject(NULL, "file.output", MMA_StreamName, fname, TAG_END))
               {
                  if (MediaConnectTagList(saver, 1, output, 0, NULL))
                  {
                     DoMethod(output, MMM_SignalAtEnd, (IPTR)FindTask(NULL), SIGBREAKB_CTRL_C);
                     DoMethod(output, MMM_Play);
                     Wait(SIGBREAKF_CTRL_C);
                     retval = TRUE;
                  }
                  DisposeObject(output);
               }
            }
            DisposeObject(saver);
         }
         DisposeObject(video_filter);
      }
      DisposeObject(memory_stream);
   }

   return retval;
}

/*=-------------------------------------------------------------------------------------------------*
 * CGXVideo VLayer overlay coordination.                                                            *
 *                                                                                                   *
 * The hardware backend itself lives in morphos-overlay.c.  These wrappers keep the Render MCC       *
 * call sites small and pass the current MUI/window/frame state to that module.                       *
 *---------------------------------------------------------------------------------------------------*/
/* Renderer selection is stored in currprefs.amiga_use_overlay:
 *   0 = surface (WritePixelArray), 1 = CGXVideo overlay, 2 = TinyGL.
 * Any non-zero value is an "accelerated" mode, so the existing boolean checks
 * keep working; TinyGL falls back to the overlay and then to the surface. */

static BOOL Render_AccelAttached(void)
{
   return MorphOverlay_HasLayer() || MorphTinyGL_IsAttached();
}

static void Render_SetAccelFailed(BOOL failed)
{
   MorphOverlay_SetFailed(failed);
   MorphTinyGL_SetFailed(failed);
}

static void Render_ResetAccelState(void)
{
   MorphOverlay_ResetRuntimeState();
   MorphTinyGL_SetFailed(FALSE);
}

static BOOL Render_AccelWanted(void)
{
   if (!currprefs.amiga_use_overlay || MorphOverlay_IsSuspended())
      return FALSE;

   if (currprefs.amiga_use_overlay == RENDER_MODE_TINYGL &&
       MorphTinyGL_IsAvailable() && !MorphTinyGL_IsFailed())
      return TRUE;

   return CGXVideoBase && !MorphOverlay_IsFailed();
}

static void Render_DestroyOverlay(struct RenderData *data)
{
   (void)data;
   MorphOverlay_Destroy();
   MorphTinyGL_Destroy();
}

static BOOL Render_FullscreenScreenIsActive(const struct RenderData *data)
{
   return MorphOverlay_FullscreenScreenIsActive(data->FullScreen,
                                                 data->screen,
                                                 data->window);
}

static void Render_PollOverlayVisibility(void)
{
   struct RenderData *data;

   if (!obj_rendermcc || !render_mcc || !MorphOverlay_HasLayer())
      return;

   data = (struct RenderData *)INST_DATA(render_mcc->mcc_Class, obj_rendermcc);

   /* Check the screen recorded by the VLayer itself.  This catches both a
    * fullscreen layer and any stale windowed layer when another screen is
    * brought to the front. */
   if (!MorphOverlay_OwnerScreenIsVisible())
   {
      Render_DestroyOverlay(data);
      Render_SetAccelFailed(FALSE);
      return;
   }

   if (data->FullScreen && !Render_FullscreenScreenIsActive(data))
   {
      Render_DestroyOverlay(data);
      Render_SetAccelFailed(FALSE);
   }
}

static void Render_UpdateOverlayGeometry(struct RenderData *data, Object *obj)
{
   MorphOverlay_UpdateGeometry(obj, data->window, data->FullScreen,
                              (ULONG)Render_SourceWidth(), (ULONG)Render_SourceHeight());
}

static void Render_ClearOverlayBacking(struct RenderData *data, Object *obj)
{
   MorphOverlay_ClearBacking(obj, data->window, data->FullScreen);
}

static BOOL Render_AttachOverlay(struct RenderData *data, Object *obj)
{
   if (!currprefs.amiga_use_overlay)
      return FALSE;

   overlay_src_width = Render_SourceWidth();
   overlay_src_height = Render_SourceHeight();

   return MorphOverlay_Attach(obj, data->window, data->screen, data->FullScreen,
                             (ULONG)overlay_src_width, (ULONG)overlay_src_height);
}

static BOOL Render_PresentOverlay(struct RenderData *data, Object *obj)
{
   struct RenderSource src;

   Render_GetSource(data, &src);
   if (!src.buffer)
      return TRUE;

   return MorphOverlay_Present(obj, data->window, data->screen, data->FullScreen,
                               data->LiveResize,
                               src.buffer, src.pixel_format,
                               src.width, src.height,
                               src.pitch, src.pixbytes,
                               currprefs.gfx_vsync ? TRUE : FALSE);
}

static void Render_DrawSurfaceFrame(struct RenderData *data, Object *obj);
#ifdef PICASSO96
static void Render_DrawP96(struct RenderData *data, Object *obj, int first, int last, BOOL full);
#endif

static BOOL Render_PresentTinyGL(struct RenderData *data, Object *obj)
{
   struct RenderSource src;

   Render_GetSource(data, &src);
   if (!src.buffer)
      return TRUE;

   return MorphTinyGL_Present(obj, data->window, data->screen, data->FullScreen,
                              data->LiveResize,
                              src.buffer, src.pixel_format,
                              src.width, src.height,
                              src.pitch, src.pixbytes,
                              currprefs.gfx_vsync ? TRUE : FALSE);
}

static void Render_FlushOverlayFrame(struct RenderData *data, Object *obj)
{
   /* Never touch an attached Window/RastPort while the application is
    * iconified.  Render_Hide destroys the VLayer for this case, but keep the
    * frame path guarded as well because frame flushes may race MUI's hide
    * notifications.
    */
   if (data->Iconified || !data->Active || !currprefs.amiga_use_overlay ||
       MorphOverlay_IsSuspended() || (!CGXVideoBase && !MorphTinyGL_IsAvailable()))
      return;

   /* TinyGL has priority when selected.  If it cannot create a context or a
    * frame fails, remember that and continue with the CGXVideo overlay (or the
    * plain surface) below, exactly as if TinyGL had not been requested.
    */
   if (currprefs.amiga_use_overlay == RENDER_MODE_TINYGL &&
       MorphTinyGL_IsAvailable() && !MorphTinyGL_IsFailed())
   {
      /* A VLayer left over from a previous overlay session would stay above
       * the TinyGL output, so make sure it is gone. */
      if (MorphOverlay_HasLayer())
         MorphOverlay_Destroy();

      if (Render_PresentTinyGL(data, obj))
         return;

      write_log("MUIGFX: TinyGL presentation failed, falling back.\n");
      MorphTinyGL_Destroy();
      MorphTinyGL_SetFailed(TRUE);
   }

   if (!CGXVideoBase)
   {
      Render_DrawSurfaceFrame(data, obj);
      return;
   }

   // Reject a layer that belongs to an old Window/Screen.  In particular, a
   // persistent windowed layer must never be accepted as the fullscreen one.
   if (MorphOverlay_HasLayer() &&
       !MorphOverlay_BelongsTo(data->window, data->screen, data->FullScreen))
   {
      Render_DestroyOverlay(data);
      Render_SetAccelFailed(FALSE);
   }

   /* The VLayer has a fixed source size: rebuild it when the frame size
    * changes (switching between the native and the Picasso96 display, or
    * a new Picasso96 screen mode). */
   if (MorphOverlay_HasLayer() &&
       (overlay_src_width != Render_SourceWidth() || overlay_src_height != Render_SourceHeight()))
   {
      Render_DestroyOverlay(data);
      Render_SetAccelFailed(FALSE);
   }

   /* A fullscreen VLayer must not remain above another public screen. */
   if (!Render_FullscreenScreenIsActive(data))
   {
      if (MorphOverlay_HasLayer())
         Render_DestroyOverlay(data);
      Render_SetAccelFailed(FALSE);
      return;
   }

   if (!MorphOverlay_HasLayer() && !MorphOverlay_IsFailed())
   {
      if (!Render_AttachOverlay(data, obj))
         MorphOverlay_SetFailed(TRUE);
   }

   if (MorphOverlay_HasLayer())
   {
      if (!Render_PresentOverlay(data, obj))
      {
         write_log("MUIGFX: CGXVideo overlay presentation failed, using surface output.\n");
         Render_DestroyOverlay(data);
         MorphOverlay_SetFailed(TRUE);
         Render_DrawSurfaceFrame(data, obj);
      }
   }
   else if (MorphOverlay_IsFailed())
      Render_DrawSurfaceFrame(data, obj);
}

static void Render_DrawSurfaceFrame(struct RenderData *data, Object *obj)
{
   int sx = data->XOffset;
   int sy = data->YOffset;

#ifdef PICASSO96
   if (MorphP96_IsActive())
   {
      Render_DrawP96(data, obj, 0, MorphP96_Height() - 1, TRUE);
      return;
   }
#endif

   if (!data->Buffer || !gfxvidinfo.rowbytes)
      return;

   if (data->FullScreen)
   {
      sx += ((int)data->ScrWidth - (int)data->WinWidth) / 2;
      sy += ((int)data->ScrHeight - (int)data->WinHeight) / 2;
   }

   WritePixelArray(data->Buffer, 0, 0, gfxvidinfo.rowbytes, _rp(obj), sx, sy, gfxvidinfo.width, gfxvidinfo.height, RECTFMT_ARGB);
}

#ifdef PICASSO96
// Where the Picasso96 frame goes inside the render area: 1:1 and centred
// when it fits, otherwise scaled down keeping the aspect ratio.
static void Render_P96Rect(Object *obj, LONG *left, LONG *top, LONG *width, LONG *height)
{
   LONG area_width  = _mwidth(obj);
   LONG area_height = _mheight(obj);
   LONG src_width   = Render_SourceWidth();
   LONG src_height  = Render_SourceHeight();

   *width  = src_width;
   *height = src_height;

   /* Small modes (320x240) are shown 2x, 3x ... as far as the area allows. */
   if (src_width > 0 && src_height > 0 &&
       src_width * 2 <= area_width && src_height * 2 <= area_height)
   {
      LONG zoom = area_width / src_width;
      if (area_height / src_height < zoom)
         zoom = area_height / src_height;
      *width  = src_width * zoom;
      *height = src_height * zoom;
   }
   else if (src_width > area_width || src_height > area_height)
   {
      *width  = area_width;
      *height = area_height;
      if (((unsigned long long)area_width * (unsigned long long)src_height) >
          ((unsigned long long)area_height * (unsigned long long)src_width))
         *width = (LONG)(((unsigned long long)area_height * src_width) / src_height);
      else
         *height = (LONG)(((unsigned long long)area_width * src_height) / src_width);
      if (*width < 1) *width = 1;
      if (*height < 1) *height = 1;
   }

   *left = _mleft(obj) + (area_width - *width) / 2;
   *top  = _mtop(obj) + (area_height - *height) / 2;
}

/*=-------------------------------------------------------------------------------------------------*
 * RTG overlays: host BitMaps shown over parts of the Picasso96 screen (uni_morphos.h,              *
 * uni_rtg_overlay).  QuarkTex NG's 3D pictures are drawn by TinyGL into BitMaps in video memory;    *
 * reading them back for Amiga memory costs ~48 ms a frame (CPU reads of video memory), so they     *
 * are blitted onto the window instead (video memory to video memory), after every frame and after   *
 * every redraw of the RTG screen (surface renderer, scaled with BitMapScale when the display is), *
 * or into the TinyGL renderer's render bitmap at each present, before it goes to the window.  Not  *
 * with the CGXVideo overlay: its video layer is written by the CPU only.                            *
 *---------------------------------------------------------------------------------------------------*/
#include "uni_morphos.h"

/* One entry per picture and Amiga bitmap: a fullscreen program that double
 * buffers (ChangeScreenBuffer) gives its frames for the bitmap about to be
 * shown, so each of its buffers has a picture of its own, shown while that
 * buffer is displayed (The Vague #1, 2026-12-09). */
#define RTG_OVERLAYS 16

static struct RtgOverlay
{
   ULONG id;                    /* 0: free                                          */
   struct BitMap *bitmap;
   LONG src_x, src_y, width, height;
   ULONG address;               /* the Amiga bitmap (picasso96_state.Address) it is on */
   LONG left, top;              /* where, in Amiga bitmap coordinates               */
   LONG rects;
   LONG rect[UNI_RTG_OVERLAY_MAX_RECTS][4];
   /* A scaled display: the picture scaled to it (BitMapScale), remade when
    * a new frame was given (fresh FALSE) or the display size changed. */
   struct BitMap *scaled;
   LONG scaled_w, scaled_h;
   BOOL fresh;
} rtg_overlays[RTG_OVERLAYS];

/* PowerPC time base ticks the last scaling took (UniRtgOverlay.scale_ticks). */
static ULONG rtg_scale_ticks;

static ULONG rtg_timebase(void)
{
   ULONG t;
   __asm__ volatile ("mftb %0" : "=r" (t));
   return t;
}

/* What the display showed when pictures were last drawn: a flip or scroll
 * (ChangeScreenBuffer, ScrollVPort) shows other pictures. */
static ULONG rtg_shown_address;
static LONG rtg_shown_x, rtg_shown_y;

static int rtg_overlay_count;   /* entries in use */

/* The TinyGL renderer draws the pictures itself, into its render bitmap
 * before that goes to the window (MorphTinyGL_SetCompose): at its presents,
 * so a new picture or a flip asks for one (MorphUAE_RtgOverlayVsync). */
static BOOL rtg_tinygl_present;

static BOOL Render_RtgTinyGL(void)
{
   return currprefs.amiga_use_overlay == RENDER_MODE_TINYGL && !MorphOverlay_IsSuspended() &&
          MorphTinyGL_IsAvailable() && !MorphTinyGL_IsFailed();
}

/* Pictures stay until their program removes them, the RTG mode changes or
 * the RTG display goes off (an Amiga reset): no time limit, as a program may
 * draw nothing new for a long time (The Vague #1 on a still page; a 3 s
 * limit showed the Amiga copy there, 2026-12-09).  A program that crashes
 * leaves its picture until then. */

/* Whether pictures can be shown over the RTG screen now: 0 if so, else a
 * UNI_RTG_OVERLAY_NO_* reason. */
static ULONG Render_RtgOverlayRefusal(struct RenderData *data, Object *obj)
{
   LONG left, top, width, height;

   if (!data->Active || data->Iconified || !MorphP96_IsActive() || !_rp(obj))
      return UNI_RTG_OVERLAY_NO_DISPLAY;
   /* The CGXVideo overlay: its picture is a video layer that only the CPU
    * writes, so there is no blitting pictures into it. */
   if (Render_AccelWanted() && !Render_RtgTinyGL())
      return UNI_RTG_OVERLAY_NO_RENDERER;
   Render_P96Rect(obj, &left, &top, &width, &height);
   if (width < 1 || height < 1)
      return UNI_RTG_OVERLAY_NO_DISPLAY;
   return 0;
}

static BOOL Render_RtgOverlayPossible(struct RenderData *data, Object *obj)
{
   return Render_RtgOverlayRefusal(data, obj) == 0;
}

/* The picture scaled to the display (width x height for the RTG frame's
 * frame_w x frame_h), made if missing, of another size or older than the
 * picture.  FALSE if it cannot be. */
static BOOL RtgOverlay_Scale(struct RtgOverlay *o, struct RastPort *rp, LONG width, LONG height,
                             LONG frame_w, LONG frame_h)
{
   struct BitScaleArgs bsa;
   LONG w = o->width * width / frame_w, h = o->height * height / frame_h;
   ULONG t0;

   if (w < 1 || h < 1 || o->width > 16383 || o->height > 16383 || w > 16383 || h > 16383)
      return FALSE;
   if (o->scaled && (o->scaled_w != w || o->scaled_h != h))
   {
      FreeBitMap(o->scaled);
      o->scaled = NULL;
   }
   if (!o->scaled)
   {
      o->scaled = AllocBitMap(w, h, GetBitMapAttr(rp->BitMap, BMA_DEPTH), BMF_MINPLANES | BMF_DISPLAYABLE, rp->BitMap);
      if (!o->scaled)
         return FALSE;
      o->scaled_w = w;
      o->scaled_h = h;
      o->fresh = FALSE;
   }
   if (o->fresh)
      return TRUE;
   memset(&bsa, 0, sizeof(bsa));
   bsa.bsa_SrcX = o->src_x;
   bsa.bsa_SrcY = o->src_y;
   bsa.bsa_SrcWidth = o->width;
   bsa.bsa_SrcHeight = o->height;
   bsa.bsa_XSrcFactor = o->width;
   bsa.bsa_YSrcFactor = o->height;
   bsa.bsa_XDestFactor = w;
   bsa.bsa_YDestFactor = h;
   bsa.bsa_SrcBitMap = o->bitmap;
   bsa.bsa_DestBitMap = o->scaled;
   t0 = rtg_timebase();
   BitMapScale(&bsa);
   rtg_scale_ticks += rtg_timebase() - t0;
   o->fresh = TRUE;
   return TRUE;
}

static void RtgOverlay_FreeScaled(struct RtgOverlay *o)
{
   if (o->scaled)
      FreeBitMap(o->scaled);
   o->scaled = NULL;
}

/* Frame x (or y) to the RastPort's, for a frame of size n shown as size m
 * starting at origin. */
static LONG rtg_map(LONG v, LONG n, LONG m, LONG origin)
{
   return origin + v * m / n;
}

/* Blits one picture's visible parts onto the window: the RTG frame is shown
 * at left, top, width x height in the RastPort (scaled if that is not its
 * size). */
static void Render_DrawRtgOverlay(struct RastPort *rp, LONG left, LONG top, LONG width, LONG height,
                                  struct RtgOverlay *o)
{
   struct picasso96_state_struct *st = &picasso96_state;
   LONG frame_w = MorphP96_Width(), frame_h = MorphP96_Height();
   LONG n = o->rects ? o->rects : 1, i;
   BOOL scaled = width != frame_w || height != frame_h;

   if (!o->bitmap || o->address != (ULONG)st->Address)
      return;
   if (scaled && !RtgOverlay_Scale(o, rp, width, height, frame_w, frame_h))
      return;
   for (i = 0; i < n; i++)
   {
      /* In Amiga bitmap coordinates, inclusive, clipped to the picture. */
      LONG x0 = o->left, y0 = o->top, x1 = o->left + o->width - 1, y1 = o->top + o->height - 1;

      if (o->rects)
      {
         if (o->rect[i][0] > x0) x0 = o->rect[i][0];
         if (o->rect[i][1] > y0) y0 = o->rect[i][1];
         if (o->rect[i][2] < x1) x1 = o->rect[i][2];
         if (o->rect[i][3] < y1) y1 = o->rect[i][3];
      }
      /* To the shown part of the RTG bitmap (the display's scroll offset). */
      if (x0 < st->XOffset) x0 = st->XOffset;
      if (y0 < st->YOffset) y0 = st->YOffset;
      if (x1 > st->XOffset + frame_w - 1) x1 = st->XOffset + frame_w - 1;
      if (y1 > st->YOffset + frame_h - 1) y1 = st->YOffset + frame_h - 1;
      if (x0 > x1 || y0 > y1)
         continue;
      if (!scaled)
         BltBitMapRastPort(o->bitmap, o->src_x + (x0 - o->left), o->src_y + (y0 - o->top),
                           rp, left + x0 - st->XOffset, top + y0 - st->YOffset,
                           x1 - x0 + 1, y1 - y0 + 1, 0xC0);
      else
      {
         /* The part's place on the window, and the picture's own (the
          * scaled bitmap's top left), in frame coordinates mapped. */
         LONG px = rtg_map(o->left - st->XOffset, frame_w, width, left);
         LONG py = rtg_map(o->top - st->YOffset, frame_h, height, top);
         LONG dx0 = rtg_map(x0 - st->XOffset, frame_w, width, left);
         LONG dy0 = rtg_map(y0 - st->YOffset, frame_h, height, top);
         LONG dx1 = rtg_map(x1 + 1 - st->XOffset, frame_w, width, left);
         LONG dy1 = rtg_map(y1 + 1 - st->YOffset, frame_h, height, top);
         LONG sx = dx0 - px, sy = dy0 - py;

         if (sx < 0) { dx0 -= sx; sx = 0; }
         if (sy < 0) { dy0 -= sy; sy = 0; }
         if (dx1 - dx0 > o->scaled_w - sx) dx1 = dx0 + o->scaled_w - sx;
         if (dy1 - dy0 > o->scaled_h - sy) dy1 = dy0 + o->scaled_h - sy;
         if (dx1 > dx0 && dy1 > dy0)
            BltBitMapRastPort(o->scaled, sx, sy, rp, dx0, dy0, dx1 - dx0, dy1 - dy0, 0xC0);
      }
   }
}

/* The visible parts of all pictures in RTG frame (display) coordinates,
 * inclusive; returns how many (at most max). */
static int Render_RtgOverlayAreas(LONG (*area)[4], int max)
{
   struct picasso96_state_struct *st = &picasso96_state;
   int i, n = 0;
   LONG r;

   for (i = 0; i < RTG_OVERLAYS; i++)
   {
      const struct RtgOverlay *o = &rtg_overlays[i];
      LONG count;

      if (!o->id || !o->bitmap || o->address != (ULONG)st->Address)
         continue;
      count = o->rects ? o->rects : 1;
      for (r = 0; r < count && n < max; r++)
      {
         LONG x0 = o->left, y0 = o->top, x1 = o->left + o->width - 1, y1 = o->top + o->height - 1;

         if (o->rects)
         {
            if (o->rect[r][0] > x0) x0 = o->rect[r][0];
            if (o->rect[r][1] > y0) y0 = o->rect[r][1];
            if (o->rect[r][2] < x1) x1 = o->rect[r][2];
            if (o->rect[r][3] < y1) y1 = o->rect[r][3];
         }
         if (x0 > x1 || y0 > y1)
            continue;
         area[n][0] = x0 - st->XOffset;
         area[n][1] = y0 - st->YOffset;
         area[n][2] = x1 - st->XOffset;
         area[n][3] = y1 - st->YOffset;
         n++;
      }
   }
   return n;
}

/* Lines first..last of the (unscaled) RTG frame, except where pictures are
 * shown: Amiga memory there holds an older frame (written every 25th), and
 * drawing it before the picture is blitted again flickers (the gears demo's
 * Shell output changing lines next to it, 2026-12-09).  Split into bands of
 * lines whose covered parts are the same, and the gaps of each band. */
static void Render_WriteP96Lines(struct RastPort *rp, const UBYTE *buffer, LONG pitch,
                                 LONG left, LONG top, LONG width, LONG first, LONG last)
{
   static LONG area[RTG_OVERLAYS * UNI_RTG_OVERLAY_MAX_RECTS][4];
   int n = rtg_overlay_count ? Render_RtgOverlayAreas(area, RTG_OVERLAYS * UNI_RTG_OVERLAY_MAX_RECTS) : 0;
   LONG y = first;

   if (!n)
   {
      WritePixelArray((APTR)buffer, 0, first, pitch, rp, left, top + first, width, last - first + 1, RECTFMT_ARGB);
      return;
   }
   while (y <= last)
   {
      /* The band: from y to just before the next area edge. */
      LONG end = last, x = 0;
      int i;

      for (i = 0; i < n; i++)
      {
         if (area[i][1] > y && area[i][1] - 1 < end) end = area[i][1] - 1;
         if (area[i][1] <= y && area[i][3] >= y && area[i][3] < end) end = area[i][3];
      }
      /* Its gaps, left to right. */
      while (x < width)
      {
         LONG next = width, skip_to = x;

         for (i = 0; i < n; i++)
         {
            if (area[i][1] > y || area[i][3] < y || area[i][2] < x)
               continue;
            if (area[i][0] <= x)
            {
               if (area[i][2] + 1 > skip_to) skip_to = area[i][2] + 1;
            }
            else if (area[i][0] < next)
               next = area[i][0];
         }
         if (skip_to > x)
         {
            x = skip_to;
            continue;
         }
         WritePixelArray((APTR)buffer, x, y, pitch, rp, left + x, top + y, next - x, end - y + 1, RECTFMT_ARGB);
         x = next;
      }
      y = end + 1;
   }
}

/* The TinyGL renderer's compose hooks: whether there are pictures, and
 * drawing them into its render bitmap, where the RTG frame is at left, top,
 * width x height (scaled to fit the area). */
static BOOL Render_ComposeWanted(void)
{
   return rtg_overlay_count > 0 && MorphP96_IsActive();
}

/* Scaled pictures are drawn with GL (copied into a texture in video memory
 * and drawn scaled by the GPU): BitMapScale took 213 ms for 640x480 from
 * QuarkTex NG's bitmaps (fullscreen The Vague #1 at 4 fps, 2026-12-10).
 * If TinyGL cannot copy from them, BitMapScale it is. */
static BOOL rtg_gl_failed;

static void Render_GLRtgOverlay(LONG left, LONG top, LONG width, LONG height, struct RtgOverlay *o)
{
   struct picasso96_state_struct *st = &picasso96_state;
   LONG frame_w = MorphP96_Width(), frame_h = MorphP96_Height();
   LONG n = o->rects ? o->rects : 1, i;
   float fx = (float)width / (float)frame_w, fy = (float)height / (float)frame_h;
   ULONG t0;

   if (!o->bitmap || o->address != (ULONG)st->Address || o->width < 1 || o->height < 1)
      return;
   t0 = rtg_timebase();
   if (!MorphTinyGL_PictureCopy(o->bitmap, o->src_x, o->src_y, o->width, o->height))
   {
      write_log("MUIGFX: 3D pictures are scaled with BitMapScale.\n");
      rtg_gl_failed = TRUE;
      return;
   }
   for (i = 0; i < n; i++)
   {
      LONG x0 = o->left, y0 = o->top, x1 = o->left + o->width - 1, y1 = o->top + o->height - 1;

      if (o->rects)
      {
         if (o->rect[i][0] > x0) x0 = o->rect[i][0];
         if (o->rect[i][1] > y0) y0 = o->rect[i][1];
         if (o->rect[i][2] < x1) x1 = o->rect[i][2];
         if (o->rect[i][3] < y1) y1 = o->rect[i][3];
      }
      if (x0 < st->XOffset) x0 = st->XOffset;
      if (y0 < st->YOffset) y0 = st->YOffset;
      if (x1 > st->XOffset + frame_w - 1) x1 = st->XOffset + frame_w - 1;
      if (y1 > st->YOffset + frame_h - 1) y1 = st->YOffset + frame_h - 1;
      if (x0 > x1 || y0 > y1)
         continue;
      MorphTinyGL_PictureRect((float)(x0 - o->left) / o->width, (float)(y0 - o->top) / o->height,
                              (float)(x1 + 1 - o->left) / o->width, (float)(y1 + 1 - o->top) / o->height,
                              left + (x0 - st->XOffset) * fx, top + (y0 - st->YOffset) * fy,
                              left + (x1 + 1 - st->XOffset) * fx, top + (y1 + 1 - st->YOffset) * fy);
   }
   rtg_scale_ticks += rtg_timebase() - t0;
}

/* rp NULL: the pictures drawn with GL (scaled ones); else the ones blitted
 * into the render bitmap. */
static void Render_ComposeRtgOverlays(struct RastPort *rp, LONG left, LONG top, LONG width, LONG height)
{
   BOOL scaled = width != MorphP96_Width() || height != MorphP96_Height();
   int i;

   rtg_shown_address = (ULONG)picasso96_state.Address;
   rtg_shown_x = picasso96_state.XOffset;
   rtg_shown_y = picasso96_state.YOffset;
   if (!MorphP96_IsActive() || width < 1 || height < 1)
      return;
   for (i = 0; i < RTG_OVERLAYS; i++)
   {
      if (!rtg_overlays[i].id)
         continue;
      if (!rp)
      {
         if (scaled && !rtg_gl_failed)
            Render_GLRtgOverlay(left, top, width, height, &rtg_overlays[i]);
      }
      else if (!scaled || rtg_gl_failed)
         Render_DrawRtgOverlay(rp, left, top, width, height, &rtg_overlays[i]);
   }
}

/* All pictures, after the RTG frame was drawn (Render_DrawP96). */
static void Render_DrawRtgOverlays(struct RenderData *data, Object *obj)
{
   LONG left, top, width, height;
   int i;

   /* The TinyGL renderer draws them at its presents. */
   if (Render_RtgTinyGL())
      return;
   rtg_shown_address = (ULONG)picasso96_state.Address;
   rtg_shown_x = picasso96_state.XOffset;
   rtg_shown_y = picasso96_state.YOffset;
   if (!rtg_overlay_count || !Render_RtgOverlayPossible(data, obj))
      return;
   Render_P96Rect(obj, &left, &top, &width, &height);
   for (i = 0; i < RTG_OVERLAYS; i++)
      if (rtg_overlays[i].id)
         Render_DrawRtgOverlay(_rp(obj), left, top, width, height, &rtg_overlays[i]);
}

/* Draw lines first..last of the Picasso96 frame with WritePixelArray (or
 * the whole frame with ScalePixelArray when it has to be scaled).  "full"
 * also clears the parts of the area that the frame does not cover. */
static void Render_DrawP96(struct RenderData *data, Object *obj, int first, int last, BOOL full)
{
   const UBYTE *buffer = MorphP96_Buffer();
   struct RastPort *rp = _rp(obj);
   LONG left, top, width, height;
   LONG src_width  = MorphP96_Width();
   LONG src_height = MorphP96_Height();
   LONG pitch      = MorphP96_Pitch();

   if (!buffer || !rp || src_width <= 0 || src_height <= 0 || _mwidth(obj) < 1 || _mheight(obj) < 1)
      return;

   Render_P96Rect(obj, &left, &top, &width, &height);

   if (full || data->P96Clear)
   {
      LONG ml = _mleft(obj), mt = _mtop(obj), mr = _mright(obj), mb = _mbottom(obj);

      if (top > mt)
         FillPixelArray(rp, ml, mt, _mwidth(obj), top - mt, 0x00000000);
      if (top + height <= mb)
         FillPixelArray(rp, ml, top + height, _mwidth(obj), mb - (top + height) + 1, 0x00000000);
      if (left > ml)
         FillPixelArray(rp, ml, top, left - ml, height, 0x00000000);
      if (left + width <= mr)
         FillPixelArray(rp, left + width, top, mr - (left + width) + 1, height, 0x00000000);

      data->P96Clear = FALSE;
      first = 0;
      last = src_height - 1;
   }

   if (first < 0) first = 0;
   if (last >= src_height) last = src_height - 1;
   if (first > last)
      return;

   if (width == src_width && height == src_height)
      Render_WriteP96Lines(rp, buffer, pitch, left, top, src_width, first, last);
   else
   {
      /* Scaled: the whole frame, but not where 3D pictures are shown (a
       * clip region on the window's layer without their areas). */
      static LONG area[RTG_OVERLAYS * UNI_RTG_OVERLAY_MAX_RECTS][4];
      int n = rtg_overlay_count ? Render_RtgOverlayAreas(area, RTG_OVERLAYS * UNI_RTG_OVERLAY_MAX_RECTS) : 0;
      struct Layer *layer = rp->Layer;
      struct Region *clip = NULL, *old = NULL;

      if (n && layer && (clip = NewRegion()))
      {
         struct Rectangle r;
         int i;

         r.MinX = left; r.MinY = top; r.MaxX = left + width - 1; r.MaxY = top + height - 1;
         OrRectRegion(clip, &r);
         for (i = 0; i < n; i++)
         {
            r.MinX = rtg_map(area[i][0], src_width, width, left);
            r.MinY = rtg_map(area[i][1], src_height, height, top);
            r.MaxX = rtg_map(area[i][2] + 1, src_width, width, left) - 1;
            r.MaxY = rtg_map(area[i][3] + 1, src_height, height, top) - 1;
            if (r.MaxX >= r.MinX && r.MaxY >= r.MinY)
               ClearRectRegion(clip, &r);
         }
         LockLayer(0, layer);
         old = InstallClipRegion(layer, NULL);
         if (old)
            AndRegionRegion(old, clip);
         InstallClipRegion(layer, clip);
      }
      ScalePixelArray((APTR)buffer, src_width, src_height, pitch, rp,
                      left, top, width, height, RECTFMT_ARGB);
      if (clip)
      {
         InstallClipRegion(layer, old);
         UnlockLayer(layer);
         DisposeRegion(clip);
      }
   }

   /* The 3D pictures again when MUI asked for everything (the window was
    * uncovered or resized); line updates leave their areas alone
    * (Render_WriteP96Lines), and each new picture is drawn when given. */
   if (full)
      Render_DrawRtgOverlays(data, obj);
}

/* Small RTG modes (up to 400x300, e.g. 320x240 for CyberGraphX demos)
 * get a window or fullscreen screen of twice their size; Render_P96Rect
 * then shows them 2x. */
static void Render_P96Zoom(LONG *width, LONG *height)
{
   if (*width > 0 && *height > 0 && *width <= 400 && *height <= 300)
   {
      *width  *= 2;
      *height *= 2;
   }
}

/* Size of the render area for the Picasso96 screen in windowed mode.  It
 * is the RTG resolution, scaled down when the window would not fit on the
 * screen the window is opened on. */
static void Render_P96WindowSize(struct RenderData *data, Object *obj, LONG *width, LONG *height)
{
   struct Screen *screen = _screen(obj);
   struct Window *window = _window(obj);   /* NULL until the window is open */
   LONG chrome_w = 32, chrome_h = 120;
   LONG max_w, max_h;

   (void)data;
   *width  = Render_SourceWidth();
   *height = Render_SourceHeight();
   Render_P96Zoom(width, height);

   if (!screen)
      return;

   /* Window borders, toolbar and status bar around the render area.  Use
    * MUI's window pointer: data->window may still refer to a window that
    * was closed by a fullscreen/window switch. */
   if (window && _mwidth(obj) > 0 && _mheight(obj) > 0 &&
       window->Width > _mwidth(obj) && window->Height > _mheight(obj))
   {
      chrome_w = (LONG)window->Width - (LONG)_mwidth(obj);
      chrome_h = (LONG)window->Height - (LONG)_mheight(obj);
   }

   max_w = (LONG)screen->Width - chrome_w;
   max_h = (LONG)screen->Height - chrome_h - (LONG)screen->BarHeight - 1;
   if (max_w < 160) max_w = 160;
   if (max_h < 120) max_h = 120;

   if (*width > max_w || *height > max_h)
   {
      if (((unsigned long long)max_w * (unsigned long long)*height) >
          ((unsigned long long)max_h * (unsigned long long)*width))
      {
         *width = (LONG)(((unsigned long long)max_h * *width) / *height);
         *height = max_h;
      }
      else
      {
         *height = (LONG)(((unsigned long long)max_w * *height) / *width);
         *width = max_w;
      }
   }
}

// Size the fullscreen host screen should have: the Picasso96 resolution
// while RTG is active (so it is shown 1:1 without scaling), otherwise the
// native chipset display size.
static void Render_FullscreenWantedSize(struct RenderData *data, LONG *width, LONG *height)
{
#ifdef PICASSO96
   if (MorphP96_IsActive() && MorphP96_Width() > 0 && MorphP96_Height() > 0)
   {
      *width  = MorphP96_Width();
      *height = MorphP96_Height();
      Render_P96Zoom(width, height);
      return;
   }
#endif
   *width  = data->WinWidth;
   *height = data->WinHeight;
}

// Open a custom screen for fullscreen mode, sized for the current display.
// Returns NULL if no suitable mode exists or the screen could not open.
/* Keep the MorphOS screen blanker away while our fullscreen screen is open
 * (SA_StopBlanker nests: every TRUE is undone by one FALSE). */
static void Render_CloseFullscreenScreen(struct Screen *scr)
{
#ifdef SA_StopBlanker
   SetAttrs(scr, SA_StopBlanker, FALSE, TAG_DONE);
#endif
   CloseScreen(scr);
}

static struct Screen *Render_OpenFullscreenScreen(struct RenderData *data)
{
   struct Screen *scr;
   ULONG modeid, serror = 0;
   LONG width, height;

   Render_FullscreenWantedSize(data, &width, &height);

   modeid = BestCModeIDTags(CYBRBIDTG_NominalWidth,  width,
                            CYBRBIDTG_NominalHeight, height,
                            CYBRBIDTG_Depth,         data->Depth,
                            TAG_DONE);
   if (modeid == INVALID_ID)
   {
      write_log("MUIGFX: no screen mode for %ldx%ld fullscreen\n", (long)width, (long)height);
      return NULL;
   }

   scr = OpenScreenTags(NULL,
                        SA_Title,     "MorphUAE Screen",
                        SA_ShowTitle, FALSE,
                        SA_DisplayID, modeid,
                        SA_Quiet,     TRUE,
                        SA_ErrorCode, &serror,
                        TAG_DONE);
   if (!scr)
   {
      debug_print("%s (%d) - ErrorCode : %lu\n", __func__, __LINE__, serror);
      return NULL;
   }

#ifdef SA_StopBlanker
   SetAttrs(scr, SA_StopBlanker, TRUE, TAG_DONE);
#endif
   data->modeid      = modeid;
   data->ScrWidth    = scr->Width;
   data->ScrHeight   = scr->Height;
   data->FSReqWidth  = (WORD)width;
   data->FSReqHeight = (WORD)height;
   write_log("MUIGFX: fullscreen screen %dx%d for a %ldx%ld display\n",
             scr->Width, scr->Height, (long)width, (long)height);
   return scr;
}

// While in fullscreen, the displayed resolution changed (RTG on/off or a
// new Picasso96 mode).  Move the borderless window to a new screen of the
// right size so the frame is not scaled.  Returns TRUE if it was handled.
static BOOL Render_ResizeFullscreen(struct RenderData *data)
{
   struct Screen *old_screen, *new_screen;
   LONG width, height;

   Render_FullscreenWantedSize(data, &width, &height);
   if (width == data->FSReqWidth && height == data->FSReqHeight)
      return FALSE;

   data->DisplayTransition = TRUE;
   if (Render_AccelAttached())
      Render_DestroyOverlay(data);
   Render_SetAccelFailed(FALSE);

   set(win_main, MUIA_Window_Open, FALSE);
   data->Active = FALSE;
   data->window = NULL;
   twnd = NULL;

   old_screen = data->screen;
   new_screen = Render_OpenFullscreenScreen(data);
   if (new_screen)
   {
      data->screen = new_screen;
      set(win_main, MUIA_Window_Screen, new_screen);
      if (old_screen && old_screen != data->ogscreen)
         Render_CloseFullscreenScreen(old_screen);
      fscheck = TRUE;
   }
   /* else keep the old screen; the frame is scaled to fit as before */

   set(win_main, MUIA_Window_Open, TRUE);
   data->DisplayTransition = FALSE;

   if (data->window)
      SetWindowPointer(data->window, WA_PointerType, POINTERTYPE_INVISIBLE, WM_ObtainEvents, TRUE, TAG_DONE);

   return TRUE;
}

/* morphos-p96.c: the Picasso96 display was switched on/off or got a new
 * size.  Rebuild the presenters and let MUI resize the window. */
/* The window (with the overlay or TinyGL renderer, which let it have any
 * size) given the size of its render area for the RTG screen, as the
 * surface renderer's fixed size does; kept on its screen. */
static void Render_SetWindowBox(struct Window *win, LONG left, LONG top, LONG nw, LONG nh)
{
   struct Screen *scr = win ? win->WScreen : NULL;

   if (!scr || nw < 1 || nh < 1)
      return;
   if (left + nw > scr->Width)
      left = scr->Width - nw;
   if (top + nh > scr->Height)
      top = scr->Height - nh;
   if (left < 0)
      left = 0;
   if (top < 0)
      top = 0;
   if (left != win->LeftEdge || top != win->TopEdge || nw != win->Width || nh != win->Height)
      ChangeWindowBox(win, left, top, nw, nh);
}

static void Render_FitWindowToP96(struct RenderData *data)
{
   struct Window *win;
   LONG w, h;

   if (!obj_rendermcc || !MorphP96_IsActive() || !changed_prefs.amiga_use_overlay ||
       !(CGXVideoBase || MorphTinyGL_IsAvailable()))
      return;
   win = _window(obj_rendermcc);
   Render_P96WindowSize(data, obj_rendermcc, &w, &h);
   if (win && _mwidth(obj_rendermcc) > 0 && _mheight(obj_rendermcc) > 0 &&
       (w != _mwidth(obj_rendermcc) || h != _mheight(obj_rendermcc)))
      Render_SetWindowBox(win, win->LeftEdge, win->TopEdge,
                          (LONG)win->Width + w - _mwidth(obj_rendermcc),
                          (LONG)win->Height + h - _mheight(obj_rendermcc));
}

/* The area's limits (Render_Askminmax) with the overlay and TinyGL
 * renderers: any size from 160x120, def by default; while the window is
 * reopened after fullscreen only the saved size: MUI kept an older window
 * size (not the default) when the area could have any (2026-12-10), as
 * the surface renderer's fixed size never lets it. */
static void Render_ScalingLimits(struct RenderData *data, struct MUI_MinMax *mm,
                                 LONG min_w, LONG min_h, LONG def_w, LONG def_h)
{
   if (data->RestorePending)
   {
      /* The saved size if the display still has the size it had then
       * (native: overscan, NTSC; RTG: its mode), else the display's own. */
      LONG w = def_w, h = def_h;

      if (data->SavedWidth > 0 && data->SavedHeight > 0 &&
          data->SavedSourceWidth == Render_SourceWidth() &&
          data->SavedSourceHeight == Render_SourceHeight())
      {
         w = data->SavedWidth;
         h = data->SavedHeight;
      }
      mm->MinWidth  += w;
      mm->DefWidth  += w;
      mm->MaxWidth  += w;
      mm->MinHeight += h;
      mm->DefHeight += h;
      mm->MaxHeight += h;
      return;
   }
   mm->MinWidth  += min_w;
   mm->MinHeight += min_h;
   mm->DefWidth  += def_w;
   mm->DefHeight += def_h;
   mm->MaxWidth  += MUI_MAXMAX;
   mm->MaxHeight += MUI_MAXMAX;
}

void MorphUAE_P96StateChanged(void)
{
   struct RenderData *data;
   Object *parent = NULL;

   if (!obj_rendermcc || !render_mcc)
      return;

   data = (struct RenderData *)INST_DATA(render_mcc->mcc_Class, obj_rendermcc);
   data->P96Clear = TRUE;
   p96_present_pending = FALSE;

   if (Render_AccelAttached())
      Render_DestroyOverlay(data);
   Render_SetAccelFailed(FALSE);

   // In fullscreen, reopen the screen at the new resolution instead of
   // scaling the frame into a screen sized for the old one.
   if (data->FullScreen && !data->Iconified && data->window)
      Render_ResizeFullscreen(data);

   if (!data->Active || data->Iconified || !data->window)
      return;

   /* Clear what the previous display left behind. */
   if (_rp(obj_rendermcc))
      FillPixelArray(_rp(obj_rendermcc), _mleft(obj_rendermcc), _mtop(obj_rendermcc),
                     _mwidth(obj_rendermcc), _mheight(obj_rendermcc), 0x00000000);

   if (!data->FullScreen)
   {
      /* Make MUI ask Render_Askminmax() again and resize the window. */
      get(obj_rendermcc, MUIA_Parent, &parent);
      if (parent)
      {
         DoMethod(parent, MUIM_Group_InitChange);
         DoMethod(parent, MUIM_Group_ExitChange);
      }

      /* The overlay and TinyGL renderers scale, so the window may have any
       * size and MUI keeps the one it has: size it to the new RTG screen
       * (as the surface renderer's fixed size does), and the user may
       * resize it afterwards. */
      Render_FitWindowToP96(data);
   }

   MorphP96_InvalidateAll();
   if (!MorphP96_IsActive())
      notice_screen_contents_lost();
}

/* morphos-p96.c: lines first..last of the Picasso96 frame were updated. */
void MorphUAE_P96Present(int first_line, int last_line)
{
   if (!obj_rendermcc)
      return;

   tmp_first_line = first_line;
   tmp_last_line = last_line;
   p96_present_pending = TRUE;
   set(obj_rendermcc, MUIA_Render_State, MUIV_FlushPicasso);
}

static void RtgOverlay_Remove(int i)
{
   if (!rtg_overlays[i].id)
      return;
   rtg_overlays[i].id = 0;
   rtg_overlays[i].bitmap = NULL;
   RtgOverlay_FreeScaled(&rtg_overlays[i]);
   rtg_overlay_count--;
   /* What was under it comes back from Amiga memory. */
   MorphP96_InvalidateAll();
}

/* morphos-p96.c: the RTG mode changed or the RTG display went on or off. */
void MorphUAE_RtgOverlayClear(void)
{
   int i;

   for (i = 0; i < RTG_OVERLAYS; i++)
      RtgOverlay_Remove(i);
}

/* morphos-p96.c, every vertical blank.  Non-zero: the TinyGL renderer
 * has to present (a new picture, or a flip to other ones). */
int MorphUAE_RtgOverlayVsync(void)
{
   int present = rtg_tinygl_present;

   rtg_tinygl_present = FALSE;
   if (!rtg_overlay_count)
      return present;
   /* The program flipped or scrolled its screen: the pictures for what is
    * shown now (before this vertical blank's lines, which leave their
    * areas alone). */
   if (obj_rendermcc && rtg_overlay_count &&
       (rtg_shown_address != (ULONG)picasso96_state.Address ||
        rtg_shown_x != picasso96_state.XOffset || rtg_shown_y != picasso96_state.YOffset))
   {
      if (Render_RtgTinyGL())
      {
         rtg_shown_address = (ULONG)picasso96_state.Address;
         rtg_shown_x = picasso96_state.XOffset;
         rtg_shown_y = picasso96_state.YOffset;
         present = TRUE;
      }
      else
         Render_DrawRtgOverlays((struct RenderData *)INST_DATA(render_mcc->mcc_Class, obj_rendermcc), obj_rendermcc);
   }
   return present;
}

/* uaenative.c's uni_rtg_overlay (uni_morphos.h): show, move or remove a
 * picture over the RTG screen.  UNI_RTG_OVERLAY_SHOWN: shown (drawn now if
 * its bitmap is the one displayed, else when the program shows that one);
 * else UNI_RTG_OVERLAY_NO_* (0 for a removal). */
unsigned long MorphUAE_RtgOverlay(struct UniRtgOverlay *in)
{
   struct RenderData *data;
   struct RtgOverlay *o = NULL;
   LONG left, top, width, height, n;
   ULONG refusal;
   int i, free_slot = -1;
   BOOL moved;

   if (!in || !in->id)
      return 0;
   in->shown_address = (ULONG)picasso96_state.Address;
   in->shown_x = picasso96_state.XOffset;
   in->shown_y = picasso96_state.YOffset;
   in->drawn = 0;
   in->scale_ticks = 0;
   if (!in->bitmap)
   {
      /* address 0: all of the id's pictures */
      for (i = 0; i < RTG_OVERLAYS; i++)
         if (rtg_overlays[i].id == in->id && (!in->address || rtg_overlays[i].address == in->address))
            RtgOverlay_Remove(i);
      return 0;
   }
   for (i = 0; i < RTG_OVERLAYS; i++)
   {
      if (rtg_overlays[i].id == in->id && rtg_overlays[i].address == in->address)
         o = &rtg_overlays[i];
      else if (!rtg_overlays[i].id && free_slot < 0)
         free_slot = i;
   }
   refusal = obj_rendermcc ? 0 : UNI_RTG_OVERLAY_NO_DISPLAY;
   if (!refusal)
   {
      data = (struct RenderData *)INST_DATA(render_mcc->mcc_Class, obj_rendermcc);
      refusal = Render_RtgOverlayRefusal(data, obj_rendermcc);
   }
   if (!refusal && (in->width <= 0 || in->height <= 0))
      refusal = UNI_RTG_OVERLAY_NO_DISPLAY;
   if (!refusal && !o && free_slot < 0)
      refusal = UNI_RTG_OVERLAY_NO_ROOM;
   if (refusal)
   {
      /* None of the id's pictures stays: the program writes them all into
       * Amiga memory again. */
      for (i = 0; i < RTG_OVERLAYS; i++)
         if (rtg_overlays[i].id == in->id)
            RtgOverlay_Remove(i);
      return refusal;
   }
   if (!o)
   {
      o = &rtg_overlays[free_slot];
      memset(o, 0, sizeof(*o));
      o->id = in->id;
      o->address = in->address;
      rtg_overlay_count++;
      moved = FALSE;
   }
   else
   {
      moved = o->left != in->left || o->top != in->top || o->width != in->width ||
              o->height != in->height || o->rects != in->rects ||
              (in->rects > 0 && memcmp(o->rect, in->rect, sizeof(o->rect[0]) * in->rects) != 0);
   }
   n = in->rects;
   if (n < 0) n = 0;
   if (n > UNI_RTG_OVERLAY_MAX_RECTS) n = UNI_RTG_OVERLAY_MAX_RECTS;
   o->bitmap = in->bitmap;
   o->src_x = in->src_x;
   o->src_y = in->src_y;
   o->width = in->width;
   o->height = in->height;
   o->left = in->left;
   o->top = in->top;
   o->rects = n;
   if (n)
      memcpy(o->rect, in->rect, sizeof(o->rect[0]) * n);
   /* Moved, resized or uncovered differently: the RTG frame is redrawn
    * whole at the next vertical blank (what was under the old place), the
    * pictures over it. */
   if (moved)
      MorphP96_InvalidateAll();
   o->fresh = FALSE;
   if (Render_RtgTinyGL())
   {
      /* Drawn at the renderer's next present (asked for at the next
       * vertical blank). */
      MorphTinyGL_SetCompose(Render_ComposeWanted, Render_ComposeRtgOverlays);
      rtg_tinygl_present = TRUE;
   }
   else
   {
      Render_P96Rect(obj_rendermcc, &left, &top, &width, &height);
      Render_DrawRtgOverlay(_rp(obj_rendermcc), left, top, width, height, o);
   }
   /* All scaling since the last frame given (flips included). */
   in->scale_ticks = rtg_scale_ticks;
   rtg_scale_ticks = 0;
   in->drawn = o->address == (ULONG)picasso96_state.Address;
   return UNI_RTG_OVERLAY_SHOWN;
}

/* morphos-p96.c: size of the Workbench screen, used for the mode list. */
void MorphUAE_P96GetDesktopSize(int *width, int *height)
{
   struct Screen *screen;

   *width = 0;
   *height = 0;
   if (!IntuitionBase)
      return;

   if ((screen = LockPubScreen(NULL)))
   {
      *width = screen->Width;
      *height = screen->Height;
      UnlockPubScreen(NULL, screen);
   }
}
#endif /* PICASSO96 */

static void Render_SuspendOverlayForUI(struct RenderData *data, Object *obj)
{
   MorphOverlay_Suspend();
   if (Render_AccelAttached())
   {
      Render_DestroyOverlay(data);
      Render_DrawSurfaceFrame(data, obj);
   }
}

static void Render_ResumeOverlayAfterUI(void)
{
   MorphOverlay_Resume();
   MorphTinyGL_SetFailed(FALSE);
}

/* Apply an overlay preference change immediately to the already-created MUI
 * window.  MUIA_Window_SizeGadget is an init-time attribute, so the gadget is
 * created for the windowed window from the start.  Actual resize permission is
 * controlled by Render_Askminmax(): reopening the window makes MUI query the
 * new min/max values and update the Intuition window limits.
 */
static void Render_ApplyOverlayPreference(struct RenderData *data, Object *obj, LONG mode)
{
   ULONG was_open = FALSE;
   BOOL enable = mode ? TRUE : FALSE;
   LONG old_mode = currprefs.amiga_use_overlay;

   if (mode < RENDER_MODE_SURFACE || mode > RENDER_MODE_TINYGL)
      mode = RENDER_MODE_SURFACE;

   changed_prefs.amiga_use_overlay = mode;
   currprefs.amiga_use_overlay = mode;

   /* Switching between surface/overlay/TinyGL: drop whatever presenter was
    * attached so the next frame builds the right one. */
   if (old_mode != mode)
      Render_DestroyOverlay(data);

   Render_ResetAccelState();

   if (!enable && Render_AccelAttached())
      Render_DestroyOverlay(data);

   if (!data->FullScreen && win_main)
   {
      ULONG native_width  = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_WIDTH : OVERSCAN_GFX_WIDTH :  uae_get_ntsc() ? DEFAULT_NTSC_WIDTH : DEFAULT_GFX_WIDTH;
      ULONG native_height = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_HEIGHT : OVERSCAN_GFX_HEIGHT :  uae_get_ntsc() ? DEFAULT_NTSC_HEIGHT : DEFAULT_GFX_HEIGHT;

      get(win_main, MUIA_Window_Open, &was_open);

      /* Closing/reopening forces a fresh MUIM_AskMinMax pass.  This is needed
       * when changing from resizable overlay mode to fixed surface mode (and
       * vice versa); merely changing changed_prefs leaves the old Intuition
       * WindowLimits in place.
       */
      if (was_open)
         set(win_main, MUIA_Window_Open, FALSE);

      if (was_open)
      {
         set(win_main, MUIA_Window_Open, TRUE);

         /* When disabling overlay, also collapse an already enlarged window
          * back to the native UAE render size.  Keep the existing border and
          * toolbar contribution by changing only the delta of the render Area.
          */
         if (!enable && data->window)
         {
            LONG target_width = (LONG)data->window->Width + (LONG)native_width - (LONG)_mwidth(obj);
            LONG target_height = (LONG)data->window->Height + (LONG)native_height - (LONG)_mheight(obj);

            if (target_width < 1) target_width = 1;
            if (target_height < 1) target_height = 1;

            ChangeWindowBox(data->window, data->window->LeftEdge, data->window->TopEdge,
                            target_width, target_height);
         }
      }

      return;
   }

   /* Fullscreen is never user-resizable.  Only update the VLayer state. */
   if (mode == RENDER_MODE_OVERLAY && data->Active && !MorphOverlay_HasLayer())
   {
      if (!Render_AttachOverlay(data, obj))
         MorphOverlay_SetFailed(TRUE);
   }
}

/*=*/

// Render MCC

/*=----------------------------- Render_New() --------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_New(struct IClass *cl, Object *obj, struct opSet *msg)
{
   struct RenderData *data;
   debug_print("%s (%d)\n", __func__, __LINE__);

   obj = DoSuperNew(cl, obj,
                    InnerSpacing(0, 0),
                    MUIA_Frame,        MUIV_Frame_None,
                    MUIA_Background,   MUII_WindowBack,
                    MUIA_FillArea,     FALSE,
                    MUIA_DoubleBuffer, uae_get_doublebuffer() ? TRUE : FALSE,
                    TAG_MORE,          msg->ops_AttrList);

   if (!obj)
      return(0);

   data = (struct RenderData *)INST_DATA(cl, obj);

   data->screen = NULL;
   data->ogscreen = NULL;
   data->modeid = 0;
   data->window = NULL;
   data->Active = FALSE;
   data->InitOK = FALSE;
   data->showpointer = TRUE;
   data->FullScreen = FALSE;
   data->DisplayTransition = FALSE;
   data->ToolBar = TRUE;
   data->Iconified = FALSE;
   data->BitMap = NULL;
   data->Buffer = NULL;
   MorphOverlay_MarkBackingDirty();
   data->LiveResize = FALSE;
   data->PixelFormat = -1;
   data->XOffset = 0;
   data->YOffset = 0;
   data->render_state = MUIV_FlushClearScreen;

   data->WinWidth  = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_WIDTH  : OVERSCAN_GFX_WIDTH : uae_get_ntsc() ? DEFAULT_NTSC_WIDTH : DEFAULT_GFX_WIDTH;
   data->WinHeight = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_HEIGHT : OVERSCAN_GFX_HEIGHT : uae_get_ntsc() ? DEFAULT_NTSC_HEIGHT : DEFAULT_GFX_HEIGHT;
   data->ScrWidth  = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_WIDTH  : OVERSCAN_GFX_WIDTH : uae_get_ntsc() ? DEFAULT_NTSC_WIDTH : DEFAULT_GFX_WIDTH;
   data->ScrHeight = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_HEIGHT : OVERSCAN_GFX_HEIGHT : uae_get_ntsc() ? DEFAULT_NTSC_HEIGHT : DEFAULT_GFX_HEIGHT;
   data->Depth = 24;
   data->FSReqWidth = 0;
   data->FSReqHeight = 0;
   data->MouseX = 0;
   data->MouseY = 0;
   data->OldX = 0;
   data->OldY = 0;
   data->LeftEdge = 0;
   /* The first window opens with the area at the display's own size (no
    * saved size yet: Render_ScalingLimits), as with the surface renderer;
    * MUI would otherwise give the overlay and TinyGL renderers the window
    * size of the last run (2026-12-10). */
   data->SavedWidth = data->SavedHeight = 0;
   data->RestorePending = TRUE;
   data->TopEdge = 0;
#ifdef USE_INPUTHANDLER
   data->TriggerTime = 100;
#endif
   return((ULONG)obj);
}
/*=*/

/*=----------------------------- Render_Dispose() ----------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_Dispose(struct IClass *cl, Object *obj, Msg msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   debug_print("%s (%d)\n", __func__, __LINE__);

   data->Active = FALSE;
   Render_DestroyOverlay(data);

   // The below action might need to be moved to the set-dispatcher and called with MUIV_CleanupGraphics

   if (data->Buffer)
   {
      FreeVec(data->Buffer);
      data->Buffer = NULL;
   }

   if (data->BitMap)
   {
      WaitBlit();
      FreeBitMap(data->BitMap);
      data->BitMap = NULL;
   }

   if (data->FullScreen)
   {
      Render_CloseFullscreenScreen(data->screen);
      data->FullScreen = FALSE;
   }

   return(DoSuperMethodA(cl, obj, msg));
}
/*=*/

/*=----------------------------- Render_Set() --------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_Set(struct IClass *cl, Object *obj, struct opSet *msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   struct TagItem *TagList = NULL;
   struct TagItem *tag = NULL;
   struct RastPort *rp = _rp(obj);
   LONG val;
   ULONG poprc;
   int redbits,  greenbits,  bluebits;
   int redshift, greenshift, blueshift;
   int byte_swap = FALSE;
   int pixfmt;
   int found = TRUE;
   int dcnt;
   Object *mstrip = NULL;

   //debug_print("%s (%d)\n", __func__, __LINE__);

   /* The window reopened at the area's old size: make it resizable again
    * (Render_ScalingLimits); MUI keeps the size it has. */
   if (data->RelaxPending && data->Active && !data->FullScreen && !data->RestorePending)
   {
      Object *parent = NULL;

      data->RelaxPending = FALSE;
      get(obj, MUIA_Parent, &parent);
      if (parent)
      {
         DoMethod(parent, MUIM_Group_InitChange);
         DoMethod(parent, MUIM_Group_ExitChange);
      }
   }

   if(msg -> ops_AttrList)
   {
      for(TagList = msg -> ops_AttrList; tag = NextTagItem(&TagList);)
      {
         switch (tag->ti_Tag)
         {
            case MUIA_Render_State :
               data->render_state = tag->ti_Data;

               /* Hardware overlay presentation is not a MUI drawing operation.
                * Calling MUI_Redraw() for every video frame makes the Area's
                * normal background race with the VLayer during live resize,
                * which appears as alternating grey/video flashes.
                */
               if (data->render_state == MUIV_FlushScreenOverlay)
               {
                  Render_FlushOverlayFrame(data, obj);
                  data->render_state = 0;
               }
#ifdef PICASSO96
               else if (data->render_state == MUIV_FlushPicasso && Render_AccelWanted())
               {
                  // The overlay/TinyGL presenters always take the whole frame.
                  p96_present_pending = FALSE;
                  Render_FlushOverlayFrame(data, obj);
               }
               /* Changed RTG lines: an update, not a whole redraw, which
                * MUI starts by filling the object with its background:
                * the lines drawn over it hid that, but not where they leave
                * a 3D picture's area alone (grey bands, The Vague #1). */
               else if (data->render_state == MUIV_FlushPicasso && MorphP96_IsActive())
                  MUI_Redraw(obj_rendermcc, MADF_DRAWUPDATE);
#endif
               else
                  MUI_Redraw(obj_rendermcc, MADF_DRAWOBJECT);
               break;

            case MUIA_Pointer_State :
               if (tag->ti_Data == MUIV_ShowPointer)
               {
                  if (!data->showpointer)
                  {
                     SetWindowPointer(data->window, WA_PointerType, POINTERTYPE_NORMAL, WM_ObtainEvents, TRUE, TAG_DONE);
                     data->showpointer = TRUE;
                  }
               }
               else if (tag->ti_Data == MUIV_HidePointer)
               {
                  if (data->showpointer)
                  {
                     SetWindowPointer(data->window, WA_PointerType, POINTERTYPE_INVISIBLE, WM_ObtainEvents, TRUE, TAG_DONE);
                     data->showpointer = FALSE;
                  }
               }  break;

            case MUIA_Floppy_Hotkey :
               if (tag->ti_Data == MUIV_HKTriggerEjectAll)
               {
                  for (dcnt=0; dcnt < MUIV_HKTriggerEjectAll; dcnt++)
                     strcpy(changed_prefs.df[dcnt], "");

                  SetAttrs(obj_LEDmcc[0], MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_DF0), TAG_DONE);
                  SetAttrs(obj_LEDmcc[1], MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_DF1), TAG_DONE);
                  SetAttrs(obj_LEDmcc[2], MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_DF2), TAG_DONE);
                  SetAttrs(obj_LEDmcc[3], MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_DF3), TAG_DONE);
                  clear_disk_state();
                  set_window_title();
               }
               else
               {
                  Render_SuspendOverlayForUI(data, obj);
                  OpenFileReq(ASL_LOAD_IMAGEFILE, tag->ti_Data);
                  Render_ResumeOverlayAfterUI();
               }
               break;

            case MUIA_Reset_Type :
               if (tag->ti_Data == MUIV_Reset_Menu)
               {
                  if ((mstrip = MenustripObject,
                     Child, MenuObject,
                        Child, MenuitemObject, MUIA_UserData, 1, MUIA_Menuitem_Title, Locale_GetString(MSG_MNU_RESET), End,
                        Child, MenuitemObject, MUIA_UserData, 2, MUIA_Menuitem_Title, Locale_GetString(MSG_MNU_RESET_OCS), End,
                        Child, MenuitemObject, MUIA_UserData, 3, MUIA_Menuitem_Title, Locale_GetString(MSG_MNU_RESET_ECS), End,
                        Child, MenuitemObject, MUIA_UserData, 4, MUIA_Menuitem_Title, Locale_GetString(MSG_MNU_RESET_AGA), End,
                        Child, MenuitemObject, MUIA_UserData, 5, MUIA_Menuitem_Title, Locale_GetString(MSG_MNU_RESET_CUS), End,
                     End,
                  End))
                  {
                     Render_SuspendOverlayForUI(data, obj);
                     poprc = DoMethod(mstrip, MUIM_Menustrip_Popup,btn_reset, 0, _left(btn_reset), _bottom(btn_reset)+1);
                     Render_ResumeOverlayAfterUI();
                     MUI_DisposeObject(mstrip);

                     if (poprc)
                     {

                        switch (poprc)
                        {
                              case 2 : set(but_gen_machine, MUIA_Cycle_Active, UAE_CFGTYPE_OCS); break;
                              case 3 : set(but_gen_machine, MUIA_Cycle_Active, UAE_CFGTYPE_ECS); break;
                              case 4 : set(but_gen_machine, MUIA_Cycle_Active, UAE_CFGTYPE_AGA); break;
                              case 5 : set(but_gen_machine, MUIA_Cycle_Active, UAE_CFGTYPE_CUS); break;
                              default : break;
                        }

                        if (poprc != 1)
                        {
                           kill_filesys_unit(currprefs.mountinfo, 0);
                           kill_filesys_unit(currprefs.mountinfo, 1);
                           free_mountinfo (currprefs.mountinfo);
                           //FirstConfig = TRUE;
                           setup_generic();
                           uae_restarted = TRUE;
                           uae_restart (-1, NULL);
                        }
                        else
                           set(obj_rendermcc, MUIA_Reset_Type, MUIV_Reset_UserSelect);
                     }
                  }
               }
               else if (tag->ti_Data == MUIV_Reset_UserSelect)
               {
                  get(but_gen_resetmode, MUIA_Cycle_Active, &val);
                  uae_reset(val);
                  set_window_title();
               }
               else
                  uae_reset (tag->ti_Data);
                  set_window_title();
               break;

            case MUIA_Renderer_Type :
            {
               /* The toolbar's renderer button: a menu of the three renderers
                * (the current one ticked, those this machine lacks disabled);
                * the choice is applied at once as the settings' "Use" does,
                * and shown in the settings' cycle gadget. */
               LONG mode = (LONG)tag->ti_Data;
               LONG current = currprefs.amiga_use_overlay;

               if (current < RENDER_MODE_SURFACE || current > RENDER_MODE_TINYGL)
                  current = RENDER_MODE_SURFACE;
               if (mode == MUIV_Renderer_Menu)
               {
                  mode = -1;
                  if ((mstrip = MenustripObject,
                     Child, MenuObject,
                        Child, MenuitemObject, MUIA_UserData, 1, MUIA_Menuitem_Title, cyc_list_renderer[RENDER_MODE_SURFACE],
                           MUIA_Menuitem_Checkit, TRUE, MUIA_Menuitem_Checked, current == RENDER_MODE_SURFACE,
                           MUIA_Menuitem_Exclude, 6, End,
                        Child, MenuitemObject, MUIA_UserData, 2, MUIA_Menuitem_Title, cyc_list_renderer[RENDER_MODE_OVERLAY],
                           MUIA_Menuitem_Checkit, TRUE, MUIA_Menuitem_Checked, current == RENDER_MODE_OVERLAY,
                           MUIA_Menuitem_Exclude, 5, MUIA_Menuitem_Enabled, CGXVideoBase != NULL, End,
                        Child, MenuitemObject, MUIA_UserData, 3, MUIA_Menuitem_Title, cyc_list_renderer[RENDER_MODE_TINYGL],
                           MUIA_Menuitem_Checkit, TRUE, MUIA_Menuitem_Checked, current == RENDER_MODE_TINYGL,
                           MUIA_Menuitem_Exclude, 3, MUIA_Menuitem_Enabled, MorphTinyGL_IsAvailable(), End,
                     End,
                  End))
                  {
                     Render_SuspendOverlayForUI(data, obj);
                     poprc = DoMethod(mstrip, MUIM_Menustrip_Popup, btn_renderer, 0, _left(btn_renderer), _bottom(btn_renderer)+1);
                     Render_ResumeOverlayAfterUI();
                     MUI_DisposeObject(mstrip);
                     if (poprc >= 1 && poprc <= 3)
                        mode = (LONG)poprc - 1;
                  }
               }
               if (mode >= RENDER_MODE_SURFACE && mode <= RENDER_MODE_TINYGL && mode != current)
               {
                  nnset(but_gen_renderer, MUIA_Cycle_Active, mode);
                  Render_ApplyOverlayPreference(data, obj, mode);
               }
               break;
            }

            case MUIA_Display_Type :
            {
               struct Screen *old_fullscreen_screen = NULL;

               /* A normal window resize also generates MUIM_Hide/MUIM_Show,
                * so Render_Hide keeps a windowed VLayer attached.  A display
                * mode transition is different: the Intuition Window itself is
                * about to be closed/recreated.  Mark the transition and let
                * Render_Hide tear the VLayer down in the normal MUI order.
                */
               data->DisplayTransition = TRUE;

               /* The VLayer is tied to the Window used by AttachVLayerTags().
                * Tear it down explicitly before rebinding MUI to another
                * Window/Screen.  Do not rely on MUIM_Hide here because the
                * resize workaround deliberately preserves windowed VLayers.
                */
               if (Render_AccelAttached())
               {
                  Render_DestroyOverlay(data);
                  Render_SetAccelFailed(FALSE);
               }

               /* Save window position while the Intuition Window is still
                * valid.  Reading twnd after MUIA_Window_Open=FALSE is a use of
                * a closed Window pointer and can corrupt the return-to-window
                * path.
                */
               if (!data->FullScreen && data->window)
               {
                  data->LeftEdge = data->window->LeftEdge;
                  data->TopEdge = data->window->TopEdge;
                  data->SavedWidth = _mwidth(obj_rendermcc);
                  data->SavedHeight = _mheight(obj_rendermcc);
                  data->SavedSourceWidth = Render_SourceWidth();
                  data->SavedSourceHeight = Render_SourceHeight();
                  data->ogscreen = data->screen;
               }

               set(win_main, MUIA_Window_Open, FALSE);
               data->Active = FALSE;
               data->window = NULL;
               twnd = NULL;

               if (data->FullScreen)
               {

                  old_fullscreen_screen = data->screen;
                  data->screen = data->ogscreen;
                  data->FullScreen = FALSE;
                  /* The area's size from before, if the display still has
                   * the size it had then (overlay and TinyGL renderers: the
                   * surface one has the display's size). */
                  data->RestorePending = changed_prefs.amiga_use_overlay &&
                                         (CGXVideoBase || MorphTinyGL_IsAvailable());

                  SetAttrs(win_main,
                           MUIA_Window_Screen,      data->ogscreen,
                           MUIA_Window_Borderless,  FALSE,
                           MUIA_Window_DragBar,     TRUE,
                           MUIA_Window_CloseGadget, TRUE,
                           MUIA_Window_DepthGadget, TRUE,
                           MUIA_Window_SizeGadget,  TRUE,
                           MUIA_Window_Frontdrop,   FALSE,
                           MUIA_Window_Title,       "MorphUAE",
                           TAG_DONE);

                  /* The MUI window no longer references the custom screen, so
                   * it is now safe to close it.
                   */
                  if (old_fullscreen_screen && old_fullscreen_screen != data->ogscreen)
                     Render_CloseFullscreenScreen(old_fullscreen_screen);

               if (uae_get_toolbar())
                  set(obj_rendermcc, MUIA_Toolbar_Active, MUIV_Toolbar_On);

               }
               else
               {
                  {
                     struct Screen *tmpscreen;

                     // Sized for the RTG resolution while Picasso96 is
                     // active, otherwise for the native display.
                     tmpscreen = Render_OpenFullscreenScreen(data);

                     if (tmpscreen)
                     {
                        data->screen = tmpscreen;
                        data->FullScreen = TRUE;
                        set(obj_rendermcc, MUIA_Toolbar_Active, MUIV_Toolbar_Off);
                        SetAttrs(win_main,
                                 MUIA_Window_Screen,      data->screen,
                                 MUIA_Window_Borderless,  TRUE,
                                 MUIA_Window_DragBar,     FALSE,
                                 MUIA_Window_CloseGadget, FALSE,
                                 MUIA_Window_DepthGadget, FALSE,
                                 MUIA_Window_SizeGadget,  FALSE,
                                 MUIA_Window_Frontdrop,   TRUE,
                                 MUIA_Window_Title,       NULL,
                                 TAG_DONE);
                     }
                  }

                  fscheck = TRUE;
               }

               set(win_main, MUIA_Window_Open, TRUE);
               data->DisplayTransition = FALSE;

               /* MUIM_Show normally refreshes data->window synchronously when
                * the MUI window is reopened.  Guard the pointer nevertheless
                * so a failed reopen cannot dereference the old closed Window.
                */
               if (data->window)
                  SetWindowPointer(data->window, WA_PointerType, (data->FullScreen) ? POINTERTYPE_INVISIBLE : POINTERTYPE_NORMAL, WM_ObtainEvents, TRUE, TAG_DONE);

               if (!data->FullScreen)
               {
                  /* Its size: Render_ScalingLimits (RestorePending). */
                  SetAttrs(win_main, MUIA_Window_LeftEdge, data->LeftEdge, MUIA_Window_TopEdge, data->TopEdge, TAG_DONE);
               }

               set_window_title();
            }  break;

            case MUIA_Toolbar_Active :
            {
               if (tag->ti_Data == MUIV_Toolbar_On)
               {
                  data->ToolBar = TRUE;
                  set(grp_toolbar, MUIA_ShowMe, TRUE);
               }
               else if (tag->ti_Data == MUIV_Toolbar_Off)
               {
                  data->ToolBar = FALSE;
                  set(grp_toolbar, MUIA_ShowMe, FALSE);
               }
               else // MUIV_Toolbar_Toggle
               {
                  if (!data->FullScreen)
                     data->ToolBar = !data->ToolBar;
                  else
                     data->ToolBar = FALSE;

                  set(grp_toolbar, MUIA_ShowMe, data->ToolBar);
                  uae_set_toolbar(data->ToolBar);
               }
            } break;

            case MUIA_IOPort0 :
            {
               if (tag->ti_Data == MUIV_IOPorts_Menu)
               {
                  if ((mstrip = ioport_menu(ioport_selection(changed_prefs.jport0, changed_prefs.jport0_cd32pad))))
                  {
                     poprc = DoMethod(mstrip, MUIM_Menustrip_Popup,btn_ioport0,0,_left(btn_ioport0),_bottom(btn_ioport0)+1);
                     MUI_DisposeObject(mstrip);
                     if (poprc) set(obj_rendermcc, MUIA_IOPort0, poprc);
                  }
               }
               else if (tag->ti_Data == MUIV_IOPorts_Mouse)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port0, 0);
                  set(btn_ioport0, MUIA_Rawimage_Data, gfx_mouse);
               }
               else if (tag->ti_Data == MUIV_IOPorts_Joy0)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port0, 1);
                  set(btn_ioport0, MUIA_Rawimage_Data, gfx_joystick0);
               }
               else if (tag->ti_Data == MUIV_IOPorts_Joy1)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port0, 2);
                  set(btn_ioport0, MUIA_Rawimage_Data, gfx_joystick1);
               }
               else if (tag->ti_Data == MUIV_IOPorts_Key1)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port0, 3);
                  set(btn_ioport0, MUIA_Rawimage_Data, gfx_keyboard1);
               }
               else if (tag->ti_Data == MUIV_IOPorts_Key2)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port0, 4);
                  set(btn_ioport0, MUIA_Rawimage_Data, gfx_keyboard2);
               }
               else if (tag->ti_Data == MUIV_IOPorts_CD32)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port0, 6);
                  set(btn_ioport0, MUIA_Rawimage_Data, gfx_joypad);
               }
               else //(tag->ti_Data == MUIV_IOPorts_Key3)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port0, 5);
                  set(btn_ioport0, MUIA_Rawimage_Data, gfx_keyboard3);
               }
            } break;

            case MUIA_IOPort1 :
            {
               if (tag->ti_Data == MUIV_IOPorts_Menu)
               {
                  if ((mstrip = ioport_menu(ioport_selection(changed_prefs.jport1, changed_prefs.jport1_cd32pad))))
                  {
                     poprc = DoMethod(mstrip, MUIM_Menustrip_Popup,btn_ioport1,0,_left(btn_ioport1),_bottom(btn_ioport1)+1);
                     MUI_DisposeObject(mstrip);
                     if (poprc) set(obj_rendermcc, MUIA_IOPort1, poprc);
                  }
               }
               else if (tag->ti_Data == MUIV_IOPorts_Mouse)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port1, 0);
                  set(btn_ioport1, MUIA_Rawimage_Data, gfx_mouse);
               }
               else if (tag->ti_Data == MUIV_IOPorts_Joy0)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port1, 1);
                  set(btn_ioport1, MUIA_Rawimage_Data, gfx_joystick0);
               }
               else if (tag->ti_Data == MUIV_IOPorts_Joy1)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port1, 2);
                  set(btn_ioport1, MUIA_Rawimage_Data, gfx_joystick1);
               }
               else if (tag->ti_Data == MUIV_IOPorts_Key1)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port1, 3);
                  set(btn_ioport1, MUIA_Rawimage_Data, gfx_keyboard1);
               }
               else if (tag->ti_Data == MUIV_IOPorts_Key2)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port1, 4);
                  set(btn_ioport1, MUIA_Rawimage_Data, gfx_keyboard2);
               }
               else if (tag->ti_Data == MUIV_IOPorts_CD32)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port1, 6);
                  set(btn_ioport1, MUIA_Rawimage_Data, gfx_joypad);
               }
               else // (tag->ti_Data == MUIV_IOPorts_Key2)
               {
                  set(obj_rendermcc, MUIA_Runtime_Port1, 5);
                  set(btn_ioport1, MUIA_Rawimage_Data, gfx_keyboard3);
               }
            } break;

#ifdef USE_SAVESTATE
            case MUIA_Savestate :
               if (tag->ti_Data == MUIV_Savestate_Menu)
               {

                  if ((mstrip = MenustripObject,
                     Child, MenuObject,
                        Child, MenuitemObject, MUIA_UserData, 1, MUIA_Menuitem_Title, Locale_GetString(MSG_BTN_SAVESTATE_LOAD), End,
                        Child, MenuitemObject, MUIA_UserData, 2, MUIA_Menuitem_Title, Locale_GetString(MSG_BTN_SAVESTATE_SAVE), End,
                     End,
                  End))
                  {
                     Render_SuspendOverlayForUI(data, obj);
                     poprc = DoMethod(mstrip, MUIM_Menustrip_Popup,btn_savestate,0,_left(btn_savestate),_bottom(btn_savestate)+1);
                     Render_ResumeOverlayAfterUI();
                     MUI_DisposeObject(mstrip);
                     if (poprc) set(obj_rendermcc, MUIA_Savestate, poprc);
                  }

               }
               else if (tag->ti_Data == MUIV_Savestate_Load)
               {
                  debug_print("%s (%d) - MUIV_Savestate_Load\n", __func__, __LINE__);
                  set(btn_savestate, MUIA_Disabled, TRUE);
                  Render_SuspendOverlayForUI(data, obj);
                  OpenFileReq(ASL_LOAD_SAVESTATE, NULL);
                  Render_ResumeOverlayAfterUI();
                  set(btn_savestate, MUIA_Disabled, FALSE);
               }
               else
               {
                  debug_print("%s (%d) - MUIV_Savestate_Save\n", __func__, __LINE__);
                  set(btn_savestate, MUIA_Disabled, TRUE);
                  Render_SuspendOverlayForUI(data, obj);
                  OpenFileReq(ASL_SAVE_SAVESTATE, NULL);
                  Render_ResumeOverlayAfterUI();
                  set(btn_savestate, MUIA_Disabled, FALSE);
               }  break;
#endif
            case MUIA_Initializing_Gfx :
               if (tag->ti_Data == MUIV_InitGraphics)
               {
                  int bytes_per_row;
                  int bytes_per_pixel;

                  data->InitOK = TRUE;

                  gfxvidinfo.width  = data->WinWidth;  //currprefs.gfx_width_win;
                  gfxvidinfo.height = data->WinHeight; //currprefs.gfx_height_win;

                  if (gfxvidinfo.width < 320)
                     gfxvidinfo.width = 320;

                  if (!currprefs.gfx_correct_aspect && (gfxvidinfo.width < 64))
                     gfxvidinfo.width = 200;

                  gfxvidinfo.width += 7;
                  gfxvidinfo.width &= ~7;

                  data->BitMap = AllocBitMap (gfxvidinfo.width, 1, 8, BMF_CLEAR | BMF_MINPLANES, rp->BitMap);

                  if (!data->BitMap)
                  {
                     write_log ("Unable to allocate BitMap.\n");
                     data->InitOK = FALSE;
                  }

                  bytes_per_row   = GetCyberMapAttr (rp->BitMap, CYBRMATTR_XMOD);
                  bytes_per_pixel = GetCyberMapAttr (rp->BitMap, CYBRMATTR_BPPIX);

                  buffer = AllocVec (bytes_per_row * tmp_gfxinfo->height, MEMF_ANY);

                  if (buffer)
                  {
                     tmp_gfxinfo->bufmem      = buffer;
                     tmp_gfxinfo->pixbytes    = bytes_per_pixel;
                     tmp_gfxinfo->rowbytes    = bytes_per_row;
                     tmp_gfxinfo->flush_line  = flush_line_cgx;
                     tmp_gfxinfo->flush_block = flush_block_cgx;
                  }

                  data->Buffer = buffer;

                  if (!data->Buffer)
                  {
                     write_log ("Unable to allocate off-screen buffer.\n");
                     data->InitOK = FALSE;
                  }

                  gfxvidinfo.flush_clear_screen = flush_clear_screen_gfxlib;
                  gfxvidinfo.flush_screen       = dummy_flush_screen;
                  gfxvidinfo.lockscr            = dummy_lock;
                  gfxvidinfo.unlockscr          = dummy_unlock;


                  if (!gfxvidinfo.bufmem)
                  {
                     write_log ("MUIGFX: Not enough memory for video bufmem.\n");
                     data->InitOK = FALSE;
                  }

                  gfxvidinfo.maxblocklines = MAXBLOCKLINES_MAX;

                  if (!init_colors ())
                  {
                     write_log ("MUIGFX: Failed to init colors.\n");
                     data->InitOK = FALSE;
                  }

                  if (data->InitOK)
                  {
                     reset_drawing ();
                  }

               }
               else if (tag->ti_Data == MUIV_InitColours)
               {

                  pixfmt = GetCyberMapAttr (_rp(obj)->BitMap, (LONG)CYBRMATTR_PIXFMT);
                  data->PixelFormat = pixfmt;
                  data->Depth = GetCyberMapAttr (_rp(obj)->BitMap, (LONG)CYBRMATTR_DEPTH);

                  debug_print("%s (%d) - PixFMT = %d, DEPTH = %d\n", __func__, __LINE__, pixfmt, data->Depth);

                  switch (pixfmt)
                  {
                     case PIXFMT_RGB15PC:
                        byte_swap = TRUE;
                     case PIXFMT_RGB15:
                        redbits  = 5;  greenbits  = 5; bluebits  = 5;
                        redshift = 10; greenshift = 5; blueshift = 0;
                        break;
                     case PIXFMT_RGB16PC:
                        byte_swap = TRUE;
                     case PIXFMT_RGB16:
                        redbits  = 5;  greenbits  = 6;  bluebits  = 5;
                        redshift = 11; greenshift = 5;  blueshift = 0;
                        break;
                     case PIXFMT_RGBA32:
                        redbits  = 8;  greenbits  = 8;  bluebits  = 8;
                        redshift = 24; greenshift = 16; blueshift = 8;
                        break;
                     case PIXFMT_BGRA32: // //RGBA
                        redbits  = 8;  greenbits  = 8;  bluebits  = 8;
                        //redshift = 8;  greenshift = 16; blueshift = 24;
                        redshift = 16;  greenshift = 8; blueshift = 0;
                        break;
                     case PIXFMT_ARGB32:
                        redbits  = 8;  greenbits  = 8;  bluebits  = 8;
                        redshift = 16; greenshift = 8;  blueshift = 0;
                        break;
                     default:
                        redbits  = 0;  greenbits  = 0;  bluebits  = 0;
                        redshift = 0;  greenshift = 0;  blueshift = 0;
                        found = FALSE;
                        break;
                  }

                  if (found)
                  {
                     alloc_colors64k (redbits, greenbits, bluebits, redshift, greenshift, blueshift, 8, 24, 0xff, 0);
                        write_log ("MUIGFX: Using a %d-bit true-colour display.\n", redbits + greenbits + bluebits);
                  }
                  else
                     write_log ("MUIGFX: Unsupported pixel format.\n");
               }  break;

            case MUIA_Cleanup_Gfx :
               if (tag->ti_Data == MUIV_CleanupGraphics)
               {
                  closepseudodevices ();
               }
               else if (tag->ti_Data == MUIV_Iconified)
               {
                  /* Iconification is a real window hide, unlike the temporary
                   * MUIM_Hide/MUIM_Show pairs generated by live resizing.  A
                   * VLayer must not remain attached to an Intuition Window that
                   * MUI is about to iconify/close.  Keeping it here leaves CGXVideo
                   * with a stale Window/RastPort and can lead to invalid accesses.
                   */
                  data->Iconified = TRUE;
                  data->Active = FALSE;
                  if (Render_AccelAttached())
                     Render_DestroyOverlay(data);
                  Render_SetAccelFailed(FALSE);
               }
               else if (tag->ti_Data == MUIV_UnIconified)
               {
                 if (uae_get_state() == UAE_STATE_PAUSED && tmpdata)
                 {
                    MUI_Redraw(obj_rendermcc, MADF_DRAWUPDATE);
                 }
                 data->Iconified = FALSE;
                 Render_SetAccelFailed(FALSE);
               } break;
            case MUIA_Settings_Adjust :
               if (tag->ti_Data == MUIV_Reset_General)
                  reset_tab(ID_BUT_GEN_RESET);
               else if (tag->ti_Data == MUIV_Reset_OCS)
                  reset_tab(ID_BUT_OCS_RESET);
               else if (tag->ti_Data == MUIV_Reset_ECS)
                  reset_tab(ID_BUT_ECS_RESET);
               else if (tag->ti_Data == MUIV_Reset_AGA)
                  reset_tab(ID_BUT_AGA_RESET);
               else if (tag->ti_Data == MUIV_Reset_Custom)
                  reset_tab(ID_BUT_CUS_RESET);
               else if (tag->ti_Data == MUIV_Reset_All)
                  reset_all();
               else if (tag->ti_Data == MUIV_Settings_Use)
               {
                  int numunits = 0;
                  LONG use_overlay;
                  BOOL needs_restart = compare_settings();

                  DoMethod(app, MUIM_Application_Save, MUIV_Application_Save_ENV);
                  setup_generic();
                  use_overlay = changed_prefs.amiga_use_overlay;
                  if (needs_restart)
                     uae_restarted = TRUE;

                  set(win_settings, MUIA_Window_Open, FALSE);
                  Render_ApplyOverlayPreference(data, obj, use_overlay);
                  if (needs_restart)
                     uae_restart (-1, NULL);

                  set_window_title();
               }
               else if (tag->ti_Data == MUIV_Settings_SaveUse)
               {
                  int numunits = 0;
                  LONG use_overlay;
                  BOOL needs_restart = compare_settings();

                  DoMethod(app, MUIM_Application_Save, MUIV_Application_Save_ENV);
                  DoMethod(app, MUIM_Application_Save, MUIV_Application_Save_ENVARC);
                  setup_generic();
                  use_overlay = changed_prefs.amiga_use_overlay;

                  if (needs_restart)
                     uae_restarted = TRUE;

                  set(win_settings, MUIA_Window_Open, FALSE);
                  Render_ApplyOverlayPreference(data, obj, use_overlay);

                  if (needs_restart)
                     uae_restart (-1, NULL);

                  set_window_title();
               }
               else if (tag->ti_Data == MUIV_Settings_Save)
               {
                  LONG overlay_value = 0;

                  /* Save historically does not apply the other machine prefs,
                   * but overlay changes the live presentation/window geometry.
                   * Read and apply this one setting immediately as requested.
                   */
                  get(but_gen_renderer, MUIA_Cycle_Active, &overlay_value);
                  if (overlay_value < RENDER_MODE_SURFACE || overlay_value > RENDER_MODE_TINYGL)
                     overlay_value = RENDER_MODE_SURFACE;
                  changed_prefs.amiga_use_overlay = overlay_value;

                  DoMethod(app, MUIM_Application_Save, MUIV_Application_Save_ENV);
                  DoMethod(app, MUIM_Application_Save, MUIV_Application_Save_ENVARC);
                  set(win_settings, MUIA_Window_Open, FALSE);
                  Render_ApplyOverlayPreference(data, obj, overlay_value);
               }
               else if (tag->ti_Data == MUIV_Settings_Window)
               {
                  fetch_current_settings();
                  set(win_settings, MUIA_Window_Open, TRUE);
               }
               else if (tag->ti_Data == MUIV_Settings_Hardfiles)
                  update_hardfile_gadgets();
               else // MUIV_Settings_Cancel
                  set(win_settings, MUIA_Window_Open, FALSE);
               break;

            case MUIA_Runtime_Port0 :
            {
               LONG tmpp = tag->ti_Data;
               changed_prefs.jport0 = ioport_jsem(tmpp);
               changed_prefs.jport0_cd32pad = ioport_is_cd32pad(tmpp);
               /* The settings' cycle gadget shows the choice too (its entries
                * are in the same order as the selections). */
               if (tmpp >= 0 && tmpp <= 6)
                  nnset(but_gen_joy0, MUIA_Cycle_Active, tmpp);

               inputdevice_updateconfig (&changed_prefs);
            } break;

            case MUIA_Runtime_Port1 :
            {
               LONG tmpp = tag->ti_Data;
               changed_prefs.jport1 = ioport_jsem(tmpp);
               changed_prefs.jport1_cd32pad = ioport_is_cd32pad(tmpp);
               /* The settings' cycle gadget shows the choice too (its entries
                * are in the same order as the selections). */
               if (tmpp >= 0 && tmpp <= 6)
                  nnset(but_gen_joy1, MUIA_Cycle_Active, tmpp);

               inputdevice_updateconfig (&changed_prefs);
            } break;

            case MUIA_Control_UAE :
               if (tag->ti_Data == MUIV_Control_UAE_Toggle)
               {
                  if (uae_get_state() == UAE_STATE_PAUSED)
                  {
                     uae_resume();
                     Render_ResumeOverlayAfterUI();

                     if (tmpdata)
                        FreeVec(tmpdata);

                     tmpdata = NULL;
                     set_window_title();
                  }
                  else
                  {
                     uae_pause();

                     Render_SuspendOverlayForUI(data, obj);

                     tmpdata = AllocVec(_width(obj)*_height(obj)*4, MEMF_ANY);

                     if (tmpdata)
                     {
                        lock = LockIBase(0);
                        ReadPixelArray(tmpdata, 0, 0, _width(obj)*4, _rp(obj), _left(obj), _top(obj), _width(obj), _height(obj), RECTFMT_ARGB);
                        UnlockIBase (lock);
                     }
                     set(win_main, MUIA_Window_Title, Locale_GetString(MSG_EMULATION_PAUSED));
                  }
               }
               else if (tag->ti_Data == MUIV_Control_UAE_Pause)
               {
                  if (data->Active)
                     uae_pause();
                  data->Active = FALSE;

                  Render_SuspendOverlayForUI(data, obj);
                  MUI_Request(NULL, NULL, 0L, Locale_GetString(MSG_REQUESTER_TITLE), Locale_GetString(MSG_REQUESTER_BUTTON), Locale_GetString(MSG_REQUESTER_TEXT));
               }
               else // MUIV_Control_UAE_Resume
               {
                  if (data->Active == FALSE)
                     uae_resume();
                  data->Active = TRUE;
                  Render_ResumeOverlayAfterUI();
               }
               break;
         }
      }
   }
   return(DoSuperMethodA(cl, obj, (Msg) msg));
}
/*=*/

/*=----------------------------- Render_Setup() ------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_Setup(struct IClass *cl, Object *obj, Msg msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);

   debug_print("%s (%d)\n", __func__, __LINE__);

   if (!DoSuperMethodA(cl, obj, msg))
      return(FALSE);

   data->screen = _screen(obj);
   data->window = _window(obj);

   data->ScrWidth  = data->screen->Width;
   data->ScrHeight = data->screen->Height;

#ifdef USE_INPUTHANDLER
   data->ih.ihn_Object  = obj;
   data->ih.ihn_Millis  = data->TriggerTime;
   data->ih.ihn_Method  = MUIM_Mouse_Trigger;
   data->ih.ihn_Flags   = MUIIHNF_TIMER;

   DoMethod(_app(obj),MUIM_Application_AddInputHandler,&data->ih);
#endif

   // IDCMP_DELTAMOVE
   data->eh.ehn_Object = obj;
   data->eh.ehn_Class  = cl;
   data->eh.ehn_Events = IDCMP_MOUSEBUTTONS|IDCMP_RAWKEY|IDCMP_MOUSEMOVE|IDCMP_NEWSIZE|IDCMP_ACTIVEWINDOW|IDCMP_INACTIVEWINDOW|IDCMP_REFRESHWINDOW;
   data->eh.ehn_Flags  = MUI_EHF_GUIMODE; // Check this... React if the object is active or not...

   DoMethod(_win(obj), MUIM_Window_AddEventHandler, &data->eh);




   return(TRUE);
}
/*=*/

/*=----------------------------- Render_Cleanup() ----------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_Cleanup(struct IClass *cl, Object *obj, Msg msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   debug_print("%s (%d)\n", __func__, __LINE__);

   Render_DestroyOverlay(data);
   DoMethod(_win(obj), MUIM_Window_RemEventHandler, &data->eh);

#ifdef USE_INPUTHANDLER
   DoMethod(_app(obj), MUIM_Application_RemInputHandler, &data->ih);
#endif

   return(DoSuperMethodA(cl, obj, (Msg)msg));
}
/*=*/

static ULONG Render_Askminmax(struct IClass *cl, Object *obj, struct MUIP_AskMinMax *msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);

   debug_print("%s (%d) FS = %d\n", __func__, __LINE__, data->FullScreen);

   DoSuperMethodA(cl, obj, (Msg)msg);
   data->screen = _screen(obj);

#ifdef PICASSO96
   if (!data->FullScreen && MorphP96_IsActive())
   {
      LONG p96_width, p96_height;

      Render_P96WindowSize(data, obj, &p96_width, &p96_height);

      if (changed_prefs.amiga_use_overlay && (CGXVideoBase || MorphTinyGL_IsAvailable()))
      {
         /* The accelerated presenters scale, so the window stays resizable. */
         Render_ScalingLimits(data, msg->MinMaxInfo, 160, 120, p96_width, p96_height);
      }
      else
      {
         msg->MinMaxInfo->MinWidth  += p96_width;
         msg->MinMaxInfo->DefWidth  += p96_width;
         msg->MinMaxInfo->MaxWidth  += p96_width;
         msg->MinMaxInfo->MinHeight += p96_height;
         msg->MinMaxInfo->DefHeight += p96_height;
         msg->MinMaxInfo->MaxHeight += p96_height;
      }
      return(0);
   }
#endif

   if (data->FullScreen)
   {
      msg->MinMaxInfo->MinWidth  += data->ScrWidth;
      msg->MinMaxInfo->DefWidth  += data->ScrWidth;
      msg->MinMaxInfo->MinHeight += data->ScrHeight;
      msg->MinMaxInfo->DefHeight += data->ScrHeight;
      msg->MinMaxInfo->MaxWidth  += data->ScrWidth;
      msg->MinMaxInfo->MaxHeight += data->ScrHeight;
   }
   else
   {
      ULONG native_width  = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_WIDTH : OVERSCAN_GFX_WIDTH : uae_get_ntsc() ? DEFAULT_NTSC_WIDTH : DEFAULT_GFX_WIDTH;
      ULONG native_height = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_HEIGHT : OVERSCAN_GFX_HEIGHT : uae_get_ntsc() ? DEFAULT_NTSC_HEIGHT : DEFAULT_GFX_HEIGHT;

      if (changed_prefs.amiga_use_overlay && (CGXVideoBase || MorphTinyGL_IsAvailable()))
      {
         /* Keep the UAE framebuffer at native size. CGXVideo scales the VLayer
          * to the current MUI Area. The size gadget exists for the window from
          * construction time; these Min/Max values decide whether MUI actually
          * permits resizing. Non-overlay mode below remains fixed-size.
          */
         Render_ScalingLimits(data, msg->MinMaxInfo,
                              (native_width  < 160) ? native_width  : 160,
                              (native_height < 120) ? native_height : 120,
                              native_width, native_height);
      }
      else
      {
         msg->MinMaxInfo->MinWidth  += native_width;
         msg->MinMaxInfo->DefWidth  += native_width;
         msg->MinMaxInfo->MinHeight += native_height;
         msg->MinMaxInfo->DefHeight += native_height;
         msg->MinMaxInfo->MaxWidth  += native_width;
         msg->MinMaxInfo->MaxHeight += native_height;
      }
   }

   debug_print("%s (%d) : %d x %d\n", __func__, __LINE__, currprefs.gfx_width_win, currprefs.gfx_height_win);
   debug_print("%s (%d) : %d x %d\n", __func__, __LINE__, data->ScrWidth, data->ScrHeight);

   return(0);
}
/*=*/

/*=----------------------------- Render_Draw() -------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_Draw(struct IClass *cl, Object *obj, struct MUIP_Draw *msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   //debug_print("%s (%d)\n", __func__, __LINE__);

   /* Do not let a fullscreen VLayer remain visible when MorphUAE's custom
    * screen is behind Ambient/another screen.  The fast overlay redraw path
    * returns before the normal render-state switch, so this check has to be
    * done before that early return as well as in the frame-present path.
    */
   if (data->FullScreen && MorphOverlay_HasLayer() &&
       !Render_FullscreenScreenIsActive(data))
   {
      Render_DestroyOverlay(data);
      Render_SetAccelFailed(FALSE);
      return(0);
   }

   /* MUI redraws must not trigger an extra video-buffer flip.  The emulation
    * frame path owns LockVLayer()/SwapVLayerBuffer(); redraw/resize only
    * updates the destination geometry and the black backing area.
    */
   if (MorphOverlay_HasLayer() && currprefs.amiga_use_overlay && !MorphOverlay_IsSuspended() &&
       data->render_state != MUIV_FlushClearScreen &&
       data->render_state != MUIV_ScreenShoot)
   {
      MorphOverlay_MarkBackingDirty();
      Render_UpdateOverlayGeometry(data, obj);
      Render_ClearOverlayBacking(data, obj);
      return(0);
   }

   DoSuperMethodA(cl, obj, (Msg)msg);

   if (data->Active)
   {
#ifdef PICASSO96
      // While the Picasso96 screen is shown, every redraw except a
      // screenshot shows the RTG frame: a partial one when requested by
      // MorphUAE_P96Present(), the full frame when MUI asks for a redraw.
      if (((msg->flags & MADF_DRAWOBJECT) ||
           ((msg->flags & MADF_DRAWUPDATE) && data->render_state == MUIV_FlushPicasso)) &&
          MorphP96_IsActive() && data->render_state != MUIV_ScreenShoot)
      {
         if (data->render_state == MUIV_FlushPicasso && p96_present_pending)
            Render_DrawP96(data, obj, tmp_first_line, tmp_last_line, FALSE);
         else
            Render_DrawP96(data, obj, 0, MorphP96_Height() - 1, TRUE);
         p96_present_pending = FALSE;
         return(0);
      }
#endif
      if ((msg->flags & MADF_DRAWOBJECT)) // Triggered draw update from function
      {
         if (data->render_state == MUIV_FlushClearScreen)
         {
            ULONG area_width = _width(obj);
            ULONG area_height = _height(obj);
            ULONG logo_width = area_width;
            ULONG logo_height;
            LONG logo_left;
            LONG logo_top;

            /* A hardware overlay would cover the normal MUI logo/clear draw. */
            if (MorphOverlay_HasLayer())
            {
               Render_DestroyOverlay(data);
               Render_SetAccelFailed(FALSE);
            }

            /* Keep the 640:512 logo aspect ratio and center it in the render area. */
            logo_height = (logo_width * 512UL) / 640UL;
            if (logo_height > area_height)
            {
               logo_height = area_height;
               logo_width = (logo_height * 640UL) / 512UL;
            }

            logo_left = _left(obj) + ((LONG)area_width - (LONG)logo_width) / 2;
            logo_top = _top(obj) + ((LONG)area_height - (LONG)logo_height) / 2;

            FillPixelArray(_rp(obj), _left(obj), _top(obj), area_width, area_height, 0x00000000);
            ScalePixelArray(gfx_logo, 640, 512, 640 * 4, _rp(obj),
                            logo_left, logo_top, logo_width, logo_height, RECTFMT_ARGB);
         }
         else if (data->render_state == MUIV_FlushLineCGX)
         {
            WritePixelArray(data->Buffer, 0, tmp_line_no, tmp_gfxinfo->rowbytes, _rp(obj), data->XOffset, data->YOffset + tmp_line_no, tmp_gfxinfo->width, 1, RECTFMT_RAW);
         }
         else if (data->render_state == MUIV_FlushBlockCGX)
         {
            if (!data->FullScreen)
               WritePixelArray(data->Buffer, 0, tmp_first_line, tmp_gfxinfo->rowbytes, _rp(obj), data->XOffset, data->YOffset + tmp_first_line, tmp_gfxinfo->width, tmp_last_line - tmp_first_line + 1, RECTFMT_ARGB);
            else
            {
               if (fscheck) // Do this just once on first toggle between window and fullscreen mode...
               {
                  xdiff = data->ScrWidth - data->WinWidth;
                  ydiff = data->ScrHeight - data->WinHeight;
                  xstart = xdiff / 2;
                  ystart = ydiff / 2;
                  fscheck = FALSE;
                  FillPixelArray (_rp(obj), 0, 0, data->ScrWidth, data->ScrHeight, 0x00000000);
               }

               WritePixelArray(data->Buffer, 0, tmp_first_line, tmp_gfxinfo->rowbytes, _rp(obj), xstart+data->XOffset, ystart+data->YOffset + tmp_first_line, tmp_gfxinfo->width, tmp_last_line - tmp_first_line + 1, RECTFMT_ARGB);
            }
         }
         else if (data->render_state == MUIV_ScreenShoot)
         {
            ULONG slock;
            UBYTE *sdata = NULL;
            BPTR dlock = NULL;
            UBYTE sfnme[512];
            char sftmp[64];
            char tdir[512];
            int tlen = 0;

            sfnme[0] = '\0';

            /* ReadPixelArray cannot see pixels produced by a hardware VLayer. */
            if (MorphOverlay_HasLayer())
            {
               Render_DestroyOverlay(data);
               Render_SetAccelFailed(FALSE);
               Render_DrawSurfaceFrame(data, obj);
            }

            sdata = AllocVec(_width(obj)*_height(obj)*4, MEMF_ANY);

            if (sdata)
            {
               slock = LockIBase(0);
               ReadPixelArray(sdata, 0, 0, _width(obj)*4, _rp(obj), _left(obj), _top(obj), _width(obj), _height(obj), RECTFMT_ARGB);
               GetAttr(MUIA_String_Contents, gen_sshotdir_str, (ULONG *)&sshotval);

               strcpy(tdir, sshotval);
               tlen = strlen(tdir);
               if (tlen > 0)
               {
                  if (tdir[tlen-1] == '/')
                     tdir[tlen-1] = '\0';
               }

               dlock = Lock(tdir, SHARED_LOCK);

               if (!dlock)
                  dlock = CreateDir(tdir);

               if (dlock)
               {
                  UnLock(dlock);
                  sprintf(sftmp, "MorphUAE-Screenshoot_%03d.png", sshotcntr++);
                  AddPart(sfnme, sshotval, 80);
                  AddPart(sfnme, sftmp, 80);
                  Save_Reggae(sfnme, sdata, _width(obj), _height(obj), 4);
               }

               UnlockIBase (slock);
               FreeVec(sdata);
               sdata = NULL;
            }
            data->render_state = 0;
         }
         else
            return(0);
      }
      else if ((msg->flags & MADF_DRAWUPDATE))
         if (data->Iconified && tmpdata && _rp(obj))
         {
            WritePixelArray(tmpdata, 0, 0, _width(obj)*4, _rp(obj), _left(obj), _top(obj), _width(obj), _mbottom(obj)-_mtop(obj)+1, RECTFMT_ARGB);
         }

   }
   return(0);
}
/*=*/

/*=----------------------------- Render_InitResize ---------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_InitResize(struct IClass *cl, Object *obj, Msg msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   ULONG result;

   data->LiveResize = TRUE;
   result = DoSuperMethodA(cl, obj, msg);

   if (MorphOverlay_HasLayer())
   {
      MorphOverlay_MarkBackingDirty();
      Render_UpdateOverlayGeometry(data, obj);
      Render_ClearOverlayBacking(data, obj);
   }

   return result;
}
/*=*/

/*=----------------------------- Render_ExitResize ---------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_ExitResize(struct IClass *cl, Object *obj, Msg msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   ULONG result;

   result = DoSuperMethodA(cl, obj, msg);
   data->LiveResize = FALSE;

   if (MorphOverlay_HasLayer())
   {
      MorphOverlay_MarkBackingDirty();
      Render_UpdateOverlayGeometry(data, obj);
      Render_ClearOverlayBacking(data, obj);

      /* Refresh exactly once after live resize has finished. */
      if (data->Active && (data->Buffer || MorphP96_IsActive()))
         Render_PresentOverlay(data, obj);
   }

   return result;
}
/*=*/

/*=----------------------------- Render_Hide ---------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_Hide(struct IClass *cl, Object *obj, Msg msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   ULONG result;
   ULONG app_iconified = FALSE;

   mm_data = NULL;
   mm_obj = NULL;

   /* Iconification must tear down the VLayer.  The persistent-windowed-layer
    * rule below is only for temporary Hide/Show pairs during resizing.  MUI
    * may deliver the application Iconified notify just before or around this
    * method, so check both our cached flag and the application attribute.
    */
   if (app)
      get(app, MUIA_Application_Iconified, &app_iconified);

   if (data->Iconified || app_iconified)
   {
      data->Iconified = TRUE;
      data->Active = FALSE;
      Render_DestroyOverlay(data);
      Render_SetAccelFailed(FALSE);

      result = DoSuperMethodA(cl, obj, (Msg)msg);

      /* Do not retain stale Intuition pointers across iconification. */
      data->window = NULL;
      data->screen = NULL;
      twnd = NULL;
      return result;
   }

   /* MorphOS MUI repeatedly sends MUIM_Hide/MUIM_Show to the render object
    * while the window size gadget is being dragged.  It does not send
    * MUIM_InitResize/MUIM_ExitResize to this class, so LiveResize cannot be
    * used to recognise those temporary hides.
    *
    * A windowed VLayer is attached to the Intuition Window, not to MUI's
    * temporary visibility state.  Keep the same handle and attachment for
    * every windowed Hide.  Real teardown is done by Cleanup/Dispose and the
    * explicit overlay-suspend paths.  Fullscreen keeps the old conservative
    * behaviour because a fullscreen layer must never survive a screen/window
    * transition.
    */
   if (Render_AccelAttached() && currprefs.amiga_use_overlay &&
       !data->FullScreen && !data->DisplayTransition)
   {
      MorphOverlay_MarkBackingDirty();
      result = DoSuperMethodA(cl, obj, (Msg)msg);

      /* Keep frame delivery enabled.  A matching MUIM_Show normally follows
       * immediately during live window resizing; setting Active=FALSE here
       * would unnecessarily stop the VLayer path between the pair.
       */
      data->Active = TRUE;
      return result;
   }

   data->Active = FALSE;
   Render_DestroyOverlay(data);
   return(DoSuperMethodA(cl, obj, (Msg)msg));
}
/*=*/

/*=----------------------------- Render_Show ---------------------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_Show(struct IClass *cl, Object *obj, Msg msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   struct Window *old_window = data->window;
   struct Window *new_window;
   ULONG result;

   /* Let MUI finish showing the Area before reading its committed geometry. */
   result = DoSuperMethodA(cl, obj, (Msg)msg);
   if (!result)
      return(result);

   data->screen = _screen(obj);
   new_window = (struct Window *)_window(obj);
   twnd = data->window = new_window;
   data->Active = TRUE;
   mm_data = data;
   mm_obj = obj;
   data->XOffset = _mleft(obj);
   data->YOffset = _mtop(obj);

   if (data->screen)
   {
      data->ScrWidth = data->screen->Width;
      data->ScrHeight = data->screen->Height;
   }

   /* Back from fullscreen: opened at the area's old size; its limits are
    * lifted at the next Render_Set. */
   if (data->RestorePending)
   {
      data->RestorePending = FALSE;
      data->RelaxPending = TRUE;
   }

   Render_ResetAccelState();

   /* A temporary resize Hide/Show keeps the same Intuition Window.  In that
    * case preserve the existing attached VLayer and only let the normal frame
    * path update its indents.  If MUI really recreated the Window, the old
    * attachment is no longer valid and must be rebuilt.
    */
   if (Render_AccelAttached() && currprefs.amiga_use_overlay && !data->FullScreen)
   {
      if (old_window && new_window && old_window == new_window)
      {
         MorphOverlay_MarkBackingDirty();
         Render_UpdateOverlayGeometry(data, obj);
         return result;
      }

      Render_DestroyOverlay(data);
   }

   /* Do not attach here. MUIM_Show may run before the complete window group
    * has settled its final child geometry. The first completed UAE frame will
    * attach the VLayer with the final render-area indents.
    */
   reset_drawing ();
#ifdef PICASSO96
   data->P96Clear = TRUE;
   MorphP96_InvalidateAll();
#endif

   return(result);
}
/*=*/

/*=----------------------------- Magic mouse helpers -----------------------*
 *                                                                          *
 * Mapping between window coordinates and the native UAE framebuffer, used  *
 * by the virtual mouse driver (absolute_mouse=mousehack) and magic mouse.  *
 *--------------------------------------------------------------------------*/

// Where the framebuffer ends up in the window (window coordinates).

static BOOL Render_DisplayRect(struct RenderData *data, Object *obj, LONG *left, LONG *top, LONG *width, LONG *height)
{
   LONG src_width  = Render_SourceWidth();
   LONG src_height = Render_SourceHeight();
   struct Window *window = data->window;

   if (!window || !obj)
      return FALSE;

#ifdef PICASSO96
   if (MorphP96_IsActive() && !MorphOverlay_HasLayer() && !MorphTinyGL_IsAttached())
   {
      Render_P96Rect(obj, left, top, width, height);
      return TRUE;
   }
#endif

   if (MorphOverlay_HasLayer() || MorphTinyGL_IsAttached())
   {
      /* VLayer / TinyGL: aspect-preserving fit, same as their geometry code */
      LONG area_left, area_top, area_width, area_height;

      if (data->FullScreen)
      {
         area_left   = (LONG)window->BorderLeft;
         area_top    = (LONG)window->BorderTop;
         area_width  = (LONG)window->Width - (LONG)window->BorderLeft - (LONG)window->BorderRight;
         area_height = (LONG)window->Height - (LONG)window->BorderTop - (LONG)window->BorderBottom;
      }
      else
      {
         area_left   = (LONG)_mleft(obj);
         area_top    = (LONG)_mtop(obj);
         area_width  = (LONG)_mwidth(obj);
         area_height = (LONG)_mheight(obj);
      }
      if (area_width < 1 || area_height < 1)
         return FALSE;

      *width  = area_width;
      *height = area_height;
      if (((unsigned long long)area_width * (unsigned long long)src_height) >
          ((unsigned long long)area_height * (unsigned long long)src_width))
      {
         *width = (LONG)(((unsigned long long)area_height * src_width) / src_height);
         if (*width < 1) *width = 1;
      }
      else
      {
         *height = (LONG)(((unsigned long long)area_width * src_height) / src_width);
         if (*height < 1) *height = 1;
      }
      *left = area_left + (area_width - *width) / 2;
      *top  = area_top + (area_height - *height) / 2;
   }
   else
   {
      /* WritePixelArray path: 1:1, centred on the screen in fullscreen */
      *left   = data->XOffset + (data->FullScreen ? xstart : 0);
      *top    = data->YOffset + (data->FullScreen ? ystart : 0);
      *width  = src_width;
      *height = src_height;
   }
   return TRUE;
}

// Feed the host pointer position (window coordinates) to the mouse driver.
static void Render_MagicMouseMove(struct RenderData *data, Object *obj, LONG wx, LONG wy)
{
   LONG left, top, width, height, nx, ny;
   LONG src_width  = Render_SourceWidth();
   LONG src_height = Render_SourceHeight();

   if (currprefs.input_tablet == TABLET_OFF)
      return;
   if (!Render_DisplayRect(data, obj, &left, &top, &width, &height))
      return;

   /* Clamp to the display so the Amiga pointer stops at the edge. */
   if (wx < left) wx = left;
   if (wx >= left + width) wx = left + width - 1;
   if (wy < top) wy = top;
   if (wy >= top + height) wy = top + height - 1;

   nx = ((wx - left) * src_width) / width;
   ny = ((wy - top) * src_height) / height;
   inputdevice_mousehack_position(nx, ny);
}

/* Move the host pointer with an absolute input.device event. */

static void Render_WarpPointer(struct Screen *screen, LONG x, LONG y)
{
   struct MsgPort *port;
   struct IOStdReq *io;
   struct InputEvent ie;
   struct IEPointerPixel pp;

   if (!screen)
      return;
   port = CreateMsgPort();
   if (!port)
      return;
   io = (struct IOStdReq *)CreateIORequest(port, sizeof(struct IOStdReq));
   if (io)
   {
      if (OpenDevice("input.device", 0, (struct IORequest *)io, 0) == 0)
      {
         memset(&ie, 0, sizeof(ie));
         pp.iepp_Screen = screen;
         pp.iepp_Position.X = x;
         pp.iepp_Position.Y = y;
         ie.ie_Class = IECLASS_NEWPOINTERPOS;
         ie.ie_SubClass = IESUBCLASS_PIXEL;
         ie.ie_Code = IECODE_NOBUTTON;
         ie.ie_EventAddress = (APTR)&pp;
         io->io_Command = IND_WRITEEVENT;
         io->io_Data = (APTR)&ie;
         io->io_Length = sizeof(ie);
         DoIO((struct IORequest *)io);
         CloseDevice((struct IORequest *)io);
      }
      DeleteIORequest((struct IORequest *)io);
   }
   DeleteMsgPort(port);
}

// Called by inputdevice.c (magic mouse "mouse edge"): the Amiga pointer is
// stuck at an edge, move the host pointer out of the window at that point.
// x/y are native framebuffer coordinates.

void setmouseactivexy (int x, int y, int dir)
{
   struct RenderData *data = mm_data;
   Object *obj = mm_obj;
   LONG left, top, width, height, wx, wy, cx, cy;
   LONG src_width  = Render_SourceWidth();
   LONG src_height = Render_SourceHeight();
   const LONG diff = 8;

   if (!data || !obj || !data->window || !data->screen || data->FullScreen || data->Iconified)
      return;
   if (!Render_DisplayRect(data, obj, &left, &top, &width, &height))
      return;

   if (x < 0) x = 0;
   if (x >= src_width) x = src_width - 1;
   if (y < 0) y = 0;
   if (y >= src_height) y = src_height - 1;
   wx = left + (x * width) / src_width;
   wy = top + (y * height) / src_height;

   if (dir & 1) wx = _mleft(obj) - diff;
   if (dir & 2) wx = _mright(obj) + diff;
   if (dir & 4) wy = _mtop(obj) - diff;
   if (dir & 8) wy = _mbottom(obj) + diff;
   if (!dir)
   {
      wx = _mleft(obj) + _mwidth(obj) / 2;
      wy = _mtop(obj) + _mheight(obj) / 2;
   }

   Render_WarpPointer(data->screen, data->window->LeftEdge + wx, data->window->TopEdge + wy);

   // Relative tracking continues from where the host pointer is now, using
   // the same clamping as IDCMP_MOUSEMOVE, so the warp does not move the
   // Amiga pointer.

   cx = (wx < _mleft(obj)) ? _mleft(obj) : (wx >= _mright(obj)) ? _mright(obj) : wx;
   cy = (wy < _mtop(obj)) ? _mtop(obj) : (wy >= _mbottom(obj)) ? _mbottom(obj) : wy;
   data->MouseX = cx;
   data->MouseY = cy;
   resyncmousestate_new(cx, cy);
   if (dir)
      set(obj, MUIA_Pointer_State, MUIV_ShowPointer);
}
/*=*/

/*=----------------------------- Render_EventHandler() -----------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_EventHandler(struct IClass *cl, Object *obj, struct MUIP_HandleEvent *msg)
{
   int code, qualifier;
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   #define _between(a,x,b) ((x)>=(a) && (x)<=(b))
   #define _isinobject(x,y) (_between(_mleft(obj),(x),_mright(obj)) && _between(_mtop(obj),(y),_mbottom(obj)))

   /* Sending the custom fullscreen screen behind Ambient does not always
    * produce IDCMP_INACTIVEWINDOW first.  Detach as soon as any event proves
    * that the MorphUAE screen is no longer the frontmost Intuition screen.
    */
   if (data->FullScreen && MorphOverlay_HasLayer() &&
       !Render_FullscreenScreenIsActive(data))
   {
      Render_DestroyOverlay(data);
      Render_SetAccelFailed(FALSE);
   }

   if (msg->imsg)
   {
      code = msg->imsg->Code;
      qualifier = msg->imsg->Qualifier;

      switch(msg->imsg->Class)
      {
         case IDCMP_RAWKEY:
         {
            int keycode = code & 127;
            int state   = code & 128 ? 0 : 1;

            /* Intuition's Amiga+M screen-depth shortcut may move the current
             * screen behind Ambient before we get any useful inactive-window
             * notification.  Remove the hardware plane on key-down, before
             * the screen switch.  This also removes a stale windowed VLayer. */
            if (state && keycode == RAWKEY_M &&
                (qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)) &&
                MorphOverlay_HasLayer())
            {
               Render_DestroyOverlay(data);
               Render_SetAccelFailed(FALSE);
            }

            if ((qualifier & IEQUALIFIER_REPEAT) == 0)
               inputdevice_do_keyboard (keycode, state);

         }  break;

         case IDCMP_MOUSEMOVE:
            Render_MagicMouseMove(data, obj, msg->imsg->MouseX, msg->imsg->MouseY);
            data->MouseX = (msg->imsg->MouseX >= _mleft(obj)) ? (msg->imsg->MouseX < _mright(obj)) ? msg->imsg->MouseX : _mright(obj) : _mleft(obj);
            data->MouseY = (msg->imsg->MouseY >= _mtop(obj)) ? (msg->imsg->MouseY < _mbottom(obj)) ? msg->imsg->MouseY : _mbottom(obj) : _mtop(obj);

#ifndef USE_INPUTHANDLER
            setmousestate_new(data->MouseX, data->MouseY);
#endif
            if (_isinobject(msg->imsg->MouseX, msg->imsg->MouseY))
            {
#ifdef USE_INPUTHANDLER
               data->TriggerTime = 1;
#endif
               // magic_mousecursor=both/host: keep the host pointer visible
               // while the virtual mouse driver tracks it

               if (!data->FullScreen && inputdevice_magicmouse_hostcursor())
                  set(obj_rendermcc, MUIA_Pointer_State, MUIV_ShowPointer);
               else
                  set(obj_rendermcc, MUIA_Pointer_State, MUIV_HidePointer);
            }
            else
            {
#ifdef USE_INPUTHANDLER
               data->TriggerTime = 100;
#endif
               //resyncmousestate_new(data->MouseX, data->MouseY);
               set(obj_rendermcc, MUIA_Pointer_State, MUIV_ShowPointer);
            }

#ifdef USE_INPUTHANDLER
            data->ih.ihn_Millis  = data->TriggerTime;
#endif
            break;

         case IDCMP_MOUSEBUTTONS:
         {
            if (_isinobject(msg->imsg->MouseX, msg->imsg->MouseY))
            {
               switch (code)
               {
                  case SELECTDOWN :
                     setmousebuttonstate (0, 0, 1); break;
                  case SELECTUP :
                     setmousebuttonstate (0, 0, 0); break;
                  case MIDDLEDOWN :
                     setmousebuttonstate (0, 2, 1); break;
                  case MIDDLEUP :
                     setmousebuttonstate (0, 2, 0); break;
                  case MENUDOWN :
                     setmousebuttonstate (0, 1, 1); break;
                  case MENUUP :
                     setmousebuttonstate (0, 1, 0); break;
               }
            }  
         }  break;

         case IDCMP_NEWSIZE:
            /* Keep the existing VLayer handle and attachment.  Change only the
             * destination indents so the currently visible hardware layer can
             * follow the size gadget immediately; MUIM_Draw performs a second
             * guarded update after MUI has finalized the child layout.
             */
            if (MorphOverlay_HasLayer())
            {
               MorphOverlay_MarkBackingDirty();
               Render_UpdateOverlayGeometry(data, obj);
            }
            break;

         case IDCMP_REFRESHWINDOW:
            /* Window movement/exposure can reveal stale pixels in the normal
             * RastPort around the hardware layer.  Clear it once on the next
             * overlay draw/present instead of doing a surface blit every frame.
             */
            if (MorphOverlay_HasLayer())
               MorphOverlay_MarkBackingDirty();
            break;

         case IDCMP_ACTIVEWINDOW:
            /* In windowed mode focus must not control the video backend.
             * Fullscreen is special: after returning from Ambient/another
             * screen, allow the next frame to recreate the detached VLayer.
             */
            Render_SetAccelFailed(FALSE);
            inputdevice_acquire ();
            inputdevice_release_all_keys ();
            break;

         case IDCMP_INACTIVEWINDOW:
            /* Keep the VLayer across ordinary window focus changes, but never
             * leave a fullscreen overlay attached when MorphUAE's custom screen
             * is no longer active/frontmost.
             */
            if (data->FullScreen && MorphOverlay_HasLayer())
            {
               Render_DestroyOverlay(data);
               Render_SetAccelFailed(FALSE);
            }
            inputdevice_unacquire ();
            break;

         default :
            //debug_print("%s (%d) - Unknown event class: %x\n", __func__, __LINE__, msg->imsg->Class);
            break;
      }
   }
   return 0;
}
/*=*/

#ifdef USE_INPUTHANDLER
/*=----------------------------- Render_MouseTrigger() -----------------------*
 *                                                                            *
 *----------------------------------------------------------------------------*/
static ULONG Render_MouseTrigger(struct IClass *cl, Object *obj, Msg msg)
{
   struct RenderData *data = (struct RenderData *)INST_DATA(cl, obj);
   setmousestate_new(data->MouseX, data->MouseY);
   //debug_print("%s (%d) - MouseX = %d ; MouseY = %d\n", __func__, __LINE__, data->MouseX, data->MouseY);
}
#endif

/*=*/

DISPATCHER(Render)
{
   switch (msg->MethodID)
   {
      case OM_NEW             : return Render_New          (cl, obj, (APTR)msg); break;
      case OM_DISPOSE         : return Render_Dispose      (cl, obj, (APTR)msg); break;
      case OM_SET             : return Render_Set          (cl, obj, (APTR)msg); break;
      case MUIM_Setup         : return Render_Setup        (cl, obj, (APTR)msg); break;
      case MUIM_Cleanup       : return Render_Cleanup      (cl, obj, (APTR)msg); break;
      case MUIM_AskMinMax     : return Render_Askminmax    (cl, obj, (APTR)msg); break;
      case MUIM_Draw          : return Render_Draw         (cl, obj, (APTR)msg); break;
#ifdef MUIM_InitResize
      case MUIM_InitResize    : return Render_InitResize   (cl, obj, (APTR)msg); break;
#endif
#ifdef MUIM_ExitResize
      case MUIM_ExitResize    : return Render_ExitResize   (cl, obj, (APTR)msg); break;
#endif
      case MUIM_Show          : return Render_Show         (cl, obj, (APTR)msg); break;
      case MUIM_Hide          : return Render_Hide         (cl, obj, (APTR)msg); break;
      case MUIM_HandleEvent   : return Render_EventHandler (cl, obj, (APTR)msg); break;
#ifdef USE_INPUTHANDLER
      case MUIM_Mouse_Trigger : return Render_MouseTrigger (cl, obj, (APTR)msg); break;
#endif
   }

   return DoSuperMethodA(cl, obj, msg);
}
DISPATCHER_END

void Cleanup_Render(struct MUI_CustomClass *mcc)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   if (mcc) MUI_DeleteCustomClass(mcc);
   mcc = NULL;
}

struct MUI_CustomClass *Init_Render(void)
{
   struct MUI_CustomClass *mcc = NULL;
   debug_print("%s (%d)\n", __func__, __LINE__);
   mcc = MUI_CreateCustomClass(NULL, MUIC_Area, NULL, sizeof(struct RenderData), DISPATCHER_REF(Render));
   return(mcc);
}

void update_led_status(int led, int on)
{
   //debug_print("%s (%d) - LED-Value = %d\n", __func__, __LINE__, on);

   set(obj_LEDmcc[led-1], MUIA_LED_Colour, (on) ? (on==1 ? MUIV_LED_Colour_Green : MUIV_LED_Colour_Red) :  get_disk_state(led-1) ? ((uae_get_cfgtype() == UAE_CFGTYPE_OCS) ? MUIV_LED_Colour_Blue1x : MUIV_LED_Colour_Blue2x) : MUIV_LED_Colour_Off);

}

/****************************************************************************/

extern void initpseudodevices(void);
extern void closepseudodevices(void);
extern int ievent_alive;


/*
 * Dummy buffer locking methods
 */
static int dummy_lock (struct vidbuf_description *gfxinfo)
{
   return 1;
}

static void dummy_unlock (struct vidbuf_description *gfxinfo)
{
}

static void dummy_flush_screen (struct vidbuf_description *gfxinfo, int first_line, int last_line)
{
   /* flush_screen() is called once after all changed blocks of a frame.
    * This is the correct place to swap the double-buffered hardware overlay.
    */
#ifdef PICASSO96
   if (MorphP96_IsActive())
      return;
#endif
   if (Render_AccelWanted())
   {
      tmp_gfxinfo = gfxinfo;
      set(obj_rendermcc, MUIA_Render_State, MUIV_FlushScreenOverlay);
   }
}

static void flush_line_cgx (struct vidbuf_description *gfxinfo, int line_no)
{
   debug_print("%s (%d)\n", __func__, __LINE__);

   /* Do not paint the same frame to the normal MUI surface while the
    * hardware overlay path is requested.  The VLayer scales by itself; if
    * attaching/presenting it fails, MorphOverlay_IsFailed() is set and subsequent
    * flushes fall back to the surface path.
    */
   if (MorphOverlay_IsActive() || MorphTinyGL_IsAttached() || Render_AccelWanted())
      return;
#ifdef PICASSO96
   if (MorphP96_IsActive())
      return;
#endif

   tmp_gfxinfo = gfxinfo;
   tmp_line_no = line_no;

   set(obj_rendermcc, MUIA_Render_State, MUIV_FlushLineCGX);
}

static void flush_block_cgx (struct vidbuf_description *gfxinfo, int first_line, int last_line)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);

   if (MorphOverlay_IsActive() || MorphTinyGL_IsAttached() || Render_AccelWanted())
      return;
#ifdef PICASSO96
   if (MorphP96_IsActive())
      return;
#endif

   tmp_gfxinfo = gfxinfo;
   tmp_first_line = first_line;
   tmp_last_line = last_line;

   set(obj_rendermcc, MUIA_Render_State, MUIV_FlushBlockCGX);
}

static void flush_clear_screen_gfxlib (struct vidbuf_description *gfxinfo)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   tmp_gfxinfo = gfxinfo;

   set(obj_rendermcc, MUIA_Render_State, MUIV_FlushClearScreen);
}


/****************************************************************************/

static int init_colors (void)
{
   int success = TRUE;  // This really doesn't do anything... TODO...
   //debug_print("%s (%d)\n", __func__, __LINE__);
   set(obj_rendermcc, MUIA_Initializing_Gfx, MUIV_InitColours);
   return success;
}

/****************************************************************************/

static int mui_setup_window(void)
{
   debug_print("%s (%d)\n", __func__, __LINE__);

   app = ApplicationObject,MUIA_Application_Title          , "MorphUAE",
                           MUIA_Application_Version        , MVERSTAG,
                           MUIA_Application_Copyright      , "OnyxSoft",
                           MUIA_Application_Author         , "Stefan Blixth",
                           MUIA_Application_Description    , Locale_GetString(MSG_APPLICATION_DESCRIPTION),
                           MUIA_Application_Base           , "MorphUAE",
                           MUIA_Application_DiskObject     , morphuae_icon,
                           MUIA_Application_HelpFile       , "PROGDIR:MorphUAE.guide",
                           MUIA_Application_SingleTask     , TRUE,
                           MUIA_Application_UseCommodities , TRUE,

                           SubWindow, win_main = WindowObject,
                              MUIA_Frame,                 MUIV_Frame_None,
                              MUIA_Window_Borderless,     FALSE,
                              MUIA_Window_CloseGadget,    TRUE,
                              MUIA_Window_DepthGadget,    TRUE,
                              MUIA_Window_SizeGadget,     TRUE,
                              MUIA_Window_DragBar,        TRUE,
                              MUIA_Window_Title,          "MorphUAE",
                              MUIA_Window_ID,             MAKE_ID('M','U','A','E'),
                              MUIA_Window_AppWindow,      TRUE,
                              MUIA_Window_DisableKeys,    MUIKEYF_WINDOW_CLOSE,

                              WindowContents, VGroup,

                                 Child, obj_rendermcc = NewObject(render_mcc->mcc_Class, NULL, NoFrame, MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0, MUIA_Background, MUII_WindowBack, TAG_DONE),
                                 Child, grp_toolbar = HGroup, NoFrame,
                                    MUIA_InnerTop, 1,
                                    MUIA_InnerLeft, 2,
                                    MUIA_InnerRight, 2,
                                    MUIA_InnerBottom, 2,
                                    Child, btn_settings = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_SETTINGS),
                                       MUIA_Rawimage_Data, gfx_tools,
                                    End,

                                    Child, btn_reset = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_RESET),
                                       MUIA_Rawimage_Data, gfx_clockwise,
                                    End,

                                    Child, btn_fullscreen = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_FULLSCREEN),
                                       MUIA_Rawimage_Data, gfx_fullscreen,
                                    End,

                                    Child, btn_renderer = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_RENDERER),
                                       MUIA_Rawimage_Data, gfx_renderer,
                                    End,

                                    Child, btn_camera = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_SCREENSHOT),
                                       MUIA_Rawimage_Data, gfx_camera,
                                    End,

                                    Child, btn_pauseresume = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_PAUSERESUME),
                                       MUIA_Rawimage_Data, gfx_resume,
                                    End,

                                    Child, btn_about = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_ABOUT),
                                       MUIA_Rawimage_Data, gfx_about,
                                    End,

                                    Child, HVSpace,
                                    //Child, Label1("0 "),
                                    Child, btn_ioport0 = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_IOPORT0),
                                       MUIA_Rawimage_Data, gfx_mouse,
                                    End,
                                    Child, btn_ioport1 = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_IOPORT1),
                                       MUIA_Rawimage_Data, gfx_joystick1,
                                    End,

                                    Child, HVSpace,
#ifdef USE_SAVESTATE
                                    Child, btn_savestate = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_SAVESTATE),
                                       MUIA_Rawimage_Data, gfx_restore,
                                    End,
#endif
                                    Child, btn_eject = RawimageObject,
                                       MUIA_DoubleBuffer, 0,
                                       MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                                       MUIA_Frame, MUIV_Frame_Button,
                                       MUIA_InputMode, MUIV_InputMode_RelVerify,
                                       MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_EJECT),
                                       MUIA_Rawimage_Data, gfx_eject,
                                    End,
                                    Child, obj_LEDmcc[0] = NewObject(LED_mcc[0]->mcc_Class, NULL, MUIA_Frame, MUIV_Frame_Button, MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0, MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_DF0), TAG_DONE),
                                    Child, obj_LEDmcc[1] = NewObject(LED_mcc[1]->mcc_Class, NULL, MUIA_Frame, MUIV_Frame_Button, MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0, MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_DF1), TAG_DONE),
                                    Child, obj_LEDmcc[2] = NewObject(LED_mcc[2]->mcc_Class, NULL, MUIA_Frame, MUIV_Frame_Button, MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0, MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_DF2), TAG_DONE),
                                    Child, obj_LEDmcc[3] = NewObject(LED_mcc[3]->mcc_Class, NULL, MUIA_Frame, MUIV_Frame_Button, MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0, MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_DF3), TAG_DONE),
                                 End,
                              End,
                           End,

                           SubWindow, win_about = WindowObject,
                              MUIA_Frame,                 MUIV_Frame_Window,
                              MUIA_Window_Borderless,     FALSE,
                              MUIA_Window_CloseGadget,    TRUE,
                              MUIA_Window_DepthGadget,    TRUE,
                              MUIA_Window_SizeGadget,     TRUE,
                              MUIA_Window_DragBar,        TRUE,
                              MUIA_Window_Title,          Locale_GetString(MSG_ABOUT_WINDOWTITLE),
                              MUIA_Window_ID,             MAKE_ID('A','U','A','E'),
                              MUIA_Window_AppWindow,      FALSE,

                              WindowContents, VGroup,
                                 Child, HVSpace,
                                 Child, RawimageObject,
                                    MUIA_DoubleBuffer, 0,
                                    MUIA_Frame, MUIV_Frame_None,
                                    MUIA_Rawimage_Data, small_logo,
                                 End,
                                 Child, TextObject, NoFrame,
                                    MUIA_Text_PreParse, "\33c \33b",
                                    MUIA_Text_Contents, ABOUTSTR,
                                 End,
                                 Child, TextObject, NoFrame,
                                    MUIA_Text_PreParse, "\33n \33c",
                                    MUIA_Text_Contents, Locale_GetString(MSG_ABOUTSTR),
                                 End,
                                 Child, VSpace(0),
                                 Child, TextObject, NoFrame,
                                    MUIA_Text_PreParse, "\33c",
                                    MUIA_Text_Contents, Locale_GetString(MSG_ABOUT_COPYRIGHT),
                                 End,
                              End,
                           End,

                           SubWindow, win_settings = WindowObject,
                              MUIA_Frame,                 MUIV_Frame_Window,
                              MUIA_Window_Borderless,     FALSE,
                              MUIA_Window_CloseGadget,    TRUE,
                              MUIA_Window_DepthGadget,    TRUE,
                              MUIA_Window_SizeGadget,     TRUE,
                              MUIA_Window_DragBar,        TRUE,
                              MUIA_Window_Title,          Locale_GetString(MSG_SETTINGS_WINDOWTITLE),
                              MUIA_Window_ID,             MAKE_ID('S','U','A','E'),
                              MUIA_Window_AppWindow,      FALSE,

                              WindowContents, HGroup, NoFrame,

                               Child, VGroup, NoFrame,
                                  InnerSpacing(0, 0),
                                  Child, RegisterGroup(Pages),
                                     MUIA_Register_Frame, TRUE,

                                     Child, VGroup,  // General Tab
                                        Child, ColGroup(2),
                                           Child, but_gen_reset = TextObject, ButtonFrame,
                                              MUIA_Background, MUII_ButtonBack,
                                              MUIA_Weight, 0,
                                              MUIA_Text_PreParse, "\33c",
                                              MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_RESETTODEFAULT),
                                              MUIA_InputMode, MUIV_InputMode_RelVerify,
                                           End,
                                           Child, HSpace(0),
                                           Child, Label1(" "),
                                           Child, Label1(" "),
                                           Child, Label1(Locale_GetString(MSG_SETTINGS_MACHINETYPE)), Child, but_gen_machine = CycleObject, MUIA_Cycle_Entries, cyc_gen_machine, MUIA_ObjectID, ID_PRFS_GEN_MACHINE, MUIA_UserData, ID_PRFS_GEN_MACHINE, End,
                                           Child, Label1(" "),
                                           Child, Label1(" "),
                                        End,

                                        Child, RegisterGroup(SubPagesGen),
                                           MUIA_Register_Frame, TRUE,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Sound Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_SOUNDOUTPUT)), Child, but_gen_sound = CycleObject, MUIA_Cycle_Entries, cyc_list_sndout, MUIA_ObjectID, ID_PRFS_GEN_SOUND, MUIA_UserData, ID_PRFS_GEN_SOUND, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_SOUNDCHANNELS)), Child, but_gen_channels = CycleObject, MUIA_Cycle_Entries, cyc_list_sndchan, MUIA_ObjectID, ID_PRFS_GEN_CHANNELS, MUIA_UserData, ID_PRFS_GEN_CHANNELS, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_SOUNDFREQ)), Child, but_gen_frequency = CycleObject, MUIA_Cycle_Entries, cyc_gen_frequency, MUIA_ObjectID, ID_PRFS_GEN_FREQUENCY, MUIA_UserData, ID_PRFS_GEN_FREQUENCY, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_LATENCY)), Child, but_gen_latency = CycleObject, MUIA_Cycle_Entries, cyc_gen_latency, MUIA_ObjectID, ID_PRFS_GEN_LATENCY, MUIA_UserData, ID_PRFS_GEN_LATENCY, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // I/O Devices Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_IOJOY0)), Child, but_gen_joy0 = CycleObject, MUIA_Cycle_Entries, cyc_list_jport, MUIA_ObjectID, ID_PRFS_GEN_JOY0, MUIA_UserData, ID_PRFS_GEN_JOY0, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_IOJOY1)), Child, but_gen_joy1 = CycleObject, MUIA_Cycle_Entries, cyc_list_jport, MUIA_ObjectID, ID_PRFS_GEN_JOY1, MUIA_UserData, ID_PRFS_GEN_JOY1, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_IOFLOPPYNUM)), Child, but_gen_floppynum = CycleObject, MUIA_Cycle_Entries, cyc_list_floppynum, MUIA_ObjectID, ID_PRFS_GEN_FLOPPYNUM, MUIA_UserData, ID_PRFS_GEN_FLOPPYNUM, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_IOFLOPPY)), Child, but_gen_floppyspd = CycleObject, MUIA_Cycle_Entries, cyc_list_floppy, MUIA_ObjectID, ID_PRFS_GEN_FLOPPY, MUIA_UserData, ID_PRFS_GEN_FLOPPY, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_IOKEYBOARD)), Child, but_gen_language = CycleObject, MUIA_Cycle_Entries, cyc_list_keys, MUIA_ObjectID, ID_PRFS_GEN_LANGUAGE, MUIA_UserData, ID_PRFS_GEN_LANGUAGE, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Graphics Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_GFXBLITS)), Child, but_gen_blitter = CycleObject, MUIA_Cycle_Entries, cyc_list_blits, MUIA_ObjectID, ID_PRFS_GEN_BLITTER, MUIA_UserData, ID_PRFS_GEN_BLITTER, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_GFXSPRITE)), Child, but_gen_sprite = CycleObject, MUIA_Cycle_Entries, cyc_list_sprites, MUIA_ObjectID, ID_PRFS_GEN_SPRITE, MUIA_UserData, ID_PRFS_GEN_SPRITE, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_GFXFRAMES)), Child, but_gen_framerate = CycleObject, MUIA_Cycle_Entries, cyc_list_frames, MUIA_ObjectID, ID_PRFS_GEN_FRAMERATE, MUIA_UserData, ID_PRFS_GEN_FRAMERATE, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_RENDER)), Child, but_gen_renderer = CycleObject, MUIA_Cycle_Entries, cyc_list_renderer, MUIA_ObjectID, ID_PRFS_GEN_RENDERER, MUIA_UserData, ID_PRFS_GEN_RENDERER, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Misc Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_RESETTYPE)), Child, but_gen_resetmode = CycleObject, MUIA_Cycle_Entries, cyc_list_reset, MUIA_ObjectID, ID_PRFS_GEN_RESETMODE, MUIA_UserData, ID_PRFS_GEN_RESETMODE, End,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_SSHOT),'v'),
                                                 Child, HGroup,
                                                    Child, gen_sshotdir = PopaslObject,
                                                       MUIA_Popstring_String, gen_sshotdir_str = MyKeyString("Ram:", 1023, NULL, ID_PRFS_GEN_SSHOTDIR, 100),
                                                       MUIA_Popstring_Button, PopButton(MUII_PopDrawer),
                                                       MUIA_Disabled, FALSE,
                                                       ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_SSHOTPATH),
                                                    End,
                                                 End,
                                                 //Child, Label1(Locale_GetString(MSG_SETTINGS_IOMAGICMOUSE)), Child, but_gen_magicmouse = CycleObject, MUIA_Cycle_Entries, cyc_list_magicmouse, MUIA_ObjectID, ID_PRFS_GEN_MAGICMOUSE, MUIA_UserData, ID_PRFS_GEN_MAGICMOUSE, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_IOMAGICMOUSE)),
                                                 Child, HGroup,
                                                    Child, chk_gen_magicmouse = MUICreateCheckbox(FALSE, ID_PRFS_GEN_MAGICMOUSE),
                                                    Child, but_gen_magiccursor = CycleObject, MUIA_Cycle_Entries, cyc_list_magiccursor, MUIA_Disabled, TRUE, MUIA_ObjectID, ID_PRFS_GEN_MAGICCURSOR, MUIA_UserData, ID_PRFS_GEN_MAGICCURSOR, End,
                                                 End,
//                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_BSDSOCKET)),
//                                                 Child, HGroup,
//                                                    Child, chk_gen_bsdsocket = MUICreateCheckbox(FALSE, ID_PRFS_GEN_BSDSOCKET),
//                                                    Child, HSpace(0),
//                                                    MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_BSDSOCKET),
//                                                 End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                        End,
                                     End,
                                     Child, VGroup,  // OCS Tab
                                        Child, ColGroup(2),
                                           Child, but_ocs_reset = TextObject, ButtonFrame,
                                              MUIA_Background, MUII_ButtonBack,
                                              MUIA_Weight, 0,
                                              MUIA_Text_PreParse, "\33c",
                                              MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_RESETTODEFAULT),
                                              MUIA_InputMode, MUIV_InputMode_RelVerify,
                                           End,
                                           Child, HSpace(0),
                                           Child, Label1(" "),
                                           Child, Label1(" "),
                                        End,
                                        Child, RegisterGroup(SubPagesOCS),
                                           MUIA_Register_Frame, TRUE,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Kickstarts Page...
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_KICKFILE),'f'),
                                                 Child, cyc_ocs_kickstart = PopaslObject,
                                                    MUIA_Popstring_String, ocs_kickstart_str = MyKeyString("PROGDIR:Kickstarts/Kick1.rom", 1023, NULL, ID_PRFS_OCS_KICKSTART, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_KICKFILEASL),
                                                 End,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_KICKKEYFILE),'k'),
                                                 Child, cyc_ocs_kickstartkey = PopaslObject,
                                                    MUIA_Popstring_String, ocs_kickstartkey_str = MyKeyString("PROGDIR:Kickstarts/rom.key", 1023, NULL, ID_PRFS_OCS_KICKSTARTKEY, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_KICKKEYFILEASL),
                                                 End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Memory Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_CHIPMEM)), Child, but_ocs_chipmem = CycleObject, MUIA_Cycle_Entries, cyc_ocs_chipmem, MUIA_ObjectID, ID_PRFS_OCS_CHIPMEM, MUIA_UserData, ID_PRFS_OCS_CHIPMEM, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_FASTMEM)), Child, but_ocs_fastmem = CycleObject, MUIA_Cycle_Entries, cyc_ocs_fastmem, MUIA_ObjectID, ID_PRFS_OCS_FASTMEM, MUIA_UserData, ID_PRFS_OCS_FASTMEM,  End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // CPU Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_CPUSPEED)), Child, but_ocs_speed = CycleObject, MUIA_Cycle_Entries, cyc_list_speed, MUIA_ObjectID, ID_PRFS_OCS_SPEED, MUIA_UserData, ID_PRFS_OCS_SPEED, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                        End,
                                     End,
                                     Child, VGroup,  // ECS Tab
                                        Child, ColGroup(2),
                                           Child, but_ecs_reset = TextObject, ButtonFrame,
                                              MUIA_Background, MUII_ButtonBack,
                                              MUIA_Weight, 0,
                                              MUIA_Text_PreParse, "\33c",
                                              MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_RESETTODEFAULT),
                                              MUIA_InputMode, MUIV_InputMode_RelVerify,
                                           End,
                                           Child, HSpace(0),
                                           Child, Label1(" "),
                                           Child, Label1(" "),
                                        End,
                                        Child, RegisterGroup(SubPagesECS),
                                           MUIA_Register_Frame, TRUE,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Kickstart Page...
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_KICKFILE),'f'),
                                                 Child, cyc_ecs_kickstart = PopaslObject,
                                                    MUIA_Popstring_String, ecs_kickstart_str = MyKeyString("PROGDIR:Kickstarts/Kick2.rom", 1023, NULL, ID_PRFS_ECS_KICKSTART, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_KICKFILEASL),
                                                 End,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_KICKKEYFILE),'k'),
                                                 Child, cyc_ecs_kickstartkey = PopaslObject,
                                                    MUIA_Popstring_String, ecs_kickstartkey_str = MyKeyString("PROGDIR:Kickstarts/rom.key", 1023, NULL, ID_PRFS_ECS_KICKSTARTKEY, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_KICKKEYFILEASL),
                                                 End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Memory Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_CHIPMEM)), Child, but_ecs_chipmem = CycleObject, MUIA_Cycle_Entries, cyc_ecs_chipmem, MUIA_ObjectID, ID_PRFS_ECS_CHIPMEM, MUIA_UserData, ID_PRFS_ECS_CHIPMEM, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_FASTMEM)), Child, but_ecs_fastmem = CycleObject, MUIA_Cycle_Entries, cyc_ecs_fastmem, MUIA_ObjectID, ID_PRFS_ECS_FASTMEM, MUIA_UserData, ID_PRFS_ECS_FASTMEM, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Chipset Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_ECSMODE)), Child, but_ecs_mode = CycleObject, MUIA_Cycle_Entries, cyc_ecs_mode, MUIA_ObjectID, ID_PRFS_ECS_MODE, MUIA_UserData, ID_PRFS_ECS_MODE, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // CPU Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_CPUSPEED)), Child, but_ecs_speed = CycleObject, MUIA_Cycle_Entries, cyc_list_speed, MUIA_ObjectID, ID_PRFS_ECS_SPEED, MUIA_UserData, ID_PRFS_ECS_SPEED, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                        End,
                                     End,
                                     Child, VGroup,  // AGA Tab
                                        Child, ColGroup(2),
                                           Child, but_aga_reset = TextObject, ButtonFrame,
                                              MUIA_Background, MUII_ButtonBack,
                                              MUIA_Weight, 0,
                                              MUIA_Text_PreParse, "\33c",
                                              MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_RESETTODEFAULT),
                                              MUIA_InputMode, MUIV_InputMode_RelVerify,
                                           End,
                                           Child, HSpace(0),
                                           Child, Label1(" "),
                                           Child, Label1(" "),
                                        End,
                                        Child, RegisterGroup(SubPagesAGA),
                                           MUIA_Register_Frame, TRUE,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Kickstart Page...
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_KICKFILE),'f'),
                                                 Child, cyc_aga_kickstart = PopaslObject,
                                                    MUIA_Popstring_String, aga_kickstart_str = MyKeyString("PROGDIR:Kickstarts/Kick3.rom", 1023, NULL, ID_PRFS_AGA_KICKSTART, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_KICKFILEASL),
                                                 End,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_KICKKEYFILE),'k'),
                                                 Child, cyc_aga_kickstartkey = PopaslObject,
                                                    MUIA_Popstring_String, aga_kickstartkey_str = MyKeyString("PROGDIR:Kickstarts/rom.key", 1023, NULL, ID_PRFS_AGA_KICKSTARTKEY, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_KICKKEYFILEASL),
                                                 End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Memory Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_FASTMEM)), Child, but_aga_fastmem = CycleObject, MUIA_Cycle_Entries, cyc_aga_fastmem, MUIA_ObjectID, ID_PRFS_AGA_FASTMEM, MUIA_UserData, ID_PRFS_AGA_FASTMEM, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // CPU Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_CPUSPEED)), Child, but_aga_speed = CycleObject, MUIA_Cycle_Entries, cyc_list_speed, MUIA_ObjectID, ID_PRFS_AGA_SPEED, MUIA_UserData, ID_PRFS_AGA_SPEED, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                        End,
                                     End,
                                     Child, VGroup,
                                        Child, ColGroup(2),
                                           Child, but_cus_reset = TextObject, ButtonFrame,
                                              MUIA_Background, MUII_ButtonBack,
                                              MUIA_Weight, 0,
                                              MUIA_Text_PreParse, "\33c",
                                              MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_RESETTODEFAULT),
                                              MUIA_InputMode, MUIV_InputMode_RelVerify,
                                           End,
                                           Child, HSpace(0),
                                           Child, Label1(" "),
                                           Child, Label1(" "),
                                        End,
                                        Child, RegisterGroup(SubPagesCUS),
                                           MUIA_Register_Frame, TRUE,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Kickstart Page...
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_KICKFILE),'f'),
                                                 Child, cyc_cus_kickstart = PopaslObject,
                                                    MUIA_Popstring_String, cus_kickstart_str = MyKeyString("PROGDIR:Kickstarts/Kick3.rom", 1023, NULL, ID_PRFS_CUS_KICKSTART, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_KICKFILEASL),
                                                 End,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_KICKKEYFILE),'k'),
                                                 Child, cyc_cus_kickstartkey = PopaslObject,
                                                    MUIA_Popstring_String, cus_kickstartkey_str = MyKeyString("PROGDIR:Kickstarts/rom.key", 1023, NULL, ID_PRFS_CUS_KICKSTARTKEY, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_KICKKEYFILEASL),
                                                 End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Memory Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_CHIPMEM)), Child, but_cus_chipmem = CycleObject, MUIA_Cycle_Entries, cyc_cus_chipmem, MUIA_ObjectID, ID_PRFS_CUS_CHIPMEM, MUIA_UserData, ID_PRFS_CUS_CHIPMEM, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_FASTMEM)), Child, but_cus_fastmem = CycleObject, MUIA_Cycle_Entries, cyc_cus_fastmem, MUIA_ObjectID, ID_PRFS_CUS_FASTMEM, MUIA_UserData, ID_PRFS_CUS_FASTMEM, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_ZORROMEM)), Child, but_cus_zorromem = CycleObject, MUIA_Cycle_Entries, cyc_cus_zorromem, MUIA_ObjectID, ID_PRFS_CUS_ZORROMEM, MUIA_UserData, ID_PRFS_CUS_ZORROMEM, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_RTGMEM)), Child, but_cus_rtgmem = CycleObject, MUIA_Cycle_Entries, cyc_cus_rtgmem, MUIA_ObjectID, ID_PRFS_CUS_RTGMEM, MUIA_UserData, ID_PRFS_CUS_RTGMEM, MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_RTGMEM), End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // Chipset Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_CHIPSET)), Child, but_cus_chipset = CycleObject, MUIA_Cycle_Entries, cyc_cus_chipset, MUIA_ObjectID, ID_PRFS_CUS_CHIPSET, MUIA_UserData, ID_PRFS_CUS_CHIPSET, End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, HGroup,
                                              Child, ColGroup(2),
                                                 // CPU Page...
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_CPU)), Child, but_cus_cpu = CycleObject, MUIA_Cycle_Entries, cyc_cus_cpu, MUIA_ObjectID, ID_PRFS_CUS_CPU, MUIA_UserData, ID_PRFS_CUS_CPU, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_JIT)), Child, but_cus_jit = CycleObject, MUIA_Cycle_Entries, cyc_list_jit, MUIA_ObjectID, ID_PRFS_CUS_JIT, MUIA_UserData, ID_PRFS_CUS_JIT, End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_JITMEM)), Child, but_cus_jitmem = CycleObject, MUIA_Cycle_Entries, cyc_list_jitmem, MUIA_ObjectID, ID_PRFS_CUS_JITMEM, MUIA_UserData, ID_PRFS_CUS_JITMEM, MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_JITMEM), End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_JITFPU)),
                                                 Child, HGroup,
                                                    Child, chk_cus_jitfpu = MUICreateCheckbox(TRUE, ID_PRFS_CUS_JITFPU),
                                                    Child, HSpace(0),
                                                    MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_JITFPU),
                                                 End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_PPCCARD)), Child, but_cus_ppccard = CycleObject, MUIA_Cycle_Entries, cyc_cus_ppccard, MUIA_ObjectID, ID_PRFS_CUS_PPCCARD, MUIA_UserData, ID_PRFS_CUS_PPCCARD, MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_PPCCARD), End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_PPCMEM)), Child, but_cus_ppcmem = CycleObject, MUIA_Cycle_Entries, cyc_cus_ppcmem, MUIA_Cycle_Active, 1, MUIA_ObjectID, ID_PRFS_CUS_PPCMEM, MUIA_UserData, ID_PRFS_CUS_PPCMEM, MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_PPCMEM), End,
                                                 Child, VSpace(0), Child, VSpace(0),
                                              End,
                                           End,
                                           Child, VGroup,
                                              // Harddisks Page...
                                              Child, HGroup,
                                                Child, Label1(Locale_GetString(MSG_SETTINGS_VHD1)),
                                                Child, HSpace(0),
                                              End,
                                              Child, HGroup,
                                                 Child, chk_harddisk1 = MUICreateCheckbox(FALSE, ID_PRFS_CUS_USEVHD1),
                                                 Child, cyc_cus_harddisk1 = PopaslObject,
                                                    MUIA_Popstring_String, cus_harddisk1_str = MyKeyString("PROGDIR:Harddisks/", 1023, NULL, ID_PRFS_CUS_HARDDISK1, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopDrawer),
                                                    MUIA_Disabled, TRUE,
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_VHDPATH),
                                                 End,
                                              End,

                                              Child, grp_cus_harddisk1 = HGroup,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_DEVICENAME),'d'),
                                                 Child, cus_devname1_str = MyKeyString("DH0", 32, NULL, ID_PRFS_CUS_DEVNAME1, 20),
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_VOLUMENAME),'v'),
                                                 Child, cus_volname1_str = MyKeyString("System", 32, NULL, ID_PRFS_CUS_VOLNAME1, 80),
                                                 MUIA_Disabled, TRUE,
                                              End,

                                              Child, HGroup,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_VHD2)),
                                                 Child, HSpace(0),
                                              End,
                                              Child, HGroup,
                                                 Child, chk_harddisk2 = MUICreateCheckbox(FALSE, ID_PRFS_CUS_USEVHD2),
                                                 Child, cyc_cus_harddisk2 = PopaslObject,
                                                    MUIA_Popstring_String, cus_harddisk2_str = MyKeyString("PROGDIR:Harddisks/", 1023, NULL, ID_PRFS_CUS_HARDDISK2, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopDrawer),
                                                    MUIA_Disabled, TRUE,
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_VHDPATH),
                                                 End,
                                              End,

                                              Child, grp_cus_harddisk2 = HGroup,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_DEVICENAME),'d'),
                                                 Child, cus_devname2_str = MyKeyString("DH1", 32, NULL, ID_PRFS_CUS_DEVNAME2, 20),
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_VOLUMENAME),'v'),
                                                 Child, cus_volname2_str = MyKeyString("Work", 32, NULL, ID_PRFS_CUS_VOLNAME2, 80),
                                                 MUIA_Disabled, TRUE,
                                              End,
                                              Child, VSpace(0), Child, VSpace(0),
                                           End,
                                           //
                                           Child, VGroup,
                                              // Hardfiles Page...
                                              Child, HGroup,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_HDCONTROLLER)),
                                                 Child, but_cus_hdcontroller = CycleObject, MUIA_Cycle_Entries, cyc_cus_hdcontroller,
                                                    MUIA_ObjectID, ID_PRFS_CUS_HDCONTROLLER, MUIA_UserData, ID_PRFS_CUS_HDCONTROLLER,
                                                    MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_HDCONTROLLER),
                                                 End,
                                                 Child, HSpace(0),
                                              End,
                                              Child, HGroup,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_HDF1)),
                                                 Child, HSpace(0),
                                              End,
                                              Child, HGroup,
                                                 Child, chk_cus_hdf[0] = MUICreateCheckbox(FALSE, ID_PRFS_CUS_USEHDF1),
                                                 Child, pop_cus_hdf[0] = PopaslObject,
                                                    MUIA_Popstring_String, cus_hdf_str[0] = MyKeyString("PROGDIR:Hardfiles/", 1023, NULL, ID_PRFS_CUS_HDF1, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    MUIA_Disabled, TRUE,
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_HDFPATH),
                                                    ASLFR_DoPatterns, TRUE,
                                                    ASLFR_InitialPattern, "#?.hdf",
                                                 End,
                                              End,
                                              Child, grp_cus_hdf[0] = HGroup,
                                                 MUIA_Disabled, TRUE,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_DEVICENAME),'d'),
                                                 Child, cus_hdfdev_str[0] = StringObject, StringFrame,
                                                    MUIA_String_MaxLen, 32, MUIA_String_Contents, "DH2", MUIA_Weight, 20,
                                                    MUIA_ObjectID, ID_PRFS_CUS_HDFDEV1, MUIA_UserData, ID_PRFS_CUS_HDFDEV1,
                                                    MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_HDFDEVNAME),
                                                 End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_READONLY)),
                                                 Child, chk_cus_hdfro[0] = MUICreateCheckbox(FALSE, ID_PRFS_CUS_HDFRO1),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_BOOTPRI)),
                                                 Child, cus_hdfboot_str[0] = MyIntString("0", ID_PRFS_CUS_HDFBOOT1, 15),
                                              End,
                                              Child, grp_cus_hdfgeo[0] = HGroup,
                                                 MUIA_Disabled, TRUE,
                                                 MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_HDFGEOMETRY),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_SECTORS)),
                                                 Child, cus_hdfsecs_str[0] = MyIntString("0", ID_PRFS_CUS_HDFSECS1, 10),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_SURFACES)),
                                                 Child, cus_hdfsurf_str[0] = MyIntString("0", ID_PRFS_CUS_HDFSURF1, 10),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_RESERVED)),
                                                 Child, cus_hdfres_str[0] = MyIntString("0", ID_PRFS_CUS_HDFRES1, 10),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_BLOCKSIZE)),
                                                 Child, cus_hdfblk_str[0] = MyIntString("512", ID_PRFS_CUS_HDFBLK1, 10),
                                              End,
                                              Child, HGroup,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_HDF2)),
                                                 Child, HSpace(0),
                                              End,
                                              Child, HGroup,
                                                 Child, chk_cus_hdf[1] = MUICreateCheckbox(FALSE, ID_PRFS_CUS_USEHDF2),
                                                 Child, pop_cus_hdf[1] = PopaslObject,
                                                    MUIA_Popstring_String, cus_hdf_str[1] = MyKeyString("PROGDIR:Hardfiles/", 1023, NULL, ID_PRFS_CUS_HDF2, 100),
                                                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                                                    MUIA_Disabled, TRUE,
                                                    ASLFR_TitleText, Locale_GetString(MSG_SETTINGS_HDFPATH),
                                                    ASLFR_DoPatterns, TRUE,
                                                    ASLFR_InitialPattern, "#?.hdf",
                                                 End,
                                              End,
                                              Child, grp_cus_hdf[1] = HGroup,
                                                 MUIA_Disabled, TRUE,
                                                 Child, KeyLabel2(Locale_GetString(MSG_SETTINGS_DEVICENAME),'d'),
                                                 Child, cus_hdfdev_str[1] = StringObject, StringFrame,
                                                    MUIA_String_MaxLen, 32, MUIA_String_Contents, "DH3", MUIA_Weight, 20,
                                                    MUIA_ObjectID, ID_PRFS_CUS_HDFDEV2, MUIA_UserData, ID_PRFS_CUS_HDFDEV2,
                                                    MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_HDFDEVNAME),
                                                 End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_READONLY)),
                                                 Child, chk_cus_hdfro[1] = MUICreateCheckbox(FALSE, ID_PRFS_CUS_HDFRO2),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_BOOTPRI)),
                                                 Child, cus_hdfboot_str[1] = MyIntString("-1", ID_PRFS_CUS_HDFBOOT2, 15),
                                              End,
                                              Child, grp_cus_hdfgeo[1] = HGroup,
                                                 MUIA_Disabled, TRUE,
                                                 MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_HDFGEOMETRY),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_SECTORS)),
                                                 Child, cus_hdfsecs_str[1] = MyIntString("0", ID_PRFS_CUS_HDFSECS2, 10),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_SURFACES)),
                                                 Child, cus_hdfsurf_str[1] = MyIntString("0", ID_PRFS_CUS_HDFSURF2, 10),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_RESERVED)),
                                                 Child, cus_hdfres_str[1] = MyIntString("0", ID_PRFS_CUS_HDFRES2, 10),
                                                 Child, Label2(Locale_GetString(MSG_SETTINGS_BLOCKSIZE)),
                                                 Child, cus_hdfblk_str[1] = MyIntString("512", ID_PRFS_CUS_HDFBLK2, 10),
                                              End,
                                              Child, VSpace(0),
                                           End,
                                           //
                                           Child, VGroup,
                                              // Misc Page...
                                              Child, ColGroup(2),
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_BSDSOCKET)),
                                                 Child, HGroup,
                                                    Child, chk_gen_bsdsocket = MUICreateCheckbox(FALSE, ID_PRFS_GEN_BSDSOCKET),
                                                    Child, HSpace(0),
                                                    MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_BSDSOCKET),
                                                 End,
                                                 Child, Label1(Locale_GetString(MSG_SETTINGS_NATIVECODE)),
                                                 Child, HGroup,
                                                    Child, chk_gen_nativecode = MUICreateCheckbox(FALSE, ID_PRFS_GEN_NATIVECODE),
                                                    Child, HSpace(0),
                                                    MUIA_ShortHelp, Locale_GetString(MSG_SHORTHELP_NATIVECODE),
                                                 End,
                                              End,
                                              Child, VSpace(0), Child, VSpace(0),
                                              //
                                           End,
                                        End,
                                     End,
                                  End,
                                  Child, HGroup,
                                     Child, but_use = TextObject, ButtonFrame,
                                        MUIA_Background, MUII_ButtonBack,
                                        MUIA_Text_PreParse, "\33c",
                                        MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_USE),
                                        MUIA_InputMode, MUIV_InputMode_RelVerify,
                                     End,
                                     Child, but_saveuse = TextObject, ButtonFrame,
                                        MUIA_Background, MUII_ButtonBack,
                                        MUIA_Text_PreParse, "\33c",
                                        MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_SAVEANDUSE),
                                        MUIA_InputMode, MUIV_InputMode_RelVerify,
                                     End,
                                     Child, but_save = TextObject, ButtonFrame,
                                        MUIA_Background, MUII_ButtonBack,
                                        MUIA_Text_PreParse, "\33c",
                                        MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_SAVE),
                                        MUIA_InputMode, MUIV_InputMode_RelVerify,
                                     End,
                                     Child, but_cancel = TextObject, ButtonFrame,
                                        MUIA_Background, MUII_ButtonBack,
                                        MUIA_Text_PreParse, "\33c",
                                        MUIA_Text_Contents, Locale_GetString(MSG_SETTINGS_CANCEL),
                                        MUIA_InputMode, MUIV_InputMode_RelVerify,
                                     End,
                                  End,
                               End,
                            End,
                         End,
                      End;

   if (!app)
   {
      write_log ("Could not create MUI application!\n");
      return 0;
   }

   DoMethod(app, MUIM_Notify, MUIA_Application_Iconified, TRUE, obj_rendermcc, 3, MUIM_Set, MUIA_Cleanup_Gfx, MUIV_Iconified);
   DoMethod(app, MUIM_Notify, MUIA_Application_Iconified, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Cleanup_Gfx, MUIV_UnIconified);
   DoMethod(app, MUIM_Notify, MUIA_Application_DoubleStart, TRUE, app, 3, MUIM_Set, MUIA_Application_Iconified, FALSE);

   DoMethod(win_main, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, app, 2, MUIM_Application_ReturnID, MUIV_Application_ReturnID_Quit);
   DoMethod(chk_gen_magicmouse, MUIM_Notify, MUIA_Selected, MUIV_EveryTime, but_gen_magiccursor, 3, MUIM_Set, MUIA_Disabled, MUIV_NotTriggerValue);
   DoMethod(win_main, MUIM_Notify, MUIA_AppMessage, MUIV_EveryTime, win_main, 3, MUIM_CallHook, &AppMsg_hook, MUIV_TriggerValue);
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl lalt r", obj_rendermcc, 3, MUIM_Set, MUIA_Reset_Type, MUIV_Reset_Soft);
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl lalt h", obj_rendermcc, 3, MUIM_Set, MUIA_Reset_Type, MUIV_Reset_Hard);
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl lalt q", app, 2, MUIM_Application_ReturnID, MUIV_Application_ReturnID_Quit);

   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "alt h", obj_rendermcc, 3, MUIM_Set, MUIA_Pointer_State, MUIV_HidePointer);
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "alt s", obj_rendermcc, 3, MUIM_Set, MUIA_Pointer_State, MUIV_ShowPointer);
   
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl alt 1", obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerFloppy0);
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl alt 2", obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerFloppy1);
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl alt 3", obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerFloppy2);
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl alt 4", obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerFloppy3);
   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl alt e", obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerEjectAll);

   DoMethod(obj_LEDmcc[0], MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerFloppy0);
   DoMethod(obj_LEDmcc[1], MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerFloppy1);
   DoMethod(obj_LEDmcc[2], MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerFloppy2);
   DoMethod(obj_LEDmcc[3], MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerFloppy3);

   DoMethod(btn_reset, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Reset_Type, MUIV_Reset_Menu);
   DoMethod(btn_renderer, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Renderer_Type, MUIV_Renderer_Menu);

   DoMethod(btn_ioport0, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_IOPort0, MUIV_IOPorts_Menu);
   DoMethod(btn_ioport1, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_IOPort1, MUIV_IOPorts_Menu);

#ifdef USE_SAVESTATE
   DoMethod(btn_savestate, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Savestate, MUIV_Savestate_Menu);
#endif
   DoMethod(btn_eject, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Floppy_Hotkey, MUIV_HKTriggerEjectAll);
   DoMethod(btn_camera, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Render_State, MUIV_ScreenShoot);

   DoMethod(btn_fullscreen, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Display_Type, MUIV_Display_Toggle);
   DoMethod(btn_pauseresume, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Control_UAE, MUIV_Control_UAE_Toggle);

   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "alt return", obj_rendermcc, 3, MUIM_Set, MUIA_Display_Type, MUIV_Display_Toggle);

   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl alt t", obj_rendermcc, 3, MUIM_Set, MUIA_Toolbar_Active, MUIV_Toolbar_Toggle);

   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl alt p", obj_rendermcc, 3, MUIM_Set, MUIA_Control_UAE, MUIV_Control_UAE_Toggle);

   DoMethod(win_main, MUIM_Notify, MUIA_Window_InputEvent, "ctrl alt s", obj_rendermcc, 3, MUIM_Set, MUIA_Render_State, MUIV_ScreenShoot);

   DoMethod(btn_about, MUIM_Notify, MUIA_Pressed, FALSE, win_about, 3, MUIM_Set, MUIA_Window_Open, TRUE);
   DoMethod(win_about, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, win_about, 3, MUIM_Set, MUIA_Window_Open, FALSE);

   DoMethod(btn_settings, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Settings_Window);
   DoMethod(win_settings, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, win_settings, 3, MUIM_Set, MUIA_Window_Open, FALSE);
   DoMethod(but_gen_reset, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Reset_General);
   DoMethod(but_ocs_reset, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Reset_OCS);
   DoMethod(but_ecs_reset, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Reset_ECS);
   DoMethod(but_aga_reset, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Reset_AGA);
   DoMethod(but_cus_reset, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Reset_Custom);

   DoMethod(chk_harddisk1, MUIM_Notify, MUIA_Selected, TRUE, cyc_cus_harddisk1, 3, MUIM_Set, MUIA_Disabled, FALSE);
   DoMethod(chk_harddisk1, MUIM_Notify, MUIA_Selected, TRUE, grp_cus_harddisk1, 3, MUIM_Set, MUIA_Disabled, FALSE);
   DoMethod(chk_harddisk1, MUIM_Notify, MUIA_Selected, FALSE, cyc_cus_harddisk1, 3, MUIM_Set, MUIA_Disabled, TRUE);
   DoMethod(chk_harddisk1, MUIM_Notify, MUIA_Selected, FALSE, grp_cus_harddisk1, 3, MUIM_Set, MUIA_Disabled, TRUE);

   DoMethod(chk_harddisk2, MUIM_Notify, MUIA_Selected, TRUE, cyc_cus_harddisk2, 3, MUIM_Set, MUIA_Disabled, FALSE);
   DoMethod(chk_harddisk2, MUIM_Notify, MUIA_Selected, TRUE, grp_cus_harddisk2, 3, MUIM_Set, MUIA_Disabled, FALSE);
   DoMethod(chk_harddisk2, MUIM_Notify, MUIA_Selected, FALSE, cyc_cus_harddisk2, 3, MUIM_Set, MUIA_Disabled, TRUE);
   DoMethod(chk_harddisk2, MUIM_Notify, MUIA_Selected, FALSE, grp_cus_harddisk2, 3, MUIM_Set, MUIA_Disabled, TRUE);

   DoMethod(but_cus_hdcontroller, MUIM_Notify, MUIA_Cycle_Active, MUIV_EveryTime, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Settings_Hardfiles);
   for (int h = 0; h < HDF_SLOTS; h++)
      DoMethod(chk_cus_hdf[h], MUIM_Notify, MUIA_Selected, MUIV_EveryTime, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Settings_Hardfiles);

   DoMethod(but_use, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Settings_Use);
   DoMethod(but_saveuse, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Settings_SaveUse);
   DoMethod(but_save, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Settings_Save);
   DoMethod(but_cancel, MUIM_Notify, MUIA_Pressed, FALSE, obj_rendermcc, 3, MUIM_Set, MUIA_Settings_Adjust, MUIV_Settings_Cancel);

   set(obj_rendermcc, MUIA_Settings_Adjust, MUIV_Reset_All);
   DoMethod(app, MUIM_Application_Load, MUIV_Application_Load_ENV);
   update_hardfile_gadgets();   /* the loaded checkboxes may not have changed, so no notify */

   /* Old-style UAE config is authoritative for amiga.use_overlay. */
   if (uae_get_oldconfig())
      set(but_gen_renderer, MUIA_Cycle_Active, currprefs.amiga_use_overlay);

   if(!uae_get_toolbar())
      set(obj_rendermcc, MUIA_Toolbar_Active, MUIV_Toolbar_Off);

   setup_generic();
   uae_restarted = TRUE;
   uae_restart (-1, NULL);

   set(win_main, MUIA_Window_Open, TRUE);

   gfxvidinfo.width  = currprefs.gfx_width_win;
   gfxvidinfo.height = currprefs.gfx_height_win;

   debug_print("%s (%d) - %d x %d\n", __func__, __LINE__, gfxvidinfo.width, gfxvidinfo.height);

   clear_disk_state();

   for (int ic = 0; ic < 4; ic++)
     if (strlen(currprefs.df[ic]))
         manage_disk_state(ic, currprefs.df[ic]);

   if (uae_get_use_fullscreen())
      set(obj_rendermcc, MUIA_Display_Type, MUIV_Display_Toggle);

   set_window_title();

   return 1;
}


/****************************************************************************/

// Parse the type of tool...
BOOL FetchType(struct WBArg *wbarg)
{
   struct DiskObject *dobj;
   char **toolarray;
   char *temp;
   BOOL success = FALSE;

   debug_print("%s (%d)\n", __func__, __LINE__);

   if ((*wbarg->wa_Name) && (dobj=GetDiskObject(wbarg->wa_Name)))
   {
      toolarray = (char **)dobj->do_ToolTypes;

      if ((temp = FindToolType((STRPTR *)toolarray,"OVERSCAN")))
         uae_set_overscan(UAE_OVERSCAN_ON);

      if ((temp = FindToolType((STRPTR *)toolarray,"FULLSCREEN")))
         uae_set_use_fullscreen(UAE_FULLSCREEN_ON);

      if ((temp = FindToolType((STRPTR *)toolarray,"DOUBLEBUFFER")))
         uae_set_doublebuffer(UAE_DOUBLEBUFFER_ON);

      if ((temp = FindToolType((STRPTR *)toolarray,"NOTOOLBAR")))
         uae_set_toolbar(UAE_TOOLBAR_OFF);

      if ((temp = FindToolType((STRPTR *)toolarray,"OCS")))
         uae_set_cfgtype(UAE_CFGTYPE_OCS);

      if ((temp = FindToolType((STRPTR *)toolarray,"ECS")))
         uae_set_cfgtype(UAE_CFGTYPE_ECS);

      if ((temp = FindToolType((STRPTR *)toolarray,"AGA")))
         uae_set_cfgtype(UAE_CFGTYPE_AGA);

      if ((temp = FindToolType((STRPTR *)toolarray,"CUSTOM")))
         uae_set_cfgtype(UAE_CFGTYPE_CUS);

      if ((temp = FindToolType((STRPTR *)toolarray,"NTSC")))
         uae_set_ntsc(UAE_NTSC_ON);

      if ((temp = FindToolType((STRPTR *)toolarray,"OLDCONFIG")))
         uae_set_oldconfig(UAE_OLDCONFIG_ON);

      FreeDiskObject(dobj);
      success = TRUE;
   }

   return(success);
}

// Check ToolTypes settings on icon...
BOOL FetchTools(int argc, char **argv)
{
   struct WBStartup *WBenchMsg;
   struct WBArg *wbarg;
   LONG olddir = -1;
   LONG i;

   WBenchMsg = (struct WBStartup *)argv;

   debug_print("%s (%d)\n", __func__, __LINE__);

   for (i=0, wbarg = WBenchMsg->sm_ArgList ; i < WBenchMsg->sm_NumArgs; i++, wbarg++)
   {
      olddir = -1;

      if ((wbarg->wa_Lock)&&(*wbarg->wa_Name))
         olddir = CurrentDir(wbarg->wa_Lock);

      FetchType(wbarg);

      if(olddir != -1)
         CurrentDir(olddir);
   }
}

int graphics_setup (int argc, char **argv)
{

   debug_print("%s (%d)\n", __func__, __LINE__);

   MorphOverlay_Init();
   MorphOverlay_DetectCPU();

   if (!(IntuitionBase = (void*) OpenLibrary ("intuition.library", 0L))) return 0;
   if (!(IconBase = OpenLibrary ("icon.library", 37L))) return 0;
   if (!(GfxBase = (void*) OpenLibrary ("graphics.library", 0L))) return 0;
   if (!(LayersBase = OpenLibrary ("layers.library", 0L))) return 0;
   if (!(MUIMasterBase = OpenLibrary(MUIMASTER_NAME, MUIMASTER_VMIN))) return 0;
   if (!(CyberGfxBase = OpenLibrary ("cybergraphics.library", 40))) return 0;

   /* Optional: normal CyberGraphX rendering remains the fallback when
    * cgxvideo.library or VLayer support is unavailable.
    */
   CGXVideoBase = OpenLibrary ("cgxvideo.library", 0);

   MorphTinyGL_Init();

   if (!(UtilityBase = OpenLibrary ("utility.library", 39))) return 0;
   if (!(render_mcc = Init_Render())) return 0;
   if (!(RawFilterBase = OpenLibrary("multimedia/rawvideo.filter", 51))) return 0;
   if (!(MemoryStreamBase = OpenLibrary("multimedia/memory.stream", 51))) return 0;
   if (!(FileOutputBase = OpenLibrary("multimedia/file.output", 51))) return 0;
   
   //AuxCoreBase = OpenLibrary(AUXCORENAME, 0);

   for (int cntr=0; cntr <NUM_OF_LEDS; cntr++)
   {
      if (!(LED_mcc[cntr] = Init_LED()))
         return 0;
   }

   if (argc == 0)
      FetchTools(argc, argv);

   Locale_Open("MorphUAE.catalog", 2, 1);
   Populate_Strings();
   morphuae_icon = GetDiskObject("PROGDIR:MorphUAE");

   initpseudodevices ();
   return 1;
}


/* Allocate and set-up off-screen buffer for rendering Amiga display to
 * when using CGX V41 or better
 *
 * gfxinfo - the buffer description (which gets filled in by this routine)
 *
 */
static APTR setup_cgx_buffer (struct vidbuf_description *gfxinfo)
{
   tmp_gfxinfo = gfxinfo;
   debug_print("%s (%d) - tmp_gfxinfo->width = %d ; tmp_gfxinfo->height = %d\n", __func__, __LINE__, tmp_gfxinfo->width, tmp_gfxinfo->height);
   set(obj_rendermcc, MUIA_Initializing_Gfx, MUIV_InitGraphics);
   return tmp_gfxinfo->bufmem;
}

int graphics_init(void)
{
   if (!uae_restarted)
   {
      gfxvidinfo.width  = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_WIDTH : OVERSCAN_GFX_WIDTH : uae_get_ntsc() ? DEFAULT_NTSC_WIDTH : DEFAULT_GFX_WIDTH;
      gfxvidinfo.height = uae_get_overscan() ? uae_get_ntsc() ? OVERSCAN_NTSC_HEIGHT : OVERSCAN_GFX_HEIGHT : uae_get_ntsc() ? DEFAULT_NTSC_HEIGHT : DEFAULT_GFX_HEIGHT;

      gfxvidinfo.width += 7;
      gfxvidinfo.width &= ~7;

      if (!mui_setup_window ())
            return 0;

      gfxvidinfo.emergmem = 0;
      gfxvidinfo.linemem  = 0;

      setup_cgx_buffer (&gfxvidinfo);

      gfxvidinfo.flush_clear_screen = flush_clear_screen_gfxlib;
      gfxvidinfo.flush_screen       = dummy_flush_screen;
      gfxvidinfo.lockscr            = dummy_lock;
      gfxvidinfo.unlockscr          = dummy_unlock;


      if (!gfxvidinfo.bufmem)
      {
            write_log ("MUIGFX: Not enough memory for video bufmem.\n");
            return 0;
      }

      gfxvidinfo.maxblocklines = MAXBLOCKLINES_MAX;

      if (!init_colors ())
      {
            write_log ("MUIGFX: Failed to init colors.\n");
            return 0;
      }
   }
   else
   {
      uae_restarted = FALSE;
      valid_kick = uae_get_kick_status();
      debug_print("%s (%d) VALID KickStart = %d\n", __func__, __LINE__, valid_kick);
      if (!valid_kick)
         set(obj_rendermcc, MUIA_Control_UAE, MUIV_Control_UAE_Pause);
      else
         set(obj_rendermcc, MUIA_Control_UAE, MUIV_Control_UAE_Resume);
   }

   setup_generic();
   reset_drawing();
   debug_print("%s (%d) - ROMFile = %s\n", __func__, __LINE__, currprefs.romfile);

   return 1; 
}


/****************************************************************************/

void graphics_leave (void)
{
   debug_print("%s (%d) - Restarted = %d\n", __func__, __LINE__, uae_restarted);
   set(obj_rendermcc, MUIA_Cleanup_Gfx, MUIV_CleanupGraphics);

   if (!uae_restarted)
   {
      if (app) MUI_DisposeObject(app);
      if (render_mcc) Cleanup_Render(render_mcc);
      if (tmpdata) FreeVec(tmpdata);

      MorphTinyGL_Shutdown();
#ifdef PICASSO96
      MorphP96_Shutdown();
#endif

      for (int cntr=0; cntr <NUM_OF_LEDS; cntr++)
            if (LED_mcc[cntr]) Cleanup_LED(LED_mcc[cntr]);

      if (FileOutputBase) CloseLibrary(FileOutputBase);
      if (MemoryStreamBase) CloseLibrary(MemoryStreamBase);
      if (RawFilterBase) CloseLibrary(RawFilterBase);
      if (UtilityBase) CloseLibrary ((void*)UtilityBase);
      if (AslBase) CloseLibrary( (void*) AslBase);
      if (GfxBase) CloseLibrary ((void*)GfxBase);
      if (IconBase) CloseLibrary ((void*)IconBase);
      if (LayersBase) CloseLibrary (LayersBase);
      if (IntuitionBase) CloseLibrary ((void*)IntuitionBase);
      if (MUIMasterBase) CloseLibrary(MUIMasterBase);
      if (CGXVideoBase) CloseLibrary((void*)CGXVideoBase);
      CGXVideoBase = NULL;
      if (CyberGfxBase) CloseLibrary((void*)CyberGfxBase);
      //if (AuxCoreBase) CloseLibrary((void *)AuxCoreBase);

      Locale_Close();
   }
}

/****************************************************************************/
/*
int do_inhibit_frame (int onoff)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   if (onoff != -1)
   {
      inhibit_frame = onoff ? 1 : 0;
      if (inhibit_frame)
         write_log ("display disabled\n");
      else
         write_log ("display enabled\n");
         //set_title ();
   }
   return inhibit_frame;
}
*/
/***************************************************************************/

void graphics_notify_state (int state)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
}

/***************************************************************************/

void handle_events(void)
{
   ULONG muisig = 0;

   /* Amiga+M can send the custom fullscreen screen behind Ambient without
    * delivering an IDCMP event to the MorphUAE window.  Poll screen depth in
    * the normal MUI input pump so the hardware VLayer is detached even when
    * frame drawing has stopped because the fullscreen window is inactive.
    */
   Render_PollOverlayVisibility();

   if (DoMethod(app, MUIM_Application_NewInput, &muisig) == MUIV_Application_ReturnID_Quit)
      uae_quit();

   Render_PollOverlayVisibility();
}

/***************************************************************************/

int debuggable (void)
{
    return 1;
}

/***************************************************************************/


/***************************************************************************/


/****************************************************************************/

int check_prefs_changed_gfx (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return 0;
}

/****************************************************************************/

void toggle_mousegrab (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   write_log ("Mouse grab not supported\n");
}

int is_fullscreen (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   //return fullscreen;
}

int is_vsync (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return 0;
}

void toggle_fullscreen (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
}

void screenshot (int type)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
}

/****************************************************************************
 *
 * Mouse inputdevice functions
 */

#define MAX_BUTTONS     3
#define MAX_AXES        3
#define FIRST_AXIS      0
#define FIRST_BUTTON    MAX_AXES

static int init_mouse (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return 1;
}

static void close_mouse (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return;
}

static int acquire_mouse (unsigned int num, int flags)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return 1;
}

static void unacquire_mouse (unsigned int num)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return;
}

static unsigned int get_mouse_num (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return 1;
}

static const char *get_mouse_name (unsigned int mouse)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return "Default mouse";
}

static unsigned int get_mouse_widget_num (unsigned int mouse)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return MAX_AXES + MAX_BUTTONS;
}

static int get_mouse_widget_first (unsigned int mouse, int type)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   switch (type)
   {
      case IDEV_WIDGET_BUTTON:
         return FIRST_BUTTON;
      case IDEV_WIDGET_AXIS:
         return FIRST_AXIS;
   }
   return -1;
}

static int get_mouse_widget_type (unsigned int mouse, unsigned int num, char *name, uae_u32 *code)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   if (num >= MAX_AXES && num < MAX_AXES + MAX_BUTTONS)
   {
      if (name)
         sprintf (name, "Button %d", num + 1 + MAX_AXES);
      return IDEV_WIDGET_BUTTON;
   }
   else if (num < MAX_AXES)
   {
      if (name)
         sprintf (name, "Axis %d", num + 1);
      return IDEV_WIDGET_AXIS;
   }
   return IDEV_WIDGET_NONE;
}

static void read_mouse (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
    /* We handle mouse input in handle_events() */
}

struct inputdevice_functions inputdevicefunc_mouse = {
   init_mouse,
   close_mouse,
   acquire_mouse,
   unacquire_mouse,
   read_mouse,    //
   get_mouse_num, //
   get_mouse_name,
   get_mouse_widget_num,
   get_mouse_widget_type,
   get_mouse_widget_first
};

/*
 * Default inputdevice config for mouse
 */
void input_get_default_mouse (struct uae_input_device *uid)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   /* Supports only one mouse for now */
   uid[0].eventid[ID_AXIS_OFFSET + 0][0]   = INPUTEVENT_MOUSE1_HORIZ;
   uid[0].eventid[ID_AXIS_OFFSET + 1][0]   = INPUTEVENT_MOUSE1_VERT;
   uid[0].eventid[ID_AXIS_OFFSET + 2][0]   = INPUTEVENT_MOUSE1_WHEEL;
   uid[0].eventid[ID_BUTTON_OFFSET + 0][0] = INPUTEVENT_JOY1_FIRE_BUTTON;
   uid[0].eventid[ID_BUTTON_OFFSET + 1][0] = INPUTEVENT_JOY1_2ND_BUTTON;
   uid[0].eventid[ID_BUTTON_OFFSET + 2][0] = INPUTEVENT_JOY1_3RD_BUTTON;
   uid[0].enabled = 1;
}

/****************************************************************************
 *
 * Keyboard inputdevice functions
 */
static unsigned int get_kb_num (void)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   return 1;
}

static const char *get_kb_name (unsigned int kb)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   return "Default keyboard";
}

static unsigned int get_kb_widget_num (unsigned int kb)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   return 128;
}

static int get_kb_widget_first (unsigned int kb, int type)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   return 0;
}

static int get_kb_widget_type (unsigned int kb, unsigned int num, char *name, uae_u32 *code)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   // fix me
   *code = num;
   return IDEV_WIDGET_KEY;
}

static int keyhack (int scancode, int pressed, int num)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   return scancode;
}

static void read_kb (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
}

static int init_kb (void)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   return 1;
}

static void close_kb (void)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
}

static int acquire_kb (unsigned int num, int flags)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
   return 1;
}

static void unacquire_kb (unsigned int num)
{
   debug_print("%s (%d)\n", __func__, __LINE__);
}

struct inputdevice_functions inputdevicefunc_keyboard =
{
   init_kb,
   close_kb,
   acquire_kb,
   unacquire_kb,
   read_kb,
   get_kb_num,
   get_kb_name,
   get_kb_widget_num,
   get_kb_widget_type,
   get_kb_widget_first
};

int getcapslockstate (void)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   return 0;
}

void setcapslockstate (int state)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
}

/****************************************************************************
 *
 * Handle gfx specific cfgfile options
 */

//static const char *screen_type[] = { "custom", "public", "ask", 0 };
static const char *renderer_types[] = { "surface", "overlay", "tinygl", 0 };

void gfx_default_options (struct uae_prefs *p)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   p->amiga_use_overlay = 0;
}

void gfx_save_options (FILE *f, const struct uae_prefs *p)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);
   cfgfile_write (f, "# overlay display\n");
   cfgfile_write (f, "amiga.use_overlay=%s\n", p->amiga_use_overlay ? "yes" : "no");
   cfgfile_write (f, "amiga.renderer=%s\n", renderer_types[(p->amiga_use_overlay >= 0 && p->amiga_use_overlay <= 2) ? p->amiga_use_overlay : 0]);
}

int gfx_parse_option (struct uae_prefs *p, const char *option, const char *value)
{
   //debug_print("%s (%d)\n", __func__, __LINE__);

   if (cfgfile_strval (option, value, "renderer", &p->amiga_use_overlay, renderer_types, 0))
      return 1;

   return cfgfile_yesno (option, value, "use_overlay", &p->amiga_use_overlay);
}

/****************************************************************************/
