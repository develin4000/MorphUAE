/*
 * cube_ogles2: the spinning cube through ogles2.library (OpenGL ES 2.0),
 * built with the ogles2 SDK 1.3.1 (quarktex/sdk/): a vertex and a fragment
 * shader, the corners and their colours in a vertex buffer, the triangles
 * in an index buffer, the matrix as a uniform, a depth buffer.
 */
#include <proto/ogles2.h>
#include "cube_common.h"

static const char *vertexShader =
	"uniform mat4 u_mvp;\n"
	"attribute vec3 a_position;\n"
	"attribute vec3 a_colour;\n"
	"varying vec3 v_colour;\n"
	"void main() {\n"
	"    v_colour = a_colour;\n"
	"    gl_Position = u_mvp * vec4(a_position, 1.0);\n"
	"}\n";

static const char *fragmentShader =
	"precision mediump float;\n"
	"varying vec3 v_colour;\n"
	"void main() {\n"
	"    gl_FragColor = vec4(v_colour, 1.0);\n"
	"}\n";

static GLuint compile(GLenum type, const char *source) {
	GLuint s = glCreateShader(type);
	GLint ok = 0;
	glShaderSource(s, 1, &source, NULL);
	glCompileShader(s);
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetShaderInfoLog(s, sizeof(log), NULL, log);
		printf("cube_ogles2: shader: %s\n", log);
	}
	return s;
}

static GLuint program(void) {
	GLuint vs = compile(GL_VERTEX_SHADER, vertexShader), fs = compile(GL_FRAGMENT_SHADER, fragmentShader);
	GLuint p = glCreateProgram();
	GLint ok = 0;
	glAttachShader(p, vs);
	glAttachShader(p, fs);
	glBindAttribLocation(p, 0, "a_position");
	glBindAttribLocation(p, 1, "a_colour");
	glLinkProgram(p);
	glDeleteShader(vs);
	glDeleteShader(fs);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetProgramInfoLog(p, sizeof(log), NULL, log);
		printf("cube_ogles2: link: %s\n", log);
		glDeleteProgram(p);
		return 0;
	}
	return p;
}

int main(void) {
	static GLfloat vertices[8 * 6];	/* x, y, z, r, g, b */
	struct Window *window;
	void *context = NULL;
	ULONG error = 0;
	GLuint prog = 0, buffers[2] = {0, 0};
	GLint mvpLocation;
	GLfloat m[16];
	int i, frame = 0, rc = 20;

	if (!OGLES2Open()) {
		printf("cube_ogles2: needs ogles2.library 1.3 (QuarkTex NG's) in LIBS:\n");
		return 20;
	}
	if (!(window = cube_window("ogles2 (OpenGL ES 2.0) cube"))) {
		printf("cube_ogles2: cannot open a window\n");
		OGLES2Close();
		return 20;
	}
	context = aglCreateContextTags2(&error, OGLES2_CCT_WINDOW, (ULONG) window, OGLES2_CCT_DEPTH, 16,
		OGLES2_CCT_STENCIL, 0, TAG_DONE);
	if (!context) {
		printf("cube_ogles2: aglCreateContextTags2 failed (error %lu); a 15-, 16- or 32-bit RTG screen is needed\n",
			(unsigned long) error);
		goto out;
	}
	aglMakeCurrent(context);
	if (!(prog = program()))
		goto out;
	glUseProgram(prog);
	mvpLocation = glGetUniformLocation(prog, "u_mvp");

	for (i = 0; i < 8; i++) {
		vertices[i * 6 + 0] = cube_corner(i, 0);
		vertices[i * 6 + 1] = cube_corner(i, 1);
		vertices[i * 6 + 2] = cube_corner(i, 2);
		vertices[i * 6 + 3] = cube_colour(i, 0);
		vertices[i * 6 + 4] = cube_colour(i, 1);
		vertices[i * 6 + 5] = cube_colour(i, 2);
	}
	glGenBuffers(2, buffers);
	glBindBuffer(GL_ARRAY_BUFFER, buffers[0]);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffers[1]);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(cube_index), cube_index, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat), (const void *) 0);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat), (const void *) (3 * sizeof(GLfloat)));
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);

	glViewport(0, 0, CUBE_WIDTH, CUBE_HEIGHT);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glClearColor(0.15f, 0.15f, 0.2f, 1.0f);

	printf("cube_ogles2: running; close the window, press Esc or Ctrl-C to quit\n");
	while (cube_events(window)) {
		cube_mvp(m, (float) CUBE_WIDTH / CUBE_HEIGHT, CUBE_SPIN_Y(frame), CUBE_SPIN_X(frame));
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		glUniformMatrix4fv(mvpLocation, 1, GL_FALSE, m);
		glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, (const void *) 0);
		aglSwapBuffers();
		cube_fps("cube_ogles2", ++frame);
	}
	rc = 0;

out:
	if (context) {
		if (buffers[0])
			glDeleteBuffers(2, buffers);
		if (prog)
			glDeleteProgram(prog);
		aglDestroyContext(context);
	}
	CloseWindow(window);
	OGLES2Close();
	return rc;
}
