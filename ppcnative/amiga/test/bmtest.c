/*
 * BMTest: opens the screen the WarpOS demo "PowerUp" opens (640x480, depth
 * 32, mode from BestCModeIDTagList) and tries AllocBitMap with the demo's
 * arguments and variants of them, printing each result. 68k only: it shows
 * what the graphics system accepts, without any PPC code.
 *   BMTest [width height depth]
 *   BMTest SCROLL	the demo's second effect: a 320x960 depth 16 screen
 *			shown 240 lines at a time, ScrollVPort between them,
 *			with and without LockBitMapTagList
 * No C library: its own entry, dos output.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <graphics/gfx.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <inline/macros.h>

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct GfxBase *GfxBase;
struct IntuitionBase *IntuitionBase;
struct Library *CyberGfxBase;

#define BestCModeIDTagList(tags) LP1(60, ULONG, BestCModeIDTagList, struct TagItem *, tags, a0, , CyberGfxBase)
#define GetCyberMapAttr(bm, attr) LP2(96, ULONG, GetCyberMapAttr, struct BitMap *, bm, a0, ULONG, attr, d0, , CyberGfxBase)
#define CYBRBIDTG_Depth         0x80050000
#define CYBRBIDTG_NominalWidth  0x80050001
#define CYBRBIDTG_NominalHeight 0x80050002
#define CYBRMATTR_PIXFMT        0x80000001
#define CYBRMATTR_ISCYBERGFX    0x80000008
#define CYBRMATTR_ISLINEARMEM   0x80000009
#define LockBitMapTagList(bm, tags) LP2(168, APTR, LockBitMapTagList, struct BitMap *, bm, a0, struct TagItem *, tags, a1, , CyberGfxBase)
#define UnLockBitMap(handle) LP1NR(174, UnLockBitMap, APTR, handle, a0, , CyberGfxBase)
#define LBMI_BASEADDRESS        0x84001007

static int run(void);

__asm__(
	"	.text\n"
	"	.globl	_start\n"
	"_start:\n"
	"	jmp	_entry\n"
);

int entry(void) {
	int result = RETURN_FAIL;
	SysBase = *(struct ExecBase **) 4;
	DOSBase = (struct DosLibrary *) OpenLibrary("dos.library", 37);
	if (DOSBase) {
		result = run();
		CloseLibrary((struct Library *) DOSBase);
	}
	return result;
}

static void say(const char *format, ULONG a, ULONG b, ULONG c, ULONG d) {
	ULONG v[4];
	v[0] = a; v[1] = b; v[2] = c; v[3] = d;
	VPrintf((STRPTR) format, v);
}

static ULONG number(STRPTR *p) {
	ULONG n = 0;
	while (**p == ' ' || **p == '\t') (*p)++;
	while (**p >= '0' && **p <= '9') n = n * 10 + *(*p)++ - '0';
	return n;
}

static void describe(const char *what, struct BitMap *bm) {
	say("  %s: bitmap $%08lx, width %ld, height %ld,", (ULONG) what, (ULONG) bm,
	    GetBitMapAttr(bm, BMA_WIDTH), GetBitMapAttr(bm, BMA_HEIGHT));
	say(" depth %ld, flags $%08lx", GetBitMapAttr(bm, BMA_DEPTH), GetBitMapAttr(bm, BMA_FLAGS), 0, 0);
	if (CyberGfxBase && GetCyberMapAttr(bm, CYBRMATTR_ISCYBERGFX))
		say(", RTG pixel format %ld, linear %ld\n", GetCyberMapAttr(bm, CYBRMATTR_PIXFMT),
		    GetCyberMapAttr(bm, CYBRMATTR_ISLINEARMEM), 0, 0);
	else
		say(", not an RTG bitmap\n", 0, 0, 0, 0);
}

static void try(ULONG w, ULONG h, ULONG depth, ULONG flags, struct BitMap *friend, const char *note) {
	struct BitMap *bm = AllocBitMap(w, h, depth, flags, friend);
	say("AllocBitMap(%ld, %ld, %ld, ", w, h, depth, 0);
	say("$%08lx, %s): ", flags, (ULONG) (friend ? "friend = screen" : "no friend"), 0, 0);
	if (bm) {
		say("ok  [%s]\n", (ULONG) note, 0, 0, 0);
		describe("new", bm);
		WaitBlit();
		FreeBitMap(bm);
	} else {
		say("FAILED  [%s]\n", (ULONG) note, 0, 0, 0);
	}
}

static void scroll(struct Screen *screen, int lines) {
	struct ViewPort *vp = &screen->ViewPort;
	int i;
	for (i = 0; i < 3; i++) {
		say("  ScrollVPort to line %ld ... ", i * lines, 0, 0, 0);
		Flush(Output());
		vp->RasInfo->RyOffset = i * lines;
		ScrollVPort(vp);
		say("returned\n", 0, 0, 0, 0);
		Flush(Output());
		Delay(25);
	}
	vp->RasInfo->RyOffset = 0;
	ScrollVPort(vp);
}

static int scrollTest(void) {
	struct TagItem modeTags[4], screenTags[6], lockTags[2];
	struct Screen *screen;
	struct BitMap *bm;
	ULONG mode, base = 0;
	APTR handle;

	modeTags[0].ti_Tag = CYBRBIDTG_Depth;         modeTags[0].ti_Data = 16;
	modeTags[1].ti_Tag = CYBRBIDTG_NominalWidth;  modeTags[1].ti_Data = 320;
	modeTags[2].ti_Tag = CYBRBIDTG_NominalHeight; modeTags[2].ti_Data = 240;
	modeTags[3].ti_Tag = TAG_DONE;
	mode = BestCModeIDTagList(modeTags);
	say("BestCModeIDTagList(320 x 240, depth 16) -> $%08lx\n", mode, 0, 0, 0);
	screenTags[0].ti_Tag = SA_Width;     screenTags[0].ti_Data = 320;
	screenTags[1].ti_Tag = SA_Height;    screenTags[1].ti_Data = 960;
	screenTags[2].ti_Tag = SA_DisplayID; screenTags[2].ti_Data = mode;
	screenTags[3].ti_Tag = SA_Depth;     screenTags[3].ti_Data = 16;
	screenTags[4].ti_Tag = SA_Type;      screenTags[4].ti_Data = CUSTOMSCREEN;
	screenTags[5].ti_Tag = TAG_DONE;
	screen = OpenScreenTagList(NULL, screenTags);
	if (!screen) {
		say("OpenScreenTagList(320 x 960, depth 16) failed\n", 0, 0, 0, 0);
		return RETURN_FAIL;
	}
	bm = screen->RastPort.BitMap;
	say("screen $%08lx, %ld x %ld\n", (ULONG) screen, screen->Width, screen->Height, 0);
	describe("screen", bm);
	say("without a lock:\n", 0, 0, 0, 0);
	scroll(screen, 240);
	lockTags[0].ti_Tag = LBMI_BASEADDRESS; lockTags[0].ti_Data = (ULONG) &base;
	lockTags[1].ti_Tag = TAG_DONE;
	handle = LockBitMapTagList(bm, lockTags);
	say("LockBitMapTagList -> $%08lx, base address $%08lx\n", (ULONG) handle, base, 0, 0);
	if (handle) {
		say("with the bitmap locked:\n", 0, 0, 0, 0);
		scroll(screen, 240);
		UnLockBitMap(handle);
		say("unlocked\n", 0, 0, 0, 0);
	}
	CloseScreen(screen);
	return RETURN_OK;
}

static int run(void) {
	STRPTR p = GetArgStr();
	ULONG w = number(&p), h = number(&p), depth = number(&p), mode;
	struct TagItem modeTags[4], screenTags[6];
	struct Screen *screen;
	struct BitMap *friend;

	if (!w) w = 640;
	if (!h) h = 480;
	if (!depth) depth = 32;
	GfxBase = (struct GfxBase *) OpenLibrary("graphics.library", 39);
	IntuitionBase = (struct IntuitionBase *) OpenLibrary("intuition.library", 39);
	CyberGfxBase = OpenLibrary("cybergraphics.library", 40);
	if (!GfxBase || !IntuitionBase || !CyberGfxBase) {
		say("BMTest: needs graphics/intuition 39 and cybergraphics.library 40\n", 0, 0, 0, 0);
		goto out;
	}
	say("graphics.library %ld.%ld, cybergraphics.library %ld.%ld\n",
	    GfxBase->LibNode.lib_Version, GfxBase->LibNode.lib_Revision,
	    CyberGfxBase->lib_Version, CyberGfxBase->lib_Revision);
	say("free memory: %ld bytes (chip %ld)\n", AvailMem(MEMF_ANY), AvailMem(MEMF_CHIP), 0, 0);
	{
		STRPTR q = GetArgStr();
		while (*q == ' ') q++;
		if ((q[0] | 32) == 's' && (q[1] | 32) == 'c') {
			scrollTest();
			goto out;
		}
	}

	modeTags[0].ti_Tag = CYBRBIDTG_Depth;         modeTags[0].ti_Data = depth;
	modeTags[1].ti_Tag = CYBRBIDTG_NominalWidth;  modeTags[1].ti_Data = w;
	modeTags[2].ti_Tag = CYBRBIDTG_NominalHeight; modeTags[2].ti_Data = h;
	modeTags[3].ti_Tag = TAG_DONE;
	mode = BestCModeIDTagList(modeTags);
	say("BestCModeIDTagList(%ld x %ld, depth %ld) -> $%08lx\n", w, h, depth, mode);

	/* Before the screen: no friend */
	try(w, h, depth, 0x00050017, NULL, "the demo's flags, before the screen");

	screenTags[0].ti_Tag = SA_Width;     screenTags[0].ti_Data = w;
	screenTags[1].ti_Tag = SA_Height;    screenTags[1].ti_Data = h;
	screenTags[2].ti_Tag = SA_DisplayID; screenTags[2].ti_Data = mode;
	screenTags[3].ti_Tag = SA_Depth;     screenTags[3].ti_Data = depth;
	screenTags[4].ti_Tag = SA_Type;      screenTags[4].ti_Data = CUSTOMSCREEN;
	screenTags[5].ti_Tag = TAG_DONE;
	screen = OpenScreenTagList(NULL, screenTags);
	if (!screen) {
		say("OpenScreenTagList failed\n", 0, 0, 0, 0);
		goto out;
	}
	friend = screen->RastPort.BitMap;
	say("screen $%08lx\n", (ULONG) screen, 0, 0, 0);
	describe("screen", friend);

	try(w, h, depth, 0x00050017, friend, "exactly what the demo asks");
	try(w, h, depth, 0x00000017, friend, "without the unknown bits $00050000");
	try(w, h, depth, 0x00000013, friend, "also without INTERLEAVED");
	try(w, h, depth, 0x00000003, friend, "CLEAR|DISPLAYABLE");
	try(w, h, depth, 0x00000002, friend, "DISPLAYABLE");
	try(w, h, depth, 0x00010017, friend, "only bit $00010000");
	try(w, h, depth, 0x00040017, friend, "only bit $00040000");
	try(w, h, depth, 0x00050017, NULL, "the demo's flags, no friend");
	try(w, h, depth, 0x00000017, NULL, "no unknown bits, no friend");
	try(w, h, 8, 0x00000017, friend, "depth 8");

	Delay(25);
	CloseScreen(screen);
out:
	if (CyberGfxBase) CloseLibrary(CyberGfxBase);
	if (IntuitionBase) CloseLibrary((struct Library *) IntuitionBase);
	if (GfxBase) CloseLibrary((struct Library *) GfxBase);
	return RETURN_OK;
}
