/*
 * MorphUAE - Picasso96 (uaegfx) host display support for MorphOS
 *
 * This is the host ("DX_*" / "gfx_*_picasso") side of the Picasso96
 * emulation in picasso96.c.  It is modelled after WinUAE's RTG code:
 *
 *  - The Amiga side frame buffer (gfxmemory) is the only real frame buffer.
 *    picasso96.c reports which display lines were modified (DX_Invalidate),
 *    and this module never writes into the Amiga memory.
 *  - At every vertical blank the modified lines of the visible screen are
 *    converted from the Amiga RTG pixel format into a 32-bit ARGB host
 *    buffer (cf. copyrow() in WinUAE's picasso96_win.cpp), using a CLUT for
 *    8-bit modes and a 64K entry lookup table for the 15/16-bit modes.
 *  - The ARGB buffer is then handed to the MUI render object in
 *    morphos-win.c, which presents it with WritePixelArray/ScalePixelArray,
 *    the CGXVideo overlay or TinyGL, exactly like the native display.
 *
 * Because the host buffer is always ARGB32, the pixel format of the host
 * screen does not matter and all RTG formats below can be offered to P96.
 */

#include "sysconfig.h"
#include "sysdeps.h"

#include "options.h"
#include "uae.h"
#include "memory.h"
#include "custom.h"
#include "picasso96.h"
#include "morphos-p96.h"
#include "inputdevice.h"

#ifdef PICASSO96

/* RGB formats announced to rtg.library.  32-bit is offered as BGRA
 * (like WinUAE does) since P96 has palette emulation problems with
 * ARGB32 boards, see InitPicasso96().  16-bit is big-endian (CyberGraphX
 * RGB16/RGB15), as on the PPC-era cards (CyberVision PPC, BVision PPC):
 * software that writes pixels itself assumes it (the WarpOS demo
 * "PowerUp" copies big-endian R5G6B5 texels straight to the screen), and
 * it is the host's own byte order.  The PC formats used before swapped
 * the bytes of every such pixel. */
#define P96_HOST_FORMATS (RGBFF_CLUT | RGBFF_R5G6B5 | RGBFF_R5G5B5 | RGBFF_B8G8R8A8)

/* Full refresh interval (in frames) used while the JIT is active.  JIT
 * compiled code may write into the RTG frame buffer without going through
 * the gfxmem bank handlers, so those writes are never reported. */
#define P96_JIT_REFRESH_FRAMES 50

static struct {
    uae_u8  *raw;           /* allocated memory                           */
    uae_u32 *buffer;        /* 16-byte aligned ARGB32 frame               */
    int      width;
    int      height;
    int      pitch;         /* bytes per row of buffer                    */
    int      alloc_bytes;

    int      active;        /* RTG display switched on                    */
    int      full_refresh;  /* present everything (the host lost it)    */
    int      check_all;     /* convert everything, present what changed   */
    int      dirty_first;
    int      dirty_last;
    int      frame_counter;

    uae_u32  rgbx16_format; /* format the 16-bit table was built for      */
    uae_u32 *rgbx16;        /* 65536 entries: big-endian u16 -> ARGB32    */
    uae_u32  clut[256];     /* CLUT -> ARGB32                             */
} p96;

/* Hardware sprite: the RTG mouse pointer, drawn over the converted lines.
 * With the magic mouse set to show only the host pointer it is left out
 * (bit 0 of magic_sprite_mask, as for the native sprite 0). */
#define P96_SPRITE_MAX 128

static struct {
    int     on;
    int     w, h;
    int     x, y;           /* top left corner, display relative          */
    int     hidden;         /* hidden for the host pointer last vsync      */
    uae_u8  pix[P96_SPRITE_MAX * P96_SPRITE_MAX];
    uae_u32 col[4];
} p96spr = { 0, 0, 0, 0, 0, 0, { 0 }, { 0, 0xffcc4422, 0xff000000, 0xffeecc88 } };

/****************************************************************************/

static void p96_reset_dirty (void)
{
    p96.dirty_first = 0x7fffffff;
    p96.dirty_last  = -1;
    p96.full_refresh = 0;
    p96.check_all = 0;
}

static void p96_free_buffer (void)
{
    if (p96.raw)
	free (p96.raw);
    p96.raw = NULL;
    p96.buffer = NULL;
    p96.alloc_bytes = 0;
}

static int p96_alloc_buffer (int width, int height)
{
    int pitch = width * 4;
    int bytes = pitch * height;

    if (width <= 0 || height <= 0)
	return 0;

    if (bytes > p96.alloc_bytes) {
	p96_free_buffer ();
	p96.raw = malloc (bytes + 16);
	if (!p96.raw) {
	    write_log ("P96: Out of memory for a %dx%d host frame buffer\n", width, height);
	    return 0;
	}
	p96.buffer = (uae_u32 *)(((unsigned long)p96.raw + 15) & ~15UL);
	p96.alloc_bytes = bytes;
    }
    p96.width  = width;
    p96.height = height;
    p96.pitch  = pitch;
    memset (p96.buffer, 0, bytes);
    return 1;
}

/* Build the lookup table for the 15/16-bit formats.  The index is the
 * pixel as read big-endian from memory (byte 0 in bits 15..8).  */
static int p96_build_rgbx16 (uae_u32 format)
{
    int v;

    if (p96.rgbx16 && p96.rgbx16_format == format)
	return 1;

    if (!p96.rgbx16) {
	p96.rgbx16 = malloc (65536 * sizeof (uae_u32));
	if (!p96.rgbx16)
	    return 0;
    }

    for (v = 0; v < 65536; v++) {
	uae_u16 swapped = (uae_u16)((v >> 8) | ((v & 0xff) << 8));
	uae_u16 p;
	int r, g, b, gbits = 5;

	switch (format) {
	case RGBFB_R5G6B5PC:
	    p = swapped; r = (p >> 11) & 31; g = (p >> 5) & 63; b = p & 31; gbits = 6;
	    break;
	case RGBFB_R5G5B5PC:
	    p = swapped; r = (p >> 10) & 31; g = (p >> 5) & 31; b = p & 31;
	    break;
	case RGBFB_R5G6B5:
	    p = v;       r = (p >> 11) & 31; g = (p >> 5) & 63; b = p & 31; gbits = 6;
	    break;
	case RGBFB_R5G5B5:
	    p = v;       r = (p >> 10) & 31; g = (p >> 5) & 31; b = p & 31;
	    break;
	case RGBFB_B5G6R5PC:
	    p = swapped; b = (p >> 11) & 31; g = (p >> 5) & 63; r = p & 31; gbits = 6;
	    break;
	case RGBFB_B5G5R5PC:
	default:
	    p = swapped; b = (p >> 10) & 31; g = (p >> 5) & 31; r = p & 31;
	    break;
	}
	r = (r << 3) | (r >> 2);
	b = (b << 3) | (b >> 2);
	g = (gbits == 6) ? ((g << 2) | (g >> 4)) : ((g << 3) | (g >> 2));
	p96.rgbx16[v] = 0xff000000 | (r << 16) | (g << 8) | b;
    }
    p96.rgbx16_format = format;
    return 1;
}

static int p96_is_16bit (uae_u32 format)
{
    switch (format) {
    case RGBFB_R5G6B5PC: case RGBFB_R5G5B5PC:
    case RGBFB_R5G6B5:   case RGBFB_R5G5B5:
    case RGBFB_B5G6R5PC: case RGBFB_B5G5R5PC:
	return 1;
    }
    return 0;
}

static int p96_bytes_per_pixel (uae_u32 format)
{
    switch (format) {
    case RGBFB_CLUT:
	return 1;
    case RGBFB_R8G8B8: case RGBFB_B8G8R8:
	return 3;
    case RGBFB_A8R8G8B8: case RGBFB_A8B8G8R8:
    case RGBFB_R8G8B8A8: case RGBFB_B8G8R8A8:
	return 4;
    default:
	return p96_is_16bit (format) ? 2 : 0;
    }
}

/* Convert one row of Amiga RTG pixels into ARGB32 (WinUAE copyrow()). */
static void p96_convert_row (uae_u32 *dst, const uae_u8 *src, int width, uae_u32 format)
{
    int x;

    switch (format) {
    case RGBFB_CLUT:
	for (x = 0; x < width; x++)
	    dst[x] = p96.clut[src[x]];
	break;

    case RGBFB_R5G6B5PC: case RGBFB_R5G5B5PC:
    case RGBFB_R5G6B5:   case RGBFB_R5G5B5:
    case RGBFB_B5G6R5PC: case RGBFB_B5G5R5PC:
	for (x = 0; x < width; x++, src += 2)
	    dst[x] = p96.rgbx16[(src[0] << 8) | src[1]];
	break;

    case RGBFB_A8R8G8B8:
	for (x = 0; x < width; x++, src += 4)
	    dst[x] = 0xff000000 | (src[1] << 16) | (src[2] << 8) | src[3];
	break;
    case RGBFB_B8G8R8A8:
	for (x = 0; x < width; x++, src += 4)
	    dst[x] = 0xff000000 | (src[2] << 16) | (src[1] << 8) | src[0];
	break;
    case RGBFB_R8G8B8A8:
	for (x = 0; x < width; x++, src += 4)
	    dst[x] = 0xff000000 | (src[0] << 16) | (src[1] << 8) | src[2];
	break;
    case RGBFB_A8B8G8R8:
	for (x = 0; x < width; x++, src += 4)
	    dst[x] = 0xff000000 | (src[3] << 16) | (src[2] << 8) | src[1];
	break;

    case RGBFB_R8G8B8:
	for (x = 0; x < width; x++, src += 3)
	    dst[x] = 0xff000000 | (src[0] << 16) | (src[1] << 8) | src[2];
	break;
    case RGBFB_B8G8R8:
	for (x = 0; x < width; x++, src += 3)
	    dst[x] = 0xff000000 | (src[2] << 16) | (src[1] << 8) | src[0];
	break;

    default:
	for (x = 0; x < width; x++)
	    dst[x] = 0xff000000;
	break;
    }
}

static int p96_sprite_visible (void)
{
    return p96spr.on && p96spr.w > 0 && p96spr.h > 0 && !p96spr.hidden;
}

/* Lines covered by the sprite must be converted (and so redrawn) again */
static void p96_sprite_invalidate (void)
{
    if (p96spr.on && p96spr.w > 0 && p96spr.h > 0)
	DX_Invalidate (p96spr.y < 0 ? 0 : p96spr.y, p96spr.y + p96spr.h - 1);
}

static void p96_sprite_row (uae_u32 *dst, int y, int width)
{
    const uae_u8 *s;
    int x, x0, x1;

    y -= p96spr.y;
    if (y < 0 || y >= p96spr.h)
	return;
    s = p96spr.pix + y * p96spr.w;
    x0 = p96spr.x < 0 ? -p96spr.x : 0;
    x1 = p96spr.w;
    if (p96spr.x + x1 > width)
	x1 = width - p96spr.x;
    for (x = x0; x < x1; x++) {
	if (s[x])
	    dst[p96spr.x + x] = p96spr.col[s[x]];
    }
}

void MorphP96_SpriteImage (int w, int h, const unsigned char *pixels)
{
    p96_sprite_invalidate ();
    if (w > P96_SPRITE_MAX)
	w = P96_SPRITE_MAX;
    if (h > P96_SPRITE_MAX)
	h = P96_SPRITE_MAX;
    if (!pixels)
	w = h = 0;
    p96spr.w = w;
    p96spr.h = h;
    if (w && h)
	memcpy (p96spr.pix, pixels, w * h);
    p96_sprite_invalidate ();
}

void MorphP96_SpriteColor (int index, unsigned long rgb)
{
    if (index < 1 || index > 3)
	return;
    p96spr.col[index] = 0xff000000 | (uae_u32)rgb;
    p96_sprite_invalidate ();
}

void MorphP96_SpritePos (int x, int y)
{
    if (x == p96spr.x && y == p96spr.y)
	return;
    p96_sprite_invalidate ();
    p96spr.x = x;
    p96spr.y = y;
    p96_sprite_invalidate ();
}

void MorphP96_SpriteShow (int on)
{
    p96_sprite_invalidate ();
    p96spr.on = on;
    p96_sprite_invalidate ();
}

/* Convert the visible lines first..last (display relative) into the host
 * buffer.  Returns the number of lines converted. */
/* One converted row, compared with the frame buffer's before it is
 * written: only rows that changed are presented (uploading to the host is
 * what costs). Rows wider than this are written without comparing. */
#define P96_ROW_MAX 4096
static uae_u32 p96_row[P96_ROW_MAX];

/* Converts the lines first..last into the frame buffer; *pfirst/*plast
 * become the lines that changed (all of them if force). The number of
 * changed lines. */
static int p96_convert_lines (int *pfirst, int *plast, int force)
{
    int first = *pfirst, last = *plast, changed_first = -1, changed_last = -1;
    struct picasso96_state_struct *st = &picasso96_state;
    uae_u32 format = st->RGBFormat;
    int bpp = p96_bytes_per_pixel (format);
    int width = st->Width < p96.width ? st->Width : p96.width;
    int sprite = p96_sprite_visible ();
    int y;

    if (last >= p96.height)
	last = p96.height - 1;
    if (first < 0)
	first = 0;
    if (first > last)
	return 0;

    if (p96_is_16bit (format) && !p96_build_rgbx16 (format))
	bpp = 0;
    /* A screen narrower than the mode (a 320 wide screen in a 640 wide
     * mode): only its own row is shown, the rest is black, instead of
     * running on into the next rows. */
    if (bpp && st->BytesPerRow) {
	int rowpix = st->BytesPerRow / bpp - st->XOffset;
	if (width > rowpix)
	    width = rowpix > 0 ? rowpix : 0;
    }

    for (y = first; y <= last; y++) {
	uae_u32 *row = (uae_u32 *)((uae_u8 *)p96.buffer + y * p96.pitch);
	int compare = !force && p96.width <= P96_ROW_MAX;
	uae_u32 *dst = compare ? p96_row : row;
	int ok = 0;

	if (bpp && width > 0 && st->BytesPerRow && gfxmemory && y < st->Height
	    && (!st->VirtualHeight || y + st->YOffset < st->VirtualHeight)
	    && st->Address >= gfxmem_start) {
	    uae_u32 off = (st->Address - gfxmem_start)
			  + (uae_u32)(y + st->YOffset) * st->BytesPerRow
			  + (uae_u32)st->XOffset * bpp;

	    if (st->YOffset >= 0 && st->XOffset >= 0
		&& off + (uae_u32)width * bpp <= allocated_gfxmem) {
		p96_convert_row (dst, gfxmemory + off, width, format);
		if (width < p96.width)
		    memset (dst + width, 0, (p96.width - width) * 4);
		ok = 1;
	    }
	}
	if (!ok)
	    memset (dst, 0, p96.width * 4);
	if (sprite)
	    p96_sprite_row (dst, y, p96.width);
	if (compare) {
	    if (!memcmp (row, dst, p96.width * 4))
		continue;
	    memcpy (row, dst, p96.width * 4);
	}
	if (changed_first < 0)
	    changed_first = y;
	changed_last = y;
    }
    *pfirst = changed_first;
    *plast = changed_last;
    return changed_first < 0 ? 0 : changed_last - changed_first + 1;
}

/****************************************************************************/
/* Interface for morphos-win.c                                              */

int MorphP96_IsActive (void)
{
    return p96.active && p96.buffer != NULL;
}

const unsigned char *MorphP96_Buffer (void)
{
    return (const unsigned char *)p96.buffer;
}

int MorphP96_Width (void)  { return p96.width;  }
int MorphP96_Height (void) { return p96.height; }
int MorphP96_Pitch (void)  { return p96.pitch;  }

void MorphP96_InvalidateAll (void)
{
    p96.full_refresh = 1;
}

void MorphP96_Shutdown (void)
{
    p96.active = 0;
    p96_free_buffer ();
    if (p96.rgbx16)
	free (p96.rgbx16);
    p96.rgbx16 = NULL;
}

/* Called from picasso_handle_vsync() after picasso96.c has flushed its
 * pending line.  Converts and presents the dirty part of the screen. */
void gfx_flush_picasso (void)
{
    int first, last, force, pictures;

    pictures = MorphUAE_RtgOverlayVsync ();
    if (!MorphP96_IsActive ())
	return;

    /* the magic mouse switched between the host and the Amiga pointer */
    if (p96spr.hidden != !(magic_sprite_mask & 1)) {
	p96spr.hidden = !(magic_sprite_mask & 1);
	p96_sprite_invalidate ();
    }

    if (currprefs.cachesize && ++p96.frame_counter >= P96_JIT_REFRESH_FRAMES) {
	p96.frame_counter = 0;
	p96.check_all = 1;
    }

    force = p96.full_refresh;
    if (p96.full_refresh || p96.check_all) {
	first = 0;
	last  = p96.height - 1;
    } else {
	first = p96.dirty_first;
	last  = p96.dirty_last;
    }
    p96_reset_dirty ();

    if (last < first) {
	if (pictures)
	    MorphUAE_P96Present (0, 0);
	return;
    }
    if (last >= p96.height)
	last = p96.height - 1;
    if (first < 0)
	first = 0;

    /* Only the lines that changed go to the host, unless it lost the
     * picture (full_refresh): invalidations may be speculative (the JIT's
     * once a second, native PPC code's every frame).  A new 3D picture
     * needs a present of its own with the TinyGL renderer. */
    if (p96_convert_lines (&first, &last, force) > 0)
	MorphUAE_P96Present (first, last);
    else if (pictures)
	MorphUAE_P96Present (0, 0);
}

/****************************************************************************/
/* Host interface used by picasso96.c                                       */

/* Resolutions offered to the Amiga.  Modes larger than the Workbench
 * screen are skipped (they would only be shown scaled down).  320x240 is
 * offered for CyberGraphX demos; morphos-win.c shows modes up to 400x300
 * at 2x (or more) so they are not tiny.  */
static const struct { int w, h; } p96_resolutions[] = {
    /* 320x240: CyberGraphX/WarpOS demos ask BestCModeIDTagList for it;
     * without it they got 640x400 and showed a 320-wide screen on a
     * 640-wide display (two lines side by side: "PowerUp"). */
    {  320,  240 }, {  640,  400 }, {  640,  480 }, {  640,  512 },
    {  800,  480 }, {  800,  600 }, { 1024,  600 }, { 1024,  768 },
    { 1152,  864 }, { 1280,  720 }, { 1280,  800 }, { 1280, 1024 },
    { 1366,  768 }, { 1440,  900 }, { 1600,  900 }, { 1600, 1200 },
    { 1680, 1050 }, { 1920, 1080 }, { 1920, 1200 }, { 2560, 1440 },
    {    0,    0 }
};

static int p96_add_resolution (int count, int w, int h)
{
    static const int depths[] = { 1, 2, 4 };
    unsigned int i;

    for (i = 0; i < sizeof depths / sizeof depths[0]; i++) {
	if (count >= MAX_PICASSO_MODES)
	    break;
	DisplayModes[count].res.width  = w;
	DisplayModes[count].res.height = h;
	DisplayModes[count].depth      = depths[i];
	DisplayModes[count].refresh    = 60;
	count++;
    }
    return count;
}

int DX_FillResolutions (uae_u16 *ppixel_format)
{
    int desk_w = 0, desk_h = 0;
    int count = 0, i, have_desktop = 0;

    MorphUAE_P96GetDesktopSize (&desk_w, &desk_h);
    if (desk_w < 640 || desk_h < 480) {
	desk_w = 1024;
	desk_h = 768;
    }

    for (i = 0; p96_resolutions[i].w; i++) {
	int w = p96_resolutions[i].w, h = p96_resolutions[i].h;

	/* Always keep the basic 640x480/800x600 modes. */
	if ((w > desk_w || h > desk_h) && !(w <= 800 && h <= 600))
	    continue;
	if (w == desk_w && h == desk_h)
	    have_desktop = 1;
	if (count + 3 > MAX_PICASSO_MODES)
	    break;
	count = p96_add_resolution (count, w, h);
    }
    if (!have_desktop && count + 3 <= MAX_PICASSO_MODES)
	count = p96_add_resolution (count, desk_w, desk_h);

    /* The format of our host frame buffer as far as picasso96.c is
     * concerned.  Do not use A8R8G8B8 here: that would enable the
     * byte-swap work-around in InitPicasso96() and drop the other
     * formats. */
    picasso_vidinfo.rgbformat = RGBFB_B8G8R8A8;
    *ppixel_format = P96_HOST_FORMATS;

    write_log ("P96: %d display modes (desktop %dx%d)\n", count, desk_w, desk_h);
    return count;
}

int DX_BitsPerCannon (void)
{
    return 8;
}

void DX_SetPalette (int start, int count)
{
    int i;

    if (start < 0)
	start = 0;
    if (start + count > 256)
	count = 256 - start;

    for (i = start; i < start + count; i++) {
	picasso_vidinfo.clut[i] = p96.clut[i] = 0xff000000
	    | (picasso96_state.CLUT[i].Red   << 16)
	    | (picasso96_state.CLUT[i].Green <<  8)
	    |  picasso96_state.CLUT[i].Blue;
    }
    if (count > 0 && picasso96_state.RGBFormat == RGBFB_CLUT)
	p96.full_refresh = 1;
}

void DX_SetPalette_vsync (void)
{
}

void DX_Invalidate (int first, int last)
{
    if (first < 0)
	first = 0;
    if (last < first)
	return;
    if (first < p96.dirty_first)
	p96.dirty_first = first;
    if (last > p96.dirty_last)
	p96.dirty_last = last;
}

/* No accelerated host operations: picasso96.c does the work in the Amiga
 * frame buffer and reports the modified area through DX_Invalidate(). */
int DX_Fill (int dstx, int dsty, int width, int height, uae_u32 color, RGBFTYPE rgbtype)
{
    return 0;
}

int DX_Blit (int srcx, int srcy, int dstx, int dsty, int width, int height, BLIT_OPCODE opcode)
{
    return 0;
}

void gfx_set_picasso_modeinfo (int w, int h, int depth, int rgbfmt)
{
    int changed = (w != p96.width || h != p96.height);

    /* Also called on every SetPanning (each flip of a double buffered
     * screen): the 3D pictures go only with a new size. */
    if (changed)
	MorphUAE_RtgOverlayClear ();

    write_log ("P96: Mode %dx%d, %d bit, RGB format %d\n", w, h, depth, rgbfmt);

    picasso_vidinfo.width     = w;
    picasso_vidinfo.height    = h;
    picasso_vidinfo.depth     = depth;
    picasso_vidinfo.pixbytes  = 4;
    picasso_vidinfo.rowbytes  = w * 4;
    picasso_vidinfo.extra_mem = 0;   /* we never get a copy of each write */
    /* Same format as the Amiga side, so that picasso96.c does not try to
     * convert anything itself; the conversion happens here at vsync. */
    picasso_vidinfo.rgbformat = rgbfmt;

    if (changed || !p96.buffer) {
	if (!p96_alloc_buffer (w, h)) {
	    p96.width = p96.height = p96.pitch = 0;
	    return;
	}
    }
    if (p96_is_16bit (rgbfmt))
	p96_build_rgbx16 (rgbfmt);

    p96_reset_dirty ();
    p96.full_refresh = 1;

    if (changed && p96.active)
	MorphUAE_P96StateChanged ();
}

void gfx_set_picasso_baseaddr (uaecptr a)
{
}

void gfx_set_picasso_state (int on)
{
    on = on ? 1 : 0;
    if (on != p96.active)
	MorphUAE_RtgOverlayClear ();
    if (on == p96.active)
	return;

    write_log ("P96: Switching to %s display\n", on ? "RTG" : "native");
    p96.active = on;
    p96_reset_dirty ();
    p96.full_refresh = 1;
    p96.frame_counter = 0;
    MorphUAE_P96StateChanged ();
}

uae_u8 *gfx_lock_picasso (void)
{
    return (uae_u8 *)p96.buffer;
}

void gfx_unlock_picasso (void)
{
}

#endif /* PICASSO96 */
