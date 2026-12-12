/*
 * ring: two linked rings (tori) tumbling, smooth-lit with a highlight, a
 * striped texture wrapped around them (repeating texture coordinates).
 * This project's own take on PiStorm3D's "ring" milestone demo, whose
 * source is not published.
 */
#include "demo.h"

const char demo_name[] = "ring";

#define AROUND 36	/* steps around the ring */
#define TUBE   16	/* steps around the tube */
#define CORNERS (AROUND * TUBE * 6)

typedef struct {
	float p[3], n[3], s, t;
} Corner;

static Corner ring[CORNERS];
static RVertex out[CORNERS];
static unsigned char stripes[64 * 64 * 4];
static int texture;

static void point(Corner *c, int i, int j) {
	const float big = 1.6f, small = 0.45f;
	float u = i * 2.0f * DEMO_PI / AROUND, v = j * 2.0f * DEMO_PI / TUBE;
	float cu = demo_cos(u), su = demo_sin(u), cv = demo_cos(v), sv = demo_sin(v);
	c->p[0] = (big + small * cv) * cu;
	c->p[1] = (big + small * cv) * su;
	c->p[2] = small * sv;
	c->n[0] = cv * cu;
	c->n[1] = cv * su;
	c->n[2] = sv;
	c->s = (float) i / AROUND * 6.0f;	/* six stripes around */
	c->t = (float) j / TUBE;
}

int demo_setup(void) {
	int i, j, k = 0, x, y;
	for (i = 0; i < AROUND; i++)
		for (j = 0; j < TUBE; j++) {
			/* (i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1):
			 * counter-clockwise seen from outside the tube */
			point(&ring[k++], i, j);
			point(&ring[k++], i + 1, j);
			point(&ring[k++], i + 1, j + 1);
			point(&ring[k++], i, j);
			point(&ring[k++], i + 1, j + 1);
			point(&ring[k++], i, j + 1);
		}
	/* Bands across s (gold and dark), a thin line along t. */
	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++) {
			unsigned char *p = stripes + (y * 64 + x) * 4;
			int band = x < 40, line = (y & 15) == 0;
			p[0] = band ? 255 : 90;
			p[1] = band ? 200 : 70;
			p[2] = band ? 90 : 120;
			if (line) {
				p[0] /= 2; p[1] /= 2; p[2] /= 2;
			}
			p[3] = 255;
		}
	if ((texture = r_texture(stripes, 64)) < 0)
		printf("ring: the texture was refused; drawing without it\n");
	return 1;
}

/* One ring, turned by a (3 x 3), moved by (dx, dy, dz), coloured. */
static void draw(const float *a, float dx, float dy, float dz, float r, float g, float b) {
	/* Light from up left in front; the highlight's direction halfway
	 * between it and the viewer. */
	static const float light[3] = {-0.40f, 0.57f, 0.72f}, half[3] = {-0.21f, 0.30f, 0.93f};
	int k;
	for (k = 0; k < CORNERS; k++) {
		const Corner *c = &ring[k];
		RVertex *v = &out[k];
		float p[3], n[3], d, h, h2, spec, shade;
		p[0] = c->p[0]; p[1] = c->p[1]; p[2] = c->p[2];
		n[0] = c->n[0]; n[1] = c->n[1]; n[2] = c->n[2];
		demo_turn(a, p);
		demo_turn(a, n);
		d = n[0] * light[0] + n[1] * light[1] + n[2] * light[2];
		h = n[0] * half[0] + n[1] * half[1] + n[2] * half[2];
		if (d < 0.0f) d = 0.0f;
		if (h < 0.0f) h = 0.0f;
		h2 = h * h; h2 = h2 * h2; h2 = h2 * h2;	/* h^8 */
		spec = h2 * h2;				/* h^16 */
		shade = 0.25f + 0.85f * d;
		v->x = p[0] + dx; v->y = p[1] + dy; v->z = p[2] + dz;
		v->r = r * shade + spec; v->g = g * shade + spec; v->b = b * shade + spec;
		if (v->r > 1.0f) v->r = 1.0f;
		if (v->g > 1.0f) v->g = 1.0f;
		if (v->b > 1.0f) v->b = 1.0f;
		v->a = 1.0f;
		v->s = c->s;
		v->t = c->t;
	}
	r_triangles(out, CORNERS);
}

void demo_draw(int frame) {
	float projection[16], rx[9], ry[9], rz[9], a[9], b[9], link[9];
	float t = (float) frame;
	int i;

	r_frame_begin(0.05f, 0.05f, 0.12f);
	demo_frustum(projection, 0.5f, 1.0f, 30.0f);	/* 4.5 units up and down at the rings */
	r_matrix(projection);
	r_mode(texture, 0, 1);

	/* The pair tumbles; the second ring is turned 90 degrees about x
	 * and moved along x by the first one's radius, so they link. */
	demo_rotation(rx, 0, t * 0.9f);
	demo_rotation(ry, 1, t * 1.3f);
	demo_rotation(rz, 2, t * 0.4f);
	demo_rotation(link, 0, 90.0f);
	for (i = 0; i < 9; i++)
		a[i] = 0.0f;
	/* a = rx * ry * rz (3 x 3, column-major) */
	{
		float m[9];
		int r, c, k;
		for (c = 0; c < 3; c++)
			for (r = 0; r < 3; r++) {
				float s = 0.0f;
				for (k = 0; k < 3; k++)
					s += ry[k * 3 + r] * rz[c * 3 + k];
				m[c * 3 + r] = s;
			}
		for (c = 0; c < 3; c++)
			for (r = 0; r < 3; r++) {
				float s = 0.0f;
				for (k = 0; k < 3; k++)
					s += rx[k * 3 + r] * m[c * 3 + k];
				a[c * 3 + r] = s;
			}
		/* b = a * link */
		for (c = 0; c < 3; c++)
			for (r = 0; r < 3; r++) {
				float s = 0.0f;
				for (k = 0; k < 3; k++)
					s += a[k * 3 + r] * link[c * 3 + k];
				b[c * 3 + r] = s;
			}
	}
	{
		/* the second ring's centre: (1.6, 0, 0) turned with the pair,
		 * the pair's middle at (0.8, 0, 0) brought to the centre */
		float off[3] = {1.6f, 0.0f, 0.0f}, mid[3] = {0.8f, 0.0f, 0.0f};
		demo_turn(a, off);
		demo_turn(a, mid);
		draw(a, -mid[0], -mid[1], -mid[2] - 9.0f, 1.0f, 0.85f, 0.6f);
		draw(b, off[0] - mid[0], off[1] - mid[1], off[2] - mid[2] - 9.0f, 0.6f, 0.8f, 1.0f);
	}
	r_frame_end();
}
