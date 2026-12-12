// Warp3D texels to RGBA8 for TinyGL (host/morphos/ffp_tinygl.cpp). No
// TinyGL in here, so the unit test (tests/host) checks it on any host.
//
// The formats and types are those host/w3d.cpp hands to glTexImage2D for
// the Warp3D texture formats (its formats[] and types[]). The result is
// what OpenGL 1.1 stores for them in a GL_RGBA texture: GL_ALPHA is
// 0, 0, 0, A; GL_LUMINANCE L, L, L, 1; GL_LUMINANCE_ALPHA L, L, L, A;
// GL_INTENSITY I, I, I, I (as host/ffp.cpp gives them on Windows).
#ifndef QUARKTEX_MORPHOS_TEXELS_H
#define QUARKTEX_MORPHOS_TEXELS_H

#include <cstdint>
#include <cstring>

namespace texels {
	// The OpenGL values (from the OpenGL headers, which this file does not
	// include).
	enum : uint32_t {
		COLOR_INDEX = 0x1900, RGB = 0x1907, RGBA = 0x1908, ALPHA = 0x1906, LUMINANCE = 0x1909,
		LUMINANCE_ALPHA = 0x190A, INTENSITY = 0x8049, BGRA = 0x80E1,
		UNSIGNED_BYTE = 0x1401, UNSIGNED_SHORT_5_6_5 = 0x8363, UNSIGNED_SHORT_4_4_4_4_REV = 0x8365,
		UNSIGNED_SHORT_1_5_5_5_REV = 0x8366, UNSIGNED_INT_8_8_8_8_REV = 0x8367
	};

	// Bytes per texel at the source, 0 for a format and type we do not take.
	inline int sourceBytes(uint32_t format, uint32_t type) {
		if (type == UNSIGNED_BYTE) {
			switch (format) {
			case COLOR_INDEX: case ALPHA: case LUMINANCE: case INTENSITY: return 1;
			case LUMINANCE_ALPHA: return 2;
			case RGB: return 3;
			case RGBA: return 4;
			}
			return 0;
		}
		if (type == UNSIGNED_SHORT_5_6_5 && format == RGB) return 2;
		if ((type == UNSIGNED_SHORT_4_4_4_4_REV || type == UNSIGNED_SHORT_1_5_5_5_REV) && format == BGRA) return 2;
		if (type == UNSIGNED_INT_8_8_8_8_REV && format == BGRA) return 4;
		return 0;
	}

	inline uint8_t expand(uint32_t value, int bits) {
		// Replicate the top bits, as OpenGL's conversion to 8 bits does.
		uint32_t v = value << (8 - bits);
		return static_cast<uint8_t>(v | (v >> bits));
	}

	inline void put(uint8_t* dest, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
		dest[0] = static_cast<uint8_t>(r);
		dest[1] = static_cast<uint8_t>(g);
		dest[2] = static_cast<uint8_t>(b);
		dest[3] = static_cast<uint8_t>(a);
	}

	// count texels at source into RGBA8 at dest. swap: the 16- and 32-bit
	// texels are in the other byte order than the host's (GL_UNPACK_SWAP_BYTES).
	// false (dest untouched) for a format and type we do not take.
	inline bool convert(const uint8_t* source, uint8_t* dest, int count, uint32_t format, uint32_t type, bool swap) {
		int bytes = sourceBytes(format, type);
		if (!bytes) return false;
		for (int i = 0; i < count; ++i, source += bytes, dest += 4) {
			if (type == UNSIGNED_BYTE) {
				switch (format) {
				case COLOR_INDEX: put(dest, 0, 0, 0, 0); break; // a CHUNKY texture without a palette
				case ALPHA: put(dest, 0, 0, 0, source[0]); break;
				case LUMINANCE: put(dest, source[0], source[0], source[0], 255); break;
				case INTENSITY: put(dest, source[0], source[0], source[0], source[0]); break;
				case LUMINANCE_ALPHA: put(dest, source[0], source[0], source[0], source[1]); break;
				case RGB: put(dest, source[0], source[1], source[2], 255); break;
				case RGBA: put(dest, source[0], source[1], source[2], source[3]); break;
				}
				continue;
			}
			if (bytes == 2) {
				uint16_t v;
				memcpy(&v, source, 2);
				if (swap) v = static_cast<uint16_t>((v >> 8) | (v << 8));
				switch (type) {
				case UNSIGNED_SHORT_5_6_5: // r in the top bits
					put(dest, expand(v >> 11, 5), expand((v >> 5) & 0x3F, 6), expand(v & 0x1F, 5), 255);
					break;
				case UNSIGNED_SHORT_1_5_5_5_REV: // BGRA reversed: a r g b from the top
					put(dest, expand((v >> 10) & 0x1F, 5), expand((v >> 5) & 0x1F, 5), expand(v & 0x1F, 5), (v & 0x8000) ? 255 : 0);
					break;
				case UNSIGNED_SHORT_4_4_4_4_REV:
					put(dest, expand((v >> 8) & 0xF, 4), expand((v >> 4) & 0xF, 4), expand(v & 0xF, 4), expand(v >> 12, 4));
					break;
				}
				continue;
			}
			uint32_t v; // UNSIGNED_INT_8_8_8_8_REV with BGRA: a r g b from the top
			memcpy(&v, source, 4);
			if (swap) v = (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24);
			put(dest, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF, v >> 24);
		}
		return true;
	}
}

#endif
