/*
 * gears: three interlocking gears turning, lit, with a chrome-like
 * reflection (a sphere map from each face's direction; the picture is made
 * here, no file needed). This project's own version of the classic
 * MiniGL/OpenGL gears that PiStorm3D's "gears" demo shows.
 */
#include "demo.h"

const char demo_name[] = "gears";

/* A gear's corners before it turns: position and face direction. */
typedef struct {
	float p[3], n[3];
} Corner;

#define MAX_CORNERS 1500
typedef struct {
	Corner corner[MAX_CORNERS];
	int count;
	float x, y;		/* where it sits */
	float r, g, b;		/* its colour */
} Gear;

static Gear gears[3];
static RVertex out[MAX_CORNERS];
static unsigned char chrome[64 * 64 * 4];
static int chromeTexture;

static void sub(float *d, const float *a, const float *b) {
	d[0] = a[0] - b[0];
	d[1] = a[1] - b[1];
	d[2] = a[2] - b[2];
}

static void put(Gear *g, const float *p, const float *n) {
	Corner *c;
	if (g->count >= MAX_CORNERS)
		return;
	c = &g->corner[g->count++];
	c->p[0] = p[0]; c->p[1] = p[1]; c->p[2] = p[2];
	c->n[0] = n[0]; c->n[1] = n[1]; c->n[2] = n[2];
}

/* A flat four-cornered face, turned so that it faces "out" (hint):
 * counter-clockwise seen from there, as two triangles. */
static void quad(Gear *g, const float *a, const float *b, const float *c, const float *d, const float *hint) {
	float u[3], v[3], n[3], l;
	sub(u, b, a);
	sub(v, c, a);
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	l = demo_sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (l <= 0.0f)
		return;
	n[0] /= l; n[1] /= l; n[2] /= l;
	if (n[0] * hint[0] + n[1] * hint[1] + n[2] * hint[2] < 0.0f) {
		const float *t = b;
		b = d;
		d = t;
		n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2];
	}
	put(g, a, n); put(g, b, n); put(g, c, n);
	put(g, a, n); put(g, c, n); put(g, d, n);
}

static void at(float *p, float radius, float angle, float z) {
	p[0] = radius * demo_cos(angle);
	p[1] = radius * demo_sin(angle);
	p[2] = z;
}

/* A gear: a hole of radius inner, teeth from outer - depth / 2 to
 * outer + depth / 2, width along z. */
static void make(Gear *g, float inner, float outer, float width, int teeth, float depth) {
	float r0 = inner, r1 = outer - depth / 2.0f, r2 = outer + depth / 2.0f, h = width / 2.0f;
	float da = 2.0f * DEMO_PI / teeth / 4.0f;
	static const float front[3] = {0, 0, 1}, back[3] = {0, 0, -1};
	int i, side;
	g->count = 0;
	for (i = 0; i < teeth; i++) {
		float a = i * 2.0f * DEMO_PI / teeth;
		/* the outline: tooth base, tooth tip, base again, gap */
		float angles[5], radii[5];
		angles[0] = a;		radii[0] = r1;
		angles[1] = a + da;	radii[1] = r2;
		angles[2] = a + 2 * da;	radii[2] = r2;
		angles[3] = a + 3 * da;	radii[3] = r1;
		angles[4] = a + 4 * da;	radii[4] = r1;
		for (side = 0; side < 2; side++) {
			float z = side ? -h : h;
			const float *hint = side ? back : front;
			float p0[3], p1[3], p2[3], p3[3];
			/* the disc under the tooth and under the gap */
			at(p0, r0, angles[0], z); at(p1, r1, angles[0], z); at(p2, r1, angles[3], z); at(p3, r0, angles[3], z);
			quad(g, p0, p1, p2, p3, hint);
			at(p0, r0, angles[3], z); at(p1, r1, angles[3], z); at(p2, r1, angles[4], z); at(p3, r0, angles[4], z);
			quad(g, p0, p1, p2, p3, hint);
			/* the tooth */
			at(p0, r1, angles[0], z); at(p1, r2, angles[1], z); at(p2, r2, angles[2], z); at(p3, r1, angles[3], z);
			quad(g, p0, p1, p2, p3, hint);
		}
		{
			int k;
			float p0[3], p1[3], p2[3], p3[3], hint[3];
			/* the outline's four edges, out */
			for (k = 0; k < 4; k++) {
				float mid = (angles[k] + angles[k + 1]) / 2.0f;
				at(p0, radii[k], angles[k], h);
				at(p1, radii[k + 1], angles[k + 1], h);
				at(p2, radii[k + 1], angles[k + 1], -h);
				at(p3, radii[k], angles[k], -h);
				hint[0] = demo_cos(mid); hint[1] = demo_sin(mid); hint[2] = 0.0f;
				quad(g, p0, p1, p2, p3, hint);
			}
			/* the hole, in */
			for (k = 0; k < 2; k++) {
				float a0 = k ? angles[3] : angles[0], a1 = k ? angles[4] : angles[3], mid = (a0 + a1) / 2.0f;
				at(p0, r0, a0, h); at(p1, r0, a1, h); at(p2, r0, a1, -h); at(p3, r0, a0, -h);
				hint[0] = -demo_cos(mid); hint[1] = -demo_sin(mid); hint[2] = 0.0f;
				quad(g, p0, p1, p2, p3, hint);
			}
		}
	}
}

/* The reflection: a bright sky fading to a dark ground, a bright horizon
 * line and a highlight up left, as a sphere map. */
static void makeChrome(void) {
	int x, y;
	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++) {
			unsigned char *p = chrome + (y * 64 + x) * 4;
			float fy = (y - 31.5f) / 32.0f, fx = (x - 31.5f) / 32.0f;	/* fy < 0: up */
			float r, g, b, d, hx, hy, glow;
			if (fy < 0.0f) {	/* sky */
				r = 0.55f - 0.25f * fy; g = 0.65f - 0.2f * fy; b = 0.85f;
			} else {		/* ground */
				r = 0.45f - 0.3f * fy; g = 0.35f - 0.25f * fy; b = 0.25f - 0.15f * fy;
			}
			d = fy < 0.0f ? -fy : fy;
			if (d < 0.08f) {	/* horizon */
				r += (0.08f - d) * 6.0f; g += (0.08f - d) * 6.0f; b += (0.08f - d) * 6.0f;
			}
			hx = fx + 0.45f;
			hy = fy + 0.45f;
			glow = 1.0f - (hx * hx + hy * hy) * 8.0f;	/* highlight */
			if (glow > 0.0f) {
				r += glow; g += glow; b += glow;
			}
			p[0] = (unsigned char) (r > 1.0f ? 255 : r * 255.0f);
			p[1] = (unsigned char) (g > 1.0f ? 255 : g * 255.0f);
			p[2] = (unsigned char) (b > 1.0f ? 255 : b * 255.0f);
			p[3] = 255;
		}
}

int demo_setup(void) {
	make(&gears[0], 1.0f, 4.0f, 1.0f, 20, 0.7f);
	gears[0].x = -3.0f; gears[0].y = -2.0f;
	gears[0].r = 1.0f; gears[0].g = 0.35f; gears[0].b = 0.3f;
	make(&gears[1], 0.5f, 2.0f, 2.0f, 10, 0.7f);
	gears[1].x = 3.1f; gears[1].y = -2.0f;
	gears[1].r = 0.35f; gears[1].g = 1.0f; gears[1].b = 0.4f;
	make(&gears[2], 1.3f, 2.0f, 0.5f, 10, 0.7f);
	gears[2].x = -3.1f; gears[2].y = 4.2f;
	gears[2].r = 0.4f; gears[2].g = 0.5f; gears[2].b = 1.0f;
	makeChrome();
	if ((chromeTexture = r_texture(chrome, 64)) < 0)
		printf("gears: the chrome texture was refused; drawing without it\n");
	return 1;
}

void demo_draw(int frame) {
	static const float light[3] = {0.408f, 0.408f, 0.816f};	/* (1, 1, 2) normalised, from the viewer's side */
	float projection[16], view[9], spinX[9], turn[9];
	float angle = frame * 2.0f;
	int i, k;

	r_frame_begin(0.0f, 0.0f, 0.0f);
	demo_frustum(projection, 1.0f, 5.0f, 60.0f);	/* 8 units up and down at the gears */
	r_matrix(projection);	/* the corners are given in eye space */
	r_mode(chromeTexture, 0, 1);

	/* The whole scene: tilted 20 degrees, turning slowly about y. */
	demo_rotation(spinX, 0, 20.0f);
	demo_rotation(view, 1, 30.0f + frame * 0.5f);

	for (i = 0; i < 3; i++) {
		Gear *g = &gears[i];
		float a = i == 0 ? angle : i == 1 ? -2.0f * angle - 9.0f : -2.0f * angle - 25.0f;
		demo_rotation(turn, 2, a);
		for (k = 0; k < g->count; k++) {
			const Corner *c = &g->corner[k];
			RVertex *v = &out[k];
			float p[3], n[3], diffuse, shade;
			p[0] = c->p[0]; p[1] = c->p[1]; p[2] = c->p[2];
			n[0] = c->n[0]; n[1] = c->n[1]; n[2] = c->n[2];
			demo_turn(turn, p);
			demo_turn(turn, n);
			p[0] += g->x;
			p[1] += g->y;
			demo_turn(view, p); demo_turn(spinX, p);
			demo_turn(view, n); demo_turn(spinX, n);
			p[2] -= 40.0f;
			diffuse = n[0] * light[0] + n[1] * light[1] + n[2] * light[2];
			shade = 0.3f + 0.9f * (diffuse > 0.0f ? diffuse : 0.0f);
			v->x = p[0]; v->y = p[1]; v->z = p[2];
			v->r = g->r * shade > 1.0f ? 1.0f : g->r * shade;
			v->g = g->g * shade > 1.0f ? 1.0f : g->g * shade;
			v->b = g->b * shade > 1.0f ? 1.0f : g->b * shade;
			v->a = 1.0f;
			v->s = n[0] * 0.5f + 0.5f;	/* sphere map */
			v->t = 0.5f - n[1] * 0.5f;
		}
		r_triangles(out, g->count);
	}
	r_frame_end();
}
