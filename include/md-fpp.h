 /*
  * UAE - The Un*x Amiga Emulator
  *
  * MC68881 emulation
  * Support functions for IEEE 754-compatible host CPUs.
  * These functions use a GCC extension (type punning through unions) and
  * should only be compiled with compilers that support this.
  *
  * Copyright 1999 Sam Jordan
  * Copyright 2007 Richard Drummond
  */

STATIC_INLINE double to_single (uae_u32 value)
{
    union {
	float f;
	uae_u32 u;
    } val;

    val.u = value;
    return val.f;
}

STATIC_INLINE uae_u32 from_single (double src)
{
    union {
	float f;
	uae_u32 u;
    } val;

    val.f = src;
    return val.u;
}

STATIC_INLINE double to_double (uae_u32 wrd1, uae_u32 wrd2)
{
    union {
	double d;
	uae_u32 u[2];
    } val;

#ifdef WORDS_BIGENDIAN
    val.u[0] = wrd1;
    val.u[1] = wrd2;
#else
    val.u[1] = wrd1;
    val.u[0] = wrd2;
#endif
    return val.d;
}

STATIC_INLINE void from_double (double src, uae_u32 * wrd1, uae_u32 * wrd2)
{
    union {
	double d;
	uae_u32 u[2];
    } val;

    val.d = src;
#ifdef WORDS_BIGENDIAN
    *wrd1 = val.u[0];
    *wrd2 = val.u[1];
#else
    *wrd1 = val.u[1];
    *wrd2 = val.u[0];
#endif
}

/*
 * 68881 extended precision (sign, 15-bit exponent, 64-bit mantissa with an
 * explicit integer bit) to and from the host double. Unlike the generic
 * versions in fpp-unknown.h these keep NaN, infinity and -0, round the
 * mantissa to nearest even and handle denormals.
 */
STATIC_INLINE double to_exten (uae_u32 wrd1, uae_u32 wrd2, uae_u32 wrd3)
{
    union {
	double d;
	uae_u64 u;
    } val;
    uae_u64 sign = (uae_u64)(wrd1 & 0x80000000) << 32;
    int exp = (wrd1 >> 16) & 0x7fff;
    uae_u64 mant = ((uae_u64)wrd2 << 32) | wrd3;
    uae_u64 m52;
    int e;

    if (exp == 0x7fff) {
	/* the integer bit does not matter for infinity and NaN */
	m52 = (mant << 1) >> 12;
	if ((mant << 1) != 0 && m52 == 0)
	    m52 = 1;		/* NaN payload only in the low bits */
	val.u = sign | ((uae_u64)0x7ff << 52) | m52;
	return val.d;
    }
    if (mant == 0) {
	val.u = sign;		/* +0 or -0 */
	return val.d;
    }
    /* normalize denormals and unnormals */
    e = (exp == 0 ? 1 : exp) - 16383;
    while (!(mant & UVAL64(0x8000000000000000))) {
	mant <<= 1;
	e--;
    }
    /* 64 -> 53 bit mantissa, round to nearest even */
    m52 = mant >> 11;
    if ((mant & 0x7ff) > 0x400 || ((mant & 0x7ff) == 0x400 && (m52 & 1))) {
	m52++;
	if (m52 >> 53) {
	    m52 >>= 1;
	    e++;
	}
    }
    if (e > 1023) {
	val.u = sign | ((uae_u64)0x7ff << 52);	/* too large: infinity */
	return val.d;
    }
    /* 1.xxx with exponent 0, ldexp handles double denormals */
    val.u = ((uae_u64)1023 << 52) | (m52 & ((UVAL64(1) << 52) - 1));
    val.d = ldexp (val.d, e);
    /* Too small for a double: keep it non-zero (smallest denormal), so
     * the sign and "not zero" still hold for FTST, FCMP and FBcc */
    if (val.u == 0)
	val.u = 1;
    val.u |= sign;
    return val.d;
}

STATIC_INLINE void from_exten (double src, uae_u32 * wrd1, uae_u32 * wrd2, uae_u32 * wrd3)
{
    union {
	double d;
	uae_u64 u;
    } val;
    uae_u32 sign;
    int exp;
    uae_u64 f, mant;

    val.d = src;
    sign = (uae_u32)(val.u >> 32) & 0x80000000;
    exp = (int)((val.u >> 52) & 0x7ff);
    f = val.u & ((UVAL64(1) << 52) - 1);

    if (exp == 0x7ff) {
	if (f == 0) {
	    mant = 0;		/* infinity */
	} else {
	    /* NaN: keep the payload; an all-ones payload (the 68881
	     * default NaN) stays all ones */
	    mant = UVAL64(0x8000000000000000) | (f << 11);
	    if (f == ((UVAL64(1) << 52) - 1))
		mant |= 0x7ff;
	}
	exp = 0x7fff;
    } else if (exp == 0) {
	if (f == 0) {
	    mant = 0;		/* +0 or -0 */
	} else {
	    /* double denormal: normalize */
	    int e = -1022;
	    mant = f << 11;
	    while (!(mant & UVAL64(0x8000000000000000))) {
		mant <<= 1;
		e--;
	    }
	    exp = e + 16383;
	}
    } else {
	mant = UVAL64(0x8000000000000000) | (f << 11);
	exp = exp - 1023 + 16383;
    }
    *wrd1 = sign | ((uae_u32)exp << 16);
    *wrd2 = (uae_u32)(mant >> 32);
    *wrd3 = (uae_u32)mant;
}

#define HAVE_from_double
#define HAVE_to_double
#define HAVE_from_single
#define HAVE_to_single
#define HAVE_to_exten
#define HAVE_from_exten

/* Get the rest of the conversion functions defined.  */
#include "fpp-unknown.h"
