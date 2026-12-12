/*
 * The demo programs (gears, ring, warp, info), each built once per QuarkTex
 * NG 3D library: the demo (gears.c, ...) makes triangles, and one of the
 * render_*.c files draws them through Warp3D, agl (StormMESA), MiniGL or
 * ogles2 (OpenGL ES 2.0). They are this project's own versions of the
 * PiStorm3D demos, whose sources are not published (demos/README.txt).
 *
 * The demo does the lighting itself (colours per corner), so the four
 * libraries draw exactly the same picture: Warp3D has no lighting, and
 * OpenGL ES 2.0 only what a shader does.
 */
#ifndef DEMO_H
#define DEMO_H

#include <stdarg.h>
#include <exec/types.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>

#define DEMO_WIDTH  320
#define DEMO_HEIGHT 240

/* ---- What a demo gives the renderer -------------------------------------- */

/* A corner: position (transformed by the matrix of r_matrix), colour
 * (0..1), texture coordinates (0..1 across the texture; more repeats it). */
typedef struct {
	float x, y, z;
	float r, g, b, a;
	float s, t;
} RVertex;

/* Opens the window and the context; prints what the library reports.
 * 0 if it failed (after printing why). */
int r_open(const char *title);
void r_close(void);

/* The library's name, as the programs print it ("Warp3D", ...). */
extern const char r_library[];

/* A square RGBA picture (size 32, 64, 128 or 256, 4 bytes a texel, rows
 * from the top); its number (0..7), or -1. */
int r_texture(const unsigned char *rgba, int size);

/* A frame: cleared to the colour, depth to "far". */
void r_frame_begin(float r, float g, float b);
void r_frame_end(void);

/* The matrix for the following triangles: column-major 4 x 4 as OpenGL
 * keeps them (projection x view x model). */
void r_matrix(const float *m);

/* How the following triangles are drawn: texture number or -1 (the
 * texture is multiplied by the colour); additive blending (source alpha,
 * one) with depth writes off; back faces dropped (counter-clockwise is the
 * front). Depth testing is always on. */
void r_mode(int texture, int additive, int cull);

/* count corners, three per triangle. */
void r_triangles(const RVertex *v, int count);

/* FALSE when the user wants to quit (close gadget, Esc, Ctrl-C). */
BOOL r_running(void);

/* ---- Helpers --------------------------------------------------------- */

/* No C library (cubes/minirt.c): text goes to the Shell through dos
 * VPrintf, whose format wants every number as a long (%ld, %lu). From
 * Workbench there is no Shell window and nothing is printed. */
static void demo_print(const char *format, ...) {
	va_list args;
	if (!Output())
		return;
	va_start(args, format);
	VPrintf((CONST_STRPTR) format, (APTR) args);
	va_end(args);
}
#define printf demo_print

#define DEMO_PI 3.14159265f

/* Sine and cosine (no maths library): reduced to -pi..pi, then the series
 * to x^13. */
static float demo_sin(float x) {
	float x2, term, sum;
	int n;
	while (x > DEMO_PI)
		x -= 2.0f * DEMO_PI;
	while (x < -DEMO_PI)
		x += 2.0f * DEMO_PI;
	x2 = x * x;
	term = sum = x;
	for (n = 2; n <= 12; n += 2) {
		term = -term * x2 / (float) (n * (n + 1));
		sum += term;
	}
	return sum;
}

static float demo_cos(float x) {
	return demo_sin(x + DEMO_PI / 2.0f);
}

/* Square root by Newton's method (for normals). */
static float demo_sqrt(float x) {
	float r = x > 1.0f ? x : 1.0f;
	int i;
	if (x <= 0.0f)
		return 0.0f;
	for (i = 0; i < 20; i++)
		r = 0.5f * (r + x / r);
	return r;
}

/* m = a * b, column-major. */
static void demo_mul(float *m, const float *a, const float *b) {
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

/* glFrustum(-w, w, -h, h, n, f) with w = h * aspect. */
static void demo_frustum(float *m, float h, float n, float f) {
	float w = h * (float) DEMO_WIDTH / DEMO_HEIGHT;
	int i;
	for (i = 0; i < 16; i++)
		m[i] = 0.0f;
	m[0] = n / w;
	m[5] = n / h;
	m[10] = (f + n) / (n - f);
	m[11] = -1.0f;
	m[14] = 2.0f * f * n / (n - f);
}

/* A rotation (degrees) about x, y or z (axis 0, 1, 2), as 3 x 3 in r. */
static void demo_rotation(float *r, int axis, float degrees) {
	float a = degrees * DEMO_PI / 180.0f, c = demo_cos(a), s = demo_sin(a);
	int i;
	for (i = 0; i < 9; i++)
		r[i] = 0.0f;
	r[axis * 4] = 1.0f;	/* the axis' own diagonal element */
	if (axis == 0) { r[4] = c; r[5] = s; r[7] = -s; r[8] = c; }
	if (axis == 1) { r[0] = c; r[2] = -s; r[6] = s; r[8] = c; }
	if (axis == 2) { r[0] = c; r[1] = s; r[3] = -s; r[4] = c; }
}

/* p = r * p for a 3 x 3 column-major r. */
static void demo_turn(const float *r, float *p) {
	float x = p[0], y = p[1], z = p[2];
	p[0] = r[0] * x + r[3] * y + r[6] * z;
	p[1] = r[1] * x + r[4] * y + r[7] * z;
	p[2] = r[2] * x + r[5] * y + r[8] * z;
}

/* A pseudo-random number 0..1 (for the stars). */
static float demo_random(void) {
	static ULONG seed = 12345;
	seed = seed * 1103515245UL + 12345UL;
	return (float) ((seed >> 8) & 0xFFFF) / 65535.0f;
}

/* The frame rate, printed every 5 seconds (DateStamp: 1/50 s). */
static void demo_fps(int frame) {
	static LONG start = -1;
	static int startFrame;
	struct DateStamp ds;
	LONG now;
	DateStamp(&ds);
	now = ds.ds_Minute * 3000 + ds.ds_Tick;	/* within the day */
	if (start < 0 || now < start) {
		start = now;
		startFrame = frame;
	} else if (now - start >= 250) {
		LONG tenths = (frame - startFrame) * 500L / (now - start);
		printf("%s: %ld.%ld frames a second\n", r_library, (long) tenths / 10, (long) tenths % 10);
		start = now;
		startFrame = frame;
	}
}

/* Each demo's main loop: setup, then draw(frame) until the user quits. */
int demo_setup(void);
void demo_draw(int frame);
extern const char demo_name[];

#endif
