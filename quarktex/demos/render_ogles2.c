/*
 * The demos' renderer for ogles2.library (OpenGL ES 2.0, demo.h), built
 * with the ogles2 SDK 1.3.1 (quarktex/sdk/): one shader pair (colour,
 * times the texture when one is bound), the matrix as a uniform, the
 * corners of each r_triangles call streamed through one vertex buffer.
 */
#include <proto/ogles2.h>
#include "demo.h"

const char r_library[] = "ogles2";

static struct Window *window;
static void *context;
static GLuint program, buffer, textures[8];
static GLint matrixLocation, useTextureLocation;
static int textureCount;

static const char *vertexShader =
	"uniform mat4 u_matrix;\n"
	"attribute vec3 a_position;\n"
	"attribute vec4 a_colour;\n"
	"attribute vec2 a_texcoord;\n"
	"varying vec4 v_colour;\n"
	"varying vec2 v_texcoord;\n"
	"void main() {\n"
	"    v_colour = a_colour;\n"
	"    v_texcoord = a_texcoord;\n"
	"    gl_Position = u_matrix * vec4(a_position, 1.0);\n"
	"}\n";

static const char *fragmentShader =
	"precision mediump float;\n"
	"uniform sampler2D u_texture;\n"
	"uniform float u_useTexture;\n"
	"varying vec4 v_colour;\n"
	"varying vec2 v_texcoord;\n"
	"void main() {\n"
	"    vec4 t = texture2D(u_texture, v_texcoord);\n"
	"    gl_FragColor = v_colour * mix(vec4(1.0), t, u_useTexture);\n"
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
		printf("ogles2: shader: %s\n", log);
	}
	return s;
}

static GLuint link(void) {
	GLuint vs = compile(GL_VERTEX_SHADER, vertexShader), fs = compile(GL_FRAGMENT_SHADER, fragmentShader);
	GLuint p = glCreateProgram();
	GLint ok = 0;
	glAttachShader(p, vs);
	glAttachShader(p, fs);
	glBindAttribLocation(p, 0, "a_position");
	glBindAttribLocation(p, 1, "a_colour");
	glBindAttribLocation(p, 2, "a_texcoord");
	glLinkProgram(p);
	glDeleteShader(vs);
	glDeleteShader(fs);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetProgramInfoLog(p, sizeof(log), NULL, log);
		printf("ogles2: link: %s\n", log);
		glDeleteProgram(p);
		return 0;
	}
	return p;
}

int r_open(const char *title) {
	ULONG error = 0;
	const char *s;
	if (!OGLES2Open()) {
		printf("ogles2: needs ogles2.library 1.3 (QuarkTex NG's) in LIBS:\n");
		return 0;
	}
	window = OpenWindowTags(NULL, WA_Title, (ULONG) title, WA_InnerWidth, DEMO_WIDTH, WA_InnerHeight, DEMO_HEIGHT,
		WA_Left, 40, WA_Top, 40, WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
		WA_RMBTrap, TRUE, WA_Activate, TRUE, WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_VANILLAKEY, TAG_DONE);
	if (!window) {
		printf("ogles2: cannot open a window\n");
		r_close();
		return 0;
	}
	context = aglCreateContextTags2(&error, OGLES2_CCT_WINDOW, (ULONG) window, OGLES2_CCT_DEPTH, 16,
		OGLES2_CCT_STENCIL, 0, TAG_DONE);
	if (!context) {
		printf("ogles2: aglCreateContextTags2 failed (error %lu); a 15-, 16- or 32-bit RTG screen is needed\n",
			(unsigned long) error);
		r_close();
		return 0;
	}
	aglMakeCurrent(context);
	s = (const char *) glGetString(GL_VENDOR);
	printf("ogles2: vendor %s\n", s ? s : "(none)");
	s = (const char *) glGetString(GL_RENDERER);
	printf("ogles2: renderer %s\n", s ? s : "(none)");
	s = (const char *) glGetString(GL_VERSION);
	printf("ogles2: version %s\n", s ? s : "(none)");
	s = (const char *) glGetString(GL_SHADING_LANGUAGE_VERSION);
	printf("ogles2: shading language %s\n", s ? s : "(none)");
	s = (const char *) glGetString(GL_EXTENSIONS);
	printf("ogles2: extensions %s\n", s ? s : "(none)");
	if (!(program = link())) {
		r_close();
		return 0;
	}
	glUseProgram(program);
	matrixLocation = glGetUniformLocation(program, "u_matrix");
	useTextureLocation = glGetUniformLocation(program, "u_useTexture");
	glUniform1i(glGetUniformLocation(program, "u_texture"), 0);
	glGenBuffers(1, &buffer);
	glBindBuffer(GL_ARRAY_BUFFER, buffer);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glEnableVertexAttribArray(2);
	glViewport(0, 0, DEMO_WIDTH, DEMO_HEIGHT);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);
	glFrontFace(GL_CCW);
	glCullFace(GL_BACK);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE);
	r_mode(-1, 0, 0);
	return 1;
}

void r_close(void) {
	if (context) {
		if (textureCount)
			glDeleteTextures(textureCount, textures);
		textureCount = 0;
		if (buffer)
			glDeleteBuffers(1, &buffer);
		buffer = 0;
		if (program)
			glDeleteProgram(program);
		program = 0;
		aglDestroyContext(context);
		context = NULL;
	}
	if (window) {
		CloseWindow(window);
		window = NULL;
	}
	OGLES2Close();
}

int r_texture(const unsigned char *rgba, int size) {
	int n = textureCount;
	if (n >= 8)
		return -1;
	glGenTextures(1, &textures[n]);
	glBindTexture(GL_TEXTURE_2D, textures[n]);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	textureCount++;
	return n;
}

void r_frame_begin(float r, float g, float b) {
	glDepthMask(GL_TRUE);
	glClearColor(r, g, b, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void r_frame_end(void) {
	aglSwapBuffers();
}

void r_matrix(const float *m) {
	glUniformMatrix4fv(matrixLocation, 1, GL_FALSE, m);
}

void r_mode(int texture, int additive, int cull) {
	if (texture >= 0 && texture < textureCount) {
		glBindTexture(GL_TEXTURE_2D, textures[texture]);
		glUniform1f(useTextureLocation, 1.0f);
	} else
		glUniform1f(useTextureLocation, 0.0f);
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
	const GLsizei stride = sizeof(RVertex);
	glBufferData(GL_ARRAY_BUFFER, count * sizeof(RVertex), v, GL_STREAM_DRAW);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (const void *) 0);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, (const void *) (3 * sizeof(float)));
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (const void *) (7 * sizeof(float)));
	glDrawArrays(GL_TRIANGLES, 0, count);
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
