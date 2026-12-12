
 /*
  * UAE - The Un*x Amiga Emulator
  *
  * Support for Amiga audio.device sound
  *
  * Copyright 1996, 1997, 1998 Samuel Devulder, Holger Jakob (AHI).
  * Copyright 2004-2007 Richard Drummond
  */

#include "sysconfig.h"
#include "sysdeps.h"

#include "options.h"
#include "gensound.h"

#include "driveclick.h"

#include "sound.h"

#include <exec/memory.h>
#include <graphics/gfxbase.h>
#include <proto/ahi.h>   /* AHIBase is opened by libnix's libauto */

struct MsgPort    *AHImp    = NULL;
struct AHIRequest *AHIio[2] = {NULL, NULL};
struct AHIRequest *linkio   = NULL;

unsigned char *buffers[2];
uae_u16 *sndbuffer;
uae_u16 *sndbufpt;
int sndbufsize;
int bufidx, ahiopen = FALSE;

int have_sound;
int clockval;
int period;
/* The highest rate init_sound() accepts: the sample period (clock / rate)
 * must be at least SOUND_MIN_PERIOD colour clocks (about 50.6 kHz on PAL). */
#define SOUND_MIN_PERIOD 70
#define SOUND_MAX_SYSTEM_FREQ 48000
#define SOUND_FALLBACK_FREQ 44100

static unsigned long def_frequency;   /* 0 until AHI has been asked */

int setup_sound (void)
{
    sound_available = 1;
    return 1;
}

/* The mixing frequency of AHI's default mode and frequency, as set in the
 * AHI settings (AHI_DEFAULT_ID / AHI_DEFAULT_FREQ, which AHI only accepts
 * in AHI_AllocAudio). Asked once; used for the "System Default" choice in
 * the settings window, which can come before init_sound(). */
unsigned long get_soundfreq(void)
{
   if (!def_frequency)
   {
      ULONG freq = 0;

      if (AHIBase)
      {
         struct AHIAudioCtrl *ctrl = AHI_AllocAudio(AHIA_AudioID, AHI_DEFAULT_ID,
                                                    AHIA_MixFreq, AHI_DEFAULT_FREQ,
                                                    AHIA_Channels, 1,
                                                    AHIA_Sounds, 1,
                                                    TAG_DONE);
         if (ctrl)
         {
            AHI_ControlAudio(ctrl, AHIC_MixFreq_Query, (IPTR)&freq, TAG_DONE);
            AHI_FreeAudio(ctrl);
         }
      }

      if (!freq)
      {
         write_log ("Sound: could not ask AHI for its default frequency, using %d Hz\n", SOUND_FALLBACK_FREQ);
         freq = SOUND_FALLBACK_FREQ;
      }
      else if (freq > SOUND_MAX_SYSTEM_FREQ)
      {
         /* AHI resamples, so a lower rate for the emulation is fine. */
         write_log ("Sound: AHI's default frequency is %lu Hz, using %d Hz\n", (unsigned long)freq, SOUND_MAX_SYSTEM_FREQ);
         freq = SOUND_MAX_SYSTEM_FREQ;
      }
      else
         write_log ("Sound: AHI's default frequency is %lu Hz\n", (unsigned long)freq);

      def_frequency = freq;
   }
   return def_frequency;
}

static BOOL open_AHI (void)
{
   if ((AHImp = CreateMsgPort()))
   {
      if ((AHIio[0] = (struct AHIRequest *)

      CreateIORequest (AHImp, sizeof (struct AHIRequest))))
      {
         AHIio[0]->ahir_Version = 4;

         if (!OpenDevice (AHINAME, 0, (struct IORequest *)AHIio[0], 0))
         {
            if ((AHIio[1] = malloc (sizeof(struct AHIRequest))))
            {
               memcpy (AHIio[1], AHIio[0], sizeof(struct AHIRequest));

               ahiopen = TRUE;
               return TRUE;
            }
         }
      }
   }
   ahiopen = FALSE;
   return FALSE;
}

static void close_AHI (void)
{
   if (!CheckIO ((struct IORequest *)AHIio[0]))
      WaitIO ((struct IORequest *)AHIio[0]);

   if (linkio)
   { /* Only if the second request was started */
      if (!CheckIO ((struct IORequest *) AHIio[1]))
         WaitIO ((struct IORequest *) AHIio[1]);
   }
   CloseDevice ((struct IORequest *) AHIio[0]);
   DeleteIORequest ((void*) AHIio[0]);
   free (AHIio[1]);
   DeleteMsgPort ((void*)AHImp);
   AHIio[0] = NULL;
   AHIio[1] = NULL;
   linkio   = NULL;
   ahiopen = FALSE;
}

static int get_clockval (void)
{
/*
   struct GfxBase *GB;
   int clk = 0;

   GB = (void*) OpenLibrary ("graphics.library", 0L);

   if (GB)
   {
      if (GB->DisplayFlags & PAL)
         clk = 3546895;        // PAL clock
      else
         clk = 3579545;        // NTSC clock

      CloseLibrary ((void *) GB);
   }
   return clk;
*/
   int clk = 0;

   if (currprefs.ntscmode)
      clk = 3579545;    // NTSC clock
   else
      clk = 3546895;    // PAL clock

   return clk;
}

int init_sound (void)
{
   /* too complex ? No it is only the allocation of a single channel ! */
   /* it would have been far less painfull if AmigaOS provided a */
   /* SOUND: device handler */
   int rate;

   if (ahiopen)
      close_sound();

   atexit (close_sound); /* if only amiga os had resource tracking */

   /* determine the clock */
   clockval = get_clockval ();
   if (clockval == 0)
      goto fail;

   if (!open_AHI ())
      goto fail;

   /* check freq */
   if (!currprefs.sound_freq)
      currprefs.sound_freq = 22000;
   if (clockval / currprefs.sound_freq < SOUND_MIN_PERIOD || clockval/currprefs.sound_freq > 65535)
   {
      write_log ("Can't use sound with desired frequency %d Hz\n", currprefs.sound_freq);
      changed_prefs.sound_freq = currprefs.sound_freq = 22000;
   }
   rate   = currprefs.sound_freq;
   period = (uae_u16)(clockval / rate);

//   if (!open_AHI ())
//      goto fail;

   /* calculate buffer size */
   /* Whole sample frames only (4 bytes in stereo, 2 in mono): the mixer
    * writes a full frame before check_sound_buffers() sees the end, so a
    * size like 4410 (11025 Hz, 100 ms, stereo) got 2 bytes written past it. */
   {
      int frame = currprefs.sound_stereo ? 4 : 2;
      sndbufsize = rate * currprefs.sound_latency * frame / 1000;
      sndbufsize = (sndbufsize + frame - 1) / frame * frame;
   }

   /* get the buffers */
   //buffers[0] = (void*) AllocMem (sndbufsize+2,MEMF_PUBLIC | MEMF_CLEAR);
   //buffers[1] = (void*) AllocMem (sndbufsize+2,MEMF_PUBLIC | MEMF_CLEAR);
   buffers[0] = AllocVec (sndbufsize, MEMF_CLEAR | MEMF_PUBLIC);
   buffers[1] = AllocVec (sndbufsize, MEMF_CLEAR | MEMF_PUBLIC);
   if (!buffers[0] || !buffers[1])
      goto fail;

   bufidx    = 0;
   sndbuffer = sndbufpt = (uae_u16*) buffers[bufidx];

   init_sound_table16 ();
   sample_handler = currprefs.sound_stereo ? sample16s_handler : sample16_handler;

   have_sound = 1;
   obtainedfreq = rate;

   write_log ("Sound driver found and configured for %s "
              "at %d Hz, buffer is %d bytes.\n",
              currprefs.sound_stereo ? "stereo" : "mono",
              rate, sndbufsize);

   sound_available = 1;
   //driveclick_init();
   return 1;

fail:
   sound_available = 0;
   return 0;
}

void close_sound (void)
{

   if (ahiopen)
   {
      close_AHI ();
   }

   if (buffers[0])
   {
      //FreeMem ((APTR) buffers[0], sndbufsize);
      FreeVec((APTR) buffers[0]);
      buffers[0] = 0;
   }

   if (buffers[1])
   {
      //FreeMem ((APTR) buffers[1], sndbufsize);
      FreeVec((APTR) buffers[1]);
      buffers[1] = 0;
   }

   if (sound_available)
   {
      sound_available = 0;
   }

   ahiopen = FALSE;
}

void pause_sound (void)
{
}

void resume_sound (void)
{
}

void reset_sound (void)
{
}

void sound_volume (int dir)
{
}

/*
 * Handle audio specific cfgfile options
 */
void audio_default_options (struct uae_prefs *p)
{
}

void audio_save_options (FILE *f, const struct uae_prefs *p)
{
}

int audio_parse_option (struct uae_prefs *p, const char *option, const char *value)
{
   return 0;
}
