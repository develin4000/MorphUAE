// Warp3D's OpenGL 1.1 calls on TinyGL (host/morphos/ffp_tinygl.h).
#include <proto/tinygl.h>
#include <tgl/gl.h>
#include <cstring>
#include <map>
#include <vector>
#include "ffp_tinygl.h"
#include "texels.h"
#include "runtime.h"

namespace ffp {
	struct Texture {
		std::vector<uint32_t> palette; // CHUNKY textures (host/w3d.cpp)
		GLint chromaMode;
		GLuint chromaLower, chromaUpper;
	};

	struct Context {
		GLContext* gl;
		std::map<GLuint, Texture>* textures;
		// Unpack state set by the host code (it applies to our conversion,
		// not to TinyGL, which always gets packed RGBA8).
		bool unpackSwap;
		GLint unpackRowLength, unpackAlignment;
		// State that DepthPoints and StencilPoints change and put back.
		bool texture2D, alphaTest, blend, fog, depthTest, stencilTest, depthMask;
		GLenum depthFunc;
		GLboolean colorMask[4];
		GLenum stencilFunction;
		GLint stencilReference;
		GLuint stencilValueMask;
		GLenum stencilFail, stencilDepthFail, stencilPass;
		bool chromaWarned;
	};

	namespace {
		Context* current = 0;

		// A plain filter for a mipmap one: Warp3D textures have no mipmaps.
		GLint baseFilter(GLint filter) {
			switch (filter) {
			case GL_NEAREST_MIPMAP_NEAREST: case GL_NEAREST_MIPMAP_LINEAR: return GL_NEAREST;
			case GL_LINEAR_MIPMAP_NEAREST: case GL_LINEAR_MIPMAP_LINEAR: return GL_LINEAR;
			}
			return filter;
		}

		void setCapability(GLenum cap, bool on) {
			Context* c = current;
			switch (cap) {
			case GL_TEXTURE_2D: c->texture2D = on; break;
			case GL_ALPHA_TEST: c->alphaTest = on; break;
			case GL_BLEND: c->blend = on; break;
			case GL_FOG: c->fog = on; break;
			case GL_DEPTH_TEST: c->depthTest = on; break;
			case GL_STENCIL_TEST: c->stencilTest = on; break;
			}
			if (on) GLEnable(c->gl, cap);
			else GLDisable(c->gl, cap);
		}

		void restoreCapability(GLenum cap, bool on) {
			if (on) GLEnable(current->gl, cap);
			else GLDisable(current->gl, cap);
		}

		// Converts width x height texels at pixels into RGBA8, rows as the
		// unpack state says, and calls upload with them.
		template <typename Upload>
		void withRgba(GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid* pixels, Upload upload) {
			Context* c = current;
			int bytes = texels::sourceBytes(format, type);
			if (!pixels || width <= 0 || height <= 0) {
				upload(static_cast<const GLvoid*>(0));
				return;
			}
			if (!bytes) {
				static bool warned = false;
				if (!warned) {
					warned = true;
					qt_log_line("Warning: a texture format TinyGL is not given (left empty)");
				}
				upload(static_cast<const GLvoid*>(0));
				return;
			}
			// Row stride at the source: the row length if set, rounded up to
			// the alignment, as glTexImage2D reads it.
			size_t rowPixels = c->unpackRowLength > 0 ? static_cast<size_t>(c->unpackRowLength) : static_cast<size_t>(width);
			size_t stride = rowPixels * bytes;
			size_t alignment = c->unpackAlignment > 0 ? static_cast<size_t>(c->unpackAlignment) : 4;
			stride = (stride + alignment - 1) / alignment * alignment;
			std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4);
			const uint8_t* source = static_cast<const uint8_t*>(pixels);
			for (GLsizei y = 0; y < height; ++y)
				texels::convert(source + y * stride, &rgba[static_cast<size_t>(y) * width * 4], width, format, type, c->unpackSwap);
			upload(static_cast<const GLvoid*>(&rgba[0]));
		}

		// TinyGL gets tightly packed RGBA8 rows, whatever was set before.
		void packedUnpack() {
			GLPixelStorei(current->gl, GL_UNPACK_ROW_LENGTH, 0);
			GLPixelStorei(current->gl, GL_UNPACK_ALIGNMENT, 4);
			GLPixelStorei(current->gl, GL_UNPACK_SWAP_BYTES, GL_FALSE);
		}
	}

	Context* create(GLContext* gl, int width, int height) {
		Context* c = new Context();
		c->gl = gl;
		c->textures = new std::map<GLuint, Texture>();
		c->unpackSwap = false;
		c->unpackRowLength = 0;
		c->unpackAlignment = 4;
		c->texture2D = c->alphaTest = c->blend = c->fog = c->depthTest = c->stencilTest = false;
		c->depthMask = true;
		c->depthFunc = GL_LESS;
		for (int i = 0; i < 4; ++i) c->colorMask[i] = GL_TRUE;
		c->stencilFunction = GL_ALWAYS;
		c->stencilReference = 0;
		c->stencilValueMask = 0xFFFFFFFF;
		c->stencilFail = c->stencilDepthFail = c->stencilPass = GL_KEEP;
		c->chromaWarned = false;
		current = c;

		// QuarkTex 0.53's matrices: Warp3D's window coordinates (y down) to
		// OpenGL's; z goes through unprojected, so the depth is (z + 1) / 2.
		GLViewport(gl, 0, 0, width, height);
		GLMatrixMode(gl, GL_PROJECTION);
		GLLoadIdentity(gl);
		GLMatrixMode(gl, GL_MODELVIEW);
		GLLoadIdentity(gl);
		GLScalef(gl, 2.0f / static_cast<float>(width), -2.0f / static_cast<float>(height), 1.0f);
		GLTranslatef(gl, -(static_cast<float>(width) / 2.0f), -(static_cast<float>(height) / 2.0f), 0.0f);
		GLDisable(gl, GL_DEPTH_TEST);
		GLDisable(gl, GL_CULL_FACE);
		GLDisable(gl, GL_DITHER);
		return c;
	}

	void destroy(Context* c) {
		if (!c) return;
		for (std::map<GLuint, Texture>::const_iterator i = c->textures->begin(); i != c->textures->end(); ++i) {
			GLuint name = i->first;
			GLDeleteTextures(c->gl, 1, &name);
		}
		delete c->textures;
		if (current == c) current = 0;
		delete c;
	}

	void makeCurrent(Context* c) {
		current = c;
	}

	bool active() {
		return current != 0;
	}

	void Begin(GLenum mode) { GLBegin(current->gl, mode); }
	void End() { GLEnd(current->gl); }
	void Vertex2f(GLfloat x, GLfloat y) { GLVertex2f(current->gl, x, y); }
	void Vertex3f(GLfloat x, GLfloat y, GLfloat z) { GLVertex3f(current->gl, x, y, z); }
	void Color3f(GLfloat r, GLfloat g, GLfloat b) { GLColor3f(current->gl, r, g, b); }
	void Color4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { GLColor4f(current->gl, r, g, b, a); }
	void Color3ub(GLubyte r, GLubyte g, GLubyte b) { GLColor4f(current->gl, r / 255.0f, g / 255.0f, b / 255.0f, 1.0f); }
	void Color4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a) {
		GLColor4f(current->gl, r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
	}
	void TexCoord2f(GLfloat s, GLfloat t) { GLTexCoord2f(current->gl, s, t); }
	void TexCoord4f(GLfloat s, GLfloat t, GLfloat r, GLfloat q) { GLTexCoord4f(current->gl, s, t, r, q); }

	void Recti(GLint x1, GLint y1, GLint x2, GLint y2) {
		GLBegin(current->gl, GL_QUADS);
		GLVertex2f(current->gl, static_cast<GLfloat>(x1), static_cast<GLfloat>(y1));
		GLVertex2f(current->gl, static_cast<GLfloat>(x2), static_cast<GLfloat>(y1));
		GLVertex2f(current->gl, static_cast<GLfloat>(x2), static_cast<GLfloat>(y2));
		GLVertex2f(current->gl, static_cast<GLfloat>(x1), static_cast<GLfloat>(y2));
		GLEnd(current->gl);
	}

	void Enable(GLenum cap) { setCapability(cap, true); }
	void Disable(GLenum cap) { setCapability(cap, false); }
	void ShadeModel(GLenum mode) { GLShadeModel(current->gl, mode); }
	void AlphaFunc(GLenum function, GLclampf reference) { GLAlphaFunc(current->gl, function, reference); }
	void Fogf(GLenum pname, GLfloat param) { GLFogf(current->gl, pname, param); }
	void Fogi(GLenum pname, GLint param) { GLFogi(current->gl, pname, param); }
	void Fogfv(GLenum pname, const GLfloat* params) { GLFogfv(current->gl, pname, params); }
	void TexEnvi(GLenum target, GLenum pname, GLint param) { GLTexEnvi(current->gl, target, pname, param); }
	void TexEnvfv(GLenum target, GLenum pname, const GLfloat* params) { GLTexEnvfv(current->gl, target, pname, params); }

	void ChromaTest(GLboolean enable) {
		if (enable && !current->chromaWarned) {
			current->chromaWarned = true;
			qt_log_line("Warning: the Warp3D chroma test is not drawn on TinyGL");
		}
	}

	std::vector<uint32_t>* TexturePalette(GLuint texture) {
		std::map<GLuint, Texture>::iterator i = current->textures->find(texture);
		return i == current->textures->end() ? 0 : &i->second.palette;
	}

	void ChromaBounds(GLuint texture, GLint mode, GLuint lower, GLuint upper) {
		std::map<GLuint, Texture>::iterator i = current->textures->find(texture);
		if (i == current->textures->end()) return;
		i->second.chromaMode = mode;
		i->second.chromaLower = lower;
		i->second.chromaUpper = upper;
	}

	void GenTextures(GLsizei n, GLuint* textures) {
		GLGenTextures(current->gl, n, textures);
		for (GLsizei i = 0; i < n; ++i) {
			Texture& t = (*current->textures)[textures[i]];
			t.palette.clear();
			t.chromaMode = 0;
			t.chromaLower = t.chromaUpper = 0;
		}
	}

	void DeleteTextures(GLsizei n, const GLuint* textures) {
		for (GLsizei i = 0; i < n; ++i) current->textures->erase(textures[i]);
		GLDeleteTextures(current->gl, n, textures);
	}

	void BindTexture(GLenum target, GLuint texture) { GLBindTexture(current->gl, target, texture); }

	void TexParameteri(GLenum target, GLenum pname, GLint param) {
		if (pname == GL_TEXTURE_MIN_FILTER) param = baseFilter(param);
		GLTexParameteri(current->gl, target, pname, param);
	}

	void TexParameterfv(GLenum target, GLenum pname, const GLfloat* params) {
		GLTexParameterfv(current->gl, target, pname, params);
	}

	void TexImage2D(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height, GLint border,
			GLenum format, GLenum type, const GLvoid* pixels) {
		withRgba(width, height, format, type, pixels, [&](const GLvoid* rgba) {
			packedUnpack();
			GLTexImage2D(current->gl, target, level, GL_RGBA, width, height, border, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
		});
	}

	void TexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height,
			GLenum format, GLenum type, const GLvoid* pixels) {
		withRgba(width, height, format, type, pixels, [&](const GLvoid* rgba) {
			if (!rgba) return;
			packedUnpack();
			GLTexSubImage2D(current->gl, target, level, x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
		});
	}

	// Points that touch only the depth or only the stencil buffer: no texture,
	// alpha test or fog to drop them, colour writes off.
	namespace {
		void beginPoints() {
			GLContext* gl = current->gl;
			GLDisable(gl, GL_TEXTURE_2D);
			GLDisable(gl, GL_ALPHA_TEST);
			GLDisable(gl, GL_FOG);
			GLDisable(gl, GL_BLEND);
			GLColorMask(gl, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
		}

		void endPoints() {
			Context* c = current;
			restoreCapability(GL_TEXTURE_2D, c->texture2D);
			restoreCapability(GL_ALPHA_TEST, c->alphaTest);
			restoreCapability(GL_FOG, c->fog);
			restoreCapability(GL_BLEND, c->blend);
			restoreCapability(GL_DEPTH_TEST, c->depthTest);
			restoreCapability(GL_STENCIL_TEST, c->stencilTest);
			GLColorMask(c->gl, c->colorMask[0], c->colorMask[1], c->colorMask[2], c->colorMask[3]);
			GLDepthMask(c->gl, c->depthMask ? GL_TRUE : GL_FALSE);
			GLDepthFunc(c->gl, c->depthFunc);
			GLStencilFunc(c->gl, c->stencilFunction, c->stencilReference, c->stencilValueMask);
			GLStencilOp(c->gl, c->stencilFail, c->stencilDepthFail, c->stencilPass);
		}
	}

	void DepthPoints(GLsizei count, const GLfloat* xyz) {
		GLContext* gl = current->gl;
		beginPoints();
		GLDisable(gl, GL_STENCIL_TEST);
		GLEnable(gl, GL_DEPTH_TEST);
		GLDepthFunc(gl, GL_ALWAYS);
		GLDepthMask(gl, GL_TRUE);
		GLBegin(gl, GL_POINTS);
		// The depth buffer holds (z + 1) / 2 of the vertex z.
		for (GLsizei i = 0; i < count; ++i) GLVertex3f(gl, xyz[3 * i], xyz[3 * i + 1], 2.0f * xyz[3 * i + 2] - 1.0f);
		GLEnd(gl);
		endPoints();
	}

	void StencilPoints(GLsizei count, const GLfloat* xy, const GLuint* values) {
		GLContext* gl = current->gl;
		beginPoints();
		GLDisable(gl, GL_DEPTH_TEST);
		GLEnable(gl, GL_STENCIL_TEST);
		GLStencilOp(gl, GL_KEEP, GL_KEEP, GL_REPLACE);
		// The reference cannot change between Begin and End: one run of
		// points per value.
		GLsizei i = 0;
		while (i < count) {
			GLuint value = values[i];
			GLStencilFunc(gl, GL_ALWAYS, static_cast<GLint>(value), 0xFF);
			GLBegin(gl, GL_POINTS);
			for (; i < count && values[i] == value; ++i) GLVertex2f(gl, xy[2 * i], xy[2 * i + 1]);
			GLEnd(gl);
		}
		endPoints();
	}

	void PixelStorei(GLenum pname, GLint param) {
		switch (pname) {
		case GL_UNPACK_SWAP_BYTES: current->unpackSwap = param != 0; break;
		case GL_UNPACK_ROW_LENGTH: current->unpackRowLength = param; break;
		case GL_UNPACK_ALIGNMENT: current->unpackAlignment = param; break;
		default: GLPixelStorei(current->gl, pname, param); break;
		}
	}

	void BlendFunc(GLenum source, GLenum destination) { GLBlendFunc(current->gl, source, destination); }
	void DepthMask(GLboolean flag) {
		current->depthMask = flag != GL_FALSE;
		GLDepthMask(current->gl, flag);
	}
	void DepthFunc(GLenum function) {
		current->depthFunc = function;
		GLDepthFunc(current->gl, function);
	}
	void LogicOp(GLenum operation) { GLLogicOp(current->gl, operation); }
	void ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
		current->colorMask[0] = r;
		current->colorMask[1] = g;
		current->colorMask[2] = b;
		current->colorMask[3] = a;
		GLColorMask(current->gl, r, g, b, a);
	}
	void Scissor(GLint x, GLint y, GLsizei width, GLsizei height) { GLScissor(current->gl, x, y, width, height); }
	void ClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) { GLClearColor(current->gl, r, g, b, a); }
	void Clear(GLbitfield mask) { GLClear(current->gl, mask); }
	void PointSize(GLfloat size) { GLPointSize(current->gl, size); }
	void LineWidth(GLfloat width) { GLLineWidth(current->gl, width); }
	void StencilFunc(GLenum function, GLint reference, GLuint mask) {
		current->stencilFunction = function;
		current->stencilReference = reference;
		current->stencilValueMask = mask;
		GLStencilFunc(current->gl, function, reference, mask);
	}
	void StencilOp(GLenum sfail, GLenum dpfail, GLenum dppass) {
		current->stencilFail = sfail;
		current->stencilDepthFail = dpfail;
		current->stencilPass = dppass;
		GLStencilOp(current->gl, sfail, dpfail, dppass);
	}
	void StencilMask(GLuint mask) { GLStencilMask(current->gl, mask); }
	void ClearStencil(GLint value) { GLClearStencil(current->gl, value); }
	void ReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid* pixels) {
		GLReadPixels(current->gl, x, y, width, height, format, type, pixels);
	}
}
