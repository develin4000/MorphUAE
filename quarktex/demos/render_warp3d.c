/*
 * The demos' renderer for Warp3D.library 4 (demo.h). Warp3D draws
 * triangles in window coordinates, so this transforms and projects the
 * corners, drops back faces and triangles reaching behind the eye, and
 * gives the rest to W3D_DrawTriangle: texture coordinates in texels,
 * w = 1 / depth for perspective-correct textures. W3D_FlushFrame shows a
 * frame in the window.
 */
#include <string.h>
#include <exec/memory.h>
#include "demo.h"
#include "warp3d_calls.h"

const char r_library[] = "Warp3D";

struct Library *Warp3DBase;
static struct Window *window;
static W3D_Context *context;
static int zbuffer;

#define MAX_TEXTURES 8
static W3D_Texture *textures[MAX_TEXTURES];
static void *images[MAX_TEXTURES];
static int sizes[MAX_TEXTURES], textureCount;

static float matrix[16];
static int modeTexture = -1, modeCull;

int r_open(const char *title) {
	ULONG error = 0;
	int i;
	struct TagItem tags[] = {
		{W3D_CC_BITMAP, 0},
		{W3D_CC_YOFFSET, 0},
		{W3D_CC_DRIVERTYPE, W3D_DRIVER_BEST},
		{TAG_DONE, 0}
	};
	if (!(Warp3DBase = OpenLibrary((STRPTR) "Warp3D.library", 4))) {
		printf("Warp3D: needs Warp3D.library 4 (QuarkTex NG's) in LIBS:\n");
		return 0;
	}
	printf("Warp3D: Warp3D.library %ld.%ld\n", (long) Warp3DBase->lib_Version, (long) Warp3DBase->lib_Revision);
	window = OpenWindowTags(NULL, WA_Title, (ULONG) title, WA_InnerWidth, DEMO_WIDTH, WA_InnerHeight, DEMO_HEIGHT,
		WA_Left, 40, WA_Top, 40, WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
		WA_RMBTrap, TRUE, WA_Activate, TRUE, WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_VANILLAKEY, TAG_DONE);
	if (!window) {
		printf("Warp3D: cannot open a window\n");
		r_close();
		return 0;
	}
	/* QuarkTex attaches a windowed context to the active window. */
	for (i = 0; i < 100 && IntuitionBase->ActiveWindow != window; i++)
		Delay(2);
	tags[0].ti_Data = (ULONG) window->RPort->BitMap;
	context = W3D_CreateContext(&error, tags);
	if (!context || error != W3D_SUCCESS) {
		printf("Warp3D: W3D_CreateContext failed (error %lu); a 15-, 16- or 32-bit RTG screen is needed\n",
			(unsigned long) error);
		context = NULL;
		r_close();
		return 0;
	}
	if ((error = W3D_AllocZBuffer(context)) != W3D_SUCCESS) {
		printf("Warp3D: W3D_AllocZBuffer failed (error %lu)\n", (unsigned long) error);
		r_close();
		return 0;
	}
	zbuffer = 1;
	W3D_SetState(context, W3D_GOURAUD, W3D_ENABLE);
	W3D_SetState(context, W3D_PERSPECTIVE, W3D_ENABLE);
	W3D_SetState(context, W3D_ZBUFFER, W3D_ENABLE);
	W3D_SetZCompareMode(context, W3D_Z_LESS);
	W3D_SetBlendMode(context, W3D_SRC_ALPHA, W3D_ONE);
	r_mode(-1, 0, 0);
	return 1;
}

void r_close(void) {
	int i;
	if (context) {
		for (i = 0; i < textureCount; i++)
			if (textures[i])
				W3D_FreeTexObj(context, textures[i]);
		if (zbuffer) {
			W3D_SetState(context, W3D_ZBUFFER, W3D_DISABLE);
			W3D_FreeZBuffer(context);
		}
		W3D_DestroyContext(context);
		context = NULL;
	}
	for (i = 0; i < textureCount; i++)
		if (images[i])
			FreeVec(images[i]);
	textureCount = 0;
	if (window) {
		CloseWindow(window);
		window = NULL;
	}
	if (Warp3DBase) {
		CloseLibrary(Warp3DBase);
		Warp3DBase = NULL;
	}
}

int r_texture(const unsigned char *rgba, int size) {
	ULONG error = 0;
	struct TagItem tags[] = {
		{W3D_ATO_IMAGE, 0},
		{W3D_ATO_FORMAT, W3D_R8G8B8A8},
		{W3D_ATO_WIDTH, 0},
		{W3D_ATO_HEIGHT, 0},
		{TAG_DONE, 0}
	};
	int n = textureCount;
	if (n >= MAX_TEXTURES || !(images[n] = AllocVec(size * size * 4, MEMF_ANY)))
		return -1;
	memcpy(images[n], rgba, size * size * 4);	/* Warp3D keeps using the picture */
	tags[0].ti_Data = (ULONG) images[n];
	tags[2].ti_Data = tags[3].ti_Data = size;
	textures[n] = W3D_AllocTexObj(context, &error, tags);
	textureCount++;
	if (!textures[n] || error != W3D_SUCCESS) {
		printf("Warp3D: W3D_AllocTexObj failed (error %lu)\n", (unsigned long) error);
		textures[n] = NULL;
		return -1;
	}
	sizes[n] = size;
	W3D_SetFilter(context, textures[n], W3D_LINEAR, W3D_LINEAR);
	W3D_SetTexEnv(context, textures[n], W3D_MODULATE, NULL);
	W3D_SetWrapMode(context, textures[n], W3D_REPEAT, W3D_REPEAT, NULL);
	return n;
}

void r_frame_begin(float r, float g, float b) {
	W3D_Double far = 1.0;
	ULONG argb = 0xFF000000UL | ((ULONG) (r * 255.0f) << 16) | ((ULONG) (g * 255.0f) << 8) | (ULONG) (b * 255.0f);
	W3D_LockHardware(context);
	W3D_SetState(context, W3D_ZBUFFER, W3D_DISABLE);
	W3D_ClearDrawRegion(context, argb);
	W3D_SetState(context, W3D_ZBUFFER, W3D_ENABLE);
	W3D_ClearZBuffer(context, &far);
}

void r_frame_end(void) {
	W3D_UnLockHardware(context);
	W3D_FlushFrame(context);
}

void r_matrix(const float *m) {
	memcpy(matrix, m, sizeof(matrix));
}

void r_mode(int texture, int additive, int cull) {
	modeTexture = texture >= 0 && texture < textureCount && textures[texture] ? texture : -1;
	modeCull = cull;
	W3D_SetState(context, W3D_TEXMAPPING, modeTexture >= 0 ? W3D_ENABLE : W3D_DISABLE);
	W3D_SetState(context, W3D_BLENDING, additive ? W3D_ENABLE : W3D_DISABLE);
	W3D_SetState(context, W3D_ZBUFFERUPDATE, additive ? W3D_DISABLE : W3D_ENABLE);
}

/* A corner in window coordinates; FALSE if it is at or behind the eye. */
static BOOL project(W3D_Vertex *w, const RVertex *v) {
	const float *m = matrix;
	float cx = m[0] * v->x + m[4] * v->y + m[8] * v->z + m[12];
	float cy = m[1] * v->x + m[5] * v->y + m[9] * v->z + m[13];
	float cz = m[2] * v->x + m[6] * v->y + m[10] * v->z + m[14];
	float cw = m[3] * v->x + m[7] * v->y + m[11] * v->z + m[15];
	float size = modeTexture >= 0 ? (float) sizes[modeTexture] : 1.0f;
	if (cw < 0.01f)
		return FALSE;
	w->x = (cx / cw + 1.0f) * 0.5f * DEMO_WIDTH;
	w->y = (1.0f - cy / cw) * 0.5f * DEMO_HEIGHT;
	w->z = (cz / cw + 1.0f) * 0.5f;
	w->w = 1.0f / cw;
	w->u = v->s * size;
	w->v = v->t * size;
	w->tex3d = 0.0f;
	w->color.r = v->r;
	w->color.g = v->g;
	w->color.b = v->b;
	w->color.a = v->a;
	w->spec.r = w->spec.g = w->spec.b = 0.0f;
	w->l = 0.0f;
	return TRUE;
}

void r_triangles(const RVertex *v, int count) {
	W3D_Triangle tri;
	int i;
	memset(&tri, 0, sizeof(tri));
	tri.tex = modeTexture >= 0 ? textures[modeTexture] : NULL;
	for (i = 0; i + 2 < count; i += 3) {
		if (!project(&tri.v1, v + i) || !project(&tri.v2, v + i + 1) || !project(&tri.v3, v + i + 2))
			continue;
		/* Window y goes down: a front face turns clockwise there. */
		if (modeCull && (tri.v2.x - tri.v1.x) * (tri.v3.y - tri.v1.y) - (tri.v2.y - tri.v1.y) * (tri.v3.x - tri.v1.x) >= 0.0f)
			continue;
		W3D_DrawTriangle(context, &tri);
	}
}

BOOL r_running(void) {
	struct IntuiMessage *msg;
	BOOL go = TRUE;
	if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
		go = FALSE;
	while ((msg = (struct IntuiMessage *) GetMsg(window->UserPort))) {
		if (msg->Class == IDCMP_CLOSEWINDOW || (msg->Class == IDCMP_VANILLAKEY && msg->Code == 27))
			go = FALSE;
		ReplyMsg((struct Message *) msg);
	}
	return go;
}
