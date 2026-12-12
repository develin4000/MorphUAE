 /*
  * UAE - The Un*x Amiga Emulator
  *
  * MC68881 emulation
  *
  * Copyright 1996 Herman ten Brugge
  * Modified 2005 Peter Keunecke
  */

#define __USE_ISOC9X  /* We might be able to pick up a NaN */
#include <math.h>
#include <fenv.h>
#include <float.h>

#include "sysconfig.h"
#include "sysdeps.h"

#include "options.h"
#include "memory.h"
#include "custom.h"
#include "events.h"
#include "newcpu.h"
#include "ersatz.h"
#include "md-fpp.h"
#include "softfloat/softfloat.h"
#include "savestate.h"

#if 1

#define	DEBUG_FPP	0

#define FFLAG_Z   0x4000
#define FFLAG_N   0x0100
#define FFLAG_NAN 0x0400

/* Set the FPSR condition codes from a result. N is the sign bit, also for
 * -0, -infinity and NaN. */
STATIC_INLINE uae_u32 fpsr_make_cc (fptype r)
{
    uae_u32 cc = signbit (r) ? 0x08000000 : 0;

    if (isnan (r))
	cc |= 0x01000000;
    else if (r == 0)
	cc |= 0x04000000;
    else if (isinf (r))
	cc |= 0x02000000;
    return cc;
}
/* FPCR bits that exist: 15-4 on the 68881/68882 and 68060, all 16 on
 * the 68040 (WinUAE) */
#define FPCR_MASK (currprefs.cpu_level == 4 ? 0xffff : 0xfff0)
#define MAKE_FPSR(regs, r) ((regs)->fpsr = ((regs)->fpsr & 0x00ffffff) | fpsr_make_cc (r))

typedef enum {
    FPP_ROUND_TO_NEAREST = 0,
    FPP_ROUND_TO_ZERO,
    FPP_ROUND_DOWN,
    FPP_ROUND_UP
} fpp_rounding_mode;

typedef enum {
    FPP_EXTENDED_PRECISION = 0,
    FPP_SINGLE_PRECISION,
    FPP_DOUBLE_PRECISION
} fpp_precision;


STATIC_INLINE void native_set_fpucw (uae_u32 m68k_cw)
{
#if USE_X86_FPUCW
    fpp_precision     m68k_prec  = (m68k_cw >> 6) & 3;
    fpp_rounding_mode m68k_round = (m68k_cw >> 4) & 3;

    unsigned int x86_prec;
    unsigned int x86_round;

    uae_u16 x;

    switch (m68k_prec) {
	case FPP_EXTENDED_PRECISION: default:	x86_prec = 3; break;
	case FPP_SINGLE_PRECISION:		x86_prec = 0; break;
	case FPP_DOUBLE_PRECISION:		x86_prec = 1; break;
    }

    switch (m68k_round) {
	case FPP_ROUND_TO_NEAREST: default:	x86_round = 0; break;
	case FPP_ROUND_TO_ZERO:			x86_round = 3; break;
	case FPP_ROUND_DOWN:			x86_round = 1; break;
	case FPP_ROUND_UP:			x86_round = 2; break;
    }

    x = 0x107f + (x86_prec << 8) + (x86_round << 10);

#ifdef _MSC_VER
    __asm {
	fldcw x
    }
#else
    __asm__ ("fldcw %0" : : "m" (*&x));
#endif
#endif /* USE_X86_FPUCW */
}

/* The rounding precision lives in FPCR bits 7-6 */
STATIC_INLINE fpp_precision get_rounding_precision (const struct regstruct *regs)
{
    return (regs->fpcr >> 6) & 3;
}

/* The rounding mode lives in FPCR bits 5-4, not in FPSR */
STATIC_INLINE fpp_rounding_mode get_rounding_mode (const struct regstruct *regs)
{
    return (regs->fpcr >> 4) & 3;
}

/* FSGLMUL/FSGLDIV: the mantissa is rounded to 24 bits, the exponent keeps
 * its full range (unlike FPCR single precision) */
STATIC_INLINE fptype round_single_mantissa (fptype v)
{
    int e;
    fptype m;

    if (v == 0 || isnan (v) || isinf (v))
	return v;
    m = frexp (v, &e);
    return ldexp (rint (ldexp (m, 24)), e - 24);	/* current rounding mode */
}

/* FSGLMUL: truncate an operand's mantissa to 24 bits */
STATIC_INLINE fptype trunc_single_mantissa (fptype v)
{
    int e;
    fptype m;

    if (v == 0 || isnan (v) || isinf (v))
	return v;
    m = frexp (v, &e);
    return ldexp (trunc (ldexp (m, 24)), e - 24);
}

/* Convert to single precision in the FPCR rounding mode */
STATIC_INLINE uae_u32 from_single_rounded (const struct regstruct *regs, fptype v)
{
    fpp_rounding_mode rounding = get_rounding_mode (regs);
    uae_u32 r;

    if (rounding == FPP_ROUND_TO_NEAREST)
	return from_single (v);
    fesetround (rounding == FPP_ROUND_TO_ZERO ? FE_TOWARDZERO :
		rounding == FPP_ROUND_DOWN ? FE_DOWNWARD : FE_UPWARD);
    r = from_single (v);
    fesetround (FE_TONEAREST);
    return r;
}

/* Round to an integral value in the given mode. Round-to-nearest rounds
 * halfway cases to even, like the 68881/68882 (2.5 -> 2, 3.5 -> 4). */
STATIC_INLINE fptype fp_round_int (fpp_rounding_mode mode, fptype src)
{
    fptype r;

    switch (mode) {
    case FPP_ROUND_TO_NEAREST:
    default:
	r = floor (src);
	{
	    fptype d = src - r;
	    if (d > 0.5 || (d == 0.5 && fmod (r, 2.0) != 0.0))
		r += 1.0;
	}
	if (r == 0.0 && src < 0.0)
	    r = -0.0;
	return r;
    case FPP_ROUND_TO_ZERO:
	return src < 0.0 ? ceil (src) : floor (src);
    case FPP_ROUND_DOWN:
	return floor (src);
    case FPP_ROUND_UP:
	return ceil (src);
    }
}

/* FMOVE to an integer format (size 0 = byte, 1 = word, 2 = long).
 * Out-of-range values saturate like on the real FPU, a NaN gives the
 * upper mantissa bits. */
STATIC_INLINE uae_s32 toint (fpp_rounding_mode mode, fptype src, int size)
{
    static const fptype limits[3][2] = {
	{ -128.0, 127.0 },
	{ -32768.0, 32767.0 },
	{ -2147483648.0, 2147483647.0 }
    };

#ifdef HAVE_ISNAN
    if (isnan (src)) {
	union { double d; uae_u64 u; } v;
	uae_u32 mant;

	v.d = (double) src;
	mant = 0x80000000 | (uae_u32) ((v.u >> 21) & 0x7fffffff);
	return size == 0 ? (uae_s32) (mant >> 24) : size == 1 ? (uae_s32) (mant >> 16) : (uae_s32) mant;
    }
#endif
    if (src < limits[size][0])
	src = limits[size][0];
    else if (src > limits[size][1])
	src = limits[size][1];
    return (uae_s32) fp_round_int (mode, src);
}

/* Would FMOVE to an integer format (size 0 = byte, 1 = word, 2 = long)
 * be an operand error (NaN or out of range after rounding)? */
STATIC_INLINE int toint_operr (fpp_rounding_mode mode, fptype src, int size)
{
    static const fptype limits[3][2] = {
	{ -128.0, 127.0 },
	{ -32768.0, 32767.0 },
	{ -2147483648.0, 2147483647.0 }
    };
    fptype r;

    if (isnan (src))
	return 1;
    r = fp_round_int (mode, src);
    return r < limits[size][0] || r > limits[size][1];
}

/* FMOD (ieee = 0, quotient rounded toward zero) and FREM (ieee = 1,
 * quotient rounded to nearest even). Returns the remainder and sets *quot
 * to the FPSR quotient byte: the quotient's sign and its low 7 bits.
 * A zero remainder has the sign of x, like the 68881/68882. */
static fptype fp_mod_rem (fptype x, fptype y, int ieee, uae_u32 *quot)
{
    fptype ax = fabs (x), ay = fabs (y), r, m;
    uae_u32 n;

    *quot = (signbit (x) != 0) != (signbit (y) != 0) ? 0x80 : 0;
    if (isnan (x) || isnan (y))
	return x + y;
    if (ay == 0 || isinf (x))
	return NAN;		/* operand error */
    if (isinf (y) || ax == 0)
	return x;		/* also keeps -0 */
    r = fmod (ax, ay);		/* exact */
    /* low 7 bits of the truncated quotient */
    m = isinf (ay * 128.0) ? ax : fmod (ax, ay * 128.0);
    n = (uae_u32)((m - r) / ay + 0.5) & 0x7f;
    if (ieee && (r > ay - r || (r == ay - r && (n & 1)))) {
	r -= ay;
	n = (n + 1) & 0x7f;
    }
    *quot |= n;
    if (r == 0)
	return signbit (x) ? -0.0 : 0.0;
    return signbit (x) ? -r : r;
}

/* The condition code byte (N, Z, I, NaN) is kept in FPSR itself, like the
 * real FPU, so any combination written with FMOVE to FPSR reads back. */
/*
 * FMOVEM.X keeps an exact copy of a loaded 80-bit value that a double
 * cannot hold (exponent out of range, unnormal, NaN payload). As long as
 * the register still holds the double it was converted to, storing it
 * with FMOVEM.X writes the original 80 bits back, so saving and restoring
 * FPU registers loses nothing.
 */
static uae_u32 fp_exten_raw[8][3];
static fptype fp_exten_val[8];
uae_u8 fp_exten_valid;	/* not static: the JIT FPU code clears the bits too */

static void fmovem_load_exten (struct regstruct *regs, int r, uae_u32 wrd1, uae_u32 wrd2, uae_u32 wrd3)
{
    uae_u32 w1, w2, w3;
    fptype d = to_exten (wrd1, wrd2, wrd3);

    regs->fp[r] = d;
    from_exten (d, &w1, &w2, &w3);
    if ((w1 & 0xffff0000) == (wrd1 & 0xffff0000) && w2 == wrd2 && w3 == wrd3) {
	fp_exten_valid &= ~(1 << r);
    } else {
	fp_exten_raw[r][0] = wrd1 & 0xffff0000;	/* the low word reads back as 0 */
	fp_exten_raw[r][1] = wrd2;
	fp_exten_raw[r][2] = wrd3;
	fp_exten_val[r] = d;
	fp_exten_valid |= 1 << r;
    }
}

static void fmovem_store_exten (const struct regstruct *regs, int r, uae_u32 *wrd1, uae_u32 *wrd2, uae_u32 *wrd3)
{
    if ((fp_exten_valid & (1 << r))
	&& memcmp (&regs->fp[r], &fp_exten_val[r], sizeof (fptype)) == 0) {
	*wrd1 = fp_exten_raw[r][0];
	*wrd2 = fp_exten_raw[r][1];
	*wrd3 = fp_exten_raw[r][2];
	return;
    }
    from_exten (regs->fp[r], wrd1, wrd2, wrd3);
}

/*
 * WinUAE's softfloat with the 68040 FPSP algorithms, for the cases where
 * the result depends on 80-bit extended arithmetic: sin/cos/tan of large
 * arguments (the FPSP reduces them with a 64-bit 2*pi, so the result is
 * not the mathematically exact one) and the FMOVECR ROM constants.
 */
static float_status fpp_fs;

static floatx80 fpp_to_floatx80 (fptype d)
{
    float64 b;
    memcpy (&b, &d, sizeof (b));
    fpp_fs.float_rounding_mode = float_round_nearest_even;
    fpp_fs.floatx80_rounding_precision = 80;
    return float64_to_floatx80 (b, &fpp_fs);
}

static fptype fpp_from_floatx80 (floatx80 a)
{
    float64 b = floatx80_to_float64 (a, &fpp_fs);
    fptype d;
    memcpy (&d, &b, sizeof (d));
    return d;
}

/* |x| from which the FPSP's argument reduction (REDUCEX) differs from
 * libm; below it the host functions give the same results */
#define FPP_TRIG_LARGE 40.0

static fptype fpp_sin (fptype x)
{
    if (!(fabs (x) > FPP_TRIG_LARGE) || isinf (x))
	return sin (x);
    return fpp_from_floatx80 (floatx80_sin (fpp_to_floatx80 (x), &fpp_fs));
}

static fptype fpp_cos (fptype x)
{
    if (!(fabs (x) > FPP_TRIG_LARGE) || isinf (x))
	return cos (x);
    return fpp_from_floatx80 (floatx80_cos (fpp_to_floatx80 (x), &fpp_fs));
}

static fptype fpp_tan (fptype x)
{
    if (!(fabs (x) > FPP_TRIG_LARGE) || isinf (x))
	return tan (x);
    return fpp_from_floatx80 (floatx80_tan (fpp_to_floatx80 (x), &fpp_fs));
}

/* FMOVECR: the 68881/68882 ROM constants and undefined offsets, rounded
 * like WinUAE's fpu_get_constant. Values a double can't hold (1e512 and
 * up, the unnormal at offset 3) keep their 80 bits for FMOVEM.X. */
static void fpp_fmovecr (struct regstruct *regs, int reg, int cr)
{
    static const struct {
	uae_u32 val[3];
	uae_u8 inexact;
	uae_s8 rndoff[4];
    } crtab[22] = {
	{ {0x40000000, 0xc90fdaa2, 0x2168c235}, 1, {0,-1,-1, 0} }, /* pi */
	{ {0x3ffd0000, 0x9a209a84, 0xfbcff798}, 1, {0, 0, 0, 1} }, /* log10(2) */
	{ {0x40000000, 0xadf85458, 0xa2bb4a9a}, 1, {0, 0, 0, 1} }, /* e */
	{ {0x3fff0000, 0xb8aa3b29, 0x5c17f0bc}, 1, {0,-1,-1, 0} }, /* log2(e) */
	{ {0x3ffd0000, 0xde5bd8a9, 0x37287195}, 0, {0, 0, 0, 0} }, /* log10(e) */
	{ {0x00000000, 0x00000000, 0x00000000}, 0, {0, 0, 0, 0} }, /* 0.0 */
	{ {0x3ffe0000, 0xb17217f7, 0xd1cf79ac}, 1, {0,-1,-1, 0} }, /* ln(2) */
	{ {0x40000000, 0x935d8ddd, 0xaaa8ac17}, 1, {0,-1,-1, 0} }, /* ln(10) */
	{ {0x3fff0000, 0x80000000, 0x00000000}, 0, {0, 0, 0, 0} }, /* 1e0 */
	{ {0x40020000, 0xa0000000, 0x00000000}, 0, {0, 0, 0, 0} }, /* 1e1 */
	{ {0x40050000, 0xc8000000, 0x00000000}, 0, {0, 0, 0, 0} }, /* 1e2 */
	{ {0x400c0000, 0x9c400000, 0x00000000}, 0, {0, 0, 0, 0} }, /* 1e4 */
	{ {0x40190000, 0xbebc2000, 0x00000000}, 0, {0, 0, 0, 0} }, /* 1e8 */
	{ {0x40340000, 0x8e1bc9bf, 0x04000000}, 0, {0, 0, 0, 0} }, /* 1e16 */
	{ {0x40690000, 0x9dc5ada8, 0x2b70b59e}, 1, {0,-1,-1, 0} }, /* 1e32 */
	{ {0x40d30000, 0xc2781f49, 0xffcfa6d5}, 1, {0, 0, 0, 1} }, /* 1e64 */
	{ {0x41a80000, 0x93ba47c9, 0x80e98ce0}, 1, {0,-1,-1, 0} }, /* 1e128 */
	{ {0x43510000, 0xaa7eebfb, 0x9df9de8e}, 1, {0,-1,-1, 0} }, /* 1e256 */
	{ {0x46a30000, 0xe319a0ae, 0xa60e91c7}, 1, {0,-1,-1, 0} }, /* 1e512 */
	{ {0x4d480000, 0xc9767586, 0x81750c17}, 1, {0, 0, 0, 1} }, /* 1e1024 */
	{ {0x5a920000, 0x9e8b3b5d, 0xc53d5de5}, 1, {0,-1,-1, 0} }, /* 1e2048 */
	{ {0x75250000, 0xc4605202, 0x8a20979b}, 1, {0,-1,-1, 0} }  /* 1e4096 */
    };
    /* 68881 and 68882 undefined offsets (most of them read as entry 0) */
    static const uae_u32 undef[11][3] = {
	{ 0x40000000, 0x00000000, 0x00000000 },
	{ 0x40010000, 0xfe000682, 0x00000000 },
	{ 0x40010000, 0xffc00503, 0x80000000 },
	{ 0x20000000, 0x7fffffff, 0x00000000 },
	{ 0x00000000, 0xffffffff, 0xffffffff },
	{ 0x3c000000, 0xffffffff, 0xfffff800 },
	{ 0x3f800000, 0xffffff00, 0x00000000 },
	{ 0x00010000, 0xf65d8d9c, 0x00000000 },
	{ 0x7fff0000, 0x001e0000, 0x00000000 },
	{ 0x43ff0000, 0x000e0000, 0x00000000 },
	{ 0x407f0000, 0x00060000, 0x00000000 }
    };
    static const uae_s8 rounding[4] = {
	float_round_nearest_even, float_round_to_zero, float_round_down, float_round_up
    };
    int mode = (regs->fpcr >> 4) & 3, prec = (regs->fpcr >> 6) & 3;
    int entry = -1, f1_adjust = 0, check_f1_adjust = 0;
    uae_u32 f[3], sr = 0;
    floatx80 x;

    if (cr == 0x00)
	entry = 0;
    else if (cr >= 0x0b && cr <= 0x0f)
	entry = cr - 0x0b + 1;
    else if (cr >= 0x30 && cr <= 0x3f)
	entry = cr - 0x30 + 6;

    if (entry >= 0) {
	f[0] = crtab[entry].val[0];
	f[1] = crtab[entry].val[1];
	f[2] = crtab[entry].val[2];
	if (crtab[entry].inexact)
	    f[2] += crtab[entry].rndoff[mode];
    } else {
	/* rounding mode and precision work very strangely here (WinUAE) */
	if (cr > 10)
	    cr = 0;
	f[0] = undef[cr][0];
	f[1] = undef[cr][1];
	f[2] = undef[cr][2];
	switch (cr) {
	case 1:
	    check_f1_adjust = 1;
	    break;
	case 2:
	    if (prec == 1 && mode == 3)
		f1_adjust = -1;
	    break;
	case 3:
	    sr = (prec == 1 && (mode == 0 || mode == 3)) ? 0x02000000 : 0x01000000;
	    break;
	case 7:
	    sr = 0x01000000;
	    check_f1_adjust = 1;
	    break;
	}
	if (check_f1_adjust && prec == 1) {
	    if (mode == 0)
		f1_adjust = -1;
	    else if (mode == 1 || mode == 2)
		f1_adjust = 1;
	}
    }

    x.high = (uae_u16)(f[0] >> 16);
    x.low = ((uae_u64)f[1] << 32) | f[2];
    fpp_fs.float_rounding_mode = rounding[mode];
    fpp_fs.floatx80_rounding_precision = 80;
    if (prec == 1)
	x = floatx80_round32 (x, &fpp_fs);
    else if (prec >= 2)
	x = floatx80_round64 (x, &fpp_fs);
    f[0] = (uae_u32)x.high << 16;
    f[1] = (uae_u32)(x.low >> 32);
    f[2] = (uae_u32)x.low;
    if (f1_adjust)
	f[1] += f1_adjust * 0x80;
    fmovem_load_exten (regs, reg, f[0], f[1], f[2]);

    /* condition codes from the 80-bit value */
    x.high = (uae_u16)(f[0] >> 16);
    x.low = ((uae_u64)f[1] << 32) | f[2];
    regs->fpsr &= 0x00ffffff;
    if (x.high & 0x8000)
	regs->fpsr |= 0x08000000;
    if ((x.high & 0x7fff) == 0x7fff && (uae_u64)(x.low << 1) != 0)
	regs->fpsr |= 0x01000000;	/* NaN */
    else if ((x.high & 0x7fff) < 0x7fff && x.low == 0)
	regs->fpsr |= 0x04000000;	/* Z (also unnormal zero) */
    else if ((x.high & 0x7fff) == 0x7fff)
	regs->fpsr |= 0x02000000;	/* I */
    regs->fpsr |= sr;
}

/*
 * FPSR exception status and accrued exception bytes, as WinUAE sets them,
 * except INEX1/INEX2 and accrued INEX (only from OVFL), which would need
 * 80-bit arithmetic for every instruction.
 *
 * The results come from the host doubles. With normal operands and a
 * normal result only INEX is possible, so nothing more is done. Zeros,
 * infinities, NaNs, denormals and out of range values run the operation
 * again in WinUAE's softfloat, only to get its exception flags.
 */
#define FPSR_BSUN	0x8000
#define FPSR_SNAN	0x4000
#define FPSR_OPERR	0x2000
#define FPSR_OVFL	0x1000
#define FPSR_UNFL	0x0800
#define FPSR_DZ		0x0400
#define FPSR_AE_IOP	0x0080
#define FPSR_AE_OVFL	0x0040
#define FPSR_AE_UNFL	0x0020
#define FPSR_AE_DZ	0x0010
#define FPSR_AE_INEX	0x0008

/* clear the exception status byte (WinUAE fpsr_clear_status) */
#define FPSR_CLEAR_STATUS(regs) ((regs)->fpsr &= 0x0fff00f8)

/* the source operand as read by get_fp_value, for the softfloat path */
static int fpp_src_size;	/* -1: FP register fpp_src_w[0], else the size */
static uae_u32 fpp_src_w[3];

static void fpp_set_exceptions (struct regstruct *regs, uae_u32 exc, int inexact)
{
    regs->fpsr |= exc;
    if (exc & FPSR_OVFL)
	regs->fpsr |= FPSR_AE_OVFL | FPSR_AE_INEX;
    if (exc & (FPSR_BSUN | FPSR_SNAN | FPSR_OPERR))
	regs->fpsr |= FPSR_AE_IOP;
    if ((exc & FPSR_UNFL) && inexact)
	regs->fpsr |= FPSR_AE_UNFL;
    if (exc & FPSR_DZ)
	regs->fpsr |= FPSR_AE_DZ;
}

/* the softfloat flags as FPSR exception bits */
static void fpp_set_softfloat_exceptions (struct regstruct *regs)
{
    int f = fpp_fs.float_exception_flags;
    uae_u32 exc = 0;

    if (f & float_flag_signaling)
	exc |= FPSR_SNAN;
    if (f & float_flag_invalid)
	exc |= FPSR_OPERR;
    if (f & float_flag_divbyzero)
	exc |= FPSR_DZ;
    if (f & float_flag_overflow)
	exc |= FPSR_OVFL;
    if (f & float_flag_underflow)
	exc |= FPSR_UNFL;
    if (exc)
	fpp_set_exceptions (regs, exc, (f & float_flag_inexact) != 0);
}

/* softfloat status in the FPCR rounding mode and precision */
static void fpp_softfloat_mode (const struct regstruct *regs)
{
    static const uae_s8 rounding[4] = {
	float_round_nearest_even, float_round_to_zero, float_round_down, float_round_up
    };
    static const uae_u8 precision[4] = { 80, 32, 64, 64 };

    fpp_fs.float_rounding_mode = rounding[(regs->fpcr >> 4) & 3];
    fpp_fs.floatx80_rounding_precision = precision[(regs->fpcr >> 6) & 3];
    fpp_fs.float_detect_tininess = float_tininess_before_rounding;
    fpp_fs.float_exception_flags = 0;
}

static floatx80 fpp_raw_floatx80 (uae_u32 w1, uae_u32 w2, uae_u32 w3)
{
    floatx80 x;
    x.high = (uae_u16)(w1 >> 16);
    x.low = ((uae_u64)w2 << 32) | w3;
    return x;
}

/* the 80 bits of a double (NaN payloads and signaling bits are kept) */
static floatx80 fpp_double_floatx80 (fptype d)
{
    uae_u32 w1, w2, w3;
    from_exten (d, &w1, &w2, &w3);
    return fpp_raw_floatx80 (w1, w2, w3);
}

/* register r holding d, with the original 80 bits if FMOVEM loaded it */
static floatx80 fpp_reg_floatx80 (int r, fptype d)
{
    if ((fp_exten_valid & (1 << r)) && memcmp (&d, &fp_exten_val[r], sizeof (fptype)) == 0)
	return fpp_raw_floatx80 (fp_exten_raw[r][0], fp_exten_raw[r][1], fp_exten_raw[r][2]);
    return fpp_double_floatx80 (d);
}

/* the source operand converted like WinUAE's get_fp_value (with its flags) */
static floatx80 fpp_src_floatx80 (fptype src)
{
    switch (fpp_src_size) {
    case -1:
	return fpp_reg_floatx80 (fpp_src_w[0], src);
    case 0: /* L */
    case 4: /* W */
    case 6: /* B */
	return int32_to_floatx80 ((uae_s32) src);
    case 1: /* S */
	return float32_to_floatx80_allowunnormal (fpp_src_w[0], &fpp_fs);
    case 5: /* D */
	return float64_to_floatx80_allowunnormal (((uae_u64)fpp_src_w[0] << 32) | fpp_src_w[1], &fpp_fs);
    case 2: /* X */
	return fpp_raw_floatx80 (fpp_src_w[0], fpp_src_w[1], fpp_src_w[2]);
    default: /* packed */
	return fpp_double_floatx80 (src);
    }
}

#define FPP_SPECIAL(x) (!isnormal (x))

/* Arithmetic (also FCMP and FTST): the exception flags of WinUAE's
 * fp_arithmetic for this source and destination */
static void fpp_arithmetic_exceptions (struct regstruct *regs, int op, int reg, fptype src, fptype dst)
{
    floatx80 a, b, c;
    uint64_t q = 0;
    flag qs = 0;
    int prec = 0;

    fpp_softfloat_mode (regs);
    /* like WinUAE: an unnormal or denormal source (and destination of a
     * dyadic operation) is normalized first */
    b = floatx80_normalize (fpp_src_floatx80 (src));
    a = fpp_reg_floatx80 (reg, dst);
    if ((op & 0x30) == 0x20 || op == 0x38)
	a = floatx80_normalize (a);
    /* FSxxx and FDxxx (68040/68060) round to single or double */
    if ((op & 0x40) && op != 0x40 + 0x38)
	prec = (op & 0x04) ? 64 : 32;
    if (prec)
	fpp_fs.floatx80_rounding_precision = prec;

    switch (op) {
    case 0x00: case 0x40: case 0x44: floatx80_move (b, &fpp_fs); break;
    case 0x01: floatx80_round_to_int (b, &fpp_fs); break;
    case 0x02: floatx80_sinh (b, &fpp_fs); break;
    case 0x03: floatx80_round_to_int_toward_zero (b, &fpp_fs); break;
    case 0x04: case 0x05: case 0x41: case 0x45: floatx80_sqrt (b, &fpp_fs); break;
    case 0x06: case 0x07: floatx80_lognp1 (b, &fpp_fs); break;
    case 0x08: floatx80_etoxm1 (b, &fpp_fs); break;
    case 0x09: floatx80_tanh (b, &fpp_fs); break;
    case 0x0a: case 0x0b: floatx80_atan (b, &fpp_fs); break;
    case 0x0c: floatx80_asin (b, &fpp_fs); break;
    case 0x0d: floatx80_atanh (b, &fpp_fs); break;
    case 0x0e: floatx80_sin (b, &fpp_fs); break;
    case 0x0f: floatx80_tan (b, &fpp_fs); break;
    case 0x10: floatx80_etox (b, &fpp_fs); break;
    case 0x11: floatx80_twotox (b, &fpp_fs); break;
    case 0x12: case 0x13: floatx80_tentox (b, &fpp_fs); break;
    case 0x14: floatx80_logn (b, &fpp_fs); break;
    case 0x15: floatx80_log10 (b, &fpp_fs); break;
    case 0x16: case 0x17: floatx80_log2 (b, &fpp_fs); break;
    case 0x18: case 0x58: case 0x5c: floatx80_abs (b, &fpp_fs); break;
    case 0x19: floatx80_cosh (b, &fpp_fs); break;
    case 0x1a: case 0x1b: case 0x5a: case 0x5e: floatx80_neg (b, &fpp_fs); break;
    case 0x1c: floatx80_acos (b, &fpp_fs); break;
    case 0x1d: floatx80_cos (b, &fpp_fs); break;
    case 0x1e: floatx80_getexp (b, &fpp_fs); break;
    case 0x1f: floatx80_getman (b, &fpp_fs); break;
    case 0x20: case 0x60: case 0x64: floatx80_div (a, b, &fpp_fs); break;
    case 0x21: floatx80_mod (a, b, &q, &qs, &fpp_fs); break;
    case 0x22: case 0x62: case 0x66: floatx80_add (a, b, &fpp_fs); break;
    case 0x23: case 0x63: case 0x67: floatx80_mul (a, b, &fpp_fs); break;
    case 0x24: floatx80_sgldiv (a, b, &fpp_fs); break;
    case 0x25: floatx80_rem (a, b, &q, &qs, &fpp_fs); break;
    case 0x26: floatx80_scale (a, b, &fpp_fs); break;
    case 0x27: floatx80_sglmul (a, b, &fpp_fs); break;
    case 0x28: case 0x68: case 0x6c: floatx80_sub (a, b, &fpp_fs); break;
    case 0x30: case 0x31: case 0x32: case 0x33:
    case 0x34: case 0x35: case 0x36: case 0x37:
	floatx80_sincos (b, &c, &fpp_fs);
	break;
    case 0x38: floatx80_cmp (a, b, &fpp_fs); break;
    case 0x3a: floatx80_tst (b, &fpp_fs); break;
    default:
	return;
    }
    fpp_set_softfloat_exceptions (regs);
}

/* FMOVE FPn,<ea>: the exception flags of the conversion */
static void fpp_move_out_exceptions (struct regstruct *regs, int reg, fptype value, int size)
{
    floatx80 a;
    fptype m = fabs (value);

    switch (size) {
    case 0: /* L */
	if (!isnan (value) && m < 2147483647.0)
	    return;
	break;
    case 4: /* W */
	if (!isnan (value) && m < 32767.0)
	    return;
	break;
    case 6: /* B */
	if (!isnan (value) && m < 127.0)
	    return;
	break;
    case 1: /* S */
	if (!FPP_SPECIAL (value) && m < 3.0e38 && m > 2.0 * FLT_MIN)
	    return;
	break;
    case 5: /* D */
	if (!FPP_SPECIAL (value))
	    return;
	break;
    case 2: /* X */
	if (!isnan (value))
	    return;
	break;
    default: /* packed */
	return;
    }
    fpp_softfloat_mode (regs);
    /* like WinUAE: unnormals and denormals are normalized first */
    a = floatx80_normalize (fpp_reg_floatx80 (reg, value));
    switch (size) {
    case 0: floatx80_to_int32 (a, &fpp_fs); break;
    case 4: floatx80_to_int16 (a, &fpp_fs); break;
    case 6: floatx80_to_int8 (a, &fpp_fs); break;
    case 1: floatx80_to_float32 (a, &fpp_fs); break;
    case 5: floatx80_to_float64 (a, &fpp_fs); break;
    case 2: floatx80_to_floatx80 (a, &fpp_fs); break;
    }
    fpp_set_softfloat_exceptions (regs);
}

STATIC_INLINE uae_u32 get_fpsr (const struct regstruct *regs)
{
    return regs->fpsr;
}

uae_u32 fpp_get_fpsr (const struct regstruct *regs)
{
    return get_fpsr (regs);
}

STATIC_INLINE void set_fpsr (struct regstruct *regs, uae_u32 x)
{
    regs->fpsr = x & 0x0ffffff8;	/* bits 31-28 and 2-0 do not exist */
}


/* single   : S  8*E 23*F */
/* double   : S 11*E 52*F */
/* extended : S 15*E 64*F */
/* E = 0 & F = 0 -> 0 */
/* E = MAX & F = 0 -> Infin */
/* E = MAX & F # 0 -> NotANumber */
/* E = biased by 127 (single) ,1023 (double) ,16383 (extended) */

STATIC_INLINE fptype to_pack (uae_u32 wrd1, uae_u32 wrd2, uae_u32 wrd3)
{
    fptype d;
    char *cp;
    char str[100];

    cp = str;
    if (wrd1 & 0x80000000)
	*cp++ = '-';
    *cp++ = (wrd1 & 0xf) + '0';
    *cp++ = '.';
    *cp++ = ((wrd2 >> 28) & 0xf) + '0';
    *cp++ = ((wrd2 >> 24) & 0xf) + '0';
    *cp++ = ((wrd2 >> 20) & 0xf) + '0';
    *cp++ = ((wrd2 >> 16) & 0xf) + '0';
    *cp++ = ((wrd2 >> 12) & 0xf) + '0';
    *cp++ = ((wrd2 >> 8) & 0xf) + '0';
    *cp++ = ((wrd2 >> 4) & 0xf) + '0';
    *cp++ = ((wrd2 >> 0) & 0xf) + '0';
    *cp++ = ((wrd3 >> 28) & 0xf) + '0';
    *cp++ = ((wrd3 >> 24) & 0xf) + '0';
    *cp++ = ((wrd3 >> 20) & 0xf) + '0';
    *cp++ = ((wrd3 >> 16) & 0xf) + '0';
    *cp++ = ((wrd3 >> 12) & 0xf) + '0';
    *cp++ = ((wrd3 >> 8) & 0xf) + '0';
    *cp++ = ((wrd3 >> 4) & 0xf) + '0';
    *cp++ = ((wrd3 >> 0) & 0xf) + '0';
    *cp++ = 'E';
    if (wrd1 & 0x40000000)
	*cp++ = '-';
    *cp++ = ((wrd1 >> 24) & 0xf) + '0';
    *cp++ = ((wrd1 >> 20) & 0xf) + '0';
    *cp++ = ((wrd1 >> 16) & 0xf) + '0';
    *cp = 0;
    sscanf (str, "%le", &d);
    return d;
}

STATIC_INLINE void from_pack (fptype src, uae_u32 * wrd1, uae_u32 * wrd2, uae_u32 * wrd3)
{
    int i;
    int t;
    char *cp;
    char str[100];

    sprintf (str, "%.16e", src);
    cp = str;
    *wrd1 = *wrd2 = *wrd3 = 0;
    if (*cp == '-') {
	cp++;
	*wrd1 = 0x80000000;
    }
    if (*cp == '+')
	cp++;
    *wrd1 |= (*cp++ - '0');
    if (*cp == '.')
	cp++;
    for (i = 0; i < 8; i++) {
	*wrd2 <<= 4;
	if (*cp >= '0' && *cp <= '9')
	    *wrd2 |= *cp++ - '0';
    }
    for (i = 0; i < 8; i++) {
	*wrd3 <<= 4;
	if (*cp >= '0' && *cp <= '9')
	    *wrd3 |= *cp++ - '0';
    }
    if (*cp == 'e' || *cp == 'E') {
	cp++;
	if (*cp == '-') {
	    cp++;
	    *wrd1 |= 0x40000000;
	}
	if (*cp == '+')
	    cp++;
	t = 0;
	for (i = 0; i < 3; i++) {
	    if (*cp >= '0' && *cp <= '9')
		t = (t << 4) | (*cp++ - '0');
	}
	*wrd1 |= t << 16;
    }
}

STATIC_INLINE int get_fp_value (uae_u32 opcode, uae_u16 extra, fptype *src)
{
    uaecptr tmppc;
    uae_u16 tmp;
    int size;
    int mode;
    int reg;
    uae_u32 ad = 0;
    static int sz1[8] = { 4, 4, 12, 12, 2, 8, 1, 0 };
    static int sz2[8] = { 4, 4, 12, 12, 2, 8, 2, 0 };

    if ((extra & 0x4000) == 0) {
	fpp_src_size = -1;
	fpp_src_w[0] = (extra >> 10) & 7;
	*src = regs.fp[(extra >> 10) & 7];
	return 1;
    }
    mode = (opcode >> 3) & 7;
    reg = opcode & 7;
    size = (extra >> 10) & 7;
    fpp_src_size = size;
    switch (mode) {
    case 0:
	fpp_src_w[0] = m68k_dreg (&regs, reg);
	switch (size) {
	case 6:
	    *src = (fptype) (uae_s8) m68k_dreg (&regs, reg);
	    break;
	case 4:
	    *src = (fptype) (uae_s16) m68k_dreg (&regs, reg);
	    break;
	case 0:
	    *src = (fptype) (uae_s32) m68k_dreg (&regs, reg);
	    break;
	case 1:
	    *src = to_single (m68k_dreg (&regs, reg));
	    break;
	default:
	    return 0;
	}
	return 1;
    case 1:
	return 0;
    case 2:
	ad = m68k_areg (&regs, reg);
	break;
    case 3:
	ad = m68k_areg (&regs, reg);
	m68k_areg (&regs, reg) += reg == 7 ? sz2[size] : sz1[size];
	break;
    case 4:
	m68k_areg (&regs, reg) -= reg == 7 ? sz2[size] : sz1[size];
	ad = m68k_areg (&regs, reg);
	break;
    case 5:
	ad = m68k_areg (&regs, reg) + (uae_s32) (uae_s16) next_iword (&regs);
	break;
    case 6:
	ad = get_disp_ea_020 (&regs, m68k_areg (&regs, reg), next_iword (&regs));
	break;
    case 7:
	switch (reg) {
	case 0:
	    ad = (uae_s32) (uae_s16) next_iword (&regs);
	    break;
	case 1:
	    ad = next_ilong (&regs);
	    break;
	case 2:
	    ad = m68k_getpc (&regs);
	    ad += (uae_s32) (uae_s16) next_iword (&regs);
	    break;
	case 3:
	    tmppc = m68k_getpc (&regs);
	    tmp = next_iword (&regs);
	    ad = get_disp_ea_020 (&regs, tmppc, tmp);
	    break;
	case 4:
	    ad = m68k_getpc (&regs);
	    m68k_setpc (&regs, ad + sz2[size]);
	    if (size == 6)
		ad++;
	    break;
	default:
	    return 0;
	}
    }
    switch (size) {
    case 0:
	*src = (fptype) (uae_s32) get_long (ad);
	break;
    case 1:
	fpp_src_w[0] = get_long (ad);
	*src = to_single (fpp_src_w[0]);
	break;
    case 2:{
	    uae_u32 wrd1, wrd2, wrd3;
	    wrd1 = get_long (ad);
	    ad += 4;
	    wrd2 = get_long (ad);
	    ad += 4;
	    wrd3 = get_long (ad);
	    fpp_src_w[0] = wrd1;
	    fpp_src_w[1] = wrd2;
	    fpp_src_w[2] = wrd3;
	    *src = to_exten (wrd1, wrd2, wrd3);
	}
	break;
    case 3:{
	    uae_u32 wrd1, wrd2, wrd3;
	    wrd1 = get_long (ad);
	    ad += 4;
	    wrd2 = get_long (ad);
	    ad += 4;
	    wrd3 = get_long (ad);
	    *src = to_pack (wrd1, wrd2, wrd3);
	}
	break;
    case 4:
	*src = (fptype) (uae_s16) get_word (ad);
	break;
    case 5:{
	    uae_u32 wrd1, wrd2;
	    wrd1 = get_long (ad);
	    ad += 4;
	    wrd2 = get_long (ad);
	    fpp_src_w[0] = wrd1;
	    fpp_src_w[1] = wrd2;
	    *src = to_double (wrd1, wrd2);
	}
	break;
    case 6:
	*src = (fptype) (uae_s8) get_byte (ad);
	break;
    default:
	return 0;
    }
    return 1;
}

STATIC_INLINE int put_fp_value (struct regstruct *regs, fptype value, uae_u32 opcode, uae_u16 extra)
{
    uae_u16 tmp;
    uaecptr tmppc;
    int     size;
    int     mode;
    int     reg;
    uae_u32 ad;

    static const int sz1[8] = { 4, 4, 12, 12, 2, 8, 1, 0 };
    static const int sz2[8] = { 4, 4, 12, 12, 2, 8, 2, 0 };

    if ((extra & 0x4000) == 0) {
	regs->fp[(extra >> 10) & 7] = value;
	return 1;
    }
    mode = (opcode >> 3) & 7;
    reg  = opcode & 7;
    size = (extra >> 10) & 7;
    ad = -1;

    switch (mode) {
    case 0: {
	fpp_rounding_mode rounding_mode = get_rounding_mode (regs);

	switch (size) {
	case 6:
	    m68k_dreg (regs, reg) = (uae_u32)(((toint (rounding_mode, value, 0) & 0xff)
				     | (m68k_dreg (regs, reg) & ~0xff)));
	    break;
	case 4:
	    m68k_dreg (regs, reg) = (uae_u32)(((toint (rounding_mode, value, 1) & 0xffff)
				     | (m68k_dreg (regs, reg) & ~0xffff)));
	    break;
	case 0:
	    m68k_dreg (regs, reg) = (uae_u32) toint (rounding_mode, value, 2);
	    break;
	case 1:
	    m68k_dreg (regs, reg) = from_single_rounded (regs, value);
	    break;
	default:
	    return 0;
	}
	return 1;
    }
    case 1:
	return 0;
    case 2:
	ad = m68k_areg (regs, reg);
	break;
    case 3:
	ad = m68k_areg (regs, reg);
	m68k_areg (regs, reg) += reg == 7 ? sz2[size] : sz1[size];
	break;
    case 4:
	m68k_areg (regs, reg) -= reg == 7 ? sz2[size] : sz1[size];
	ad = m68k_areg (regs, reg);
	break;
    case 5:
	ad = m68k_areg (regs, reg) + (uae_s32) (uae_s16) next_iword (regs);
	break;
    case 6:
	ad = get_disp_ea_020 (regs, m68k_areg (regs, reg), next_iword (regs));
	break;
    case 7:
	switch (reg) {
	case 0:
	    ad = (uae_s32) (uae_s16) next_iword (regs);
	    break;
	case 1:
	    ad = next_ilong (regs);
	    break;
	case 2:
	    ad = m68k_getpc (regs);
	    ad += (uae_s32) (uae_s16) next_iword (regs);
	    break;
	case 3:
	    tmppc = m68k_getpc (regs);
	    tmp = next_iword (regs);
	    ad = get_disp_ea_020 (regs, tmppc, tmp);
	    break;
	case 4:
	    ad = m68k_getpc (regs);
	    m68k_setpc (regs, ad + sz2[size]);
	    break;
	default:
	    return 0;
	}
    }
    switch (size) {
    case 0:
	put_long (ad, (uae_u32) toint (get_rounding_mode (regs), value, 2));
	break;
    case 1:
	put_long (ad, from_single_rounded (regs, value));
	break;
    case 2:
	{
	    uae_u32 wrd1, wrd2, wrd3;
	    from_exten (value, &wrd1, &wrd2, &wrd3);
	    put_long (ad, wrd1);
	    ad += 4;
	    put_long (ad, wrd2);
	    ad += 4;
	    put_long (ad, wrd3);
	}
	break;
    case 3:
	{
	    uae_u32 wrd1, wrd2, wrd3;
	    from_pack (value, &wrd1, &wrd2, &wrd3);
	    put_long (ad, wrd1);
	    ad += 4;
	    put_long (ad, wrd2);
	    ad += 4;
	    put_long (ad, wrd3);
	}
	break;
    case 4:
	put_word (ad, (uae_s16) toint (get_rounding_mode (regs), value, 1));
	break;
    case 5:{
	    uae_u32 wrd1, wrd2;
	    from_double (value, &wrd1, &wrd2);
	    put_long (ad, wrd1);
	    ad += 4;
	    put_long (ad, wrd2);
	}
	break;
    case 6:
	put_byte (ad, (uae_s8) toint (get_rounding_mode (regs), value, 0));
	break;
    default:
	return 0;
    }
    return 1;
}

STATIC_INLINE int get_fp_ad (uae_u32 opcode, uae_u32 * ad)
{
    uae_u16 tmp;
    uaecptr tmppc;
    int mode;
    int reg;

    mode = (opcode >> 3) & 7;
    reg = opcode & 7;
    switch (mode) {
    case 0:
    case 1:
	return 0;
    case 2:
	*ad = m68k_areg (&regs, reg);
	break;
    case 3:
	*ad = m68k_areg (&regs, reg);
	break;
    case 4:
	*ad = m68k_areg (&regs, reg);
	break;
    case 5:
	*ad = m68k_areg (&regs, reg) + (uae_s32) (uae_s16) next_iword (&regs);
	break;
    case 6:
	*ad = get_disp_ea_020 (&regs, m68k_areg (&regs, reg), next_iword (&regs));
	break;
    case 7:
	switch (reg) {
	case 0:
	    *ad = (uae_s32) (uae_s16) next_iword (&regs);
	    break;
	case 1:
	    *ad = next_ilong (&regs);
	    break;
	case 2:
	    *ad = m68k_getpc (&regs);
	    *ad += (uae_s32) (uae_s16) next_iword (&regs);
	    break;
	case 3:
	    tmppc = m68k_getpc (&regs);
	    tmp = next_iword (&regs);
	    *ad = get_disp_ea_020 (&regs, tmppc, tmp);
	    break;
	default:
	    return 0;
	}
    }
    return 1;
}

/* Condition results for every combination of the FPSR condition codes
 * (N, Z, I, NaN), measured on real hardware (from WinUAE). Index:
 * ((fpsr >> 24) & 15) * 32 + condition. Only the combinations that FPU
 * operations produce follow the documented predicates; the others are
 * what the chips really do. */
// 68040/68060
static const uae_u8 condition_table_040_060[] =
{
	0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1,
	0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1
};
// 68881/68882
static const uae_u8 condition_table_6888x[] =
{
	0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1,
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
	0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1
};

STATIC_INLINE int fpp_cond (uae_u32 opcode, int contition)
{
    const uae_u8 *table = currprefs.cpu_level >= 4 ? condition_table_040_060 : condition_table_6888x;

    /* IEEE nonaware conditions with NaN: branch/set on unordered (BSUN) */
    if ((contition & 0x10) && (regs.fpsr & 0x01000000))
	regs.fpsr |= FPSR_BSUN | FPSR_AE_IOP;
    /* bit 5 of the condition is ignored, 0x20-0x3f act like 0x00-0x1f */
    return table[((regs.fpsr >> 24) & 15) * 32 + (contition & 0x1f)];
}

/* For the JIT: FSQRT (op 0x04), FSSQRT (0x41), FDSQRT (0x45) of a positive
 * number or a zero, exactly like fpp_opp(): sqrt() in the FPCR rounding mode,
 * then rounded to single for FSSQRT or with FPCR single precision */
double fpp_jit_sqrt (int op, double src)
{
    fpp_rounding_mode rounding = get_rounding_mode (&regs);
    fptype r;

    if (rounding != FPP_ROUND_TO_NEAREST)
	fesetround (rounding == FPP_ROUND_TO_ZERO ? FE_TOWARDZERO :
		    rounding == FPP_ROUND_DOWN ? FE_DOWNWARD : FE_UPWARD);
    r = sqrt (src);
    if ((op & 0x40) ? !(op & 0x04) : get_rounding_precision (&regs) == FPP_SINGLE_PRECISION)
	r = (float)r;
    if (rounding != FPP_ROUND_TO_NEAREST)
	fesetround (FE_TONEAREST);
    return r;
}

/* For the JIT (FBcc): bit k is the condition result for the FPSR condition
 * codes k ((fpsr >> 24) & 15), from the same hardware tables as fpp_cond() */
uae_u32 fpp_cond_mask (int condition)
{
    const uae_u8 *table = currprefs.cpu_level >= 4 ? condition_table_040_060 : condition_table_6888x;
    uae_u32 mask = 0;
    int k;

    for (k = 0; k < 16; k++)
	if (table[k * 32 + (condition & 0x1f)])
	    mask |= 1 << k;
    return mask;
}

/* 68060 with the FPU disabled in PCR: F-line exception, PC = instruction */
#define FPU_DISABLED_TRAP(start) \
    if (m68k_fpu_disabled ()) { \
	m68k_setpc (regs, (start)); \
	op_illg (opcode, regs); \
	return; \
    }

void fdbcc_opp (uae_u32 opcode, struct regstruct *regs, uae_u16 extra)
{
    uaecptr pc = (uae_u32) m68k_getpc (regs);
    uae_s32 disp = (uae_s32) (uae_s16) next_iword (regs);
    int cc;

    FPU_DISABLED_TRAP (pc - 4)

#if DEBUG_FPP
    write_log ("FPU: fdbcc_opp at %08lx\n", m68k_getpc (regs));
    flush_log ();
#endif
    cc = fpp_cond (opcode, extra & 0x3f);
    if (cc == -1) {
	m68k_setpc (regs, pc - 4);
	op_illg (opcode, regs);
    } else if (!cc) {
	int reg = opcode & 0x7;

	m68k_dreg (regs, reg) = ((m68k_dreg (regs, reg) & ~0xffff)
				 | ((m68k_dreg (regs, reg) - 1) & 0xffff));
	/* branch unless the counter has reached -1 */
	if ((m68k_dreg (regs, reg) & 0xffff) != 0xffff) {
	    m68k_setpc (regs, pc + disp);
	    branch_trace (regs);
	}
    }
    /* 68040: T0 traces every FDBcc */
    if (cc != -1 && currprefs.cpu_level == 4)
	branch_trace (regs);
}

void fscc_opp (uae_u32 opcode, struct regstruct *regs, uae_u16 extra)
{
    FPU_DISABLED_TRAP (m68k_getpc (regs) - 4)
    uae_u32 ad;
    int cc;

#if DEBUG_FPP
    write_log ("FPU: fscc_opp at %08lx\n", m68k_getpc (regs));
    flush_log ();
#endif
    cc = fpp_cond (opcode, extra & 0x3f);
    if (cc == -1) {
	m68k_setpc (regs, m68k_getpc (regs) - 4);
	op_illg (opcode, regs);
    } else if ((opcode & 0x38) == 0) {
	m68k_dreg (regs, opcode & 7) = (m68k_dreg (regs, opcode & 7) & ~0xff) | (cc ? 0xff : 0x00);
    } else {
	if (get_fp_ad (opcode, &ad) == 0) {
	    m68k_setpc (regs, m68k_getpc (regs) - 4);
	    op_illg (opcode, regs);
	} else {
	    /* get_fp_ad does not update An for (An)+ and -(An); a byte
	     * access moves A7 by 2 */
	    int an = opcode & 7, inc = an == 7 ? 2 : 1;
	    if ((opcode & 0x38) == 0x20) {
		ad -= inc;
		m68k_areg (regs, an) = ad;
	    }
	    put_byte (ad, cc ? 0xff : 0x00);
	    if ((opcode & 0x38) == 0x18)
		m68k_areg (regs, an) += inc;
	}
    }
}

void ftrapcc_opp (uae_u32 opcode, struct regstruct *regs, uaecptr oldpc)
{
    int cc;

    FPU_DISABLED_TRAP (oldpc - 2)

#if DEBUG_FPP
    write_log ("FPU: ftrapcc_opp at %08lx\n", m68k_getpc (regs));
    flush_log ();
#endif
    /* 68060: FTRAPcc sets FPIAR */
    if (currprefs.cpu_level >= 6)
	regs->fpiar = oldpc - 2;
    /* the condition is in the extension word, oldpc points to it */
    cc = fpp_cond (opcode, get_word (oldpc) & 0x3f);
    if (cc == -1) {
	m68k_setpc (regs, oldpc);
	op_illg (opcode, regs);
    } else if (cc)
	Exception (7, regs, oldpc - 2);
}

void fbcc_opp (uae_u32 opcode, struct regstruct *regs, uaecptr pc, uae_u32 extra)
{
    int cc;

    FPU_DISABLED_TRAP (pc - 2)

#if DEBUG_FPP
    write_log ("FPU: fbcc_opp at %08lx\n", m68k_getpc (regs));
    flush_log ();
#endif
    /* 68060: FBcc (also FNOP) sets FPIAR; pc points after the opcode */
    if (currprefs.cpu_level >= 6)
	regs->fpiar = pc - 2;
    cc = fpp_cond (opcode, opcode & 0x3f);
    if (cc == -1) {
	m68k_setpc (regs, pc);
	op_illg (opcode, regs);
    } else if (cc) {
	if ((opcode & 0x40) == 0)
	    extra = (uae_s32) (uae_s16) extra;
	m68k_setpc (regs, pc + extra);
	branch_trace (regs);
    }
}

void fsave_opp (uae_u32 opcode, struct regstruct *regs)
{
    FPU_DISABLED_TRAP (m68k_getpc (regs) - 2)
    uae_u32 ad;
    int incr = (opcode & 0x38) == 0x20 ? -1 : 1;
    int fpu_version = 0x18; /* 68881 */
//    int fpu_version = 0x38; /* 68882 */
    int i;


#if DEBUG_FPP
    write_log ("FPU: fsave_opp at %08lx\n", m68k_getpc (regs));
    flush_log ();
#endif
    if (get_fp_ad (opcode, &ad) == 0) {
	m68k_setpc (regs, m68k_getpc (regs) - 2);
	op_illg (opcode, regs);
	return;
    }

    if (currprefs.cpu_level >= 6) {
	/* 12 byte 68060 IDLE frame: the frame format $60 is in bits 15-8
	 * of the first long, the other two longs are not used */
	if (incr < 0)
	    ad -= 12;
	put_long (ad, 0x00006000);
	put_long (ad + 4, 0);
	put_long (ad + 8, 0);
	if (incr > 0)
	    ad += 12;
    } else if (currprefs.cpu_level >= 4) {
	/* 4 byte 68040 IDLE frame.  */
	if (incr < 0) {
	    ad -= 4;
	    put_long (ad, 0x41000000);
	} else {
	    put_long (ad, 0x41000000);
	    ad += 4;
	}
    } else {
	if (incr < 0) {
	    ad -= 4;
	    put_long (ad, 0x70000000);
	    for (i = 0; i < 5; i++) {
		ad -= 4;
		put_long (ad, 0x00000000);
	    }
	    ad -= 4;
	    put_long (ad, 0x1f000000 | (fpu_version << 16));
	} else {
	    put_long (ad, 0x1f000000 | (fpu_version << 16));
	    ad += 4;
	    for (i = 0; i < 5; i++) {
		put_long (ad, 0x00000000);
		ad += 4;
	    }
	    put_long (ad, 0x70000000);
	    ad += 4;
	}
    }
    if ((opcode & 0x38) == 0x18)
	m68k_areg (regs, opcode & 7) = ad;
    if ((opcode & 0x38) == 0x20)
	m68k_areg (regs, opcode & 7) = ad;
    /* 68040: T0 traces FSAVE */
    if (currprefs.cpu_level == 4)
	branch_trace (regs);
}

void frestore_opp (uae_u32 opcode, struct regstruct *regs)
{
    FPU_DISABLED_TRAP (m68k_getpc (regs) - 2)
    uae_u32 ad;
    uae_u32 d;
    int incr = (opcode & 0x38) == 0x20 ? -1 : 1;

#if DEBUG_FPP
    write_log ("FPU: frestore_opp at %08lx\n", m68k_getpc (regs));
    flush_log ();
#endif
    if (get_fp_ad (opcode, &ad) == 0) {
	m68k_setpc (regs, m68k_getpc (regs) - 2);
	op_illg (opcode, regs);
	return;
    }
    if (currprefs.cpu_level >= 6) {
	/* 68060: every frame is 12 bytes. A NULL frame (format $00)
	 * resets the FPU like a hardware reset. */
	if (incr < 0)
	    ad -= 12;
	d = get_long (ad);
	if (((d >> 8) & 0xff) == 0x00) {
	    int i;
	    regs->fpcr = 0;
	    regs->fpsr = 0;
	    regs->fpiar = 0;
	    native_set_fpucw (regs->fpcr);
	    for (i = 0; i < 8; i++)
		regs->fp[i] = NAN;
	}
	if (incr > 0)
	    ad += 12;
    } else if (currprefs.cpu_level >= 4) {
	/* 68040 */
	if (incr < 0) {
	    /* @@@ This may be wrong.  */
	    ad -= 4;
	    d = get_long (ad);
	    if ((d & 0xff000000) != 0) { /* Not a NULL frame? */
		if ((d & 0x00ff0000) == 0) { /* IDLE */
		} else if ((d & 0x00ff0000) == 0x00300000) { /* UNIMP */
		    ad -= 44;
		} else if ((d & 0x00ff0000) == 0x00600000) { /* BUSY */
		    ad -= 92;
		}
	    }
	} else {
	    d = get_long (ad);
	    ad += 4;
	    if ((d & 0xff000000) != 0) { /* Not a NULL frame? */
		if ((d & 0x00ff0000) == 0) { /* IDLE */
		} else if ((d & 0x00ff0000) == 0x00300000) { /* UNIMP */
		    ad += 44;
		} else if ((d & 0x00ff0000) == 0x00600000) { /* BUSY */
		    ad += 92;
		}
	    }
	}
    } else {
	if (incr < 0) {
	    ad -= 4;
	    d = get_long (ad);
	    if ((d & 0xff000000) != 0) {
		if ((d & 0x00ff0000) == 0x00180000)
		    ad -= 6 * 4;
		else if ((d & 0x00ff0000) == 0x00380000)
		    ad -= 14 * 4;
		else if ((d & 0x00ff0000) == 0x00b40000)
		    ad -= 45 * 4;
	    }
	} else {
	    d = get_long (ad);
	    ad += 4;
	    if ((d & 0xff000000) != 0) {
		if ((d & 0x00ff0000) == 0x00180000)
		    ad += 6 * 4;
		else if ((d & 0x00ff0000) == 0x00380000)
		    ad += 14 * 4;
		else if ((d & 0x00ff0000) == 0x00b40000)
		    ad += 45 * 4;
	    }
	}
    }
    if ((opcode & 0x38) == 0x18)
	m68k_areg (regs, opcode & 7) = ad;
    if ((opcode & 0x38) == 0x20)
	m68k_areg (regs, opcode & 7) = ad;
}

static void fround (int reg)
{
    regs.fp[reg] = (float)regs.fp[reg];
}

/* FPIAR gets the address of a data instruction (arithmetic, FMOVE,
 * FMOVECR): always on the 68040/68060, on the 68881/68882 only while an
 * exception other than BSUN is enabled in FPCR */
STATIC_INLINE void maybe_set_fpiar (struct regstruct *regs, uaecptr pc)
{
    if ((regs->fpcr & 0x7f00) || currprefs.cpu_level >= 4)
	regs->fpiar = pc;
}

void fpp_opp (uae_u32 opcode, struct regstruct *regs, uae_u16 extra)
{
    int reg;
    fptype src;
    uae_u32 fpsr_old;
    uaecptr pc = m68k_getpc (regs) - 4;

    FPU_DISABLED_TRAP (pc)

#if DEBUG_FPP
    write_log ("FPU: %04lx %04x at %08lx\n", opcode & 0xffff, extra & 0xffff, m68k_getpc (regs) - 4);
    flush_log ();
#endif
    switch ((extra >> 13) & 0x7) {
    case 3:
	FPSR_CLEAR_STATUS (regs);
	if (put_fp_value (regs, regs->fp[(extra >> 7) & 7], opcode, extra) == 0) {
	    m68k_setpc (regs, pc);
	    op_illg (opcode, regs);
	    return;
	}
	if (extra & 0x4000)
	    fpp_move_out_exceptions (regs, (extra >> 7) & 7, regs->fp[(extra >> 7) & 7], (extra >> 10) & 7);
	/* 68040: an operand error when moving to an integer format is a
	 * (non-maskable) exception, FPIAR is not updated */
	if (currprefs.cpu_level == 4 && (extra & 0x4000)) {
	    int size = (extra >> 10) & 7;
	    if ((size == 0 || size == 4 || size == 6)
		&& toint_operr (get_rounding_mode (regs), regs->fp[(extra >> 7) & 7],
				size == 6 ? 0 : size == 4 ? 1 : 2))
		return;
	}
	maybe_set_fpiar (regs, pc);
	return;
    case 4:
    case 5:
	/* A data register can hold only one control register, an address
	 * register only FPIAR: anything else is a line F exception */
	if (((opcode & 0x38) == 0 && (extra & 0x1c00) && (extra & 0x1c00) != 0x1000
	     && (extra & 0x1c00) != 0x0800 && (extra & 0x1c00) != 0x0400)
	    || ((opcode & 0x38) == 0x08 && (extra & 0x1c00) && (extra & 0x1c00) != 0x0400)
	    /* 68060: An with no control register selected */
	    || ((opcode & 0x38) == 0x08 && !(extra & 0x1c00) && currprefs.cpu_level >= 6)) {
	    m68k_setpc (regs, m68k_getpc (regs) - 4);
	    op_illg (opcode, regs);
	    return;
	}
	/* no control register selected: the 68881/68882 uses FPIAR */
	if (!(extra & 0x1c00))
	    extra |= 0x0400;
	if ((opcode & 0x38) == 0) {
	    if (extra & 0x2000) {
		if (extra & 0x1000)
		    m68k_dreg (regs, opcode & 7) = regs->fpcr;
		if (extra & 0x0800)
		    m68k_dreg (regs, opcode & 7) = get_fpsr (regs);
		if (extra & 0x0400)
		    m68k_dreg (regs, opcode & 7) = regs->fpiar;
	    } else {
		if (extra & 0x1000) {
		    regs->fpcr = m68k_dreg (regs, opcode & 7) & FPCR_MASK;
		    native_set_fpucw (regs->fpcr);
		}
		if (extra & 0x0800)
		    set_fpsr (regs, m68k_dreg (regs, opcode & 7));
		if (extra & 0x0400)
		    regs->fpiar = m68k_dreg (regs, opcode & 7);
	    }
	} else if ((opcode & 0x38) == 0x08) {
	    if (extra & 0x2000) {
		if (extra & 0x1000)
		    m68k_areg (regs, opcode & 7) = regs->fpcr;
		if (extra & 0x0800)
		    m68k_areg (regs, opcode & 7) = get_fpsr (regs);
		if (extra & 0x0400)
		    m68k_areg (regs, opcode & 7) = regs->fpiar;
	    } else {
		if (extra & 0x1000) {
		    regs->fpcr = m68k_areg (regs, opcode & 7) & FPCR_MASK;
		    native_set_fpucw (regs->fpcr);
		}
		if (extra & 0x0800)
		    set_fpsr (regs, m68k_areg (regs, opcode & 7));
		if (extra & 0x0400)
		    regs->fpiar = m68k_areg (regs, opcode & 7);
	    }
	} else if ((opcode & 0x3f) == 0x3c) {
	    if (extra & 0x2000) {
		/* FMOVE(M) control register(s),#imm: line F */
		m68k_setpc (regs, m68k_getpc (regs) - 4);
		op_illg (opcode, regs);
		return;
	    } else {
		if (extra & 0x1000) {
		    regs->fpcr = next_ilong (regs) & FPCR_MASK;
		    native_set_fpucw (regs->fpcr);
		}
		if (extra & 0x0800)
		    set_fpsr (regs, next_ilong (regs));
		if (extra & 0x0400)
		    regs->fpiar = next_ilong (regs);
	    }
	} else if (extra & 0x2000) {
	    /* FMOVEM FPP->memory: PC relative modes not allowed */
	    uae_u32 ad;
	    int incr = 0;

	    if ((opcode & 0x3f) >= 0x3a || get_fp_ad (opcode, &ad) == 0) {
		m68k_setpc (regs, m68k_getpc (regs) - 4);
		op_illg (opcode, regs);
		return;
	    }
	    if ((opcode & 0x38) == 0x20) {
		if (extra & 0x1000)
		    incr += 4;
		if (extra & 0x0800)
		    incr += 4;
		if (extra & 0x0400)
		    incr += 4;
	    }
	    ad -= incr;
	    if (extra & 0x1000) {
		put_long (ad, regs->fpcr);
		ad += 4;
	    }
	    if (extra & 0x0800) {
		put_long (ad, get_fpsr (regs));
		ad += 4;
	    }
	    if (extra & 0x0400) {
		put_long (ad, regs->fpiar);
		ad += 4;
	    }
	    ad -= incr;
	    if ((opcode & 0x38) == 0x18)
		m68k_areg (regs, opcode & 7) = ad;
	    if ((opcode & 0x38) == 0x20)
		m68k_areg (regs, opcode & 7) = ad;
	    /* 68040: T0 traces FMOVEM control registers to memory */
	    if (currprefs.cpu_level == 4)
		branch_trace (regs);
	} else {
	    /* FMOVEM memory->FPP */
	    uae_u32 ad;
	    int incr = 0;

	    if (get_fp_ad (opcode, &ad) == 0) {
		m68k_setpc (regs, m68k_getpc (regs) - 4);
		op_illg (opcode, regs);
		return;
	    }
	    /* -(An): step down by 4 bytes per register in the list */
	    if ((opcode & 0x38) == 0x20) {
		if (extra & 0x1000)
		    incr += 4;
		if (extra & 0x0800)
		    incr += 4;
		if (extra & 0x0400)
		    incr += 4;
	    }
	    ad -= incr;
	    if (extra & 0x1000) {
		regs->fpcr = get_long (ad) & FPCR_MASK;
		native_set_fpucw (regs->fpcr);
		ad += 4;
	    }
	    if (extra & 0x0800) {
		set_fpsr (regs, get_long (ad));
		ad += 4;
	    }
	    if (extra & 0x0400) {
		regs->fpiar = get_long (ad);
		ad += 4;
	    }
	    if ((opcode & 0x38) == 0x18)
		m68k_areg (regs, opcode & 7) = ad;
	    if ((opcode & 0x38) == 0x20)
		m68k_areg (regs, opcode & 7) = ad - incr;
	}
	return;
    case 6:
    case 7:
    {
	uae_u32 ad, list = 0;
	int incr = 0;
	if (extra & 0x2000) {
	    /* FMOVEM FPP->memory: (An)+ and PC relative modes not allowed */
	    if ((opcode & 0x38) == 0x18 || (opcode & 0x3f) >= 0x3a
		|| get_fp_ad (opcode, &ad) == 0) {
		m68k_setpc (regs, m68k_getpc (regs) - 4);
		op_illg (opcode, regs);
		return;
	    }
	    switch ((extra >> 11) & 3) {
	    case 0:	/* static pred */
		list = extra & 0xff;
		incr = -1;
		break;
	    case 1:	/* dynamic pred */
		list = m68k_dreg (regs, (extra >> 4) & 7) & 0xff;
		incr = -1;
		break;
	    case 2:	/* static postinc */
		list = extra & 0xff;
		incr = 1;
		break;
	    case 3:	/* dynamic postinc */
		list = m68k_dreg (regs, (extra >> 4) & 7) & 0xff;
		incr = 1;
		break;
	    }
	    /* The list mode only sets the register order; the addresses go
	     * down for -(An) and up for every other mode, so a predecrement
	     * list with (An) stores FP7..FP0 upwards like the 68881/68882.
	     * The 68040 writes each register's words in reverse order
	     * (mantissa low, mantissa high, exponent) if the list mode does
	     * not match the EA: a predecrement list with an EA that is not
	     * -(An), or a postincrement list with -(An). The 68060 ignores
	     * the list mode: predecrement order only with -(An). (WinUAE) */
	    {
	    int swap = 0;
	    if (currprefs.cpu_level == 4)
		swap = (incr < 0) != ((opcode & 0x38) == 0x20);
	    else if (currprefs.cpu_level >= 6)
		incr = (opcode & 0x38) == 0x20 ? -1 : 1;
	    while (list) {
		uae_u32 wrd1, wrd2, wrd3;
		int r = incr < 0 ? fpp_movem_index2[list] : fpp_movem_index1[list];
		fmovem_store_exten (regs, r, &wrd1, &wrd2, &wrd3);
		if (swap) {
		    uae_u32 t = wrd1;
		    wrd1 = wrd3;
		    wrd3 = t;
		}
		if ((opcode & 0x38) == 0x20) {
		    ad -= 4;
		    put_long (ad, wrd3);
		    ad -= 4;
		    put_long (ad, wrd2);
		    ad -= 4;
		    put_long (ad, wrd1);
		} else {
		    put_long (ad, wrd1);
		    ad += 4;
		    put_long (ad, wrd2);
		    ad += 4;
		    put_long (ad, wrd3);
		    ad += 4;
		}
		list = fpp_movem_next[list];
	    }
	    }
	    if ((opcode & 0x38) == 0x18)
		m68k_areg (regs, opcode & 7) = ad;
	    if ((opcode & 0x38) == 0x20)
		m68k_areg (regs, opcode & 7) = ad;
	    /* 68040: T0 traces FMOVEM.X to memory */
	    if (currprefs.cpu_level == 4)
		branch_trace (regs);
	} else {
	    /* FMOVEM memory->FPP: -(An) not allowed */
	    if ((opcode & 0x38) == 0x20 || get_fp_ad (opcode, &ad) == 0) {
		m68k_setpc (regs, m68k_getpc (regs) - 4);
		op_illg (opcode, regs);
		return;
	    }
	    switch ((extra >> 11) & 3) {
	    case 0:	/* static pred */
		list = extra & 0xff;
		incr = -1;
		break;
	    case 1:	/* dynamic pred */
		list = m68k_dreg (regs, (extra >> 4) & 7) & 0xff;
		incr = -1;
		break;
	    case 2:	/* static postinc */
		list = extra & 0xff;
		incr = 1;
		break;
	    case 3:	/* dynamic postinc */
		list = m68k_dreg (regs, (extra >> 4) & 7) & 0xff;
		incr = 1;
		break;
	    }
	    /* register order from the list mode, direction from the EA.
	     * The 68040 uses the predecrement order only with -(An), which
	     * loads cannot use, and the 68060 ignores the list mode */
	    if (currprefs.cpu_level >= 4)
		incr = 1;
	    while (list) {
		uae_u32 wrd1, wrd2, wrd3;
		int r = incr < 0 ? fpp_movem_index2[list] : fpp_movem_index1[list];
		if ((opcode & 0x38) == 0x20) {
		    ad -= 4;
		    wrd3 = get_long (ad);
		    ad -= 4;
		    wrd2 = get_long (ad);
		    ad -= 4;
		    wrd1 = get_long (ad);
		} else {
		    wrd1 = get_long (ad);
		    ad += 4;
		    wrd2 = get_long (ad);
		    ad += 4;
		    wrd3 = get_long (ad);
		    ad += 4;
		}
		fmovem_load_exten (regs, r, wrd1, wrd2, wrd3);
		list = fpp_movem_next[list];
	    }
	    if ((opcode & 0x38) == 0x18)
		m68k_areg (regs, opcode & 7) = ad;
	    if ((opcode & 0x38) == 0x20)
		m68k_areg (regs, opcode & 7) = ad;
	}
    }
    return;
    case 0:
    case 2: /* Extremely common */
	reg = (extra >> 7) & 7;
	if ((extra & 0xfc00) == 0x5c00) {
	    /* ROM offsets $40-$7F don't exist: F-line exception, nothing
	     * changes (WinUAE, 6888x and 68040/68060 emulation) */
	    if (extra & 0x40) {
		m68k_setpc (regs, pc);
		op_illg (opcode, regs);
		return;
	    }
	    FPSR_CLEAR_STATUS (regs);
	    maybe_set_fpiar (regs, pc);
	    fpp_fmovecr (regs, reg, extra & 0x7f);
	    return;
	}
	fpsr_old = regs->fpsr;
	FPSR_CLEAR_STATUS (regs);
	/* the 68040/68060 set FPIAR before reading the operand */
	if (currprefs.cpu_level >= 4)
	    regs->fpiar = pc;
	if (get_fp_value (opcode, extra, &src) == 0) {
	    m68k_setpc (regs, pc);
	    op_illg (opcode, regs);
	    return;
	}
	maybe_set_fpiar (regs, pc);
	{
	/* Do the arithmetic in the FPCR rounding mode. The host FPU is
	 * shared with the rest of the emulator, so it goes back to round
	 * to nearest afterwards. */
	fpp_rounding_mode rounding = get_rounding_mode (regs);
	int result = 1, illegal = 0, noprec = 0, setquot = 0, ovfcheck = 0;
	uae_u32 quot = 0;
	fptype dst = regs->fp[reg];

	if (rounding != FPP_ROUND_TO_NEAREST)
	    fesetround (rounding == FPP_ROUND_TO_ZERO ? FE_TOWARDZERO :
			rounding == FPP_ROUND_DOWN ? FE_DOWNWARD : FE_UPWARD);
	switch (extra & 0x7f) {
	case 0x00: /* FMOVE */
	case 0x40: /* Explicit rounding. This is just a quick fix. */
	case 0x44: /* Same for all other cases that have three choices */
	    regs->fp[reg] = src;        /* Brian King was here. */
	    /*<ea> to register needs FPSR updated. See Motorola 68K Manual. */
	    if ((extra & 0x44) == 0x40)
		fround (reg);
	    break;
	case 0x01: /* FINT */
	    /* need to take the current rounding mode into account */
	    regs->fp[reg] = fp_round_int (get_rounding_mode (regs), src);
	    noprec = 1;		/* FINT ignores the FPCR rounding precision */
	    break;
	case 0x02: /* FSINH */
	    regs->fp[reg] = sinh (src);
	    ovfcheck = 1;
	    break;
	case 0x03: /* FINTRZ */
	    if (src >= 0.0)
		regs->fp[reg] = floor (src);
	    else
		regs->fp[reg] = ceil (src);
	    noprec = 1;
	    break;
	case 0x04: /* FSQRT */
	case 0x41:
	case 0x45:
	    regs->fp[reg] = sqrt (src);
	    if ((extra & 0x44) == 0x40)
		fround (reg);
	    break;
	case 0x06: /* FLOGNP1 */
	    regs->fp[reg] = log1p (src);	/* exact for tiny src, keeps -0 */
	    break;
	case 0x08: /* FETOXM1 */
	    regs->fp[reg] = expm1 (src);	/* exact for tiny src, keeps -0 */
	    ovfcheck = 1;
	    break;
	case 0x09: /* FTANH */
	    regs->fp[reg] = tanh (src);
	    break;
	case 0x0a: /* FATAN */
	    regs->fp[reg] = atan (src);
	    break;
	case 0x0c: /* FASIN */
	    regs->fp[reg] = asin (src);
	    break;
	case 0x0d: /* FATANH */
	    regs->fp[reg] = atanh (src);
	    break;
	case 0x0e: /* FSIN */
	    regs->fp[reg] = fpp_sin (src);
	    break;
	case 0x0f: /* FTAN */
	    regs->fp[reg] = fpp_tan (src);
	    break;
	case 0x10: /* FETOX */
	    regs->fp[reg] = exp (src);
	    ovfcheck = 1;
	    break;
	case 0x11: /* FTWOTOX */
	    regs->fp[reg] = exp2 (src);
	    ovfcheck = 1;
	    break;
	case 0x12: /* FTENTOX */
	    regs->fp[reg] = pow (10.0, src);
	    ovfcheck = 1;
	    break;
	case 0x14: /* FLOGN */
	    regs->fp[reg] = log (src);
	    break;
	case 0x15: /* FLOG10 */
	    regs->fp[reg] = log10 (src);
	    break;
	case 0x16: /* FLOG2 */
	    regs->fp[reg] = log2 (src);
	    break;
	case 0x18: /* FABS */
	case 0x58:
	case 0x5c:
	    regs->fp[reg] = fabs (src);	/* also makes -0 positive */
	    if ((extra & 0x44) == 0x40)
		fround (reg);
	    break;
	case 0x19: /* FCOSH */
	    regs->fp[reg] = cosh (src);
	    ovfcheck = 1;
	    break;
	case 0x1a: /* FNEG */
	case 0x5a:
	case 0x5e:
	    regs->fp[reg] = -src;
	    if ((extra & 0x44) == 0x40)
		fround (reg);
	    break;
	case 0x1c: /* FACOS */
	    regs->fp[reg] = acos (src);
	    break;
	case 0x1d: /* FCOS */
	    regs->fp[reg] = fpp_cos (src);
	    break;
	case 0x1e: /* FGETEXP */
	    {
	      /* 0 and NaN stay, infinity is an operand error (NaN). The
	       * exponent 0 is set as +0: the int to double conversion on PPC
	       * would give -0 in round to minus infinity mode. */
	      int expon;
	      if (src == 0 || isnan (src))
		regs->fp[reg] = src;
	      else if (isinf (src))
		regs->fp[reg] = NAN;
	      else {
		frexp (src, &expon);
		regs->fp[reg] = expon == 1 ? 0.0 : (fptype) (expon - 1);
	      }
	    }
	    break;
	case 0x1f: /* FGETMAN */
	    {
	      int expon;
	      if (isinf (src))
		regs->fp[reg] = NAN;	/* operand error */
	      else
		regs->fp[reg] = frexp (src, &expon) * 2.0;	/* 0 and NaN stay */
	    }
	    break;
	case 0x20: /* FDIV */
	case 0x60:
	case 0x64:
	    regs->fp[reg] /= src;
	    if ((extra & 0x44) == 0x40)
		fround (reg);
	    break;
	case 0x21: /* FMOD */
	    regs->fp[reg] = fp_mod_rem (regs->fp[reg], src, 0, &quot);
	    setquot = 1;
	    break;
	case 0x22: /* FADD */
	case 0x62:
	case 0x66:
	    regs->fp[reg] += src;
	    if ((extra & 0x44) == 0x40)
		fround (reg);
	    break;
	case 0x23: /* FMUL */
	case 0x63:
	case 0x67:
	    regs->fp[reg] *= src;
	    if ((extra & 0x44) == 0x40)
		fround (reg);
	    break;
	case 0x24: /* FSGLDIV */
	    regs->fp[reg] = round_single_mantissa (regs->fp[reg] / src);
	    noprec = 1;
	    break;
	case 0x25: /* FREM */
	    regs->fp[reg] = fp_mod_rem (regs->fp[reg], src, 1, &quot);
	    setquot = 1;
	    break;
	case 0x26: /* FSCALE */
	    /* Scale by 2^int(src), the source is truncated toward zero */
#ifdef HAVE_ISNAN
	    if (isnan (src))
		regs->fp[reg] = src;
	    else
#endif
	    {
		fptype n = src < 0.0 ? ceil (src) : floor (src);
		if (n > 32767.0) n = 32767.0;
		if (n < -32768.0) n = -32768.0;
		regs->fp[reg] = ldexp (regs->fp[reg], (int) n);
	    }
	    break;
	case 0x27: /* FSGLMUL */
	    /* the operands are truncated to 24-bit mantissas first */
	    regs->fp[reg] = round_single_mantissa (trunc_single_mantissa (regs->fp[reg])
						   * trunc_single_mantissa (src));
	    noprec = 1;
	    break;
	case 0x28: /* FSUB */
	case 0x68:
	case 0x6c:
	    regs->fp[reg] -= src;
	    if ((extra & 0x44) == 0x40)
		fround (reg);
	    break;
	case 0x30: /* FSINCOS */
	case 0x31:
	case 0x32:
	case 0x33:
	case 0x34:
	case 0x35:
	case 0x36:
	case 0x37:
	    regs->fp[extra & 7] = fpp_cos (src);
	    regs->fp[reg] = fpp_sin (src);
	    break;
	case 0x38: /* FCMP */
	    {
	      /* The condition codes are those of dst - src, with the signs
	       * of zeros and infinities handled like the 68881 (WinUAE) */
	      fptype tmp;
	      int dneg = signbit (dst) != 0, sneg = signbit (src) != 0;
	      if (isnan (dst) || isnan (src))
		/* the 68040 keeps the sign of the NaN operand (N set for
		 * -NaN), the 68881/68882 and 68060 give a positive NaN */
		tmp = currprefs.cpu_level == 4 ? (isnan (dst) ? dst : src) : NAN;
	      else if (dst == 0 && src == 0)
		tmp = dneg ? -0.0 : 0.0;
	      else if (isinf (dst) && isinf (src))
		tmp = dneg == sneg ? (dneg ? -0.0 : 0.0) : (dneg ? -1.0 : 1.0);
	      else if (isinf (dst))
		tmp = dneg ? -1.0 : 1.0;
	      else if (isinf (src))
		tmp = sneg ? 1.0 : -1.0;
	      else if (dst == src)
		tmp = 0.0;	/* not -0 in round to minus infinity mode */
	      else
		tmp = dst - src;
	      MAKE_FPSR (regs, tmp);
	      if (FPP_SPECIAL (dst) || FPP_SPECIAL (src))
		fpp_arithmetic_exceptions (regs, 0x38, reg, src, dst);
	    }
	    result = 0;
	    break;
	case 0x3a: /* FTST */
	    MAKE_FPSR (regs, src);
	    if (FPP_SPECIAL (src))
		fpp_arithmetic_exceptions (regs, 0x3a, reg, src, dst);
	    result = 0;
	    break;
	default:
	    illegal = 1;
	    break;
	}
	/* The maths library gives infinity on overflow in every rounding
	 * mode. Rounding toward zero, or away from the overflowed side,
	 * gives the largest finite number instead. */
	if (ovfcheck && isinf (regs->fp[reg]) && isfinite (src)
	    && (rounding == FPP_ROUND_TO_ZERO
		|| (rounding == FPP_ROUND_DOWN && regs->fp[reg] > 0)
		|| (rounding == FPP_ROUND_UP && regs->fp[reg] < 0)))
	    regs->fp[reg] = regs->fp[reg] > 0 ? DBL_MAX : -DBL_MAX;
	/* Rounding precision: FSxxx (opmode bit 6 set, bit 2 clear) round to
	 * single and FDxxx (bits 6 and 2 set) to double, whatever FPCR says.
	 * Otherwise FPCR: single is rounded here, double is the host
	 * precision already, extended is not available. */
	if (result && !illegal && !noprec
	    && ((extra & 0x40) ? !(extra & 0x04)
		: get_rounding_precision (regs) == FPP_SINGLE_PRECISION))
	    regs->fp[reg] = (float)regs->fp[reg];
	if (rounding != FPP_ROUND_TO_NEAREST)
	    fesetround (FE_TONEAREST);
	if (illegal) {
	    regs->fpsr = fpsr_old;
	    m68k_setpc (regs, m68k_getpc (regs) - 4);
	    op_illg (opcode, regs);
	    return;
	}
	if (!result)
	    return;
	if (setquot)
	    regs->fpsr = (regs->fpsr & ~0x00ff0000) | (quot << 16);
	MAKE_FPSR (regs, regs->fp[reg]);
	/* exception bits: only zeros, infinities, NaNs, denormals, the
	 * clamped largest number and, when rounding to single (FSxxx or
	 * FPCR), values at the edges of the single range can have any but INEX */
	{
	    int op = extra & 0x7f, dyadic = (op & 0x30) == 0x20;
	    fptype r = regs->fp[reg];
	    if (FPP_SPECIAL (src) || (dyadic && FPP_SPECIAL (dst)) || FPP_SPECIAL (r)
		|| ((op & 0x78) == 0x30 && FPP_SPECIAL (regs->fp[extra & 7]))
		|| ((((op & 0x44) == 0x40) || (!(op & 0x40) && get_rounding_precision (regs) == FPP_SINGLE_PRECISION))
		    && (fabs (r) >= FLT_MAX || fabs (r) <= FLT_MIN))
		|| fabs (r) == DBL_MAX)
		fpp_arithmetic_exceptions (regs, op, reg, src, dst);
	}
	/* the register no longer holds what FMOVEM loaded */
	fp_exten_valid &= ~(1 << reg);
	if ((extra & 0x78) == 0x30)
	    fp_exten_valid &= ~(1 << (extra & 7));
	return;
	}
    }
    m68k_setpc (regs, m68k_getpc (regs) - 4);
    op_illg (opcode, regs);
}

#endif

const uae_u8 *restore_fpu (const uae_u8 *src)
{
    unsigned int model, i;

    model = restore_u32 ();
    restore_u32 ();
    if (currprefs.cpu_level == 2) {
	currprefs.cpu_level++;
	init_m68k ();
    }
    changed_prefs.cpu_level = currprefs.cpu_level;
    for (i = 0; i < 8; i++) {
	uae_u32 w1 = restore_u32 ();
	uae_u32 w2 = restore_u32 ();
	uae_u32 w3 = restore_u16 ();
	regs.fp[i] = to_exten (w1, w2, w3);
    }
    regs.fpcr = restore_u32 ();
    regs.fpsr = restore_u32 ();
    regs.fpiar = restore_u32 ();
    return src;
}

uae_u8 *save_fpu (uae_u32 *len, uae_u8 *dstptr)
{
    uae_u8 *dstbak, *dst;
    unsigned int model, i;

    *len = 0;
    switch (currprefs.cpu_level)
    {
	case 3:
	model = 68881;
	break;
	case 4:
	model = 68040;
	break;
	case 6:
	model = 68060;
	break;
	default:
	return 0;
    }
    if (dstptr)
	dstbak = dst = dstptr;
    else
	dstbak = dst = malloc(4+4+8*10+4+4+4);
    save_u32 (model);
    save_u32 (0);
    for (i = 0; i < 8; i++) {
	uae_u32 w1, w2, w3;
	from_exten (regs.fp[i], &w1, &w2, &w3);
	save_u32 (w1);
	save_u32 (w2);
	save_u16 (w3);
    }
    save_u32 (regs.fpcr);
    save_u32 (regs.fpsr);
    save_u32 (regs.fpiar);
    *len = dst - dstbak;
    return dstbak;
}
