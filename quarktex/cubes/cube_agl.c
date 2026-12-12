/*
 * cube_agl: the spinning cube through agl.library (StormMESA's OpenGL 1.1
 * API): glFrustum, glRotatef, glBegin(GL_TRIANGLES) with a colour per
 * corner, the depth test, back faces culled, and AmigaMesaSwapBuffers.
 */
#include <utility/tagitem.h>
#include "cube_common.h"
#include "gl.h"		/* GL types and constants (quarktex/gl/) */
#include "agl_calls.h"	/* generated from agl.library/agl_lib.fd */

/* Tags of AmigaMesaCreateContext (agl.library/Amigamesa.h) */
#define AMA_Dummy     (TAG_USER + 32)
#define AMA_Window    (AMA_Dummy + 0x0007)
#define AMA_DoubleBuf (AMA_Dummy + 0x0030)
#define AMA_RGBMode   (AMA_Dummy + 0x0031)

struct Library *aglBase;

static void draw(int frame) {
	int i;
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glLoadIdentity();
	glTranslatef(0.0f, 0.0f, -4.0f);
	glRotatef(CUBE_SPIN_Y(frame), 0.0f, 1.0f, 0.0f);
	glRotatef(CUBE_SPIN_X(frame), 1.0f, 0.0f, 0.0f);
	glBegin(GL_TRIANGLES);
	for (i = 0; i < 36; i++) {
		int c = cube_index[i];
		glColor3f(cube_colour(c, 0), cube_colour(c, 1), cube_colour(c, 2));
		glVertex3f(cube_corner(c, 0), cube_corner(c, 1), cube_corner(c, 2));
	}
	glEnd();
}

int main(void) {
	struct Window *window;
	ULONG context;
	int frame = 0;
	struct TagItem tags[] = {
		{AMA_Window, 0},
		{AMA_RGBMode, GL_TRUE},
		{AMA_DoubleBuf, GL_TRUE},
		{TAG_DONE, 0}
	};
	const double aspect = (double) CUBE_WIDTH / CUBE_HEIGHT;

	if (!(aglBase = OpenLibrary((STRPTR) "agl.library", 0))) {
		printf("cube_agl: needs agl.library (QuarkTex NG's) in LIBS:\n");
		return 20;
	}
	if (!(window = cube_window("agl (StormMESA) cube"))) {
		printf("cube_agl: cannot open a window\n");
		CloseLibrary(aglBase);
		return 20;
	}
	tags[0].ti_Data = (ULONG) window;
	if (!(context = AmigaMesaCreateContext(tags))) {
		printf("cube_agl: AmigaMesaCreateContext failed; a 15-, 16- or 32-bit RTG screen is needed\n");
		CloseWindow(window);
		CloseLibrary(aglBase);
		return 20;
	}

	glViewport(0, 0, CUBE_WIDTH, CUBE_HEIGHT);
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glFrustum(-0.4 * aspect, 0.4 * aspect, -0.4, 0.4, 1.0, 20.0);
	glMatrixMode(GL_MODELVIEW);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);
	glEnable(GL_CULL_FACE);
	glCullFace(GL_BACK);
	glShadeModel(GL_SMOOTH);
	glClearColor(0.15f, 0.15f, 0.2f, 1.0f);
	glClearDepth(1.0);

	printf("cube_agl: running; close the window, press Esc or Ctrl-C to quit\n");
	while (cube_events(window)) {
		draw(frame);
		AmigaMesaSwapBuffers((const void *) context);
		cube_fps("cube_agl", ++frame);
	}

	AmigaMesaDestroyContext((const void *) context);
	CloseWindow(window);
	CloseLibrary(aglBase);
	return 0;
}
