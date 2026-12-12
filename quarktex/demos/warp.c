/*
 * warp: flying through a field of stars, each a glowing streak pointing
 * away from the centre, with a large pulsing flare far ahead; everything
 * drawn with additive blending (light adds up) and textures made here.
 * This project's own version of the classic MiniGL "warp" demo that
 * PiStorm3D includes.
 */
#include "demo.h"

const char demo_name[] = "warp";

#define STARS 300
#define FAR   80.0f

typedef struct {
	float x, y, z, r, g, b;
} Star;

static Star stars[STARS];
static RVertex out[STARS * 6];
static unsigned char glow[64 * 64 * 4], flare[128 * 128 * 4];
static int glowTexture, flareTexture;

static void place(Star *s, float z) {
	float tint = demo_random();
	do {
		s->x = (demo_random() - 0.5f) * 30.0f;
		s->y = (demo_random() - 0.5f) * 22.0f;
	} while (s->x * s->x + s->y * s->y < 1.0f);	/* not straight at us */
	s->z = z;
	s->r = tint < 0.3f ? 0.7f : 1.0f;		/* bluish, white or yellowish */
	s->g = tint < 0.3f ? 0.8f : tint < 0.8f ? 1.0f : 0.9f;
	s->b = tint < 0.8f ? 1.0f : 0.6f;
}

/* A soft round glow: intensity in all four channels. */
static void makeGlow(void) {
	int x, y;
	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++) {
			unsigned char *p = glow + (y * 64 + x) * 4;
			float fx = (x - 31.5f) / 32.0f, fy = (y - 31.5f) / 32.0f, d = 1.0f - (fx * fx + fy * fy);
			unsigned char c = d > 0.0f ? (unsigned char) (d * d * 255.0f) : 0;
			p[0] = p[1] = p[2] = p[3] = c;
		}
}

/* The flare: a glow, four rays and a faint ring. */
static void makeFlare(void) {
	int x, y;
	for (y = 0; y < 128; y++)
		for (x = 0; x < 128; x++) {
			unsigned char *p = flare + (y * 128 + x) * 4;
			float fx = (x - 63.5f) / 64.0f, fy = (y - 63.5f) / 64.0f, r2 = fx * fx + fy * fy;
			float ax = fx < 0.0f ? -fx : fx, ay = fy < 0.0f ? -fy : fy, i = 0.0f, ring;
			if (r2 < 1.0f) {
				float core = 1.0f - r2;
				i = core * core * core;
				if (ax < 0.03f)	/* vertical ray */
					i += (1.0f - ay) * (0.03f - ax) * 20.0f;
				if (ay < 0.03f)	/* horizontal ray */
					i += (1.0f - ax) * (0.03f - ay) * 20.0f;
				ring = r2 - 0.55f;
				if (ring < 0.0f) ring = -ring;
				if (ring < 0.04f)
					i += (0.04f - ring) * 5.0f;
			}
			if (i > 1.0f) i = 1.0f;
			p[0] = (unsigned char) (i * 255.0f);
			p[1] = (unsigned char) (i * 230.0f);
			p[2] = (unsigned char) (i * 200.0f);
			p[3] = (unsigned char) (i * 255.0f);
		}
}

int demo_setup(void) {
	int i;
	for (i = 0; i < STARS; i++)
		place(&stars[i], -2.0f - demo_random() * (FAR - 2.0f));
	makeGlow();
	makeFlare();
	glowTexture = r_texture(glow, 64);
	flareTexture = r_texture(flare, 128);
	if (glowTexture < 0 || flareTexture < 0)
		printf("warp: a texture was refused; drawing without it\n");
	return 1;
}

static void corner(RVertex *v, float x, float y, float z, float r, float g, float b, float s, float t) {
	v->x = x; v->y = y; v->z = z;
	v->r = r; v->g = g; v->b = b; v->a = 1.0f;
	v->s = s; v->t = t;
}

void demo_draw(int frame) {
	float projection[16];
	float speed = 0.5f + 0.3f * demo_sin(frame * 0.01f);	/* speeds up and slows down */
	float pulse = 0.75f + 0.25f * demo_sin(frame * 0.07f);
	int i, n = 0;

	r_frame_begin(0.0f, 0.0f, 0.02f);
	demo_frustum(projection, 0.45f, 1.0f, 100.0f);
	r_matrix(projection);

	/* The flare far ahead (camera-facing square). */
	r_mode(flareTexture, 1, 0);
	{
		float s = 26.0f, z = -FAR + 5.0f;
		corner(&out[0], -s, -s, z, pulse, pulse, pulse, 0, 1);
		corner(&out[1], s, -s, z, pulse, pulse, pulse, 1, 1);
		corner(&out[2], s, s, z, pulse, pulse, pulse, 1, 0);
		corner(&out[3], -s, -s, z, pulse, pulse, pulse, 0, 1);
		corner(&out[4], s, s, z, pulse, pulse, pulse, 1, 0);
		corner(&out[5], -s, s, z, pulse, pulse, pulse, 0, 0);
		r_triangles(out, 6);
	}

	/* The stars: a ribbon from the star back along its path, across
	 * the direction to the centre, so it shows as a streak. */
	r_mode(glowTexture, 1, 0);
	for (i = 0; i < STARS; i++) {
		Star *s = &stars[i];
		float len = 0.4f + speed * 4.0f, w = 0.12f, d, px, py, bright;
		s->z += speed;
		if (s->z > -1.5f)
			place(s, -FAR);
		d = demo_sqrt(s->x * s->x + s->y * s->y);
		px = -s->y / d * w;	/* across */
		py = s->x / d * w;
		bright = 1.0f - (-s->z) / FAR;	/* fade in from far away */
		bright *= bright;
		corner(&out[n + 0], s->x - px, s->y - py, s->z, s->r * bright, s->g * bright, s->b * bright, 0, 0.5f);
		corner(&out[n + 1], s->x + px, s->y + py, s->z, s->r * bright, s->g * bright, s->b * bright, 1, 0.5f);
		corner(&out[n + 2], s->x + px, s->y + py, s->z - len, 0, 0, 0, 1, 0.5f);
		corner(&out[n + 3], s->x - px, s->y - py, s->z, s->r * bright, s->g * bright, s->b * bright, 0, 0.5f);
		corner(&out[n + 4], s->x + px, s->y + py, s->z - len, 0, 0, 0, 1, 0.5f);
		corner(&out[n + 5], s->x - px, s->y - py, s->z - len, 0, 0, 0, 0, 0.5f);
		n += 6;
	}
	r_triangles(out, n);
	r_frame_end();
}
