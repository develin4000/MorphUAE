// The OpenGL 1.1 calls host/w3d.cpp draws Warp3D with, on MorphOS's TinyGL.
// The same interface as host/ffp.h, which emulates them on an OpenGL 3.3
// core context on Windows; TinyGL is itself a fixed-function OpenGL, so
// here they mostly go straight to it. What it does on top:
//
// - Textures: every Warp3D texel format is converted to RGBA8 on the CPU
//   before it is uploaded (with the unpack byte order and row length the
//   host code sets), the one format every TinyGL driver takes. A mipmap
//   filter becomes the plain filter of the same kind: Warp3D makes no
//   mipmaps, and without them the texture would be incomplete.
// - DepthPoints and StencilPoints draw points, as host/ffp.cpp does.
// - The chroma test is not drawn (logged once); the bounds are kept.
//   W3D_Query still answers that it is supported: that table is in the
//   68k Warp3D.library (Hardware.c), shared with the Windows host.
//
// The state it changes for those is tracked here, so nothing is read back
// from TinyGL with glGet.
#ifndef QUARKTEX_FFP_TINYGL_H
#define QUARKTEX_FFP_TINYGL_H

#include <tgl/gl.h>
#include <cstdint>
#include <vector>

// exec.library's Enable() and Disable() are macros (proto/exec.h); the
// files that use this header do not need them.
#undef Enable
#undef Disable

namespace ffp {
	// The state of one TinyGL context with Warp3D on it. create needs the
	// TinyGL context and the size of the drawing area (for the QuarkTex
	// 0.53 model view matrix) and makes the new state current.
	struct Context;
	Context* create(GLContext* gl, int width, int height);
	void destroy(Context* context);
	void makeCurrent(Context* context);
	bool active();
	// Nothing is batched on TinyGL.
	inline void flush() {}

	// Immediate mode
	void Begin(GLenum mode);
	void End();
	void Vertex2f(GLfloat x, GLfloat y);
	void Vertex3f(GLfloat x, GLfloat y, GLfloat z);
	void Color3f(GLfloat r, GLfloat g, GLfloat b);
	void Color4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
	void Color3ub(GLubyte r, GLubyte g, GLubyte b);
	void Color4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a);
	void TexCoord2f(GLfloat s, GLfloat t);
	void TexCoord4f(GLfloat s, GLfloat t, GLfloat r, GLfloat q);
	void Recti(GLint x1, GLint y1, GLint x2, GLint y2);

	void Enable(GLenum cap);
	void Disable(GLenum cap);
	void ShadeModel(GLenum mode);
	void AlphaFunc(GLenum function, GLclampf reference);
	void Fogf(GLenum pname, GLfloat param);
	void Fogi(GLenum pname, GLint param);
	void Fogfv(GLenum pname, const GLfloat* params);
	void TexEnvi(GLenum target, GLenum pname, GLint param);
	void TexEnvfv(GLenum target, GLenum pname, const GLfloat* params);

	void ChromaTest(GLboolean enable);
	std::vector<uint32_t>* TexturePalette(GLuint texture);
	void ChromaBounds(GLuint texture, GLint mode, GLuint lower, GLuint upper);

	void GenTextures(GLsizei n, GLuint* textures);
	void DeleteTextures(GLsizei n, const GLuint* textures);
	void BindTexture(GLenum target, GLuint texture);
	void TexParameteri(GLenum target, GLenum pname, GLint param);
	void TexParameterfv(GLenum target, GLenum pname, const GLfloat* params);
	void TexImage2D(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height, GLint border,
		GLenum format, GLenum type, const GLvoid* pixels);
	void TexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height,
		GLenum format, GLenum type, const GLvoid* pixels);

	void DepthPoints(GLsizei count, const GLfloat* xyz);
	void StencilPoints(GLsizei count, const GLfloat* xy, const GLuint* values);

	void PixelStorei(GLenum pname, GLint param);
	void BlendFunc(GLenum source, GLenum destination);
	void DepthMask(GLboolean flag);
	void DepthFunc(GLenum function);
	void LogicOp(GLenum operation);
	void ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a);
	void Scissor(GLint x, GLint y, GLsizei width, GLsizei height);
	void ClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a);
	void Clear(GLbitfield mask);
	void PointSize(GLfloat size);
	void LineWidth(GLfloat width);
	void StencilFunc(GLenum function, GLint reference, GLuint mask);
	void StencilOp(GLenum sfail, GLenum dpfail, GLenum dppass);
	void StencilMask(GLuint mask);
	void ClearStencil(GLint value);
	void ReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid* pixels);
}

#endif
