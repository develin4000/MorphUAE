// Executes the OpenGL command buffer written by the 68k side. The dispatch is
// generated (gldecode.auto.inc); the functions that need the Amiga addresses of
// their buffers later are implemented here.
//
// The unit test (tests/host) includes this file with QT_TEST defined and
// QT_GL pointing to recording stubs.
#ifndef QT_TEST
#ifdef __MORPHOS__
// TinyGL's glXxx macros call it on __tglContext, the current context
// (host/morphos/quarktex_morphos.cpp).
#include <proto/tinygl.h>
#include <tgl/gl.h>
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#endif
#define QT_GL(name) gl##name
#endif
#include <cstdio>
#include <cstdlib>
#include "gldecode.h"
#include "w3dcmd.h"
#include "mglcmd.h"
#include "oglescmd.h"

#if defined(__MORPHOS__) && !defined(QT_TEST)
#include <vector>
#include <cstdint>
// TinyGL takes no packed 16-bit pixel types and no BGRA: 68k GLQuake's
// textures (MiniGL's 4444) were refused (GL_INVALID_ENUM, no texture, and
// every lightmap update after it GL_INVALID_VALUE, 2026-12-10). Their pixels
// are unpacked into RGBA bytes here. The host is big-endian, as the Amiga's
// 16-bit pixels are.
namespace {
	// Whether TinyGL needs the pixels unpacked (a texture made without
	// pixels then gets RGBA bytes as its type too: 68k GLQuake's were still
	// refused, 2026-12-10).
	bool qt_needs_unpack(GLenum format, GLenum type) {
		bool packed = type == 0x8033 || type == 0x8365 || type == 0x8034 || type == 0x8366 || type == 0x8363 || type == 0x8364;
		return packed || (format == 0x80E1 && type == GL_UNSIGNED_BYTE);
	}

	bool qt_unpack_pixels(GLenum format, GLenum type, GLsizei width, GLsizei height, const void* pixels,
			std::vector<uint8_t>& out) {
		if (!pixels || width <= 0 || height <= 0) return false;
		bool bgra = format == 0x80E1; // GL_BGRA
		bool packed = type == 0x8033 || type == 0x8365 || type == 0x8034 || type == 0x8366 || type == 0x8363 || type == 0x8364;
		if (!qt_needs_unpack(format, type)) return false;
		GLint align = 4;
		glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
		if (align < 1) align = 1;
		size_t pixelBytes = packed ? 2 : 4;
		size_t rowBytes = (static_cast<size_t>(width) * pixelBytes + align - 1) / align * align;
		out.resize(static_cast<size_t>(width) * height * 4);
		const uint8_t* row = static_cast<const uint8_t*>(pixels);
		uint8_t* d = &out[0];
		for (GLsizei y = 0; y < height; ++y, row += rowBytes) {
			for (GLsizei x = 0; x < width; ++x, d += 4) {
				unsigned r, g, b, a;
				if (!packed) {
					const uint8_t* p = row + x * 4;
					r = p[2]; g = p[1]; b = p[0]; a = p[3];
					d[0] = r; d[1] = g; d[2] = b; d[3] = a;
					continue;
				}
				unsigned v = (row[x * 2] << 8) | row[x * 2 + 1];
				switch (type) {
				case 0x8033: r = (v >> 12) * 17; g = ((v >> 8) & 15) * 17; b = ((v >> 4) & 15) * 17; a = (v & 15) * 17; break;
				case 0x8365: a = (v >> 12) * 17; b = ((v >> 8) & 15) * 17; g = ((v >> 4) & 15) * 17; r = (v & 15) * 17; break;
				case 0x8034: r = (v >> 11) * 255 / 31; g = ((v >> 6) & 31) * 255 / 31; b = ((v >> 1) & 31) * 255 / 31; a = v & 1 ? 255 : 0; break;
				case 0x8366: a = v >> 15 ? 255 : 0; b = ((v >> 10) & 31) * 255 / 31; g = ((v >> 5) & 31) * 255 / 31; r = (v & 31) * 255 / 31; break;
				case 0x8363: r = (v >> 11) * 255 / 31; g = ((v >> 5) & 63) * 255 / 63; b = (v & 31) * 255 / 31; a = 255; break;
				default: b = (v >> 11) * 255 / 31; g = ((v >> 5) & 63) * 255 / 63; r = (v & 31) * 255 / 31; a = 255; break; // 565_REV
				}
				// GL_BGRA with a packed type: the first component is blue.
				if (bgra) { unsigned t = r; r = b; b = t; }
				d[0] = r; d[1] = g; d[2] = b; d[3] = a;
			}
		}
		return true;
	}

	bool qt_packed_type(GLenum t);

	void qt_tex_image_2d(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border,
			GLenum format, GLenum type, const void* pixels) {
		if (qt_packed_type(format) && type == GL_UNSIGNED_BYTE) { // as in qt_tex_sub_image_2d
			type = format;
			format = format == 0x8363 || format == 0x8364 ? GL_RGB : GL_RGBA;
		}
		if (qt_packed_type(static_cast<GLenum>(internalformat))) internalformat = GL_RGBA;
		// The large textures (a console background, a sky) into the log,
		// with the texture size limit once.
		static int logged = 0;
		if ((width > 128 || height > 128) && logged < 60) {
			char line[200];
			GLint name = 0, max = 0;
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &name);
			if (!logged) glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
			snprintf(line, sizeof(line), "texture %d level %d: %dx%d, internal format 0x%X, format 0x%X, type 0x%X%s%s",
				name, level, width, height, internalformat, format, type, pixels ? "" : ", no pixels", "");
			qt_report(line);
			if (!logged) {
				snprintf(line, sizeof(line), "TinyGL's largest texture: %d", max);
				qt_report(line);
			}
			++logged;
		}
		std::vector<uint8_t> rgba;
		if (qt_unpack_pixels(format, type, width, height, pixels, rgba)) {
			GLint align = 4;
			glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
			GLTexImage2D(__tglContext, target, level, internalformat, width, height, border, GL_RGBA, GL_UNSIGNED_BYTE, &rgba[0]);
			glPixelStorei(GL_UNPACK_ALIGNMENT, align);
			return;
		}
		if (!pixels && qt_needs_unpack(format, type)) {
			GLTexImage2D(__tglContext, target, level, internalformat, width, height, border, GL_RGBA, GL_UNSIGNED_BYTE, 0);
			return;
		}
		GLTexImage2D(__tglContext, target, level, internalformat, width, height, border, format, type, const_cast<void*>(pixels));
	}

	bool qt_packed_type(GLenum t) {
		return t == 0x8033 || t == 0x8365 || t == 0x8034 || t == 0x8366 || t == 0x8363 || t == 0x8364;
	}

	void qt_tex_sub_image_2d(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height,
			GLenum format, GLenum type, const void* pixels) {
		// MiniGL's convention: the packed pixel type as the format, the type
		// GL_UNSIGNED_BYTE (68k GLQuake's lightmap updates: format 4444,
		// GL_INVALID_VALUE, 2026-12-10).
		if (qt_packed_type(format) && type == GL_UNSIGNED_BYTE) {
			type = format;
			format = format == 0x8363 || format == 0x8364 ? GL_RGB : GL_RGBA;
		}
		std::vector<uint8_t> rgba;
		if (qt_unpack_pixels(format, type, width, height, pixels, rgba)) {
			GLint align = 4;
			glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
			GLTexSubImage2D(__tglContext, target, level, xoffset, yoffset, width, height, GL_RGBA, GL_UNSIGNED_BYTE, &rgba[0]);
			glPixelStorei(GL_UNPACK_ALIGNMENT, align);
			return;
		}
		GLTexSubImage2D(__tglContext, target, level, xoffset, yoffset, width, height, format, type, const_cast<void*>(pixels));
	}
}
#undef glTexImage2D
#define glTexImage2D qt_tex_image_2d
#undef glTexSubImage2D
#define glTexSubImage2D qt_tex_sub_image_2d
#endif

namespace {
	int32_t qt_bad_command(const Command& c) {
		char message[96];
		snprintf(message, sizeof(message), "Bad command: opcode %u, %u words",
			static_cast<unsigned>(c.u(0) >> 16), static_cast<unsigned>(c.words));
		qt_report(message);
		return 0;
	}

	// Amiga addresses of the buffers OpenGL keeps pointers to.
	enum {
		VertexArray, NormalArray, ColorArray, IndexArray, TexCoordArray, EdgeFlagArray,
		FeedbackBuffer, SelectionBuffer, Buffers
	};
	uint32_t addresses[Buffers];

	int32_t qt_manual_VertexPointer(const Command& c) {
		addresses[VertexArray] = c.u(4);
		QT_GL(VertexPointer)((GLint) (int32_t) c.u(1), (GLenum) c.u(2), (GLsizei) (int32_t) c.u(3), c.p(4));
		return 0;
	}

	int32_t qt_manual_NormalPointer(const Command& c) {
		addresses[NormalArray] = c.u(3);
		QT_GL(NormalPointer)((GLenum) c.u(1), (GLsizei) (int32_t) c.u(2), c.p(3));
		return 0;
	}

	int32_t qt_manual_ColorPointer(const Command& c) {
		addresses[ColorArray] = c.u(4);
		QT_GL(ColorPointer)((GLint) (int32_t) c.u(1), (GLenum) c.u(2), (GLsizei) (int32_t) c.u(3), c.p(4));
		return 0;
	}

	int32_t qt_manual_IndexPointer(const Command& c) {
		addresses[IndexArray] = c.u(3);
		QT_GL(IndexPointer)((GLenum) c.u(1), (GLsizei) (int32_t) c.u(2), c.p(3));
		return 0;
	}

	int32_t qt_manual_TexCoordPointer(const Command& c) {
		addresses[TexCoordArray] = c.u(4);
		QT_GL(TexCoordPointer)((GLint) (int32_t) c.u(1), (GLenum) c.u(2), (GLsizei) (int32_t) c.u(3), c.p(4));
		return 0;
	}

	int32_t qt_manual_EdgeFlagPointer(const Command& c) {
		addresses[EdgeFlagArray] = c.u(2);
		QT_GL(EdgeFlagPointer)((GLsizei) (int32_t) c.u(1), c.p(2));
		return 0;
	}

	// Sets several arrays inside one block. GetPointerv answers with the start
	// of the block for each of them; the offsets inside it are not tracked.
	int32_t qt_manual_InterleavedArrays(const Command& c) {
		addresses[VertexArray] = addresses[NormalArray] = addresses[ColorArray] = addresses[TexCoordArray] = c.u(3);
		QT_GL(InterleavedArrays)((GLenum) c.u(1), (GLsizei) (int32_t) c.u(2), c.p(3));
		return 0;
	}

	int32_t qt_manual_FeedbackBuffer(const Command& c) {
		addresses[FeedbackBuffer] = c.u(3);
		QT_GL(FeedbackBuffer)((GLsizei) (int32_t) c.u(1), (GLenum) c.u(2), c.p(3));
		return 0;
	}

	int32_t qt_manual_SelectBuffer(const Command& c) {
		addresses[SelectionBuffer] = c.u(2);
		QT_GL(SelectBuffer)((GLsizei) (int32_t) c.u(1), c.p(2));
		return 0;
	}

	// OpenGL would return host pointers. Write the Amiga address instead, in
	// the host's byte order like every other result (agl.library swaps it on
	// a little-endian host).
	int32_t qt_manual_GetPointerv(const Command& c) {
		uint32_t address = 0;
		switch (c.u(1)) {
		case GL_VERTEX_ARRAY_POINTER: address = addresses[VertexArray]; break;
		case GL_NORMAL_ARRAY_POINTER: address = addresses[NormalArray]; break;
		case GL_COLOR_ARRAY_POINTER: address = addresses[ColorArray]; break;
		case GL_INDEX_ARRAY_POINTER: address = addresses[IndexArray]; break;
		case GL_TEXTURE_COORD_ARRAY_POINTER: address = addresses[TexCoordArray]; break;
		case GL_EDGE_FLAG_ARRAY_POINTER: address = addresses[EdgeFlagArray]; break;
		case GL_FEEDBACK_BUFFER_POINTER: address = addresses[FeedbackBuffer]; break;
		case GL_SELECTION_BUFFER_POINTER: address = addresses[SelectionBuffer]; break;
		}
		uint8_t* params = c.p(2);
		if (params) memcpy(params, &address, 4);
		return 0;
	}

	// A host pointer means nothing on the Amiga side; agl.library answers
	// glGetString itself.
	int32_t qt_manual_GetString(const Command&) {
		return 0;
	}

	// An offscreen context (QT_CONTEXT_OFFSCREEN) draws into a framebuffer
	// object, which has no front or back buffer: those names become its
	// colour buffer, as the application means them.
	GLenum colourBuffer(GLenum mode, GLenum binding) {
#ifdef __MORPHOS__
		// TinyGL draws into a bitmap's buffers, never into an object of ours.
		return mode;
#endif
		GLint framebuffer = 0;
		switch (mode) {
		case GL_FRONT: case GL_BACK: case GL_FRONT_AND_BACK: case GL_LEFT: case GL_FRONT_LEFT: case GL_BACK_LEFT:
			QT_GL(GetIntegerv)(binding, &framebuffer);
			if (framebuffer) return 0x8CE0; // GL_COLOR_ATTACHMENT0
		}
		return mode;
	}

	int32_t qt_manual_DrawBuffer(const Command& c) {
		QT_GL(DrawBuffer)(colourBuffer(c.u(1), 0x8CA6 /* GL_DRAW_FRAMEBUFFER_BINDING */));
		return 0;
	}

	int32_t qt_manual_ReadBuffer(const Command& c) {
		QT_GL(ReadBuffer)(colourBuffer(c.u(1), 0x8CAA /* GL_READ_FRAMEBUFFER_BINDING */));
		return 0;
	}
}

int32_t qt_decode(const uint8_t* buffer, uint32_t bytes, QtResolver resolve) {
	int32_t result = 0;
	uint32_t offset = 0;
	while (offset + 4 <= bytes) {
		Command c = {buffer + offset, 0, resolve};
		uint32_t header = c.u(0);
		c.words = header & 0xFFFF;
		if (c.words == 0 || offset + 4 * c.words > bytes) return qt_bad_command(c);
		result = 0;
		uint32_t opcode = header >> 16;
		if (opcode < QT_W3D_FIRST || opcode >= QT_MGL_FIRST) qt_w3d_sync();
		switch (opcode) {
#include "gldecode.auto.inc"
		default:
			if (opcode >= QT_OGLES2_FIRST) {
				if (!qt_ogles2_decode(c, result)) return qt_bad_command(c);
			} else if (opcode >= QT_MGL_FIRST) {
				if (!qt_mgl_decode(c, result)) return qt_bad_command(c);
			} else if (opcode < QT_W3D_FIRST || !qt_w3d_decode(c, result)) return qt_bad_command(c);
			break;
		}
		// Tracing (QUARKTEX_TRACE_FRAME): every OpenGL and minigl command of
		// the frame (opcode = line in gl/glFuncs.txt, or gl/mglcmd.h) with its
		// first arguments in hex; Warp3D's are traced in host/w3d.cpp.
		if (qt_w3d_trace_all && (opcode < QT_W3D_FIRST || opcode >= QT_MGL_FIRST)) {
			char line[160];
			int n = snprintf(line, sizeof(line), "GL %X:", opcode);
			for (uint32_t i = 1; i < c.words && i <= 8 && n > 0 && n < static_cast<int>(sizeof(line)) - 12; ++i)
				n += snprintf(line + n, sizeof(line) - n, " %X", c.u(i));
			qt_report(line);
		}
		// Which OpenGL command an error comes from, with its first arguments.
		// Not between glBegin (5) and glEnd (75), where glGetError is an error
		// itself.
		// QUARKTEX_CHECK_ERRORS: after every OpenGL and ogles2/ogles3
		// command, in every frame.
		static bool insideBegin = false;
		static int checkErrors = -1;
#ifndef QT_TEST
		if (checkErrors < 0) checkErrors = getenv("QUARKTEX_CHECK_ERRORS") ? 1 : 0;
#else
		checkErrors = 0;
#endif
		bool check = qt_w3d_trace_all || checkErrors;
		if (check && (header >> 16) == 5) insideBegin = true;
		else if ((header >> 16) == 75) insideBegin = false;
		// minigl.library's own commands too (0x9000 up), and the command
		// before, whose error may only show now.
		static uint32_t previous = 0;
		if (check && !insideBegin && ((header >> 16) < QT_W3D_FIRST || (header >> 16) >= QT_MGL_FIRST)) {
			GLenum error = QT_GL(GetError)();
			if (error) {
				char line[240];
				int n = snprintf(line, sizeof(line), "GL error 0x%X after opcode %u (0x%X):", error, header >> 16, header >> 16);
				for (uint32_t i = 1; i < c.words && i <= 9; ++i) n += snprintf(line + n, sizeof(line) - n, " %X", c.u(i));
				snprintf(line + n, sizeof(line) - n, "; before it opcode %u (0x%X)", previous, previous);
				qt_report(line);
			}
		}
		previous = header >> 16;
		offset += 4 * c.words;
	}
	return result;
}
