/*
 * cube_warp3d: the spinning cube through Warp3D.library (V4 API).
 *
 * Warp3D only draws triangles in screen coordinates, so the program turns
 * and projects the corners itself, drops the faces turned away, and draws
 * the rest with Gouraud shading and a z-buffer. Each frame ends with
 * W3D_FlushFrame, which shows it in the window.
 */
#include <string.h>
#include "cube_common.h"
#include "warp3d_calls.h"

struct Library *Warp3DBase;

static void corner(W3D_Vertex *v, const float *screen, int i) {
	memset(v, 0, sizeof(*v));
	v->x = screen[i * 3 + 0];
	v->y = screen[i * 3 + 1];
	v->z = screen[i * 3 + 2];
	v->w = 1.0f;
	v->color.r = cube_colour(i, 0);
	v->color.g = cube_colour(i, 1);
	v->color.b = cube_colour(i, 2);
	v->color.a = 1.0f;
}

static void draw(W3D_Context *context, int frame) {
	float m[16], screen[8 * 3];
	W3D_Double clear = 1.0;
	W3D_Triangle tri;
	int i;

	cube_mvp(m, (float) CUBE_WIDTH / CUBE_HEIGHT, CUBE_SPIN_Y(frame), CUBE_SPIN_X(frame));
	for (i = 0; i < 8; i++) {
		float x = cube_corner(i, 0), y = cube_corner(i, 1), z = cube_corner(i, 2);
		float cx = m[0] * x + m[4] * y + m[8] * z + m[12];
		float cy = m[1] * x + m[5] * y + m[9] * z + m[13];
		float cz = m[2] * x + m[6] * y + m[10] * z + m[14];
		float cw = m[3] * x + m[7] * y + m[11] * z + m[15];
		screen[i * 3 + 0] = (cx / cw + 1.0f) * 0.5f * CUBE_WIDTH;
		screen[i * 3 + 1] = (1.0f - cy / cw) * 0.5f * CUBE_HEIGHT;
		screen[i * 3 + 2] = (cz / cw + 1.0f) * 0.5f;
	}

	W3D_SetState(context, W3D_ZBUFFER, W3D_DISABLE);
	W3D_ClearDrawRegion(context, 0xFF262633);
	W3D_SetState(context, W3D_ZBUFFER, W3D_ENABLE);
	W3D_ClearZBuffer(context, &clear);

	tri.tex = NULL;
	tri.st_pattern = NULL;
	for (i = 0; i < 36; i += 3) {
		const float *a = screen + cube_index[i] * 3, *b = screen + cube_index[i + 1] * 3, *c = screen + cube_index[i + 2] * 3;
		/* y goes down on the screen: a face seen from outside turns
		 * clockwise there. */
		if ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) >= 0.0f)
			continue;
		corner(&tri.v1, screen, cube_index[i]);
		corner(&tri.v2, screen, cube_index[i + 1]);
		corner(&tri.v3, screen, cube_index[i + 2]);
		W3D_DrawTriangle(context, &tri);
	}
}

int main(void) {
	struct Window *window;
	W3D_Context *context;
	ULONG error = 0;
	int frame = 0, rc = 20;
	struct TagItem tags[] = {
		{W3D_CC_BITMAP, 0},
		{W3D_CC_YOFFSET, 0},
		{W3D_CC_DRIVERTYPE, W3D_DRIVER_BEST},
		{TAG_DONE, 0}
	};

	if (!(Warp3DBase = OpenLibrary((STRPTR) "Warp3D.library", 4))) {
		printf("cube_warp3d: needs Warp3D.library 4 (QuarkTex NG's) in LIBS:\n");
		return 20;
	}
	if (!(window = cube_window("Warp3D cube"))) {
		printf("cube_warp3d: cannot open a window\n");
		CloseLibrary(Warp3DBase);
		return 20;
	}
	/* QuarkTex attaches a windowed context to the active window. */
	for (frame = 0; frame < 100 && IntuitionBase->ActiveWindow != window; frame++)
		Delay(2);
	frame = 0;

	tags[0].ti_Data = (ULONG) window->RPort->BitMap;
	context = W3D_CreateContext(&error, tags);
	if (!context || error != W3D_SUCCESS) {
		printf("cube_warp3d: W3D_CreateContext failed (error %lu); a 15-, 16- or 32-bit RTG screen is needed\n",
			(unsigned long) error);
	} else if ((error = W3D_AllocZBuffer(context)) != W3D_SUCCESS) {
		printf("cube_warp3d: W3D_AllocZBuffer failed (error %lu)\n", (unsigned long) error);
		W3D_DestroyContext(context);
	} else {
		W3D_SetState(context, W3D_TEXMAPPING, W3D_DISABLE);
		W3D_SetState(context, W3D_GOURAUD, W3D_ENABLE);
		W3D_SetState(context, W3D_ZBUFFERUPDATE, W3D_ENABLE);
		W3D_SetZCompareMode(context, W3D_Z_LESS);
		printf("cube_warp3d: running; close the window, press Esc or Ctrl-C to quit\n");
		while (cube_events(window)) {
			W3D_LockHardware(context);
			draw(context, frame);
			W3D_UnLockHardware(context);
			W3D_FlushFrame(context);
			cube_fps("cube_warp3d", ++frame);
		}
		W3D_SetState(context, W3D_ZBUFFER, W3D_DISABLE);
		W3D_FreeZBuffer(context);
		W3D_DestroyContext(context);
		rc = 0;
	}
	CloseWindow(window);
	CloseLibrary(Warp3DBase);
	return rc;
}
