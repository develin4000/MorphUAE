/*
 * info: what the library reports (as PiStorm3D's library_test), printed
 * by the renderer when it opens, then one frame of every kind of triangle
 * the demos use, held for 3 seconds:
 *   left   a colour triangle (Gouraud shading)
 *   middle a textured square (checkerboard, times the colours)
 *   right  two overlapping additive squares (red + green -> yellow)
 */
#include "demo.h"

const char demo_name[] = "info";
extern int demo_done;

static unsigned char checker[32 * 32 * 4];
static int texture;

int demo_setup(void) {
	int x, y;
	for (y = 0; y < 32; y++)
		for (x = 0; x < 32; x++) {
			unsigned char *p = checker + (y * 32 + x) * 4;
			unsigned char c = ((x >> 3) ^ (y >> 3)) & 1 ? 255 : 64;
			p[0] = p[1] = p[2] = c;
			p[3] = 255;
		}
	texture = r_texture(checker, 32);
	if (texture < 0)
		printf("info: FAIL the texture was refused\n");
	return 1;
}

static void corner(RVertex *v, float x, float y, float r, float g, float b, float a, float s, float t) {
	v->x = x;
	v->y = y;
	v->z = 0.0f;
	v->r = r;
	v->g = g;
	v->b = b;
	v->a = a;
	v->s = s;
	v->t = t;
}

/* A square as two triangles, counter-clockwise. */
static void square(RVertex *v, float x0, float y0, float x1, float y1, float r, float g, float b, float a) {
	corner(v + 0, x0, y0, r, g, b, a, 0, 1);
	corner(v + 1, x1, y0, r, g, b, a, 1, 1);
	corner(v + 2, x1, y1, r, g, b, a, 1, 0);
	corner(v + 3, x0, y0, r, g, b, a, 0, 1);
	corner(v + 4, x1, y1, r, g, b, a, 1, 0);
	corner(v + 5, x0, y1, r, g, b, a, 0, 0);
}

void demo_draw(int frame) {
	static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
	RVertex v[12];

	r_frame_begin(0.1f, 0.1f, 0.15f);
	r_matrix(identity);	/* the picture is -1..1 both ways */

	r_mode(-1, 0, 0);
	corner(v + 0, -0.95f, -0.5f, 1, 0, 0, 1, 0, 0);
	corner(v + 1, -0.40f, -0.5f, 0, 1, 0, 1, 0, 0);
	corner(v + 2, -0.67f, 0.5f, 0, 0, 1, 1, 0, 0);
	r_triangles(v, 3);

	r_mode(texture, 0, 0);
	square(v, -0.27f, -0.37f, 0.27f, 0.37f, 1.0f, 0.8f, 0.4f, 1.0f);
	r_triangles(v, 6);

	r_mode(-1, 1, 0);
	square(v, 0.40f, -0.4f, 0.80f, 0.2f, 1, 0, 0, 1);
	square(v + 6, 0.55f, -0.2f, 0.95f, 0.4f, 0, 1, 0, 1);
	r_triangles(v, 12);

	r_frame_end();
	if (frame == 0) {
		printf("info: drew colours (left), a texture (middle), additive blending (right: yellow overlap)\n");
		Delay(150);
		demo_done = 1;
	}
}
