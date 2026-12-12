/*
 * The demos' renderer for the two OpenGL 1.x libraries (demo.h), built
 * twice: with RENDER_AGL for agl.library (StormMESA: AmigaMesaCreateContext
 * on a window of its own, AmigaMesaSwapBuffers) and with RENDER_MINIGL for
 * minigl.library (MiniGL's SDK: MiniGLOpen, a context in a window it opens,
 * mglLockDisplay / mglUnlockDisplay / mglSwitchDisplay). The drawing is
 * the same: the matrix in GL_PROJECTION, glBegin(GL_TRIANGLES).
 */
#if defined(RENDER_AGL)
#include <utility/tagitem.h>
#include "demo.h"
#include "gl.h"		/* GL types and constants (quarktex/gl/) */
#include "agl_calls.h"	/* generated from agl.library/agl_lib.fd */

/* Tags of AmigaMesaCreateContext (agl.library/Amigamesa.h) */
#define AMA_Dummy     (TAG_USER + 32)
#define AMA_Window    (AMA_Dummy + 0x0007)
#define AMA_DoubleBuf (AMA_Dummy + 0x0030)
#define AMA_RGBMode   (AMA_Dummy + 0x0031)

const char r_library[] = "agl";
struct Library *aglBase;
static ULONG mesa;
#define GLSTRING(name) ((const char *) glGetString(name))

#elif defined(RENDER_MINIGL)
#include <proto/minigl.h>
#include "demo.h"

const char r_library[] = "MiniGL";
static int miniglOpen;
#define GLSTRING(name) ((const char *) glGetString(name))

#else
#error "RENDER_AGL or RENDER_MINIGL"
#endif

static struct Window *window;
static GLuint textures[8];
static int textureCount;

static void report(void) {
	const char *s;
	s = GLSTRING(GL_VENDOR);
	printf("%s: vendor %s\n", r_library, s ? s : "(none)");
	s = GLSTRING(GL_RENDERER);
	printf("%s: renderer %s\n", r_library, s ? s : "(none)");
	s = GLSTRING(GL_VERSION);
	printf("%s: version %s\n", r_library, s ? s : "(none)");
	s = GLSTRING(GL_EXTENSIONS);
	printf("%s: extensions %s\n", r_library, s ? s : "(none)");
}

static void setup(void) {
	glViewport(0, 0, DEMO_WIDTH, DEMO_HEIGHT);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	glMatrixMode(GL_PROJECTION);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);
	glShadeModel(GL_SMOOTH);
	glFrontFace(GL_CCW);
	glCullFace(GL_BACK);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE);
	r_mode(-1, 0, 0);
}

int r_open(const char *title) {
#if defined(RENDER_AGL)
	struct TagItem tags[] = {
		{AMA_Window, 0},
		{AMA_RGBMode, GL_TRUE},
		{AMA_DoubleBuf, GL_TRUE},
		{TAG_DONE, 0}
	};
	if (!(aglBase = OpenLibrary((STRPTR) "agl.library", 0))) {
		printf("agl: needs agl.library (QuarkTex NG's) in LIBS:\n");
		return 0;
	}
	printf("agl: agl.library %ld.%ld\n", (long) aglBase->lib_Version, (long) aglBase->lib_Revision);
	window = OpenWindowTags(NULL, WA_Title, (ULONG) title, WA_InnerWidth, DEMO_WIDTH, WA_InnerHeight, DEMO_HEIGHT,
		WA_Left, 40, WA_Top, 40, WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
		WA_RMBTrap, TRUE, WA_Activate, TRUE, WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_VANILLAKEY, TAG_DONE);
	if (!window) {
		printf("agl: cannot open a window\n");
		r_close();
		return 0;
	}
	tags[0].ti_Data = (ULONG) window;
	if (!(mesa = AmigaMesaCreateContext(tags))) {
		printf("agl: AmigaMesaCreateContext failed; a 15-, 16- or 32-bit RTG screen is needed\n");
		r_close();
		return 0;
	}
#else
	if (!MiniGLOpen()) {
		printf("MiniGL: needs minigl.library 30 (QuarkTex NG's, from the \"morphos\" branch) in LIBS:\n");
		return 0;
	}
	miniglOpen = 1;
	mglChooseWindowMode(GL_TRUE);
	if (!mglCreateContext(0, 0, DEMO_WIDTH, DEMO_HEIGHT)) {
		printf("MiniGL: mglCreateContext failed; a 15-, 16- or 32-bit RTG screen is needed\n");
		r_close();
		return 0;
	}
	mglEnableSync(GL_FALSE);
	/* MiniGL's own window: close gadget and keys (QuarkTex's opens it
	 * with IDCMP_CLOSEWINDOW and IDCMP_VANILLAKEY). */
	window = (struct Window *) mglGetWindowHandle();
	if (window)
		SetWindowTitles(window, (CONST_STRPTR) title, (CONST_STRPTR) ~0);
#endif
	report();
	setup();
	return 1;
}

void r_close(void) {
	if (textureCount) {
		glDeleteTextures(textureCount, textures);
		textureCount = 0;
	}
#if defined(RENDER_AGL)
	if (mesa) {
		AmigaMesaDestroyContext((const void *) mesa);
		mesa = 0;
	}
	if (window) {
		CloseWindow(window);
		window = NULL;
	}
	if (aglBase) {
		CloseLibrary(aglBase);
		aglBase = NULL;
	}
#else
	if (window) {
		mglDeleteContext();	/* closes its window */
		window = NULL;
	}
	if (miniglOpen) {
		MiniGLClose();
		miniglOpen = 0;
	}
#endif
}

int r_texture(const unsigned char *rgba, int size) {
	int n = textureCount;
	if (n >= 8)
		return -1;
	glGenTextures(1, &textures[n]);
	glBindTexture(GL_TEXTURE_2D, textures[n]);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, (const GLvoid *) rgba);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	textureCount++;
	return n;
}

void r_frame_begin(float r, float g, float b) {
#if defined(RENDER_MINIGL)
	mglLockDisplay();
#endif
	glDepthMask(GL_TRUE);
	glClearColor(r, g, b, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void r_frame_end(void) {
#if defined(RENDER_AGL)
	AmigaMesaSwapBuffers((const void *) mesa);
#else
	mglUnlockDisplay();
	mglSwitchDisplay();
#endif
}

void r_matrix(const float *m) {
	glLoadMatrixf((const GLfloat *) m);	/* GL_PROJECTION is current */
}

void r_mode(int texture, int additive, int cull) {
	if (texture >= 0 && texture < textureCount) {
		glEnable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, textures[texture]);
	} else
		glDisable(GL_TEXTURE_2D);
	if (additive) {
		glEnable(GL_BLEND);
		glDepthMask(GL_FALSE);
	} else {
		glDisable(GL_BLEND);
		glDepthMask(GL_TRUE);
	}
	if (cull)
		glEnable(GL_CULL_FACE);
	else
		glDisable(GL_CULL_FACE);
}

void r_triangles(const RVertex *v, int count) {
	int i;
	glBegin(GL_TRIANGLES);
	for (i = 0; i < count; i++) {
		glColor4f(v[i].r, v[i].g, v[i].b, v[i].a);
		glTexCoord2f(v[i].s, v[i].t);
		glVertex3f(v[i].x, v[i].y, v[i].z);
	}
	glEnd();
}

BOOL r_running(void) {
	struct IntuiMessage *msg;
	BOOL go = TRUE;
	if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
		go = FALSE;
	if (window && window->UserPort)
		while ((msg = (struct IntuiMessage *) GetMsg(window->UserPort))) {
			if (msg->Class == IDCMP_CLOSEWINDOW || (msg->Class == IDCMP_VANILLAKEY && msg->Code == 27))
				go = FALSE;
			ReplyMsg((struct Message *) msg);
		}
	return go;
}
