/*
* UAE - The Un*x Amiga Emulator
*
* UAE Native Interface (UNI) - uaenative.library
*
* Copyright 2013-2014 Frode Solheim (WinUAE/FS-UAE)
* MorphOS port for MorphUAE.
*/

#ifndef UAE_UAENATIVE_H
#define UAE_UAENATIVE_H

#ifdef WITH_UAENATIVE

/* Builds the uaenative.library resident in the boot ROM area. The library
 * is created at boot only when native code is allowed (native_code=true),
 * so the option takes effect after a reset. */
void uaenative_install (void);

/* Closes every native library the Amiga side left open (reset, quit). */
void uaenative_reset (void);

/* Every frame: refreshes the copy of the CIA page that native PPC code
 * reads (uni_cia_page). */
void uaenative_vsync (void);
void uaenative_hsync (void);
/* custom.c: a chip register's value without side effects */
uae_u16 custom_peek (int reg);

/* MorphOS side (uaenative-morphos.c): native libraries are MorphOS
 * libraries, see uni_morphos.h. open returns NULL and logs why on failure. */
void *uni_os_open (const char *name);
void *uni_os_symbol (void *library, const char *name);
void uni_os_close (void *library);

#endif /* WITH_UAENATIVE */

#endif /* UAE_UAENATIVE_H */
