/*
 * cube_minigl: the spinning cube through minigl.library, built with
 * MiniGL's SDK (PiStorm3D 30.0, quarktex/sdk/) as a MiniGL program is:
 * MiniGLOpen, a context in a window (mglChooseWindowMode), OpenGL 1.x
 * immediate mode, mglLockDisplay / mglUnlockDisplay / mglSwitchDisplay.
 */
#include <proto/minigl.h>
#include "cube_common.h"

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
	int frame = 0;
	const double aspect = (double) CUBE_WIDTH / CUBE_HEIGHT;

	if (!MiniGLOpen()) {
		printf("cube_minigl: needs minigl.library 30 (QuarkTex NG's, from the \"morphos\" branch) in LIBS:\n");
		return 20;
	}
	mglChooseWindowMode(GL_TRUE);
	if (!mglCreateContext(0, 0, CUBE_WIDTH, CUBE_HEIGHT)) {
		printf("cube_minigl: mglCreateContext failed; a 15-, 16- or 32-bit RTG screen is needed\n");
		MiniGLClose();
		return 20;
	}
	mglEnableSync(GL_FALSE);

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

	printf("cube_minigl: running; close the window, press Esc or Ctrl-C to quit\n");
	/* MiniGL's window has IDCMP_CLOSEWINDOW and IDCMP_VANILLAKEY. */
	while (cube_events((struct Window *) mglGetWindowHandle())) {
		mglLockDisplay();
		draw(frame);
		mglUnlockDisplay();
		mglSwitchDisplay();
		cube_fps("cube_minigl", ++frame);
	}

	mglDeleteContext();
	MiniGLClose();
	return 0;
}
