/*
 * UAE Native Interface (UNI) on MorphOS
 *
 * WinUAE and FS-UAE load a UNI library with dlopen() and look its functions
 * up with dlsym(). On MorphOS a UNI library is an ordinary native MorphOS
 * library instead (<name>.library), and its library base carries the one
 * native function that does the lookup. The emulator opens it with
 * OpenLibrary() and then calls uni_symbol() directly, so no 68k-style
 * library calls are involved after opening.
 *
 * One addition to UNI: besides uni_version, uni_resolve and
 * uni_uae_version, the emulator fills in a library's variable
 *
 *     void (*uni_memory_written)(uni_ulong address, uni_ulong size);
 *
 * if it has one. A library calls it after it wrote into Amiga memory through
 * a uni_resolve pointer: the emulator's display does not see such writes
 * otherwise (MorphUAE redraws only the RTG lines the emulated CPU wrote).
 *
 * A second addition: the variable
 *
 *     uni_ulong (*uni_query)(uni_ulong what);
 *
 * if a library has it, is filled with a function that answers UNI_QUERY_*
 * (uni_common.h) about the emulated machine (0 for anything it does not
 * know). A third: uni_signal (uni_common.h), filled with a function that
 * signals an emulated Amiga task, from any host task.
 *
 * A fourth: the variable
 *
 *     unsigned long (*uni_rtg_overlay)(struct UniRtgOverlay *overlay);
 *
 * filled with a function that shows a picture from a host BitMap (QuarkTex
 * NG's 3D bitmaps, in video memory) over a part of the emulated RTG screen,
 * blitted onto the emulator's window, so that it need not be read back
 * and written into Amiga memory. There is one picture per id and Amiga
 * bitmap (address): each is shown while its bitmap is the one displayed, so
 * a program that double buffers its screen gives each buffer's picture.
 * On a scaled display the emulator scales the picture (BitMapScale).
 * It returns UNI_RTG_OVERLAY_SHOWN if the picture is shown (until replaced
 * or removed), else why not (UNI_RTG_OVERLAY_NO_*; then all of the id's
 * pictures are gone and the library writes them into Amiga memory as
 * before). A NULL bitmap removes the id's picture for that address, or all
 * of them for address 0. Called from the emulator's task only (from a UNI
 * function), so it is not locked.
 *
 * The same header is in the emulator (MorphUAE include/uni_morphos.h) and in
 * every UNI library (QuarkTex NG host/morphos/uni_morphos.h); keep them equal.
 */
#ifndef UNI_MORPHOS_H
#define UNI_MORPHOS_H

#include <exec/libraries.h>

#define UNI_MORPHOS_MAGIC 0x554E494DUL /* 'UNIM' */
#define UNI_MORPHOS_ABI   1

struct UniMorphOSBase
{
	struct Library lib;
	/* UNI_MORPHOS_MAGIC: the emulator refuses libraries without it. */
	unsigned long uni_magic;
	/* UNI_MORPHOS_ABI */
	unsigned long uni_abi;
	/* The address of an exported symbol: a function, or a variable such as
	 * uni_resolve that the emulator fills in; NULL if there is none. A
	 * native PowerPC (SysV) function, called directly. */
	void *(*uni_symbol)(const char *name);
};

#define UNI_RTG_OVERLAY_MAX_RECTS 32

#define UNI_RTG_OVERLAY_SHOWN       1
#define UNI_RTG_OVERLAY_NO_DISPLAY  2 /* RTG display off, window hidden     */
#define UNI_RTG_OVERLAY_NO_RENDERER 3 /* not the surface renderer           */
#define UNI_RTG_OVERLAY_NO_SCALED   4 /* (no longer given: scaled works)    */
#define UNI_RTG_OVERLAY_NO_ROOM     5 /* too many pictures                  */

struct BitMap;

struct UniRtgOverlay
{
	unsigned long id;            /* the library's own, non-zero            */
	struct BitMap *bitmap;       /* NULL: remove the picture with this id  */
	long src_x, src_y;           /* the picture's top left in bitmap       */
	long width, height;
	unsigned long address;       /* the Amiga RTG bitmap it belongs on     */
	long left, top;              /* where on it                            */
	long rects;                  /* its visible parts (Amiga bitmap        */
	long rect[UNI_RTG_OVERLAY_MAX_RECTS][4]; /* coordinates, MinX, MinY,   */
	                             /* MaxX, MaxY); 0: all of it              */
	/* Filled in by the emulator, for the library's log: */
	unsigned long shown_address; /* the RTG bitmap the display shows       */
	long shown_x, shown_y;       /* and its scroll offset                  */
	unsigned long drawn;         /* 1 if the picture was drawn just now    */
	unsigned long scale_ticks;   /* PowerPC time base ticks spent scaling  */
	                             /* it for a scaled display just now       */
};

#endif
