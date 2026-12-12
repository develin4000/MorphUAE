/* Host check: the demo.h renderer in software, writing frame N to a PPM.
 * Same rules as the backends: drop corners at/behind the eye (w < 0.01),
 * cull clockwise (in NDC) when asked, depth LESS, depth writes off when
 * additive, colour x texture (repeat), additive = dst + src * src.a. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "demo.h"

const char r_library[] = "soft";
static float frame[DEMO_HEIGHT][DEMO_WIDTH][3], depth[DEMO_HEIGHT][DEMO_WIDTH];
static unsigned char *tex[8];
static int texSize[8], texCount, mTex = -1, mAdd, mCull;
static float M[16];
long drawn, culled, dropped;

int r_open(const char *t) { return 1; }
void r_close(void) {}
int r_texture(const unsigned char *rgba, int size) {
	tex[texCount] = malloc(size * size * 4);
	memcpy(tex[texCount], rgba, size * size * 4);
	texSize[texCount] = size;
	return texCount++;
}
void r_frame_begin(float r, float g, float b) {
	for (int y = 0; y < DEMO_HEIGHT; y++)
		for (int x = 0; x < DEMO_WIDTH; x++) {
			frame[y][x][0] = r; frame[y][x][1] = g; frame[y][x][2] = b; depth[y][x] = 1.0f;
		}
}
void r_frame_end(void) {}
void r_matrix(const float *m) { memcpy(M, m, sizeof(M)); }
void r_mode(int t, int a, int c) { mTex = t; mAdd = a; mCull = c; }
BOOL r_running(void) { return 1; }

typedef struct { float x, y, z, iw, r, g, b, a, s, t; } P;

static int proj(P *p, const RVertex *v) {
	float cx = M[0]*v->x + M[4]*v->y + M[8]*v->z + M[12];
	float cy = M[1]*v->x + M[5]*v->y + M[9]*v->z + M[13];
	float cz = M[2]*v->x + M[6]*v->y + M[10]*v->z + M[14];
	float cw = M[3]*v->x + M[7]*v->y + M[11]*v->z + M[15];
	if (cw < 0.01f) return 0;
	p->x = (cx/cw + 1) * 0.5f * DEMO_WIDTH; p->y = (1 - cy/cw) * 0.5f * DEMO_HEIGHT; p->z = (cz/cw + 1) * 0.5f;
	p->iw = 1 / cw; p->r = v->r; p->g = v->g; p->b = v->b; p->a = v->a; p->s = v->s; p->t = v->t;
	return 1;
}

void r_triangles(const RVertex *v, int count) {
	for (int i = 0; i + 2 < count; i += 3) {
		P a, b, c;
		if (!proj(&a, v+i) || !proj(&b, v+i+1) || !proj(&c, v+i+2)) { dropped++; continue; }
		float area = (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x);
		if (mCull && area >= 0) { culled++; continue; }
		if (fabsf(area) < 1e-3f) continue;
		drawn++;
		int x0 = (int) fminf(fminf(a.x,b.x),c.x), x1 = (int) fmaxf(fmaxf(a.x,b.x),c.x) + 1;
		int y0 = (int) fminf(fminf(a.y,b.y),c.y), y1 = (int) fmaxf(fmaxf(a.y,b.y),c.y) + 1;
		if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > DEMO_WIDTH) x1 = DEMO_WIDTH; if (y1 > DEMO_HEIGHT) y1 = DEMO_HEIGHT;
		for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
			float px = x + 0.5f, py = y + 0.5f;
			float wa = ((b.x-px)*(c.y-py) - (b.y-py)*(c.x-px)) / area;
			float wb = ((c.x-px)*(a.y-py) - (c.y-py)*(a.x-px)) / area;
			float wc = 1 - wa - wb;
			if (wa < 0 || wb < 0 || wc < 0) continue;
			float z = wa*a.z + wb*b.z + wc*c.z;
			if (!(z < depth[y][x])) continue;
			float iw = wa*a.iw + wb*b.iw + wc*c.iw;
#define I(f) ((wa*a.f*a.iw + wb*b.f*b.iw + wc*c.f*c.iw) / iw)
			float col[4] = {I(r), I(g), I(b), I(a)};
			if (mTex >= 0) {
				int n = texSize[mTex];
				float s = I(s), t = I(t);
				int tx = ((int) floorf(s * n) % n + n) % n, ty = ((int) floorf(t * n) % n + n) % n;
				unsigned char *q = tex[mTex] + (ty * n + tx) * 4;
				for (int k = 0; k < 4; k++) col[k] *= q[k] / 255.0f;
			}
			if (mAdd) {
				for (int k = 0; k < 3; k++) { frame[y][x][k] += col[k] * col[3]; if (frame[y][x][k] > 1) frame[y][x][k] = 1; }
			} else {
				for (int k = 0; k < 3; k++) frame[y][x][k] = col[k];
				depth[y][x] = z;
			}
		}
	}
}

int main(int argc, char **argv) {
	int n = atoi(argv[1]);
	extern int demo_setup(void); extern void demo_draw(int);
	demo_setup();
	for (int f = 0; f <= n; f++) demo_draw(f);
	FILE *o = fopen(argv[2], "wb");
	fprintf(o, "P6\n%d %d\n255\n", DEMO_WIDTH, DEMO_HEIGHT);
	for (int y = 0; y < DEMO_HEIGHT; y++) for (int x = 0; x < DEMO_WIDTH; x++)
		for (int k = 0; k < 3; k++) fputc((int) (frame[y][x][k] * 255.0f + 0.5f), o);
	fclose(o);
	{ long nan=0; for (int y=0;y<DEMO_HEIGHT;y++) for (int x=0;x<DEMO_WIDTH;x++) for(int k=0;k<3;k++) if (frame[y][x][k]!=frame[y][x][k]) nan++; fprintf(stderr,"NaN channels %ld\n",nan); }
	fprintf(stderr, "frame %d: drawn %ld, culled %ld, dropped (behind eye) %ld\n", n, drawn, culled, dropped);
	return 0;
}
int demo_done;
