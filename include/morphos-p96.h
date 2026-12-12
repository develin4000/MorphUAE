/*
 * MorphUAE - Picasso96 (uaegfx) host display support
 *
 * Interface between the platform independent Picasso96 emulation
 * (picasso96.c), the MorphOS RTG host backend (morphos-p96.c) and the
 * MUI render object (morphos-win.c).
 *
 * The backend keeps its own 32-bit ARGB frame buffer.  At every vertical
 * blank the dirty lines of the Amiga side RTG frame buffer are converted
 * into it (the same scheme WinUAE uses), and the render object presents it
 * through the normal surface, overlay or TinyGL path.
 */

#ifndef MORPHOS_P96_H
#define MORPHOS_P96_H

/* Implemented by morphos-p96.c, used by morphos-win.c */
int  MorphP96_IsActive (void);            /* RTG screen is being displayed  */
const unsigned char *MorphP96_Buffer (void); /* ARGB32 frame                */
int  MorphP96_Width (void);
int  MorphP96_Height (void);
int  MorphP96_Pitch (void);
void MorphP96_InvalidateAll (void);       /* convert everything next vsync  */
void MorphP96_Shutdown (void);

/* Hardware sprite (RTG mouse pointer), used by picasso96.c.  The image is
 * w*h pixels with values 0 (transparent) to 3, colors 1-3 are RGB. */
void MorphP96_SpriteImage (int w, int h, const unsigned char *pixels);
void MorphP96_SpriteColor (int index, unsigned long rgb);
void MorphP96_SpritePos (int x, int y);
void MorphP96_SpriteShow (int on);

/* Implemented by morphos-win.c, called by morphos-p96.c */
void MorphUAE_P96StateChanged (void);     /* switched on/off or new size    */
void MorphUAE_P96Present (int first_line, int last_line);
/* Every vertical blank: shows the 3D pictures (uni_rtg_overlay) of a
 * buffer the program flipped to.  Non-zero: the RTG frame must be
 * presented again even if no line changed (the TinyGL renderer draws the
 * pictures at its presents). */
int MorphUAE_RtgOverlayVsync (void);
/* RTG mode change, display on/off: removes all 3D pictures. */
void MorphUAE_RtgOverlayClear (void);
void MorphUAE_P96GetDesktopSize (int *width, int *height);

#endif /* MORPHOS_P96_H */
