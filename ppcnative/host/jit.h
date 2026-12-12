/*
 * Engine B: PPC-to-PPC translation of WarpOS code (jit.c).
 *
 * The PPC code runs translated, from a code cache, so that every load and
 * store reaches Amiga memory wherever it is (chip RAM, slow and fast
 * memory, RTG memory, ROM), not only the card's: each access goes through
 * a table of 64 KB pages that gives the host address of every Amiga page
 * (Amiga address + offset). Accesses through r1 (the stack, which is in
 * the card's memory) stay as they are.
 *
 * Guest-visible state is kept as on a real card: LR, CTR and the stack hold
 * guest (Amiga) addresses. Blocks end at branches; direct branches are
 * linked to their translated target once it exists, indirect ones (blr,
 * bctr) are looked up in a hash table. Calls into host functions (the
 * WarpOS PPC-side functions of ppcnative.library, and ppcn_enter's return)
 * run natively and come back through a return thunk.
 *
 * The core is plain C over 32-bit addresses, so it can also be built on
 * another machine and tested with an emulator (JIT_TEST).
 */
#ifndef PPCN_JIT_H
#define PPCN_JIT_H

#include <stdint.h>

typedef uint32_t jaddr;

/* The 64 KB page table: entry n is the offset from Amiga address
 * n << 16 to its host address. Pages that are not memory (custom chips,
 * CIA, nothing) get -(n << 16), so their host address is in the host's
 * unmapped page 0 and an access is caught as a crash. */
#define JIT_PAGES 65536
#define JIT_POISON(page) ((jaddr) 0 - ((jaddr) (page) << 16))

#define JIT_HASH_BITS 16
#define JIT_HASH (1 << JIT_HASH_BITS)	/* fast lookup, in the code cache (512 KB) */
#define JIT_MAP 262144		/* every translated block (2 MB in struct jit);
				 * Amelinium_WOS needed more than 24576 */
#define JIT_RETURNS 256		/* return stack for host calls */
#define JIT_NATIVES 320

struct jit {
	/* Set by the user before jit_init. */
	jaddr cacheBase, cacheSize;	/* the code cache (host memory, executable) */
	jaddr table;			/* the page table (host address) */
	jaddr slowFunction;		/* host address of jit_slow's entry for the code */
	jaddr self;			/* host address of this struct (r3 for jit_slow) */
	jaddr emulHandle;		/* r2 for host code (MorphOS) */
	jaddr abortFunction;		/* ppcn_enter_abort */
	jaddr r2Slot;			/* host address of 2 words: the guest's r2 and
					 * its host address (see jit.c, jit_set_r2) */
	jaddr natives[JIT_NATIVES];	/* host functions PPC code may call */
	int nativeCount;
	/* natives[rangeIndex...] are also rangeCount stubs 8 bytes apart
	 * from rangeBase: found without a search (0: none) */
	jaddr rangeBase;
	int rangeIndex, rangeCount;

	/* Per ppcn_enter (saved and restored around nested ones): where
	 * r14 for abortFunction is (ppcn_enter's frame). */
	jaddr abortSPAt;

	/* Inside. */
	jaddr hash;			/* JIT_HASH entries of (guest, host) */
	jaddr relay;			/* a patched "b" for slow-path returns */
	jaddr dispatchLR, dispatchCTR, dispatchDirect, returnThunk, slow;
	jaddr missLR, missCTR;		/* inline dispatch misses (see putIndirect) */
	jaddr codeStart, used;
	unsigned generation;		/* bumped when the cache is emptied */
	unsigned blocks, flushes;
	uint32_t divUndefined;		/* divw/divwu by 0 (or 0x80000000 / -1) seen */
	jaddr divSlot;			/* where the code counts them (0: not counted) */
	int singleNative;		/* fadds/fmuls/... as they are (else double + frsp) */
	jaddr mapGuest[JIT_MAP], mapHost[JIT_MAP];
	jaddr returns[JIT_RETURNS];
	/* The guest's r0, r4-r12 and f0-f13 at each host call, put back on
	 * its return: on a real card a library call (Run68K above all) changes
	 * only r3 (PowerUP's: r3 and r4); "PowerUp" keeps a buffer size in r12 across Run68K. */
	uint32_t keptGPR[JIT_RETURNS][10];
	uint32_t keptFPR[JIT_RETURNS][28];
	unsigned char keptR4[JIT_RETURNS];	/* 0: r4 is a result (PowerUP: r3:r4) */
	int returnDepth;
	uint32_t guestR2[2];		/* where r2Slot usually points */
	jaddr recentTargets[16];	/* the slow path's last guest targets */
	unsigned recentCount;
	unsigned slowCount[4];		/* slow-path entries by kind (statistics) */
	unsigned nativeCalls[JIT_NATIVES];	/* host calls by natives[] index */
	const char *error;		/* why the last translation failed */
	jaddr errorAddress;
};

/* Builds the fixed part of the cache (hash, dispatchers). 0 on failure. */
int jit_init(struct jit *j);

/* The host address of the translation of guest code at "guest" (translated
 * now if needed), 0 if it cannot be translated (j->error says why). */
jaddr jit_translate(struct jit *j, jaddr guest);

/* The guest address of the block whose translation contains "host", 0 if
 * none (for crash reports). */
jaddr jit_guest_for_host(struct jit *j, jaddr host);

/* The guest's r2 into the slot (and its host address); before running
 * translated code. */
void jit_set_r2(struct jit *j, uint32_t value);
uint32_t jit_get_r2(struct jit *j);

/* Empties the cache (code changed, e.g. SetCache from PPC code). */
void jit_flush(struct jit *j);

/* Called by the code's slow path (from the dispatchers) with r3 = j->self,
 * r4 = the guest's r1; see jit.c. */
void jit_slow(struct jit *j, jaddr sp);

/* Provided by the user of jit.c. */
uint32_t jit_read(jaddr address);		/* host memory */
void jit_write(jaddr address, uint32_t value);
void jit_cache_flush(jaddr address, uint32_t length);	/* make code visible */
void jit_log(const char *text, jaddr a, jaddr b);

#endif
