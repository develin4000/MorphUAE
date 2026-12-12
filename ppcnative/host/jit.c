/*
 * Engine B: PPC-to-PPC translation of WarpOS code. See jit.h.
 *
 * Scratch state lives below the guest's stack pointer, at r1 - 1024 up to
 * r1 - 800 (the "slots"): WarpOS code uses at most 220 bytes below r1
 * (PowerOpen's red zone), nothing else writes there while translated code
 * runs (host calls get a frame below r1 - 2048), and r1 is always in the
 * card's memory. Translated code needs no register of its own:
 *
 * - A load or store "op rD,d(rA)" (rA not r1) becomes, with two scratch
 *   registers S and T that the instruction does not use:
 *	stw S,SL_S0(r1); stw T,SL_S1(r1)
 *	addi S,rA,d			EA (guest address)
 *	rlwinm T,S,18,14,29		page * 4
 *	addis T,T,ha(table); lwz T,lo(table)(T)	page offset
 *	add S,S,T			host address
 *	op rD,0(S)			(X-form: op rD,0,S; update forms: the
 *					plain op, then subf rA,T,S = guest EA)
 *	lwz S,SL_S0(r1); lwz T,SL_S1(r1)
 *   No condition register, XER, LR or CTR is touched.
 * - b/bl/bc end the block in exit stubs; an exit stub goes to the slow path
 *   once, which translates its target and patches the stub's first word
 *   into a direct "b" to it. bl sets LR to the guest return address.
 * - blr/bctr (and the conditional and linking forms) store the guest
 *   target in SL_TGT and go to a dispatcher: a hash hit jumps through LR
 *   (blr: LR is used up) or CTR (bctr, and every linking form, as LR then
 *   holds the guest return address); a miss goes to the slow path.
 * - r2 is the task's EmulHandle all the time: MorphOS silently stops a task
 *   that it interrupts with another r2 (seen on MorphOS 3.22, QorIQ T1042),
 *   and WarpOS code uses r2 for its small data. The guest's r2 lives in
 *   memory (j->r2Slot); an instruction that names r2 gets a scratch X
 *   instead, loaded from the slot before and stored back after:
 *	stw X,SL_X(r1); lis X,ha(slot); lwz X,lo(slot)(X)
 *	the instruction with X for r2 (a load/store then as above)
 *	stw Y,SL_Y(r1); lis Y,ha(slot); stw X,lo(slot)(Y); lwz Y,SL_Y(r1)
 *					(only if it may write r2)
 *	lwz X,SL_X(r1)
 *   The user of jit.c starts the code with r2 = emulHandle and the guest's
 *   r2 in the slot (jit_set_r2).
 *   The slot's second word is the host address of the guest's r2, when the
 *   64 KB pages of r2 - 32 KB and r2 + 32 KB have the same offset (else 0:
 *   an access then faults at a host address below 64 KB). A load or store
 *   "op rD,d(r2)" (WarpOS small data) then needs no lookup:
 *	lis rD,ha(slot+4); lwz rD,lo(slot+4)(rD); op rD,d(rD)	(GPR loads)
 *   and with a spilled scratch for stores and FP. Writing r2 updates both
 *   words (branch-free, CR untouched).
 * - A GPR load uses its own target register as one of the two scratch
 *   registers when it can.
 * - The slow path saves the volatile registers in the slots, calls
 *   jit_slow (host C) on a frame 2 KB below r1 and returns through a
 *   "relay": a "b" in the fixed part of the cache that jit_slow patches to
 *   the target, so LR and CTR keep their guest values. Host functions
 *   (natives) are entered with LR = the return thunk, which takes the
 *   guest return address from a stack in struct jit.
 */
#include <string.h>
#include "jit.h"

/* Slots, relative to the guest's r1. */
#define SL_S0		-1024
#define SL_S1		-1020
#define SL_R10		-1016
#define SL_R11		-1012
#define SL_R12		-1008
#define SL_CR		-1004
#define SL_TGT		-1000
#define SL_PATCH	-996
#define SL_KIND		-992
#define SL_JUMP		-988
#define SL_LRV		-984
#define SL_ABORT	-980
#define SL_NEWR1	-976
#define SL_GPR(n)	(-972 + 4 * (n))	/* r0, r2-r9 (n = register) */
#define SL_XER		-932
#define SL_CTR		-928
#define SL_LR		-924
#define SL_FPSCR	-920
#define SL_FPR(n)	(-912 + 8 * (n))	/* f0-f13 */
#define SL_X		-800		/* the guest r2 scratch */
#define SL_Y		-796
#define SL_Z		-792
#define SL_CTRV		-788		/* the guest's CTR across a jump through CTR */
#define CTR_ENTRY	16		/* bytes before a block: its entry through CTR */
#define SLOW_FRAME	2048

/* SL_KIND going into jit_slow */
enum { KIND_LR, KIND_CTR, KIND_DIRECT, KIND_RET };
/* and coming out */
enum { OUT_CTR = 1, OUT_ABORT = 2, OUT_RELAY = 3 };

#define BLOCK_MAX 64		/* guest instructions per block */
#define BLOCK_ROOM 8192		/* bytes a block may need at most */
#define EXIT_WORDS 9
#define SETLR_WORDS 5

/* ---- Encoding ----------------------------------------------------------- */

#define D(op, rt, ra, d) (((uint32_t) (op) << 26) | ((rt) << 21) | ((ra) << 16) | ((uint32_t) (d) & 0xffff))
#define LWZ(rt, d, ra)	D(32, rt, ra, d)
#define STW(rs, d, ra)	D(36, rs, ra, d)
#define STWU(rs, d, ra)	D(37, rs, ra, d)
#define LFD(ft, d, ra)	D(50, ft, ra, d)
#define STFD(fs, d, ra)	D(54, fs, ra, d)
#define ADDI(rt, ra, v)	D(14, rt, ra, v)
#define ADDIS(rt, ra, v) D(15, rt, ra, v)
#define LI(rt, v)	ADDI(rt, 0, v)
#define LIS(rt, v)	ADDIS(rt, 0, v)
#define ORI(ra, rs, v)	D(24, rs, ra, v)
#define CMPWI(ra, v)	D(11, 0, ra, v)
#define X31(rt, ra, rb, xo) ((31u << 26) | ((rt) << 21) | ((ra) << 16) | ((rb) << 11) | ((uint32_t) (xo) << 1))
#define ADD(rt, ra, rb)	X31(rt, ra, rb, 266)
#define SUBF(rt, ra, rb) X31(rt, ra, rb, 40)	/* rt = rb - ra */
#define CMPLW(ra, rb)	X31(0, ra, rb, 32)
#define XOR(ra, rs, rb)	X31(rs, ra, rb, 316)
#define AND(ra, rs, rb)	X31(rs, ra, rb, 28)
#define CNTLZW(ra, rs)	X31(rs, ra, 0, 26)
#define NEG(rt, ra)	X31(rt, ra, 0, 104)
#define MFCR(rt)	X31(rt, 0, 0, 19)
#define MTCRF(rs)	((31u << 26) | ((rs) << 21) | (0xffu << 12) | (144u << 1))
#define MTCRF0(rs)	((31u << 26) | ((rs) << 21) | (0x80u << 12) | (144u << 1))	/* cr0 only */
#define SPR(n)		((((n) & 31) << 16) | (((n) >> 5) << 11))
#define MFSPR(rt, n)	((31u << 26) | ((rt) << 21) | SPR(n) | (339u << 1))
#define MTSPR(n, rs)	((31u << 26) | ((rs) << 21) | SPR(n) | (467u << 1))
#define RLWINM(ra, rs, sh, mb, me) ((21u << 26) | ((rs) << 21) | ((ra) << 16) | ((sh) << 11) | ((mb) << 6) | ((me) << 1))
#define MFFS(ft)	((63u << 26) | ((ft) << 21) | (583u << 1))
#define MTFSF(fb)	((63u << 26) | (0xffu << 17) | ((fb) << 11) | (711u << 1))
#define BLR		0x4e800020u
#define BCTR		0x4e800420u
#define BCTRL		0x4e800421u
#define SPR_XER 1
#define SPR_LR	8
#define SPR_CTR	9

#define HA(x) ((((jaddr) (x)) + 0x8000) >> 16)
#define LO(x) (((jaddr) (x)) & 0xffff)
#define HI(x) (((jaddr) (x)) >> 16)

/* Branch encodings; a target out of range is a bug in jit.c: logged (an
 * illegal instruction would follow). */
static uint32_t encodeB(jaddr from, jaddr to) {
	int32_t d = (int32_t) (to - from);
	if (d < -0x2000000 || d >= 0x2000000)
		jit_log("engine B: internal error: b out of range (from, to)", from, to);
	return (18u << 26) | ((to - from) & 0x03fffffc);
}

static uint32_t encodeBC(int bo, int bi, jaddr from, jaddr to) {
	int32_t d = (int32_t) (to - from);
	if (d < -0x8000 || d >= 0x8000)
		jit_log("engine B: internal error: bc out of range (from, to)", from, to);
	return (16u << 26) | ((uint32_t) bo << 21) | ((uint32_t) bi << 16) | ((to - from) & 0xfffc);
}

static void put(struct jit *j, uint32_t insn) {
	jit_write(j->used, insn);
	j->used += 4;
}

static void putB(struct jit *j, jaddr to) {
	put(j, encodeB(j->used, to));
}

static void putConst(struct jit *j, int reg, jaddr value) {
	put(j, LIS(reg, HI(value)));
	put(j, ORI(reg, reg, LO(value)));
}

/* ---- The fixed part ----------------------------------------------------- */

static void putSpill(struct jit *j) {
	put(j, STW(10, SL_R10, 1));
	put(j, STW(11, SL_R11, 1));
	put(j, STW(12, SL_R12, 1));
	put(j, MFCR(12));
	put(j, STW(12, SL_CR, 1));
}

static void putUnspill(struct jit *j) {
	put(j, LWZ(12, SL_CR, 1));
	put(j, MTCRF(12));
	put(j, LWZ(10, SL_R10, 1));
	put(j, LWZ(11, SL_R11, 1));
	put(j, LWZ(12, SL_R12, 1));
}

/* After code that changed only cr0: a one-field mtcrf, much cheaper than
 * the full one. */
static void putUnspillCR0(struct jit *j) {
	put(j, LWZ(12, SL_CR, 1));
	put(j, MTCRF0(12));
	put(j, LWZ(10, SL_R10, 1));
	put(j, LWZ(11, SL_R11, 1));
	put(j, LWZ(12, SL_R12, 1));
}

/* A hash dispatcher: guest target in SL_TGT; jumps through LR or CTR. */
static jaddr putDispatch(struct jit *j, int kind, jaddr *missBranch) {
	jaddr start = j->used, bne;

	putSpill(j);
	put(j, LWZ(11, SL_TGT, 1));
	put(j, RLWINM(10, 11, 1, 29 - JIT_HASH_BITS, 28));	/* ((target >> 2) & (JIT_HASH - 1)) * 8 */
	put(j, ADDIS(10, 10, HA(j->hash)));
	put(j, ADDI(10, 10, LO(j->hash)));
	put(j, LWZ(12, 0, 10));
	put(j, CMPLW(12, 11));
	bne = j->used;
	put(j, 0);				/* bne miss */
	put(j, LWZ(12, 4, 10));
	if (kind == KIND_CTR) {
		/* the guest's CTR (blrl/bclrl: its own; bctr(l): the target)
		 * for the block's CTR entry, which puts it back */
		put(j, MFSPR(11, SPR_CTR));
		put(j, STW(11, SL_CTRV, 1));
		put(j, ADDI(12, 12, -CTR_ENTRY));
	}
	put(j, MTSPR(kind == KIND_LR ? SPR_LR : SPR_CTR, 12));
	putUnspillCR0(j);
	put(j, kind == KIND_LR ? BLR : BCTR);
	jit_write(bne, encodeBC(4, 2, bne, j->used));
	put(j, LI(12, kind));
	put(j, STW(12, SL_KIND, 1));
	*missBranch = j->used;
	put(j, 0);				/* b slow */
	return start;
}

static jaddr putSlowEntry(struct jit *j, int kind, jaddr *slowBranch) {
	jaddr start = j->used;
	putSpill(j);
	put(j, LI(12, kind));
	put(j, STW(12, SL_KIND, 1));
	*slowBranch = j->used;
	put(j, 0);
	return start;
}

int jit_init(struct jit *j) {
	jaddr toSlow[6], beqCtr, beqAbort, tailCtr, tailAbort;
	int i, r;

	if (j->cacheSize < 0x100000)
		return 0;
	j->hash = j->cacheBase;
	j->used = j->cacheBase + JIT_HASH * 8;
	for (i = 0; i < JIT_HASH; i++) {
		jit_write(j->hash + 8 * i, 1);	/* never a target: odd */
		jit_write(j->hash + 8 * i + 4, 0);
	}
	j->relay = j->used;
	put(j, 0);

	j->dispatchLR = putDispatch(j, KIND_LR, &toSlow[0]);
	j->dispatchCTR = putDispatch(j, KIND_CTR, &toSlow[1]);
	j->dispatchDirect = putSlowEntry(j, KIND_DIRECT, &toSlow[2]);
	j->returnThunk = putSlowEntry(j, KIND_RET, &toSlow[3]);
	/* Misses of the inline dispatch: r10-r12 and CR spilled, target in r11. */
	for (i = 0; i < 2; i++) {
		if (i == 0)
			j->missLR = j->used;
		else
			j->missCTR = j->used;
		put(j, STW(11, SL_TGT, 1));
		put(j, LI(12, i == 0 ? KIND_LR : KIND_CTR));
		put(j, STW(12, SL_KIND, 1));
		toSlow[4 + i] = j->used;
		put(j, 0);
	}

	/* The slow path: r10-r12 and CR are in their slots already. */
	j->slow = j->used;
	for (i = 0; i < 6; i++)
		jit_write(toSlow[i], encodeB(toSlow[i], j->slow));
	put(j, STW(0, SL_GPR(0), 1));
	for (r = 2; r <= 9; r++)
		put(j, STW(r, SL_GPR(r), 1));
	put(j, MFSPR(12, SPR_XER));
	put(j, STW(12, SL_XER, 1));
	put(j, MFSPR(12, SPR_CTR));
	put(j, STW(12, SL_CTR, 1));
	put(j, MFSPR(12, SPR_LR));
	put(j, STW(12, SL_LR, 1));
	for (i = 0; i <= 13; i++)
		put(j, STFD(i, SL_FPR(i), 1));
	put(j, MFFS(0));
	put(j, STFD(0, SL_FPSCR, 1));
	put(j, STWU(1, -SLOW_FRAME, 1));
	putConst(j, 3, j->self);
	put(j, ADDI(4, 1, SLOW_FRAME));
	/* r2 is the EmulHandle already (never set here: a half-set r2 for
	 * one instruction is enough for MorphOS to stop the task). */
	putConst(j, 12, j->slowFunction);
	put(j, MTSPR(SPR_CTR, 12));
	put(j, BCTRL);
	put(j, ADDI(1, 1, SLOW_FRAME));
	put(j, LFD(0, SL_FPSCR, 1));
	put(j, MTFSF(0));
	for (i = 0; i <= 13; i++)
		put(j, LFD(i, SL_FPR(i), 1));
	put(j, LWZ(12, SL_XER, 1));
	put(j, MTSPR(SPR_XER, 12));
	put(j, LWZ(12, SL_CTR, 1));
	put(j, MTSPR(SPR_CTR, 12));
	put(j, LWZ(12, SL_LR, 1));
	put(j, MTSPR(SPR_LR, 12));
	put(j, LWZ(0, SL_GPR(0), 1));
	for (r = 2; r <= 9; r++)
		put(j, LWZ(r, SL_GPR(r), 1));
	put(j, LWZ(12, SL_KIND, 1));
	put(j, CMPWI(12, OUT_CTR));
	beqCtr = j->used;
	put(j, 0);
	put(j, CMPWI(12, OUT_ABORT));
	beqAbort = j->used;
	put(j, 0);
	/* OUT_RELAY */
	putUnspill(j);
	putB(j, j->relay);
	/* OUT_CTR: a host function, LR = SL_LRV */
	tailCtr = j->used;
	put(j, LWZ(12, SL_LRV, 1));
	put(j, MTSPR(SPR_LR, 12));
	put(j, LWZ(12, SL_JUMP, 1));
	put(j, MTSPR(SPR_CTR, 12));
	putUnspill(j);
	put(j, BCTR);
	/* OUT_ABORT: ppcn_enter_abort with r14 = SL_ABORT */
	tailAbort = j->used;
	put(j, LWZ(14, SL_ABORT, 1));
	put(j, LWZ(12, SL_JUMP, 1));
	put(j, MTSPR(SPR_CTR, 12));
	put(j, BCTR);
	jit_write(beqCtr, encodeBC(12, 2, beqCtr, tailCtr));
	jit_write(beqAbort, encodeBC(12, 2, beqAbort, tailAbort));

	j->codeStart = j->used;
	jit_cache_flush(j->cacheBase, j->used - j->cacheBase);
	memset(j->mapGuest, 0, sizeof j->mapGuest);
	j->returnDepth = 0;
	j->generation = 0;
	j->blocks = j->flushes = 0;
	return 1;
}

void jit_flush(struct jit *j) {
	int i;
	for (i = 0; i < JIT_HASH; i++)
		jit_write(j->hash + 8 * i, 1);
	memset(j->mapGuest, 0, sizeof j->mapGuest);
	j->used = j->codeStart;
	j->generation++;
	j->flushes++;
}

/* ---- The map of translated blocks ---------------------------------------- */

static jaddr mapFind(struct jit *j, jaddr guest) {
	unsigned i = (guest >> 2) & (JIT_MAP - 1), n;
	for (n = 0; n < JIT_MAP; n++, i = (i + 1) & (JIT_MAP - 1)) {
		if (j->mapGuest[i] == guest)
			return j->mapHost[i];
		if (!j->mapGuest[i])
			return 0;
	}
	return 0;
}

static int mapAdd(struct jit *j, jaddr guest, jaddr host) {
	unsigned i = (guest >> 2) & (JIT_MAP - 1), n;
	if (j->blocks * 4 >= JIT_MAP * 3)
		return 0;
	for (n = 0; n < JIT_MAP; n++, i = (i + 1) & (JIT_MAP - 1)) {
		if (!j->mapGuest[i]) {
			j->mapGuest[i] = guest;
			j->mapHost[i] = host;
			j->blocks++;
			return 1;
		}
	}
	return 0;
}

/* ---- Guest code ----------------------------------------------------------- */

static int readGuest(struct jit *j, jaddr guest, uint32_t *insn) {
	jaddr offset = jit_read(j->table + (guest >> 16) * 4);
	if ((guest & 3) || offset == JIT_POISON(guest >> 16))
		return 0;
	*insn = jit_read(guest + offset);
	return 1;
}

/* ---- Exits ---------------------------------------------------------------- */

/* A direct exit to guest code at "target"; its first word is patched to
 * "b <translation>" later. EXIT_WORDS long. */
static void putExit(struct jit *j, jaddr target) {
	jaddr patch = j->used;
	put(j, STW(12, SL_S0, 1));
	putConst(j, 12, target);
	put(j, STW(12, SL_TGT, 1));
	putConst(j, 12, patch);
	put(j, STW(12, SL_PATCH, 1));
	put(j, LWZ(12, SL_S0, 1));
	putB(j, j->dispatchDirect);
}

/* LR = value. SETLR_WORDS long. */
static void putSetLR(struct jit *j, jaddr value) {
	put(j, STW(12, SL_S0, 1));
	putConst(j, 12, value);
	put(j, MTSPR(SPR_LR, 12));
	put(j, LWZ(12, SL_S0, 1));
}

/* Jump to the guest address in LR or CTR; link: LR = next first.
 * Without link the hash lookup is inline (blr is a function return: the
 * most frequent indirect branch); the register keeps the host address. */
static void putIndirect(struct jit *j, int spr, int link, jaddr next) {
	if (!link) {
		putSpill(j);
		put(j, MFSPR(11, spr));
		put(j, RLWINM(10, 11, 1, 29 - JIT_HASH_BITS, 28));
		put(j, ADDIS(10, 10, HA(j->hash)));
		put(j, LWZ(12, LO(j->hash), 10));
		put(j, CMPLW(12, 11));
		/* the miss handler is out of a bc's reach (32 KB) */
		put(j, encodeBC(12, 2, j->used, j->used + 8));	/* beq hit */
		putB(j, spr == SPR_LR ? j->missLR : j->missCTR);
		put(j, LWZ(12, LO(j->hash + 4), 10));
		if (spr == SPR_CTR) {
			put(j, STW(11, SL_CTRV, 1));	/* bctr: CTR stays the target */
			put(j, ADDI(12, 12, -CTR_ENTRY));
		}
		put(j, MTSPR(spr, 12));
		putUnspillCR0(j);
		put(j, spr == SPR_LR ? BLR : BCTR);
		return;
	}
	put(j, STW(12, SL_S0, 1));
	put(j, MFSPR(12, spr));
	put(j, STW(12, SL_TGT, 1));
	if (link) {
		putConst(j, 12, next);
		put(j, MTSPR(SPR_LR, 12));
	}
	put(j, LWZ(12, SL_S0, 1));
	putB(j, link || spr == SPR_CTR ? j->dispatchCTR : j->dispatchLR);
}

/* ---- Loads and stores ----------------------------------------------------- */

enum { M_LOAD = 1, M_STORE = 2, M_GPR = 4, M_UPDATE = 8, M_MULTI = 16, M_NONE = 32 };

/* X-form (primary 31) memory instructions: extended opcode -> flags. */
static int xFlags(unsigned xo) {
	switch (xo) {
	case 20: case 23: case 87: case 279: case 343: case 534: case 790: case 310:
		return M_LOAD | M_GPR;			/* lwarx lwzx lbzx lhzx lhax lwbrx lhbrx eciwx */
	case 55: case 119: case 311: case 375:
		return M_LOAD | M_GPR | M_UPDATE;	/* lwzux lbzux lhzux lhaux */
	case 150: case 151: case 215: case 407: case 662: case 918: case 438:
		return M_STORE | M_GPR;			/* stwcx. stwx stbx sthx stwbrx sthbrx ecowx */
	case 183: case 247: case 439:
		return M_STORE | M_GPR | M_UPDATE;	/* stwux stbux sthux */
	case 535: case 599:
		return M_LOAD;				/* lfsx lfdx */
	case 567: case 631:
		return M_LOAD | M_UPDATE;		/* lfsux lfdux */
	case 663: case 727: case 983:
		return M_STORE;				/* stfsx stfdx stfiwx */
	case 695: case 759:
		return M_STORE | M_UPDATE;		/* stfsux stfdux */
	case 7: case 39: case 71: case 103: case 359:
		return M_LOAD;				/* lvebx lvehx lvewx lvx lvxl */
	case 135: case 167: case 199: case 231: case 487:
		return M_STORE;				/* stvebx stvehx stvewx stvx stvxl */
	case 54: case 86: case 246: case 278: case 470: case 982: case 1014: case 758:
		return M_NONE;				/* dcbst dcbf dcbtst dcbt dcbi icbi dcbz dcba */
	}
	return 0;
}

static int pickScratch(unsigned used) {
	static const unsigned char order[] = {
		12, 11, 10, 9, 8, 7, 6, 5, 4, 3,
		31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13
	};	/* never r0, r1 or r2 (the EmulHandle) */
	unsigned i;
	for (i = 0; i < sizeof order; i++)
		if (!(used & (1u << order[i])))
			return order[i];
	return -1;
}

static int stringWarned;

#define RLWIMI(ra, rs, sh, mb, me) ((20u << 26) | ((rs) << 21) | ((ra) << 16) | ((sh) << 11) | ((mb) << 6) | ((me) << 1))
#define LBZ(rt, d, ra)	D(34, rt, ra, d)
#define STB(rs, d, ra)	D(38, rs, ra, d)
#define CMPLWI(ra, v)	D(10, 0, ra, v)
#define STRING_MAX 32	/* lswx/stswx: longer ones run as they are */

/* lswi lswx stswi stswx as byte loads and stores through the page table.
 * The CPU's own may not do: on the QorIQ e5500 an unaligned one (memcpy
 * of SAS/C PPC: AmigaAMP's PowerUP engine) traps and comes back wrong.
 * lswx/stswx: the count is XER's low 7 bits, checked before each byte
 * (cr0 saved around it); more than STRING_MAX bytes: the instruction as
 * it is. 1 if put; 0 to leave it as it is (a register range with r1 or
 * r2). */
static int putString(struct jit *j, uint32_t insn, unsigned xo) {
	unsigned rD = (insn >> 21) & 31, rA = (insn >> 16) & 31, rB = (insn >> 11) & 31;
	int store = xo == 661 || xo == 725, indexed = xo == 533 || xo == 661;
	unsigned nb = indexed ? STRING_MAX : (rB ? rB : 32), regs = 0, used, i, k;
	jaddr stops[STRING_MAX], fallback = 0, done;
	int S, T, V = -1, nStops = 0;

	for (k = 0; k < (nb + 3) / 4; k++) {
		unsigned r = (rD + k) & 31;
		if (r == 1 || r == 2)
			return 0;
		regs |= 1u << r;
	}
	used = (1u << 0) | (1u << 1) | (1u << 2) | regs | (1u << rA) | (indexed ? 1u << rB : 0);
	S = pickScratch(used);
	T = S < 0 ? -1 : pickScratch(used | (1u << S));
	if (indexed)
		V = T < 0 ? -1 : pickScratch(used | (1u << S) | (1u << T));
	if (S < 0 || T < 0 || (indexed && V < 0))
		return 0;

	put(j, STW(S, SL_S0, 1));
	put(j, STW(T, SL_S1, 1));
	if (indexed) {
		put(j, STW(V, SL_Y, 1));
		put(j, MFCR(T));
		put(j, STW(T, SL_Z, 1));
		put(j, MFSPR(V, SPR_XER));
		put(j, RLWINM(V, V, 0, 25, 31));
		put(j, CMPLWI(V, STRING_MAX));
		fallback = j->used;
		put(j, 0);				/* bgt fallback */
		put(j, rA ? ADD(S, rA, rB) : X31(rB, S, rB, 444));	/* mr S,rB */
	} else {
		put(j, ADDI(S, rA, 0));			/* rA = 0: li S,0 */
	}
	put(j, RLWINM(T, S, 18, 14, 29));
	put(j, ADDIS(T, T, HA(j->table)));
	put(j, LWZ(T, LO(j->table), T));
	put(j, ADD(S, S, T));
	for (i = 0; i < nb; i++) {
		unsigned r = (rD + i / 4) & 31, b = i & 3;
		if (indexed) {
			put(j, CMPLWI(V, i));
			stops[nStops++] = j->used;
			put(j, 0);			/* ble done */
		}
		if (store) {
			put(j, RLWINM(T, r, 8 * (b + 1) & 31, 24, 31));
			put(j, STB(T, i, S));
		} else {
			if (!b)
				put(j, LI(r, 0));
			put(j, LBZ(T, i, S));
			put(j, RLWIMI(r, T, (24 - 8 * b) & 31, 8 * b, 8 * b + 7));
		}
	}
	done = j->used;
	if (indexed) {
		put(j, LWZ(T, SL_Z, 1));
		put(j, MTCRF0(T));
		put(j, LWZ(V, SL_Y, 1));
	}
	put(j, LWZ(T, SL_S1, 1));
	put(j, LWZ(S, SL_S0, 1));
	if (indexed) {
		jaddr skip = j->used;
		put(j, 0);				/* b past the fallback */
		jit_write(fallback, encodeBC(12, 1, fallback, j->used));
		put(j, LWZ(T, SL_Z, 1));
		put(j, MTCRF0(T));
		put(j, LWZ(V, SL_Y, 1));
		put(j, LWZ(T, SL_S1, 1));
		put(j, LWZ(S, SL_S0, 1));
		put(j, insn);
		jit_write(skip, encodeB(skip, j->used));
		for (k = 0; k < (unsigned) nStops; k++)
			jit_write(stops[k], encodeBC(4, 1, stops[k], done));
	}
	return 1;
}

/* 1 if insn was a memory access and has been put translated; 0 to copy it
 * as it is (not memory, or through r1); -1 if it cannot be translated. */
static int putMemory(struct jit *j, uint32_t insn) {
	unsigned op = insn >> 26, rD = (insn >> 21) & 31, rA = (insn >> 16) & 31, rB = (insn >> 11) & 31;
	unsigned xo = 0, used, newOp = 0;
	int flags, xform = 0, S, T;
	int16_t d = (int16_t) (insn & 0xffff);

	if (op >= 32 && op <= 55) {
		static const unsigned char dFlags[24] = {
			M_LOAD | M_GPR, M_LOAD | M_GPR | M_UPDATE,	/* lwz lwzu */
			M_LOAD | M_GPR, M_LOAD | M_GPR | M_UPDATE,	/* lbz lbzu */
			M_STORE | M_GPR, M_STORE | M_GPR | M_UPDATE,	/* stw stwu */
			M_STORE | M_GPR, M_STORE | M_GPR | M_UPDATE,	/* stb stbu */
			M_LOAD | M_GPR, M_LOAD | M_GPR | M_UPDATE,	/* lhz lhzu */
			M_LOAD | M_GPR, M_LOAD | M_GPR | M_UPDATE,	/* lha lhau */
			M_STORE | M_GPR, M_STORE | M_GPR | M_UPDATE,	/* sth sthu */
			M_LOAD | M_GPR | M_MULTI, M_STORE | M_GPR | M_MULTI, /* lmw stmw */
			M_LOAD, M_LOAD | M_UPDATE,			/* lfs lfsu */
			M_LOAD, M_LOAD | M_UPDATE,			/* lfd lfdu */
			M_STORE, M_STORE | M_UPDATE,			/* stfs stfsu */
			M_STORE, M_STORE | M_UPDATE			/* stfd stfdu */
		};
		flags = dFlags[op - 32];
		newOp = flags & M_UPDATE ? op - 1 : op;
	} else if (op == 31) {
		xo = (insn >> 1) & 0x3ff;
		if (xo == 533 || xo == 597 || xo == 661 || xo == 725) {
			if (putString(j, insn, xo))
				return 1;
			if (!stringWarned) {
				stringWarned = 1;
				jit_log("engine B: PPC string load/store (lswi/stswi) left untranslated", insn, 0);
			}
			return 0;
		}
		flags = xFlags(xo);
		if (!flags)
			return 0;
		xform = 1;
		if (flags & M_UPDATE)
			newOp = xo - 32;
		else
			newOp = xo;
	} else {
		return 0;
	}

	/* The stack: in the card's memory, as it is. */
	if (rA == 1 || (xform && rB == 1))
		return 0;
	/* Invalid forms: leave them to the CPU. */
	if ((flags & M_UPDATE) && (rA == 0 || ((flags & M_LOAD) && (flags & M_GPR) && rA == rD)))
		return 0;

	used = (1u << 0) | (1u << 1) | (1u << rA);
	if (xform)
		used |= 1u << rB;
	if (flags & M_GPR)
		used |= 1u << rD;
	if (flags & M_MULTI)
		used |= ~0u << rD;

	/* A GPR load into a register that is not an operand: that register
	 * holds the address, only T is spilled. */
	if ((flags & (M_LOAD | M_GPR | M_UPDATE | M_MULTI)) == (M_LOAD | M_GPR)
	    && rD > 2 && rD != rA && !(xform && rD == rB)) {
		S = rD;
		T = pickScratch(used);
		if (T < 0)
			return -1;
		put(j, STW(T, SL_S1, 1));
		if (xform)
			put(j, rA ? ADD(S, rA, rB) : X31(rB, S, rB, 444));
		else
			put(j, ADDI(S, rA, d));
		put(j, RLWINM(T, S, 18, 14, 29));
		put(j, ADDIS(T, T, HA(j->table)));
		put(j, LWZ(T, LO(j->table), T));
		put(j, ADD(S, S, T));
		if (xform)
			put(j, (insn & ~((31u << 16) | (31u << 11))) | (S << 11));
		else
			put(j, ((uint32_t) op << 26) | (rD << 21) | (S << 16));
		put(j, LWZ(T, SL_S1, 1));
		return 1;
	}

	S = pickScratch(used);
	if (S < 0)
		return -1;
	T = pickScratch(used | (1u << S));
	if (T < 0)
		return -1;

	put(j, STW(S, SL_S0, 1));
	put(j, STW(T, SL_S1, 1));
	if (xform)
		put(j, rA ? ADD(S, rA, rB) : X31(rB, S, rB, 444));	/* mr S,rB */
	else
		put(j, ADDI(S, rA, d));			/* rA = 0: li S,d */
	put(j, RLWINM(T, S, 18, 14, 29));
	put(j, ADDIS(T, T, HA(j->table)));
	put(j, LWZ(T, LO(j->table), T));
	put(j, ADD(S, S, T));

	if ((flags & (M_LOAD | M_GPR)) == (M_LOAD | M_GPR) && rD == 1 && !(flags & M_MULTI)) {
		/* A load into r1: the slots move with it. */
		if (xform)
			put(j, (insn & ~((31u << 21) | (31u << 16) | (31u << 11) | (0x3ffu << 1))) | (T << 21) | (S << 11) | (newOp << 1));
		else
			put(j, ((uint32_t) newOp << 26) | (T << 21) | (S << 16));
		put(j, LWZ(S, SL_S0, 1));
		put(j, STW(T, SL_NEWR1, 1));
		put(j, LWZ(T, SL_S1, 1));
		put(j, LWZ(1, SL_NEWR1, 1));
		return 1;
	}

	if (xform)
		put(j, (insn & ~((31u << 16) | (31u << 11) | (0x3ffu << 1))) | (S << 11) | (newOp << 1));
	else
		put(j, ((uint32_t) newOp << 26) | (rD << 21) | (S << 16));
	if (flags & M_UPDATE)
		put(j, SUBF(rA, T, S));
	put(j, LWZ(S, SL_S0, 1));
	put(j, LWZ(T, SL_S1, 1));
	return 1;
}

/* divw/divwu (and their OE and Rc forms) with what the 60x/750 give for
 * the cases PowerPC leaves undefined (division by zero, 0x80000000 / -1):
 * divw rD = rA < 0 ? -1 : 0, divwu rD = 0. The QorIQ e5500 gives other
 * values there (saturated): the demo "PowerUp" then drew polygons 200000
 * lines below its screen and crashed. OV/SO are not set on that path.
 * 1 if put, 0 to put it as it is (r1 named). */
#define CMPW(ra, rb)	X31(0, ra, rb, 0)
static int putDivide(struct jit *j, uint32_t insn) {
	unsigned rD = (insn >> 21) & 31, rA = (insn >> 16) & 31, rB = (insn >> 11) & 31;
	unsigned xo = (insn >> 1) & 0x1ff, used;
	int S, T, isSigned = xo == 491;
	jaddr toSpecial[2], toNormal = 0, toDone;
	int nSpecial = 0, k;

	if ((insn >> 26) != 31 || (xo != 491 && xo != 459))
		return 0;
	if (rD == 1 || rA == 1 || rB == 1)
		return 0;
	used = (1u << 0) | (1u << 1) | (1u << 2) | (1u << rD) | (1u << rA) | (1u << rB);
	S = pickScratch(used);
	T = S < 0 ? -1 : pickScratch(used | (1u << S));
	if (T < 0)
		return 0;
	put(j, STW(S, SL_S0, 1));
	put(j, STW(T, SL_S1, 1));
	put(j, MFCR(S));
	put(j, CMPWI(rB, 0));
	toSpecial[nSpecial++] = j->used;
	put(j, 0);				/* beq special */
	if (isSigned) {
		put(j, CMPWI(rB, -1));
		toNormal = j->used;
		put(j, 0);			/* bne normal */
		put(j, LIS(T, 0x8000));
		put(j, CMPW(rA, T));
		toSpecial[nSpecial++] = j->used;
		put(j, 0);			/* beq special */
		jit_write(toNormal, encodeBC(4, 2, toNormal, j->used));
	}
	/* normal */
	put(j, MTCRF(S));
	put(j, LWZ(S, SL_S0, 1));
	put(j, LWZ(T, SL_S1, 1));
	put(j, insn);
	toDone = j->used;
	put(j, 0);				/* b done */
	for (k = 0; k < nSpecial; k++)
		jit_write(toSpecial[k], encodeBC(12, 2, toSpecial[k], j->used));
	/* special */
	put(j, MTCRF(S));
	if (j->divSlot) {
		put(j, LIS(S, HA(j->divSlot)));
		put(j, LWZ(T, LO(j->divSlot), S));
		put(j, ADDI(T, T, 1));
		put(j, STW(T, LO(j->divSlot), S));
	}
	if (isSigned) {
		put(j, RLWINM(rD, rA, 1, 31, 31));
		put(j, NEG(rD, rD));
	} else {
		put(j, LI(rD, 0));
	}
	if (insn & 1)
		put(j, CMPWI(rD, 0));		/* Rc: cr0 (SO from XER) */
	put(j, LWZ(S, SL_S0, 1));
	put(j, LWZ(T, SL_S1, 1));
	jit_write(toDone, encodeBC(20, 0, toDone, j->used));
	return 1;
}

/* Single-precision arithmetic (primary opcode 59: fdivs fsubs fadds fmuls
 * fmsubs fmadds fnmsubs fnmadds) as the double-precision instruction
 * (opcode 63, same fields) and frsp. PowerPC leaves the result undefined
 * when an input is not representable in single format; the 604e (a
 * double-precision FPU) rounds the exact result to single, the e5500 does
 * not always give the same: "PowerUp" (single-precision maths fed by
 * double fadd results) drew green specks in one scene. Rc goes to the
 * frsp. 1 if put. */
static int putSingle(struct jit *j, uint32_t insn) {
	unsigned xo = (insn >> 1) & 31, frD = (insn >> 21) & 31;
	if (j->singleNative || (insn >> 26) != 59)
		return 0;
	if (xo != 18 && xo != 20 && xo != 21 && xo != 25 && !(xo >= 28 && xo <= 31))
		return 0;
	put(j, ((insn & ~(1u | (63u << 26))) | (63u << 26)));
	put(j, (63u << 26) | (frD << 21) | (frD << 11) | (12u << 1) | (insn & 1));	/* frsp[.] frD,frD */
	return 1;
}

/* ---- The guest's r2 ------------------------------------------------------- */

#define F21 1	/* bits 21-25 name a GPR */
#define F16 2	/* bits 16-20 */
#define F11 4	/* bits 11-15 */
#define RO  8	/* the instruction writes no GPR it names */

/* Which register fields of a (non-branch) instruction are GPRs. */
static int gprFields(uint32_t insn) {
	unsigned op = insn >> 26, xo = (insn >> 1) & 0x3ff;

	switch (op) {
	case 2: case 3: return F16 | RO;			/* tdi twi */
	case 10: case 11: return F16 | RO;			/* cmpli cmpi */
	case 7: case 8: case 12: case 13: case 14: case 15:	/* mulli subfic addic addic. addi addis */
		return F21 | F16;
	case 20: case 21: return F21 | F16;			/* rlwimi rlwinm */
	case 23: return F21 | F16 | F11;			/* rlwnm */
	case 24: case 25: case 26: case 27: case 28: case 29:	/* ori oris xori xoris andi. andis. */
		return F21 | F16;
	case 32: case 33: case 34: case 35: case 40: case 41: case 42: case 43: case 46:
		return F21 | F16;				/* integer loads, lmw */
	case 36: case 38: case 44: case 47:
		return F21 | F16 | RO;				/* stw stb sth stmw */
	case 37: case 39: case 45:
		return F21 | F16;				/* stwu stbu sthu (write rA) */
	case 48: case 50: case 52: case 54: return F16 | RO;	/* lfs lfd stfs stfd */
	case 49: case 51: case 53: case 55: return F16;		/* the update forms */
	case 31:
		switch (xo) {
		case 0: case 32: case 4:			/* cmp cmpl tw */
			return F16 | F11 | RO;
		case 339: case 371: case 83: case 19:		/* mfspr mftb mfmsr mfcr */
		case 595:					/* mfsr */
			return F21;
		case 467: case 144: case 146: case 210:		/* mtspr mtcrf mtmsr mtsr */
			return F21 | RO;
		case 659: case 242:				/* mfsrin mtsrin */
			return F21 | F11 | (xo == 242 ? RO : 0);
		case 824:					/* srawi */
			return F21 | F16;
		case 597: case 533:				/* lswi lswx (rare) */
			return F21 | F16 | (xo == 533 ? F11 : 0);
		case 725: case 661:				/* stswi stswx */
			return F21 | F16 | (xo == 661 ? F11 : 0) | RO;
		case 512: case 598: case 854: case 566: case 370: case 306:
			return 0;				/* mcrxr sync eieio tlbsync tlbia tlbie */
		case 54: case 86: case 246: case 278: case 470: case 982: case 1014: case 758:
			return F16 | F11 | RO;			/* dcb* icbi */
		case 150: case 151: case 215: case 407: case 662: case 918: case 438:
			return F21 | F16 | F11 | RO;		/* integer X stores */
		case 535: case 599: case 663: case 727: case 983:
		case 7: case 39: case 71: case 103: case 359:
		case 135: case 167: case 199: case 231: case 487:
			return F16 | F11 | RO;			/* FP and vector X loads/stores */
		case 567: case 631: case 695: case 759:
			return F16 | F11;			/* their update forms */
		}
		return F21 | F16 | F11;				/* arithmetic, logic, X loads */
	}
	return 0;	/* sc, floating point, AltiVec, CR ops */
}

/* "op rD,d(r2)", D form, no update, rD not r2: through the slot's host
 * address. 1 if put. */
static int putR2Direct(struct jit *j, uint32_t insn) {
	unsigned op = insn >> 26, rD = (insn >> 21) & 31, rA = (insn >> 16) & 31;
	jaddr hs = j->r2Slot + 4;
	int S;

	if (rA != 2)
		return 0;
	switch (op) {
	case 32: case 34: case 40: case 42:		/* lwz lbz lhz lha */
		if (rD <= 2)
			return 0;
		put(j, LIS(rD, HA(hs)));
		put(j, LWZ(rD, LO(hs), rD));
		put(j, (insn & ~(31u << 16)) | (rD << 16));
		return 1;
	case 36: case 38: case 44:			/* stw stb sth */
		if (rD == 1 || rD == 2)
			return 0;
		S = pickScratch((1u << 0) | (1u << 1) | (1u << 2) | (1u << rD));
		break;
	case 48: case 50: case 52: case 54:		/* lfs lfd stfs stfd */
		S = pickScratch((1u << 0) | (1u << 1) | (1u << 2));
		break;
	default:
		return 0;
	}
	if (S < 0)
		return 0;
	put(j, STW(S, SL_S0, 1));
	put(j, LIS(S, HA(hs)));
	put(j, LWZ(S, LO(hs), S));
	put(j, (insn & ~(31u << 16)) | ((unsigned) S << 16));
	put(j, LWZ(S, SL_S0, 1));
	return 1;
}

/* After an instruction that may have written the guest's r2 (in X): both
 * words of the slot. Y and Z are scratch registers (spilled). */
static int putR2Store(struct jit *j, int X, unsigned used) {
	int Y = pickScratch(used | (1u << X)), Z;
	if (Y < 0)
		return 0;
	Z = pickScratch(used | (1u << X) | (1u << Y));
	if (Z < 0)
		return 0;
	put(j, STW(Y, SL_Y, 1));
	put(j, STW(Z, SL_Z, 1));
	put(j, LIS(Y, HA(j->r2Slot)));
	put(j, STW(X, LO(j->r2Slot), Y));
	put(j, ADDI(Z, X, -0x8000));			/* the page of r2 - 32 KB */
	put(j, RLWINM(Z, Z, 18, 14, 29));
	put(j, ADDIS(Z, Z, HA(j->table)));
	put(j, LWZ(Z, LO(j->table), Z));
	put(j, ADDI(Y, X, 0x7fff));			/* and of r2 + 32 KB */
	put(j, RLWINM(Y, Y, 18, 14, 29));
	put(j, ADDIS(Y, Y, HA(j->table)));
	put(j, LWZ(Y, LO(j->table), Y));
	put(j, XOR(Y, Y, Z));				/* 0 if the same offset */
	put(j, CNTLZW(Y, Y));				/* 32 if the same */
	put(j, RLWINM(Y, Y, 27, 31, 31));		/* 1 if the same */
	put(j, NEG(Y, Y));				/* all ones if the same */
	put(j, ADD(Z, X, Z));				/* host address */
	put(j, AND(Z, Z, Y));
	put(j, LIS(Y, HA(j->r2Slot + 4)));
	put(j, STW(Z, LO(j->r2Slot + 4), Y));
	put(j, LWZ(Y, SL_Y, 1));
	put(j, LWZ(Z, SL_Z, 1));
	return 1;
}

void jit_set_r2(struct jit *j, uint32_t value) {
	jaddr low = jit_read(j->table + ((value - 0x8000) >> 16) * 4);
	jaddr high = jit_read(j->table + ((value + 0x7fff) >> 16) * 4);
	jit_write(j->r2Slot, value);
	jit_write(j->r2Slot + 4, low == high ? value + low : 0);
}

uint32_t jit_get_r2(struct jit *j) {
	return jit_read(j->r2Slot);
}

/* 1 if insn names the guest's r2 (and so needs the slot). */
static int usesR2(uint32_t insn, int *fields) {
	int f = gprFields(insn);
	*fields = f;
	return ((f & F21) && ((insn >> 21) & 31) == 2) || ((f & F16) && ((insn >> 16) & 31) == 2)
		|| ((f & F11) && ((insn >> 11) & 31) == 2);
}

/* insn with every r2 in a GPR field replaced by X. */
static uint32_t withX(uint32_t insn, int fields, unsigned X) {
	if ((fields & F21) && ((insn >> 21) & 31) == 2)
		insn = (insn & ~(31u << 21)) | (X << 21);
	if ((fields & F16) && ((insn >> 16) & 31) == 2)
		insn = (insn & ~(31u << 16)) | (X << 16);
	if ((fields & F11) && ((insn >> 11) & 31) == 2)
		insn = (insn & ~(31u << 11)) | (X << 11);
	return insn;
}

static unsigned namedRegs(uint32_t insn, int fields) {
	unsigned used = (1u << 0) | (1u << 1) | (1u << 2);
	if (fields & F21) {
		used |= 1u << ((insn >> 21) & 31);
		if ((insn >> 26) == 46 || (insn >> 26) == 47)	/* lmw stmw: rD..r31 */
			used |= ~0u << ((insn >> 21) & 31);
	}
	if (fields & F16)
		used |= 1u << ((insn >> 16) & 31);
	if (fields & F11)
		used |= 1u << ((insn >> 11) & 31);
	return used;
}

/* ---- Blocks ----------------------------------------------------------------- */

static jaddr translateBlock(struct jit *j, jaddr start) {
	jaddr guest, host, next;

	/* The entry through CTR (dispatcher hits): puts the guest's CTR back,
	 * which the jump used. A loop counted in CTR that calls with blrl
	 * (the PPC intro "Suicidal") lost its count before. */
	put(j, STW(12, SL_S0, 1));
	put(j, LWZ(12, SL_CTRV, 1));
	put(j, MTSPR(SPR_CTR, 12));
	put(j, LWZ(12, SL_S0, 1));
	guest = start;
	host = j->used;
	uint32_t insn;
	int n;

	for (n = 0; ; n++, guest += 4) {
		unsigned op;

		if (n == BLOCK_MAX || j->used - host > BLOCK_ROOM - 1024) {
			putExit(j, guest);
			break;
		}
		if (!readGuest(j, guest, &insn)) {
			if (n == 0) {
				j->error = "the code address is not in Amiga memory";
				j->errorAddress = guest;
				return 0;
			}
			putExit(j, guest);
			break;
		}
		op = insn >> 26;
		next = guest + 4;

		if (op == 18) {				/* b, ba, bl, bla */
			int32_t li = (int32_t) (insn << 6) >> 6 & ~3;
			jaddr target = (insn & 2) ? (jaddr) li : guest + li;
			if (insn & 1)
				putSetLR(j, next);
			putExit(j, target);
			break;
		}
		if (op == 16) {				/* bc */
			unsigned bo = (insn >> 21) & 31, bi = (insn >> 16) & 31;
			int32_t bd = (int16_t) (insn & 0xfffc);
			jaddr target = (insn & 2) ? (jaddr) bd : guest + bd;
			if (insn & 1)
				putSetLR(j, next);
			if ((bo & 0x14) == 0x14) {
				putExit(j, target);
			} else {
				put(j, encodeBC(bo, bi, j->used, j->used + 4 + EXIT_WORDS * 4));
				putExit(j, next);
				putExit(j, target);
			}
			break;
		}
		if (op == 19 && (((insn >> 1) & 0x3ff) == 16 || ((insn >> 1) & 0x3ff) == 528)) {
			unsigned bo = (insn >> 21) & 31, bi = (insn >> 16) & 31;
			int spr = ((insn >> 1) & 0x3ff) == 16 ? SPR_LR : SPR_CTR;
			int link = insn & 1;
			if ((bo & 0x14) != 0x14) {
				unsigned fall = (link ? SETLR_WORDS : 0) + EXIT_WORDS;
				put(j, encodeBC(bo, bi, j->used, j->used + 4 + fall * 4));
				if (link)
					putSetLR(j, next);
				putExit(j, next);
			}
			putIndirect(j, spr, link, next);
			break;
		}
		{
			int fields, X = -1;
			if (putR2Direct(j, insn))
				continue;
			if (usesR2(insn, &fields)) {
				if ((op == 46 || op == 47) && ((insn >> 21) & 31) <= 2) {
					j->error = "lmw/stmw from r2 or lower";
					j->errorAddress = guest;
					return 0;
				}
				X = pickScratch(namedRegs(insn, fields));
				if (X < 0) {
					j->error = "no scratch register for r2";
					j->errorAddress = guest;
					return 0;
				}
				put(j, STW(X, SL_X, 1));
				put(j, LIS(X, HA(j->r2Slot)));
				put(j, LWZ(X, LO(j->r2Slot), X));
				insn = withX(insn, fields, X);
			}
			switch (putMemory(j, insn)) {
			case 0:
				if (!putDivide(j, insn) && !putSingle(j, insn))
					put(j, insn);
				break;
			case -1:
				j->error = "a load/store multiple uses every register";
				j->errorAddress = guest;
				return 0;
			}
			if (X >= 0) {
				if (!(fields & RO) && !putR2Store(j, X, namedRegs(insn, fields))) {
					j->error = "no scratch register for r2";
					j->errorAddress = guest;
					return 0;
				}
				put(j, LWZ(X, SL_X, 1));
			}
		}
	}
	jit_cache_flush(host - CTR_ENTRY, j->used - host + CTR_ENTRY);
	return host;
}

jaddr jit_translate(struct jit *j, jaddr guest) {
	jaddr host = mapFind(j, guest);
	if (host)
		return host;
	if (j->used + BLOCK_ROOM > j->cacheBase + j->cacheSize || j->blocks * 4 >= JIT_MAP * 3) {
		if (j->flushes < 5 || j->flushes % 1000 == 0)
			jit_log(j->blocks * 4 >= JIT_MAP * 3 ? "engine B: block map full, cache emptied (blocks, flushes)"
				: "engine B: code cache full, emptied (blocks, flushes)", j->blocks, j->flushes + 1);
		jit_flush(j);
	}
	host = translateBlock(j, guest);
	if (!host)
		return 0;	/* what was put stays unused until the next flush */
	mapAdd(j, guest, host);
	return host;
}

jaddr jit_guest_for_host(struct jit *j, jaddr host) {
	jaddr best = 0, bestHost = 0;
	unsigned i;
	if (host < j->codeStart || host >= j->used)
		return 0;
	for (i = 0; i < JIT_MAP; i++)
		if (j->mapGuest[i] && j->mapHost[i] <= host && j->mapHost[i] >= bestHost) {
			best = j->mapGuest[i];
			bestHost = j->mapHost[i];
		}
	return best;
}

/* ---- The slow path ---------------------------------------------------------- */

/* natives[] index + 1, 0 if not a host function. */
static int isNative(struct jit *j, jaddr address) {
	int i, n = j->nativeCount;
	if (j->rangeCount) {
		jaddr offset = address - j->rangeBase;
		if (offset < (jaddr) j->rangeCount * 8 && !(offset & 7))
			return j->rangeIndex + offset / 8 + 1;
		n = j->rangeIndex;
	}
	for (i = 0; i < n; i++)
		if (j->natives[i] == address)
			return i + 1;
	return 0;
}

/* The registers a library call leaves alone (all but r3, r1, r2, CR, CTR,
 * XER), in their slots at the call and at the return. */
static jaddr keptSlot(int i) {
	if (i == 0)
		return SL_GPR(0);
	if (i <= 6)
		return SL_GPR(i + 3);		/* r4-r9 */
	return SL_R10 + 4 * (i - 7);		/* r10-r12 */
}

static void saveKept(struct jit *j, jaddr sp, int depth, int keepR4) {
	int i;
	j->keptR4[depth] = keepR4;
	for (i = 0; i < 10; i++)
		j->keptGPR[depth][i] = jit_read(sp + keptSlot(i));
	for (i = 0; i < 28; i++)
		j->keptFPR[depth][i] = jit_read(sp + SL_FPR(0) + 4 * i);
}

static void restoreKept(struct jit *j, jaddr sp, int depth) {
	int i;
	for (i = 0; i < 10; i++)
		if (i != 1 || j->keptR4[depth])
			jit_write(sp + keptSlot(i), j->keptGPR[depth][i]);
	for (i = 0; i < 28; i++)
		jit_write(sp + SL_FPR(0) + 4 * i, j->keptFPR[depth][i]);
}

void jit_slow(struct jit *j, jaddr sp) {
	uint32_t kind = jit_read(sp + SL_KIND);
	jaddr target = jit_read(sp + SL_TGT), host, entry;
	unsigned generation = j->generation;
	int native;

	j->recentTargets[j->recentCount++ & 15] = kind == KIND_RET && j->returnDepth > 0
		? j->returns[j->returnDepth - 1] : target;

	if (kind == KIND_RET) {
		if (j->returnDepth <= 0) {
			j->error = "a return from a host function without a call";
			goto abort;
		}
		target = j->returns[--j->returnDepth];
		restoreKept(j, sp, j->returnDepth);
		/* LR as on a real card after "blrl": the return address, not
		 * the thunk (PPC code may read it). */
		jit_write(sp + SL_LR, target);
	}
	j->slowCount[kind & 3]++;
	if (kind != KIND_DIRECT && (native = isNative(j, target)) != 0) {
		j->nativeCalls[native - 1]++;
		if (j->returnDepth >= JIT_RETURNS) {
			j->error = "host calls nested too deeply";
			goto abort;
		}
		/* PowerUP stubs (the range) return 64 bits in r3:r4 */
		saveKept(j, sp, j->returnDepth, !(j->rangeCount && native > j->rangeIndex));
		j->returns[j->returnDepth++] = jit_read(sp + SL_LR);
		jit_write(sp + SL_LRV, j->returnThunk);
		jit_write(sp + SL_JUMP, target);
		jit_write(sp + SL_KIND, OUT_CTR);
		return;
	}
	host = jit_translate(j, target);
	if (!host)
		goto abortLogged;
	entry = j->hash + ((target >> 2) & (JIT_HASH - 1)) * 8;
	jit_write(entry, target);
	jit_write(entry + 4, host);
	if (kind == KIND_DIRECT && generation == j->generation) {
		jaddr patch = jit_read(sp + SL_PATCH);
		jit_write(patch, encodeB(patch, host));
		jit_cache_flush(patch, 4);
	}
	jit_write(j->relay, encodeB(j->relay, host));
	jit_cache_flush(j->relay, 4);
	jit_write(sp + SL_KIND, OUT_RELAY);
	return;

abort:
	j->errorAddress = target;
abortLogged:
	jit_log(j->error, j->errorAddress, 0);
	jit_write(sp + SL_JUMP, j->abortFunction);
	jit_write(sp + SL_ABORT, jit_read(j->abortSPAt));
	jit_write(sp + SL_KIND, OUT_ABORT);
}
