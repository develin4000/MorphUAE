/*
 * Engine B test program (PowerPC, built with the MorphOS cross compiler and
 * linked at a fixed card address). jittest.py runs it once natively, with
 * Amiga memory at its own addresses, and once translated with chip RAM
 * elsewhere on the "host", and compares what it wrote.
 *
 * guest(out, chip, natives, mode): out = results (card memory), chip =
 * Amiga address of a 4 KB block in chip RAM, natives = a WarpOS-like
 * function table (LVO -300 at natives - 300 + 2).
 */
typedef unsigned long ULONG;
typedef unsigned short UWORD;
typedef unsigned char UBYTE;

struct node { struct node *next; ULONG value; };

__asm__(".section .entry,\"ax\"\n\tb guest\n\t.text");

/* stmw/lmw through a chip RAM pointer and through r1 */
static ULONG multiple(volatile ULONG *p0) {
	register volatile ULONG *p __asm__("r9") = p0;	/* not in lmw 24's range */
	ULONG r;
	__asm__ volatile (
		"stwu 1,-96(1)\n\t"
		"stmw 24,16(1)\n\t"		/* save r24-r31 (r1: stays as it is) */
		"li 24,1\n\tli 25,2\n\tli 26,3\n\tli 27,4\n\tli 28,5\n\tli 29,6\n\tli 30,7\n\tli 31,8\n\t"
		"stmw 24,0(%1)\n\t"		/* store 8 words to chip RAM */
		"li 24,0\n\tli 25,0\n\tli 26,0\n\tli 27,0\n\tli 28,0\n\tli 29,0\n\tli 30,0\n\tli 31,0\n\t"
		"lmw 24,0(%1)\n\t"		/* and back */
		"add %0,24,25\n\tadd %0,%0,26\n\tadd %0,%0,27\n\tadd %0,%0,28\n\tadd %0,%0,29\n\tadd %0,%0,30\n\tadd %0,%0,31\n\t"
		"lmw 24,16(1)\n\t"
		"addi 1,1,96"
		: "=&r" (r) : "b" (p) : "memory");
	return r;
}
typedef ULONG (*fn2)(ULONG, ULONG);

static ULONG fib(ULONG n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static ULONG add(ULONG a, ULONG b) { return a + b; }
static ULONG mul(ULONG a, ULONG b) { return a * b; }
static ULONG sub(ULONG a, ULONG b) { return a - b; }

static ULONG choose(ULONG k, ULONG x) {
	switch (k) {	/* a jump table */
	case 0: return x + 1;
	case 1: return x * 3;
	case 2: return x ^ 0x55;
	case 3: return x << 4;
	case 4: return x >> 1;
	case 5: return ~x;
	case 6: return x - 7;
	default: return 0;
	}
}

/* Many live registers: stmw/lmw in the prologue/epilogue (-mmultiple). */
static ULONG heavy(volatile ULONG *p, ULONG n) {
	ULONG a = p[0], b = p[1], c = p[2], d = p[3], e = p[4], f = p[5], g = p[6], h = p[7];
	ULONG i, s = 0;
	for (i = 0; i < n; i++) {
		a += b; b ^= c; c += d * 3; d -= e; e += f; f ^= g; g += h; h += a;
		s += a + b + c + d + e + f + g + h;
	}
	return s;
}

static double fpwork(double x, int n) {
	double s = 0;
	int i;
	for (i = 1; i <= n; i++)
		s += x / i;
	return s;
}

/* A WarpOS-style call: lwz r0,lvo+2(base); mtlr r0; blrl. */
static ULONG wosCall(void *base, ULONG a, ULONG b) {
	register ULONG r3 __asm__("r3") = (ULONG) base;
	register ULONG r4 __asm__("r4") = a;
	register ULONG r5 __asm__("r5") = b;
	__asm__ volatile (
		"lwz 0,-298(3)\n\tmtlr 0\n\tblrl"
		: "+r" (r3), "+r" (r4), "+r" (r5)
		:
		: "r0", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "lr", "ctr", "cr0", "memory");
	return r3;
}

/* r2 used as WarpOS code does: a data base, changed, and read back.
 * data is chip RAM (translated accesses). */
static ULONG r2work(volatile ULONG *data) {
	ULONG res, save, t;
	__asm__ volatile (
		"mr %1,2\n\t"
		"mr 2,%3\n\t"		/* r2 = data */
		"lwz %0,4(2)\n\t"	/* load through r2 */
		"addi %0,%0,1\n\t"
		"stw %0,8(2)\n\t"	/* store through r2 */
		"lwzu %2,12(2)\n\t"	/* update form: r2 = data + 12 */
		"add %0,%0,%2\n\t"
		"addi 2,2,4\n\t"	/* arithmetic on r2: data + 16 */
		"lwzx %2,2,%4\n\t"	/* X form, r2 as base: data[5] */
		"add %0,%0,%2\n\t"
		"or %2,2,2\n\t"	/* mr t,r2 */
		"subf %2,%3,%2\n\t"	/* 16 */
		"add %0,%0,%2\n\t"
		"stwx %0,%4,2\n\t"	/* X store, r2 as index: data[5] */
		"cmpw 2,%3\n\t"	/* compare with r2 */
		"mfcr %2\n\t"
		"rlwinm %2,%2,0,0,3\n\t"
		"add %0,%0,%2\n\t"
		"lwz 2,16(2)\n\t"	/* load into r2 from r2: data[8] */
		"add %0,%0,2\n\t"
		"mr 2,%1"
		: "=&r" (res), "=&r" (save), "=&r" (t)
		: "r" (data), "r" (4)
		: "cr0", "memory");
	return res;
}

/* LR after a WarpOS call returns: the return address (relative here). */
static ULONG lrAfterCall(void *natives) {
	ULONG lr, here;
	__asm__ volatile (
		"mr 3,%2\n\t"
		"lwz 0,-298(3)\n\t"
		"mtlr 0\n\t"
		"blrl\n"
		"1:\tmflr %0\n\t"
		"bl 2f\n"
		"2:\tmflr %1\n\t"
		: "=&r" (lr), "=&r" (here) : "b" (natives)
		: "r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "lr", "ctr", "memory");
	return here - lr;	/* 8 on a real CPU */
}

/* Registers across a WarpOS call: on a real card only r3 changes ("PowerUp"
 * keeps a buffer size in r12 across Run68K). Bits: 1 r12, 2 r6, 4 r0 kept. */
static ULONG keptRegs(void *natives) {
	ULONG v12, v6, v0;
	__asm__ volatile (
		"mr 3,%3\n\t"
		"lis 12,0x1234\n\t"
		"ori 12,12,0x5678\n\t"
		"li 6,66\n\t"
		"lwz 0,-298(3)\n\t"
		"mtlr 0\n\t"
		"li 0,77\n\t"
		"blrl\n\t"
		"mr %0,12\n\t"
		"mr %1,6\n\t"
		"mr %2,0"
		: "=&r" (v12), "=&r" (v6), "=&r" (v0) : "b" (natives)
		: "r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "lr", "ctr", "cr0", "memory");
	return (v12 == 0x12345678) | (v6 == 66) << 1 | (v0 == 77) << 2;
}

/* String loads/stores (SAS/C's memcpy): lswi/stswi 8 at a time, then
 * the rest with mtxer + lswx/stswx. Unaligned, through chip RAM. */
static void strcopy(volatile UBYTE *dst, volatile UBYTE *src, ULONG n) {
	__asm__ volatile (
		"1:\tcmplwi %2,8\n\tblt 2f\n\t"
		"lswi 5,%1,8\n\tstswi 5,%0,8\n\t"
		"addi %1,%1,8\n\taddi %0,%0,8\n\taddi %2,%2,-8\n\tb 1b\n"
		"2:\tmtxer %2\n\tlswx 5,0,%1\n\tstswx 5,0,%0"
		: "+b" (dst), "+b" (src), "+r" (n)
		:
		: "r5", "r6", "xer", "cr0", "memory");
}

/* lswx into r7..: the registers past the count keep their values */
static ULONG strregs(volatile UBYTE *src, ULONG n) {
	ULONG r;
	__asm__ volatile (
		"lis 7,0x7777\n\tlis 8,0x8888\n\tlis 9,0x9999\n\t"
		"lis 10,0xaaaa\n\tlis 11,0xbbbb\n\tlis 12,0xcccc\n\t"
		"mtxer %2\n\tlswx 7,0,%1\n\t"
		"rotlwi %0,7,1\n\txor %0,%0,8\n\trotlwi %0,%0,3\n\txor %0,%0,9\n\t"
		"rotlwi %0,%0,5\n\txor %0,%0,10\n\trotlwi %0,%0,7\n\txor %0,%0,11\n\t"
		"rotlwi %0,%0,9\n\txor %0,%0,12"
		: "=&r" (r)
		: "b" (src), "r" (n)
		: "r7", "r8", "r9", "r10", "r11", "r12", "xer", "memory");
	return r;
}

/* lswi/stswi with byte counts that are not a multiple of 4 */
static ULONG strodd(volatile UBYTE *dst, volatile UBYTE *src) {
	ULONG r;
	__asm__ volatile (
		"lis 8,0x1234\n\t"
		"lswi 7,%2,7\n\t"		/* r7 = 4 bytes, r8 = 3 bytes + 0 */
		"stswi 7,%1,5\n\t"
		"lswi 9,%2,1\n\t"
		"stswi 9,%1,1\n\t"
		"add %0,7,8\n\txor %0,%0,9"
		: "=&r" (r)
		: "b" (dst + 9), "b" (src + 3)
		: "r7", "r8", "r9", "memory");
	return r;
}

/* lswx/stswx of 36 bytes (more than engine B unrolls: the CPU's own),
 * in card memory */
static ULONG strlong(UBYTE *dst, UBYTE *src) {
	ULONG r;
	__asm__ volatile (
		"li %0,36\n\tmtxer %0\n\t"
		"lswx 20,0,%2\n\tstswx 20,0,%1\n\t"
		"add %0,20,28"
		: "=&r" (r)
		: "b" (dst), "b" (src)
		: "r20", "r21", "r22", "r23", "r24", "r25", "r26", "r27", "r28", "xer", "memory");
	return r;
}

static void strings(ULONG *out, ULONG chip) {
	volatile UBYTE *cb = (volatile UBYTE *) chip;
	UBYTE a[48], b[48];
	ULONG i, n, s = 0;
	for (n = 0; n <= 40; n++)
		for (i = 0; i < 4; i++)
			strcopy(cb + 3200 + n * 48 + i * 11, cb + 1 + n + i, n);
	for (i = 0; i < 3200; i++)
		s = s * 31 + cb[3200 + i];
	out[17] = s;
	s = 0;
	for (n = 1; n <= 20; n++)
		s = (s << 3 | s >> 29) ^ strregs(cb + 5 + n, n);
	out[18] = s ^ strodd(cb + 7000, cb + 100);
	for (i = 0; i < 48; i++) {
		a[i] = (UBYTE) (i * 13 + 1);
		b[i] = 0;
	}
	s = strlong(b + 1, a + 2);
	for (i = 0; i < 48; i++)
		s = s * 7 + b[i];
	out[19] = s;
}

/* divw/divwu: ordinary ones (the same natively and translated) and the
 * undefined ones (by zero, 0x80000000 / -1), which engine B gives the
 * 604/750 result. Each through Rc too: cr0 into the result. */
#define DIV(op, a, b) ({ ULONG r_, c_; __asm__ volatile (op " %0,%2,%3\n\tmfcr %1" \
	: "=&r" (r_), "=&r" (c_) : "r" (a), "r" (b) : "cr0"); r_ ^ (c_ & 0xf0000000); })
#define DIVN(op, a, b) ({ ULONG r_; __asm__ volatile (op " %0,%1,%2" : "=r" (r_) : "r" (a), "r" (b)); r_; })
/* Single-precision arithmetic on inputs that are not single values
 * (engine B: double + frsp): the results' single bits. */
static void singles(ULONG *out, volatile double *v) {
	double a = v[0], b = v[1], c = v[2];
	union { float f; ULONG u; } r;
	__asm__ volatile ("fmuls %0,%1,%2" : "=f" (r.f) : "f" (a), "f" (b));
	out[24] = r.u;
	__asm__ volatile ("fmadds %0,%1,%2,%3" : "=f" (r.f) : "f" (a), "f" (b), "f" (c));
	out[25] = r.u;
	__asm__ volatile ("fdivs %0,%1,%2" : "=f" (r.f) : "f" (c), "f" (b));
	out[26] = r.u;
}

static void divides(ULONG *out, volatile ULONG *v) {
	ULONG s = 0;
	int i;
	for (i = 1; i < 40; i++) {
		s = s * 33 + DIV("divw.", v[0] * i, v[1] + i);
		s = s * 33 + DIV("divwu.", v[2] * i, v[1] + i);
		s = s * 33 + DIVN("divw", -(int) (v[0] * i), v[1] + i);
	}
	out[20] = s;
	out[21] = DIV("divw.", v[0], 0) ^ (DIV("divw.", -(int) v[0], 0) << 4) ^ DIV("divwu.", v[2], 0) * 3
		^ DIVN("divw", 0x80000000, -1) * 5 ^ DIVN("divwu", 0x80000000, 0) * 7;
}

/* A loop counted in CTR that calls through blrl and bctrl (CTR must keep
 * its count across blrl; bctrl sets it to the target). */
static __attribute__((noinline)) ULONG ctrCallee(ULONG x) { return x * 3 + 1; }
static ULONG ctrLoop(void) {
	ULONG s = 0, f = (ULONG) ctrCallee, ctr;
	__asm__ volatile (
		"	li	%0,0\n"
		"	li	3,25\n"
		"	mtctr	3\n"
		"1:	mr	3,%0\n"
		"	mtlr	%2\n"
		"	blrl\n"
		"	mr	%0,3\n"
		"	bdnz	1b\n"
		"	mfctr	%1\n"
		: "=&r" (s), "=&r" (ctr) : "r" (f)
		: "r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "lr", "ctr", "cr0", "memory");
	return s ^ (ctr << 24);
}

/* Mode 4: a benchmark shaped like vbcc's WarpOS code: globals through r2
 * (small data), small functions (bl/blr), loops over arrays and lists in
 * card and chip memory. */
#define GLOAD(off) ({ ULONG v_; __asm__ volatile ("lwz %0," #off "(2)" : "=r" (v_) :: "memory"); v_; })
#define GSTORE(off, v) __asm__ volatile ("stw %0," #off "(2)" :: "r" (v) : "memory")

static __attribute__((noinline)) ULONG bmStep(ULONG a, ULONG b) {
	ULONG g = GLOAD(4);
	GSTORE(4, g + a);
	return (a ^ b) + GLOAD(8);
}

static __attribute__((noinline)) ULONG bmSum(volatile ULONG *p, int n) {
	ULONG s = 0;
	int i;
	for (i = 0; i < n; i++)
		s += p[i] + GLOAD(12);
	return s;
}

static __attribute__((noinline)) ULONG bench(ULONG *card, volatile ULONG *chip) {
	ULONG save, s = 0, r;
	int i;
	__asm__ volatile ("mr %0,2\n\tmr 2,%1" : "=&r" (save) : "r" (card) : "memory");
	GSTORE(4, 0);
	GSTORE(8, 3);
	GSTORE(12, 1);
	for (r = 0; r < 40; r++) {
		for (i = 0; i < 64; i++)
			s += bmStep(i, s);
		s += bmSum(card + 16, 64);
		s += bmSum(chip, 64);
	}
	s += GLOAD(4);
	__asm__ volatile ("mr 2,%0" :: "r" (save) : "memory");
	return s;
}

ULONG guest(ULONG *out, ULONG chip, void *natives, ULONG mode) {
	volatile ULONG *c = (volatile ULONG *) chip;
	volatile UBYTE *cb = (volatile UBYTE *) chip;
	volatile UWORD *cw = (volatile UWORD *) chip;
	fn2 ops[3];
	struct node nodes[8], *n;
	ULONG i, s;
	volatile ULONG *lp;

	if (mode == 1)
		return *(volatile ULONG *) 0xdff004;	/* custom chips: must crash */
	if (mode == 2)
		return ((fn2) 0xdff000)(1, 2);		/* code that is not memory: abort */
	if (mode == 4) {
		ULONG card[96];
		ULONG i;
		for (i = 0; i < 96; i++)
			card[i] = i * 5;
		out[0] = bench(card, c);
		return 0x600d;
	}
	if (mode == 3) {				/* wostest SPIN's loop */
		ULONG sink = 0, v;
		__asm__ volatile ("li %0,0\n\tmtctr %1\n"
			"1:\tstw %0,0(%2)\n\taddi %0,%0,1\n\tbdnz 1b"
			: "=&r" (v) : "r" (300000), "r" (&sink) : "ctr", "memory");
		out[0] = v;
		out[1] = sink;
		return 0x600d;
	}

	out[0] = fib(15);

	ops[0] = add; ops[1] = mul; ops[2] = sub;
	s = 0;
	for (i = 0; i < 30; i++)
		s += ops[i % 3](i, s & 0xff);
	out[1] = s;

	s = 0;
	for (i = 0; i < 20; i++)
		s = s * 7 + choose(i % 8, i);
	out[2] = s;

	/* chip RAM: words, bytes, halfwords, update forms */
	s = 0;
	for (i = 0; i < 64; i++)
		s += c[i] * (i + 1);
	out[3] = s;
	for (i = 0; i < 64; i++)
		c[64 + i] = c[i] ^ 0xa5a5a5a5;
	s = 0;
	for (i = 0; i < 256; i++)
		s += cb[i];
	out[4] = s;
	for (i = 0; i < 32; i++)
		cw[400 + i] = (UWORD) (cw[i] + i);
	lp = c + 600;
	s = 0;
	for (i = 0; i < 16; i++) {
		*++lp = i * 3;
		s += *lp;
	}
	out[5] = s;

	/* a list in chip RAM, pointers being Amiga addresses */
	for (i = 0; i < 8; i++) {
		struct node *cn = (struct node *) (chip + 3000 + i * 8);
		cn->next = i < 7 ? (struct node *) (chip + 3000 + (i + 1) * 8) : 0;
		cn->value = i * i;
	}
	s = 0;
	for (n = (struct node *) (chip + 3000); n; n = n->next)
		s += n->value;
	out[6] = s;

	/* card memory (stack) list */
	for (i = 0; i < 8; i++) {
		nodes[i].next = i < 7 ? &nodes[i + 1] : 0;
		nodes[i].value = i + 100;
	}
	s = 0;
	for (n = nodes; n; n = n->next)
		s += n->value;
	out[7] = s;

	out[8] = heavy(c, 50);
	out[9] = (ULONG) (fpwork(3.5, 40) * 1000.0);
	out[10] = wosCall(natives, 1234, 5678);
	out[11] = wosCall(natives, out[0], out[1]);
	out[12] = *(volatile ULONG *) 4;	/* absolute address 4 (chip) */
	out[13] = c[64 + 5];
	out[14] = multiple(c + 800) * 1000 + c[805];
	out[15] = r2work(c + 900) ^ c[902] ^ c[905];
	out[16] = lrAfterCall(natives);
	strings(out, chip);
	{
		static volatile ULONG v[3] = { 1000003, 7, 0xfffff123 };
		divides(out, v);
	}
	out[22] = ctrLoop();
	out[23] = keptRegs(natives);
	{
		static volatile double v[3] = { 1.0000001234567, 3.1415926535897, 0.33333333333331 };
		singles(out, v);
	}
	return 0x600d;
}
