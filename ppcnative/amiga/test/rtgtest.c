/*
 * rtgtest: a PowerUP program (PPC ELF) on its own, to be started like any
 * program, from the shell or from a Workbench icon (ppc.library's LoadSeg
 * patch). It opens a window on the default public screen (an RTG one) and
 * draws a moving pattern into the screen's memory directly from PPC code,
 * as PPC games and demos do: smooth motion means the RTG refresh works.
 * 10 seconds or the close gadget; then the frame rate: on the shell, or in
 * the window's title from Workbench (close the window then).
 *
 * No startup code: r3 = the command line (shell) or 0, r4 = the WBStartup.
 * All the OS calls through PPCCallOS; what the 68k side reads is static
 * (card memory), not on the stack.
 */
typedef unsigned long ULONG;
typedef long LONG;
typedef unsigned short UWORD;
typedef unsigned char UBYTE;

struct Caos { ULONG offset, m68kCache, ppcCache, pad[4]; ULONG regs[15]; };	/* d0 at 28 */
ULONG PPCCallOS(struct Caos *caos);
void PPCprintf(const char *format, ...);
void PPCsprintf(char *buffer, const char *format, ...);
void *PPCCreateTimerObject(ULONG *tags);
void PPCDeleteTimerObject(void *timer);
void PPCSetTimerObject(void *timer, ULONG tag, ULONG *value);
void PPCGetTimerObject(void *timer, ULONG tag, unsigned long long *value);

#define PPCTIMERTAG_CPU		0x80024001
#define PPCTIMERTAG_START	0x80024011
#define PPCTIMERTAG_STOP	0x80024012
#define PPCTIMERTAG_DIFFMICRO	0x80024016

#define WA_Dummy	0x80000063
#define WA_Left		(WA_Dummy + 0x00)
#define WA_Top		(WA_Dummy + 0x01)
#define WA_IDCMP	(WA_Dummy + 0x07)
#define WA_Title	(WA_Dummy + 0x0B)
#define WA_InnerWidth	(WA_Dummy + 0x13)
#define WA_InnerHeight	(WA_Dummy + 0x14)
#define WA_DragBar	(WA_Dummy + 0x1F)
#define WA_DepthGadget	(WA_Dummy + 0x20)
#define WA_CloseGadget	(WA_Dummy + 0x21)
#define WA_Activate	(WA_Dummy + 0x26)
#define WA_RMBTrap	(WA_Dummy + 0x27)
#define IDCMP_CLOSEWINDOW 0x200
#define CYBRMATTR_ISCYBERGFX 0x80000008
#define LBMI_PIXFMT	 0x84001004
#define LBMI_BYTESPERPIX 0x84001005
#define LBMI_BYTESPERROW 0x84001006
#define LBMI_BASEADDRESS 0x84001007

#define W 320
#define H 200

static struct Caos caos;
static ULONG winTags[24], lockTags[10], timerTags[4];
static ULONG base, bpr, bpp, fmt;
static char resultText[100];

static ULONG os(ULONG lib, LONG lvo, ULONG d0, ULONG d1, ULONG a0, ULONG a1, ULONG a2) {
	int i;
	for (i = 0; i < 15; i++) caos.regs[i] = 0;
	caos.offset = (ULONG) lvo;
	caos.regs[0] = d0;
	caos.regs[1] = d1;
	caos.regs[8] = a0;
	caos.regs[9] = a1;
	caos.regs[10] = a2;
	caos.regs[14] = lib;
	return PPCCallOS(&caos);
}

#define L(a) (*(volatile ULONG *) (a))
#define W16(a) (*(volatile UWORD *) (a))
#define B8(a) (*(volatile UBYTE *) (a))

static int closeClicked(ULONG sys, ULONG win) {
	ULONG port = L(win + 86), msg;
	int closed = 0;
	while ((msg = os(sys, -372, 0, 0, port, 0, 0))) {	/* GetMsg */
		if (L(msg + 20) == IDCMP_CLOSEWINDOW) closed = 1;
		os(sys, -378, 0, 0, 0, msg, 0);			/* ReplyMsg */
	}
	return closed;
}

int _start(char *line, ULONG wbMsg) {
	ULONG sys = L(4), intuition, gfx, cgx, win, bm, lock, frames = 0, rc = 20;
	ULONG x0, y0, x, y, phase, row;
	unsigned long long us = 0;
	void *timer;
	int closed = 0;

	intuition = os(sys, -552, 39, 0, 0, (ULONG) "intuition.library", 0);
	gfx = os(sys, -552, 39, 0, 0, (ULONG) "graphics.library", 0);
	cgx = os(sys, -552, 40, 0, 0, (ULONG) "cybergraphics.library", 0);
	if (!intuition || !gfx || !cgx) {
		if (line) PPCprintf("rtgtest: needs intuition 39, graphics 39, cybergraphics 40\n");
		goto out;
	}
	winTags[0] = WA_Left; winTags[1] = 40;
	winTags[2] = WA_Top; winTags[3] = 40;
	winTags[4] = WA_InnerWidth; winTags[5] = W;
	winTags[6] = WA_InnerHeight; winTags[7] = H;
	winTags[8] = WA_Title; winTags[9] = (ULONG) "rtgtest: PPC draws here";
	winTags[10] = WA_IDCMP; winTags[11] = IDCMP_CLOSEWINDOW;
	winTags[12] = WA_DragBar; winTags[13] = 1;
	winTags[14] = WA_DepthGadget; winTags[15] = 1;
	winTags[16] = WA_CloseGadget; winTags[17] = 1;
	winTags[18] = WA_Activate; winTags[19] = 1;
	winTags[20] = WA_RMBTrap; winTags[21] = 1;
	winTags[22] = 0;
	win = os(intuition, -606, 0, 0, 0, (ULONG) winTags, 0);	/* OpenWindowTagList */
	if (!win) {
		if (line) PPCprintf("rtgtest: cannot open a window\n");
		goto out;
	}
	bm = L(L(win + 50) + 4);					/* RPort->BitMap */
	if (!os(cgx, -96, CYBRMATTR_ISCYBERGFX, 0, bm, 0, 0)) {	/* GetCyberMapAttr */
		os(intuition, -276, 0, 0, win, (ULONG) "rtgtest: not an RTG screen", (ULONG) -1);
		if (line) PPCprintf("rtgtest: the public screen is not an RTG (CyberGraphX/P96) screen\n");
		while (!closeClicked(sys, win)) os(gfx, -270, 0, 0, 0, 0, 0);
		os(intuition, -72, 0, 0, win, 0, 0);
		goto out;
	}
	lockTags[0] = LBMI_BASEADDRESS; lockTags[1] = (ULONG) &base;
	lockTags[2] = LBMI_BYTESPERROW; lockTags[3] = (ULONG) &bpr;
	lockTags[4] = LBMI_BYTESPERPIX; lockTags[5] = (ULONG) &bpp;
	lockTags[6] = LBMI_PIXFMT; lockTags[7] = (ULONG) &fmt;
	lockTags[8] = 0;
	lock = os(cgx, -168, 0, 0, bm, (ULONG) lockTags, 0);	/* LockBitMapTagList */
	if (lock) os(cgx, -174, 0, 0, lock, 0, 0);		/* UnLockBitMap */
	if (!lock || !base || !bpr || !bpp || bpp > 4) {
		if (line) PPCprintf("rtgtest: cannot get the screen's memory\n");
		os(intuition, -72, 0, 0, win, 0, 0);
		goto out;
	}
	if (line)
		PPCprintf("rtgtest: screen memory $%08lx, %ld bytes per row, %ld bytes per pixel (format %ld)\n",
			  base, bpr, bpp, fmt);

	timerTags[0] = PPCTIMERTAG_CPU; timerTags[1] = 1; timerTags[2] = 0;
	timer = PPCCreateTimerObject(timerTags);
	if (timer) PPCSetTimerObject(timer, PPCTIMERTAG_START, 0);
	/* (the window must stay where it is: it is not followed if moved) */
	x0 = (W16(win + 4) + B8(win + 54));	/* LeftEdge + BorderLeft */
	y0 = (W16(win + 6) + B8(win + 55));	/* TopEdge + BorderTop */
	for (phase = 0; !closed; phase += 3, frames++) {
		for (y = 0; y < H; y++) {
			row = base + (y0 + y) * bpr + x0 * bpp;
			for (x = 0; x < W; x++) {
				ULONG v = ((x + phase) ^ (y + (phase >> 1))) & 255;
				ULONG pixel = (v << 16) | (((x * 255) / W) << 8) | ((v + phase) & 255);
				if (bpp == 4) L(row + x * 4) = pixel;
				else if (bpp == 2) W16(row + x * 2) = (UWORD) (((v & 0xf8) << 8) | ((x & 0xfc) << 3) | ((phase >> 3) & 31));
				else if (bpp == 3) { B8(row + x * 3) = v; B8(row + x * 3 + 1) = x; B8(row + x * 3 + 2) = phase; }
				else B8(row + x) = (UBYTE) v;
			}
		}
		closed = closeClicked(sys, win);
		os(gfx, -270, 0, 0, 0, 0, 0);				/* WaitTOF */
		if (timer) {
			PPCSetTimerObject(timer, PPCTIMERTAG_STOP, 0);
			PPCGetTimerObject(timer, PPCTIMERTAG_DIFFMICRO, &us);
			if (us >= 10000000ULL) break;
		}
	}
	if (timer) PPCDeleteTimerObject(timer);
	{
		ULONG ms = (ULONG) (us / 1000), fps10 = ms ? frames * 10000 / ms : 0;
		PPCsprintf(resultText, "rtgtest: %ld frames in %ld ms: %ld.%ld frames/s", frames, ms, fps10 / 10, fps10 % 10);
	}
	if (line) {
		PPCprintf("%s\n", resultText);
	} else if (!closed) {
		/* from Workbench: the result in the title, until closed */
		os(intuition, -276, 0, 0, win, (ULONG) resultText, (ULONG) -1);	/* SetWindowTitles */
		while (!closeClicked(sys, win)) os(gfx, -270, 0, 0, 0, 0, 0);
	}
	os(intuition, -72, 0, 0, win, 0, 0);				/* CloseWindow */
	rc = 0;
out:
	if (cgx) os(sys, -414, 0, 0, 0, cgx, 0);
	if (gfx) os(sys, -414, 0, 0, 0, gfx, 0);
	if (intuition) os(sys, -414, 0, 0, 0, intuition, 0);
	return rc;
}
