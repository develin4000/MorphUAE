/*
 * The spinning cube shared by the four test programs (cube_warp3d.c,
 * cube_agl.c, cube_minigl.c, cube_ogles2.c): the same cube, colours and
 * motion through each of QuarkTex NG's 3D libraries.
 *
 * The cube: 8 corners at +-1, each coloured by its position (the "RGB
 * cube"), so the colours blend across the faces (Gouraud shading); 12
 * triangles, counter-clockwise seen from outside.
 *
 * Quit with the close gadget, Esc or Ctrl-C. Every 5 seconds the program
 * prints its frame rate in the Shell.
 */
#ifndef CUBE_COMMON_H
#define CUBE_COMMON_H

#include <stdarg.h>
#include <exec/types.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>

/* No C library (minirt.c): text goes to the Shell through dos VPrintf,
 * whose format wants every number as a long (%ld, %lu). From Workbench
 * there is no Shell window and nothing is printed. */
static void cube_print(const char *format, ...) {
	va_list args;
	if (!Output())
		return;
	va_start(args, format);
	VPrintf((CONST_STRPTR) format, (APTR) args);
	va_end(args);
}
#define printf cube_print

/* Sine and cosine (no maths library): reduced to -pi..pi, then the series
 * to x^13, which is closer than a float holds. */
static float cube_sin(float x) {
	const float pi = 3.14159265f;
	float x2, term, sum;
	int n;
	while (x > pi)
		x -= 2.0f * pi;
	while (x < -pi)
		x += 2.0f * pi;
	x2 = x * x;
	term = sum = x;
	for (n = 2; n <= 12; n += 2) {
		term = -term * x2 / (float) (n * (n + 1));
		sum += term;
	}
	return sum;
}

static float cube_cos(float x) {
	return cube_sin(x + 1.57079633f);
}

#define CUBE_WIDTH  320
#define CUBE_HEIGHT 240

/* Corner i: x from bit 0, y from bit 1, z from bit 2. */
static float cube_corner(int i, int axis) {
	return (i >> axis) & 1 ? 1.0f : -1.0f;
}

/* Its colour: the same bits as red, green and blue, lifted off black. */
static float cube_colour(int i, int channel) {
	return (i >> channel) & 1 ? 1.0f : 0.25f;
}

/* Two triangles per face, counter-clockwise seen from outside. */
static const unsigned short cube_index[36] = {
	4, 5, 7,  4, 7, 6,	/* +z */
	1, 0, 2,  1, 2, 3,	/* -z */
	5, 1, 3,  5, 3, 7,	/* +x */
	0, 4, 6,  0, 6, 2,	/* -x */
	6, 7, 3,  6, 3, 2,	/* +y */
	0, 1, 5,  0, 5, 4,	/* -y */
};

/* The motion: degrees about y and x for frame n. */
#define CUBE_SPIN_Y(n) ((float) (n) * 1.5f)
#define CUBE_SPIN_X(n) ((float) (n) * 1.0f)

/* m = a * b, column-major 4 x 4 as OpenGL keeps them. */
static void cube_mul(float *m, const float *a, const float *b) {
	float r[16];
	int i, j, k;
	for (i = 0; i < 4; i++)
		for (j = 0; j < 4; j++) {
			float s = 0.0f;
			for (k = 0; k < 4; k++)
				s += a[k * 4 + j] * b[i * 4 + k];
			r[i * 4 + j] = s;
		}
	for (i = 0; i < 16; i++)
		m[i] = r[i];
}

/* What glFrustum(-0.4 * aspect, ..., 1, 20), glTranslatef(0, 0, -4),
 * glRotatef(ay, 0, 1, 0) and glRotatef(ax, 1, 0, 0) make, for the two
 * programs without OpenGL's matrices (Warp3D, ogles2). */
static void cube_mvp(float *m, float aspect, float ay_deg, float ax_deg) {
	const float n = 1.0f, f = 20.0f, top = 0.4f, right = 0.4f * aspect;
	float p[16] = {0}, t[16] = {0}, ry[16] = {0}, rx[16] = {0};
	float ay = ay_deg * 3.14159265f / 180.0f, ax = ax_deg * 3.14159265f / 180.0f;
	float cy = cube_cos(ay), sy = cube_sin(ay), cx = cube_cos(ax), sx = cube_sin(ax);
	p[0] = n / right;
	p[5] = n / top;
	p[10] = (f + n) / (n - f);
	p[11] = -1.0f;
	p[14] = 2.0f * f * n / (n - f);
	t[0] = t[5] = t[10] = t[15] = 1.0f;
	t[14] = -4.0f;
	ry[0] = cy; ry[2] = -sy; ry[5] = 1.0f; ry[8] = sy; ry[10] = cy; ry[15] = 1.0f;
	rx[0] = 1.0f; rx[5] = cx; rx[6] = sx; rx[9] = -sx; rx[10] = cx; rx[15] = 1.0f;
	cube_mul(m, p, t);
	cube_mul(m, m, ry);
	cube_mul(m, m, rx);
}

/* FALSE when the user wants to quit (close gadget, Esc, Ctrl-C). The
 * window may be NULL (then only Ctrl-C counts). */
static BOOL cube_events(struct Window *w) {
	struct IntuiMessage *msg;
	BOOL go = TRUE;
	if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
		go = FALSE;
	if (w && w->UserPort)
		while ((msg = (struct IntuiMessage *) GetMsg(w->UserPort))) {
			if (msg->Class == IDCMP_CLOSEWINDOW || (msg->Class == IDCMP_VANILLAKEY && msg->Code == 27))
				go = FALSE;
			ReplyMsg((struct Message *) msg);
		}
	return go;
}

/* The frame rate, printed every 5 seconds (DateStamp: 1/50 s). */
static LONG cube_ticks(void) {
	struct DateStamp ds;
	DateStamp(&ds);
	return ds.ds_Minute * 3000 + ds.ds_Tick;	/* within the day */
}

static void cube_fps(const char *name, int frame) {
	static LONG start = -1;
	static int startFrame;
	LONG now = cube_ticks();
	if (start < 0) {
		start = now;
		startFrame = frame;
	} else if (now < start) {	/* midnight */
		start = now;
		startFrame = frame;
	} else if (now - start >= 250) {
		int frames = frame - startFrame;
		LONG tenths = frames * 500L / (now - start);
		printf("%s: %ld.%ld frames a second\n", name, (long) tenths / 10, (long) tenths % 10);
		start = now;
		startFrame = frame;
	}
}

/* A window for the programs that open their own (Warp3D, agl, ogles2). */
static struct Window *cube_window(const char *title) {
	return OpenWindowTags(NULL,
		WA_Title, (ULONG) title,
		WA_InnerWidth, CUBE_WIDTH,
		WA_InnerHeight, CUBE_HEIGHT,
		WA_Left, 40,
		WA_Top, 40,
		WA_DragBar, TRUE,
		WA_DepthGadget, TRUE,
		WA_CloseGadget, TRUE,
		WA_RMBTrap, TRUE,
		WA_Activate, TRUE,
		WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_VANILLAKEY,
		TAG_DONE);
}

#endif
