/*
 * ppcnative.library: WarpOS (powerpc.library) PPC code, run by the host.
 *
 * Each Amiga task that calls RunPPC gets a "mirror": a host process that
 * runs its PPC code natively, on a stack in the card's memory that the 68k
 * library allocated (Amiga address = host address, so the PPC code and
 * the 68k side see the same stack). The first 2 KB of that block are the
 * task's TaskPPC, which FindTaskPPC(NULL) returns.
 *
 *   RunPPC (68k)   wos_runPPC hands the call to the mirror and returns; the
 *                  68k task waits for its signal and asks wos_poll what to do.
 *   Run68K (PPC)   the mirror puts the PPCArgs up, signals the 68k task and
 *                  waits; the 68k task does the call (wos_poll returned the
 *                  PPCArgs) and says so with wos_done68k. A RunPPC made by
 *                  that 68k code runs nested on the same mirror.
 *   end            the mirror writes the registers back into the caller's
 *                  PPCArgs and signals the 68k task; wos_poll then says
 *                  finished and wos_result gives the status.
 *
 * The PPC code runs translated by engine B (jit.c): one translator and
 * code cache per mirror, and a table of every Amiga 64 KB page built from
 * MorphUAE's memory, so the code reaches all Amiga memory. The environment
 * variable PPCNative/Engine = A runs it natively instead (engine A: only
 * the card's memory can be used).
 *
 * A crash in PPC code (or in a function it calls) stops its mirror and
 * sends MorphOS's trap message to the monitor process, which logs where;
 * the mirror is left stopped, the RunPPC fails with PPERR_MISCERR and the
 * Amiga program goes on.
 *
 * PPC code calls the PPC-side functions through PowerPCBase's jump table,
 * whose slots hold the stubs of wosentry.S; ppcn_wos_dispatch below calls
 * the implementation. Memory comes from the emulated Amiga's exec (card
 * memory), through Run68K.
 *
 * WarpOS values: SonnetAmiga (common/ppcdefines.i, sonnetlib, MIT).
 */
#include <stddef.h>
#include <exec/rawfmt.h>
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <exec/semaphores.h>
#include <exec/tasks.h>
#include <exec/io.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/timer.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <string.h>

#include "ppcnhost.h"
#include "jit.h"

extern struct ExecBase *SysBase;
struct Library *TimerBase;

/* ---- Entry points (wosentry.S) ---------------------------------------- */

struct wosRegs {
	ULONG gpr[32];
	double fpr[9]; /* f1-f8 in [1]..[8] (offset 136 for f1) */
	ULONG hostSP;  /* offset 200: ppcn_enter's frame, for ppcn_enter_abort */
};

/* 0 when the code returned, 1 when the monitor made it back out. */
ULONG ppcn_enter(struct wosRegs *regs, ULONG code, ULONG stack);
void ppcn_enter_abort(void);
void ppcn_enter_exit(ULONG hostSP) __attribute__((noreturn));
void ppcn_enter_ret(void);
extern const ULONG ppcn_wos_stubs[PPCN_WOS_PPCFUNCS];

/* PowerUP (pup.c, included at the end) */
#include "pupfuncs.h"
static const char *pupName(int index);
static unsigned codeGeneration;		/* PowerUP objects loaded or unloaded */
static void pupClose(void);
static void startTicker(void);
extern void (*uni_memory_written)(uni_ulong address, uni_ulong size);
extern UBYTE *uni_cia_page, *uni_custom_page;
extern const char ppcn_pup_stubs_start[];

/* ---- Mirrors ------------------------------------------------------------ */

#define MAX_DEPTH 16
/* While programs are being brought up: the first calls of each PPC task
 * go to the log, so a hang shows what came last. */
#define TRACE_CALLS 150
#define WAKE SIGBREAKF_CTRL_E

enum { CALL_RUNNING, CALL_WAIT68K, CALL_FINISHED };

/* The last calls of a PPC task, shown when it hangs (wos_close). */
#define RECENT 48
enum { REC_RUNPPC, REC_RUN68K, REC_FUNC };
struct recent {
	UBYTE kind, depth;
	UWORD index;
	ULONG a, b, c;
};

/* A RunPPC in progress; calls[1] is the outermost, nested ones follow. */
struct call {
	ULONG args;	/* the caller's PPCArgs (Amiga address, any memory) */
	ULONG mask;	/* signal for the 68k task waiting for this call */
	ULONG req;	/* CALL_WAIT68K: the PPCArgs of the Run68K */
	ULONG status;	/* CALL_FINISHED: PPERR_* */
	UBYTE state, handed, done68k;
	unsigned long long tbHanded, tbDone;	/* Run68K: when wos_poll / wos_done68k */
};

/* Run68K statistics by function (speed report). */
#define R68_STATS 32
struct r68stat {
	ULONG base;
	LONG lvo;
	ULONG count;
	unsigned long long pickup;	/* signal -> the 68k side takes it */
	unsigned long long exec;	/* the 68k call */
	unsigned long long back;	/* done -> the PPC side goes on */
	unsigned long long minTotal, maxTotal;
};

struct mirror {
	APTR emulHandle;	/* first: ppcn_wos_emulhandle reads it */
	/* second: ppcn_enter_ret (wosentry.S) finds its regs here */
	struct wosRegs *active;	/* the innermost ppcn_enter running */
	struct mirror *next;
	volatile ULONG where;	/* breadcrumb for hang reports */
	volatile ULONG whereR2;	/* r2 at the last Wait of run68K */
	ULONG breakCopies;	/* Ctrl-C..F copied from the 68k task (wos_signalFrom68K) */
	ULONG waitSem;		/* the semaphore it waits for (fObtainSemaphorePPC) */
	int basePri;		/* its priority: the emulator's (see waitWake) */
	/* Statistics (time base ticks), for the speed report. */
	unsigned long long tbWait68K;	/* in run68K, waiting for the 68k side */
	ULONG run68KCount, statReports;
	/* the state at the start of the period being measured */
	int statActive;
	unsigned long long statTb0, statWait0, statNextTb;
	struct timeval statTv0;
	ULONG statCalls0;
	unsigned statSlow0[4], statNative0[JIT_NATIVES];
	struct r68stat r68[R68_STATS];	/* since statStart */
	ULONG task68k;		/* the Amiga task */
	ULONG taskPPC;		/* its TaskPPC (card memory) */
	ULONG stackLow, stackHigh;
	struct Process *proc;
	int depth;		/* calls in progress */
	int start;		/* depth of a call to start, 0 none */
	int quit, exited;
	struct MsgPort *timerPort;
	struct timerequest *timer;
	ULONG activeCode;	/* and the code it called */
	int aborting;		/* the monitor is making it back out */
	int traced;		/* calls logged so far (TRACE_CALLS) */
	/* Run68K functions called so far: the rare ones are logged also after
	 * TRACE_CALLS (shows what a program does when it ends) */
	ULONG seenBase[64];
	LONG seenLvo[64];
	ULONG seenCalls[64];
	int seenCount;
	/* GetSysTimePPC polling (a busy wait for the next frame): it sleeps
	 * 1 ms per call meanwhile, so the emulator gets the CPU */
	struct timeval pollLast;
	int pollCount;
	struct timeval lastWake;	/* the end of its last wait (waitWake) */
	int lowered;		/* computes one below the emulator (ppcPriDelta) */
	ULONG lowerings;	/* times it was lowered (speed report) */
	struct timeval lastFlip;	/* flipPace */
	ULONG flipWaits;
	ULONG pollSleeps;
	/* the monitor's watch for a Run68K that does not return */
	ULONG watchCount, watchSeconds;
	volatile int recovered;	/* crashes it came back from */
	struct jit *jit;	/* engine B, made by the mirror on first use */
	ULONG startMsg;		/* PowerUP: its start message (replied at its end) */
	ULONG pupPort;		/* PowerUP: its message port (PPCTASKTAG_MSGPORT) */
	unsigned jitCodeGeneration;	/* codeGeneration its translations are of */
	ULONG rtgCount;			/* engine B's slow-path count at the last tick */
	unsigned long long tbIn68K;	/* when the current run68K wait began, or 0 */
	unsigned long long rtgTb, rtgWait;	/* time base, waited, at the last tick */
	int rtgDirect;			/* asked cybergraphics for a bitmap's memory */
	struct { ULONG handle, real, bitmap, cgx, base; int count; } locks[4];	/* LockBitMapTagList held (run68K) */
	ULONG waitBase;	LONG waitLvo;	/* the Run68K it waits for (where 0x301) */	/* LockBitMapTagList held (see run68K) */
	ULONG recentCount;	/* calls recorded in recent[] so far */
	struct recent recent[RECENT];
	int dead;		/* crashed and stopped for good: left alone */
	char name[48];
	struct call calls[MAX_DEPTH + 1];
};

static struct SignalSemaphore lock;
/* PPCNative/SingleFP = NATIVE: single-precision arithmetic as it is (jit.c
 * putSingle), else as double + frsp like the 604e. */
static int singleNative;
static int watchCount;	/* memory check (memWatch) */
static int memCheck;	/* PPCNative/MemCheck = ON */
static int keptCount;	/* PPCNative/KeepFreed */
struct mirror;
static void flushKept(struct mirror *m);
static int lockReady;
static struct mirror *mirrors;

/* Engine B */
#define JIT_CACHE_SIZE (32 * 1024 * 1024)
static int engineB = 1;
static jaddr *pageTable;	/* JIT_PAGES offsets */
static int pageTableReady;

uint32_t jit_read(jaddr address) {
	return *(volatile ULONG *) address;
}

void jit_write(jaddr address, uint32_t value) {
	*(volatile ULONG *) address = value;
}

/* Code just written as data: push it out of the data cache and drop the
 * instruction cache's copy, line by line (32 bytes, the smallest line of
 * the CPUs MorphOS runs on), as the PowerPC books say. CacheClearE (68k code
 * only) did not do it: the first translated block ran the cache's old
 * contents (an illegal instruction). */
void jit_cache_flush(jaddr address, uint32_t length) {
	jaddr line, end = address + length;

	for (line = address & ~31u; line < end; line += 32)
		__asm__ volatile ("dcbst 0,%0" : : "r" (line) : "memory");
	__asm__ volatile ("sync" : : : "memory");
	for (line = address & ~31u; line < end; line += 32)
		__asm__ volatile ("icbi 0,%0" : : "r" (line) : "memory");
	__asm__ volatile ("sync\n\tisync" : : : "memory");
}

void jit_log(const char *text, jaddr a, jaddr b) {
	if (!strncmp(text, "engine B: ", 10))
		text += 10;
	logLine("engine B: %s ($%08lx, $%08lx)", (ULONG) text, a, b);
}

/* Every Amiga 64 KB page: its host address - its Amiga address, from
 * MorphUAE (uni_resolve); pages that are not plain memory (custom chips,
 * CIA, nothing there) get JIT_POISON. In the emulator's process. */
static void buildPageTable(void) {
	ULONG page, mapped = 0, card = 0;

	if (pageTableReady)
		return;
	if (!pageTable)
		pageTable = AllocVec(JIT_PAGES * sizeof(jaddr), MEMF_ANY);
	if (!pageTable || !uni_resolve)
		return;
	for (page = 0; page < JIT_PAGES; page++) {
		ULONG amiga = page << 16;
		UBYTE *first = uni_resolve(amiga), *last = uni_resolve(amiga + 0xffff);
		if (first && last && last - first == 0xffff) {
			pageTable[page] = (ULONG) first - amiga;
			mapped++;
			if (!pageTable[page])
				card++;
		} else {
			pageTable[page] = JIT_POISON(page);
		}
	}
	/* The CIAs: MorphUAE's copy, so that reading $BFE001 (the mouse
	 * button, as demos do) works; writes to it go nowhere. */
	if (uni_cia_page)
		pageTable[0xbf] = (ULONG) uni_cia_page - 0xbf0000;
	/* The chip registers: MorphUAE's copy too (POTGOR, VHPOSR, ...);
	 * writes to them go nowhere. */
	if (uni_custom_page)
		pageTable[0xdf] = (ULONG) uni_custom_page - 0xdf0000;
	pageTableReady = 1;
	logLine("engine B: %ld of the Amiga's 64 KB pages are memory (%ld at their own address: the card)", mapped, card);
	logLine(uni_cia_page ? "engine B: the CIA page reads MorphUAE's copy (CIA-A port A: mouse button, fire)"
		: "engine B: MorphUAE too old for CIA reads from PPC code ($BFE001 stops the task)");
	logLine(uni_custom_page ? "engine B: the chip register page reads MorphUAE's copy (readable registers; writes do nothing)"
		: "engine B: MorphUAE too old for chip register reads from PPC code ($DFFxxx stops the task)");
}

/* The mirror's translator, made on its first RunPPC. */
static struct jit *mirrorJit(struct mirror *m) {
	struct jit *j;
	APTR cache;
	int i;

	if (m->jit || !pageTable)
		return m->jit;
	j = AllocVec(sizeof *j, MEMF_ANY | MEMF_CLEAR);
	cache = AllocVec(JIT_CACHE_SIZE, MEMF_ANY);
	if (!j || !cache) {
		FreeVec(j);
		FreeVec(cache);
		logLine("%s: engine B: no memory for its code cache", (ULONG) m->name);
		return NULL;
	}
	j->cacheBase = (jaddr) cache;
	j->cacheSize = JIT_CACHE_SIZE;
	j->table = (jaddr) pageTable;
	j->slowFunction = (jaddr) jit_slow;
	j->self = (jaddr) j;
	j->emulHandle = (jaddr) m->emulHandle;
	j->abortFunction = (jaddr) ppcn_enter_abort;
	j->r2Slot = (jaddr) j->guestR2;
	j->divSlot = (jaddr) &j->divUndefined;
	j->singleNative = singleNative;
	j->natives[j->nativeCount++] = (jaddr) ppcn_enter_ret;
	for (i = 0; i < PPCN_WOS_PPCFUNCS; i++)
		j->natives[j->nativeCount++] = ppcn_wos_stubs[i];
	/* PowerUP's (pup.c): one stub every 8 bytes */
	j->rangeBase = (jaddr) ppcn_pup_stubs_start;
	j->rangeIndex = j->nativeCount;
	j->rangeCount = PPCN_PUP_FUNCS;
	for (i = 0; i < PPCN_PUP_FUNCS; i++)
		j->natives[j->nativeCount++] = (jaddr) ppcn_pup_stubs_start + 8 * i;
	m->jitCodeGeneration = codeGeneration;
	if (!jit_init(j)) {
		FreeVec(j);
		FreeVec(cache);
		return NULL;
	}
	m->jit = j;
	logLine("%s: engine B: code cache $%08lx-$%08lx", (ULONG) m->name, (ULONG) cache, (ULONG) cache + JIT_CACHE_SIZE - 1);
	return j;
}

/* The monitor: receives the mirrors' exceptions. */
static struct Process *monitorProc;
static struct MsgPort *volatile trapPort;
static volatile int monitorExited;

static void runCall(struct mirror *m, int depth);
static void signalTaskPPC(ULONG taskPPC, ULONG signals);
static void childStarted(ULONG args, struct mirror *m);
static const char *wosName(int index);
static const char *libName(char *buffer, int size, ULONG base);

static unsigned long long timeBase(void) {
	ULONG hi, lo, hi2;
	do {
		__asm__ volatile ("mftbu %0" : "=r" (hi));
		__asm__ volatile ("mftb %0" : "=r" (lo));
		__asm__ volatile ("mftbu %0" : "=r" (hi2));
	} while (hi != hi2);
	return ((unsigned long long) hi << 32) | lo;
}

static ULONG permille(unsigned long long part, unsigned long long whole) {
	return whole ? (ULONG) (part * 1000 / whole) : 0;
}

/* The speed report: since statStart, logged after an outermost RunPPC
 * of 1 s or more and every 10 s while one runs (statCheck); at most 40
 * per task. */
static void statStart(struct mirror *m) {
	m->statActive = TimerBase != NULL;
	if (!m->statActive)
		return;
	m->statTb0 = timeBase();
	m->statNextTb = m->statTb0 + (1ULL << 22);
	GetSysTime(&m->statTv0);
	m->statWait0 = m->tbWait68K;
	memset(m->r68, 0, sizeof m->r68);
	m->statCalls0 = m->run68KCount;
	if (m->jit) {
		memcpy(m->statSlow0, m->jit->slowCount, sizeof m->statSlow0);
		memcpy(m->statNative0, m->jit->nativeCalls, sizeof m->statNative0);
	} else {
		memset(m->statSlow0, 0, sizeof m->statSlow0);
		memset(m->statNative0, 0, sizeof m->statNative0);
	}
}

static void speedReport(struct mirror *m, int final) {
	struct jit *j = m->jit;
	unsigned long long ticks, wait;
	unsigned slow[4];
	int top[5], i, k;
	struct timeval now;
	ULONG ms;

	if (!m->statActive)
		return;
	ticks = timeBase() - m->statTb0;
	wait = m->tbWait68K - m->statWait0;
	GetSysTime(&now);
	ms = (now.tv_secs - m->statTv0.tv_secs) * 1000 + ((LONG) now.tv_micro - (LONG) m->statTv0.tv_micro) / 1000;
	if (ms < (final ? 1000 : 10000))
		return;
	if (m->statReports >= 40) {
		m->statActive = 0;
		return;
	}
	m->statReports++;
	logLine("%s: speed (%s): %ld ms, %ld.%ld%% waiting for %ld Run68K (68k side), the rest PPC code and host functions",
		(ULONG) m->name, (ULONG) (final ? "RunPPC ended" : "last 10 s"), ms,
		permille(wait, ticks) / 10, permille(wait, ticks) % 10, m->run68KCount - m->statCalls0);
	if (m->flipWaits) {
		logLine("   display flips: %ld waited for the next 20 ms (at most 50 a second)", m->flipWaits);
		m->flipWaits = 0;
	}
	if (m->lowerings) {
		logLine("   computed without waiting: one below the emulator's priority %ld times", m->lowerings);
		m->lowerings = 0;
	}
	if (m->pollSleeps) {
		logLine("   polling GetSysTimePPC: slept 1 ms %ld times (lets the emulator run)", m->pollSleeps);
		m->pollSleeps = 0;
	}
	{
		/* Run68K: the six functions with the most time, then all */
		unsigned long long pickup = 0, exec = 0, back = 0, tpu = ticks / (ms ? ms : 1) / 1000;
		ULONG n = 0;
		UBYTE used[R68_STATS];
		memset(used, 0, sizeof used);
		if (!tpu)
			tpu = 1;
		for (i = 0; i < R68_STATS; i++) {
			pickup += m->r68[i].pickup;
			exec += m->r68[i].exec;
			back += m->r68[i].back;
			n += m->r68[i].count;
		}
		if (n)
			logLine("   Run68K average (us): signal -> 68k side takes it %ld, the 68k call %ld, done -> PPC goes on %ld",
				(ULONG) (pickup / n / tpu), (ULONG) (exec / n / tpu), (ULONG) (back / n / tpu));
		for (k = 0; k < 6; k++) {
			unsigned long long bestT = 0;
			int b = -1;
			char lib[32];
			struct r68stat *r;
			for (i = 0; i < R68_STATS; i++) {
				r = &m->r68[i];
				if (!used[i] && r->count && r->pickup + r->exec + r->back > bestT) {
					bestT = r->pickup + r->exec + r->back;
					b = i;
				}
			}
			if (b < 0)
				break;
			used[b] = 1;
			r = &m->r68[b];
			logLine("   Run68K %s %ld: %ld calls, %ld ms; average us: takes %ld, call %ld, back %ld; fastest %ld us, slowest %ld ms",
				(ULONG) libName(lib, sizeof lib, r->base), r->lvo, r->count, (ULONG) (bestT / tpu / 1000),
				(ULONG) (r->pickup / r->count / tpu), (ULONG) (r->exec / r->count / tpu),
				(ULONG) (r->back / r->count / tpu), (ULONG) (r->minTotal / tpu), (ULONG) (r->maxTotal / tpu / 1000));
		}
	}
	if (j) {
		for (i = 0; i < 4; i++)
			slow[i] = j->slowCount[i] - m->statSlow0[i];
		logLine("   slow path: %ld LR misses, %ld CTR misses, %ld links, %ld host returns",
			slow[0], slow[1], slow[2], slow[3]);
		logLine("   blocks %ld, cache emptied %ld times, time base %ld ticks/ms",
			j->blocks, j->flushes, (ULONG) (ticks / (ms ? ms : 1)));
		if (j->divUndefined)
			logLine("   divw/divwu by zero (or $80000000 / -1): %ld so far, given the 604/750 result", j->divUndefined);
		/* the five most called host functions */
		for (k = 0; k < 5; k++) {
			unsigned best = 0;
			int bestI = -1, t, taken;
			for (i = 0; i < j->nativeCount; i++) {
				unsigned n = j->nativeCalls[i] - m->statNative0[i];
				for (taken = 0, t = 0; t < k; t++)
					if (top[t] == i)
						taken = 1;
				if (!taken && n > best) {
					best = n;
					bestI = i;
				}
			}
			if (bestI < 0)
				break;
			top[k] = bestI;
			logLine("   host calls: %ld %s", best, (ULONG) (bestI == 0 ? "(return to the host)" : bestI - 1 < PPCN_WOS_PPCFUNCS ? wosName(bestI - 1)
				: pupName(bestI - 1 - PPCN_WOS_PPCFUNCS)));
		}
	}
	statStart(m);
}

/* Cheap enough for every Run68K and host function: GetSysTime only every
 * 2^22 time base ticks. */
static void statCheck(struct mirror *m) {
	unsigned long long now;
	if (!m || !m->statActive || !m->active)
		return;
	now = timeBase();
	if (now < m->statNextTb)
		return;
	m->statNextTb = now + (1ULL << 22);
	speedReport(m, 0);
}

/* An outermost call: on the card stack, switched to so that MorphOS knows
 * the task's stack (ETask PPCSPLower/PPCSPUpper). */
static void runOnCardStack(struct mirror *m, int depth) {
	struct StackSwapStruct sss;
	struct PPCStackSwapArgs args;

	sss.stk_Lower = (APTR) m->stackLow;
	sss.stk_Upper = m->stackHigh;
	sss.stk_Pointer = (APTR) (m->stackHigh - 64);
	memset(&args, 0, sizeof args);
	args.Args[0] = (ULONG) m;
	args.Args[1] = (ULONG) depth;
	NewPPCStackSwap(&sss, (APTR) runCall, &args);
}

/* PPCNative/SelfTest = ON: before its first call, a new PPC task spins
 * for a few seconds on its own stack, on an AllocVec stack and on its card
 * stack (each through NewPPCStackSwap but the first), logging each: shows
 * whether MorphOS stops a task that computes on a stack in the card. */
static int selfTest;
/* PPC code computes at the emulator's priority, but one below it once it
 * has not waited for anything (Run68K, a signal) for 200 ms and asks for
 * the time (fGetSysTimePPC), until its next wait (PPCNative/Priority =
 * SAME: never below). A PPC task that computes all the time (PowerUp's
 * first scene) took half the CPU at the same priority and the emulated
 * Amiga's sound broke up. Always one below was worse: after each Run68K it
 * waited ~100 ms for the busy emulator (10 Run68K a second instead of 400). */
static int ppcPriDelta = -1;
static int boostOff;	/* PPCNative/Boost = OFF: no priority boost while waiting */

/* Wait for WAKE one priority above the emulator, which is busy all the
 * time: MorphOS runs one task at a time, and a task woken at the same
 * priority waits until the emulator's time slice ends (about 3.5 ms after
 * each Run68K, measured). Back to the normal priority once awake, so busy
 * PPC code cannot starve the emulator. */
static void waitWake(struct mirror *m) {
	struct Task *me = SysBase->ThisTask;
	/* Ending (wos_close): its WAKE may be used up already, by a nested
	 * call that left its PPC code: no waiting any more. */
	if (m->quit) {
		Delay(1);
		return;
	}
	if (boostOff) {
		Wait(WAKE);
		return;
	}
	SetTaskPri(me, m->basePri + 1);
	Wait(WAKE);
	SetTaskPri(me, m->basePri);
	m->lowered = 0;
	if (TimerBase)
		GetSysTime(&m->lastWake);
	m->pollCount = 0;
}

/* waitWake for a wait inside PPC code (Run68K, WaitPPC, a semaphore):
 * when the Amiga side is gone (wos_close: quit or reset), the task leaves
 * its PPC code instead of going on, as DeleteTaskPPC of itself does, so
 * it is off the card's memory before MorphUAE frees it (a task left
 * waiting crashed there later, on a freed stack). */
static void waitWakeInCode(struct mirror *m) {
	waitWake(m);
	if (m->quit && m->active) {
		logLine("%s: leaves its PPC code (MorphUAE quits or resets)", (ULONG) m->name);
		if (m->where == 0x301) {
			char lib[32];
			logLine("%s: it waited for Run68K %s %ld, which never returned", (ULONG) m->name,
				(ULONG) libName(lib, sizeof lib, m->waitBase), m->waitLvo);
		}
		ppcn_enter_exit(m->active->hostSP);
	}
}

static ULONG spin(ULONG rounds) {
	volatile ULONG x = 0;
	ULONG r, i;
	for (r = 0; r < rounds; r++)
		for (i = 0; i < 50000000; i++)
			x++;
	return x;
}

/* The same loop with r2 = 0, as WarpOS code has it (no system calls). */
static ULONG spinR2(ULONG rounds) {
	ULONG x = 0, saved, n = rounds * 50000000;
	__asm__ volatile ("mr %0,2\n\tli 2,0\n\tmtctr %2\n"
		"1:\taddi %1,%1,1\n\tbdnz 1b\n\tmr 2,%0"
		: "=&r" (saved), "+r" (x) : "r" (n) : "ctr", "memory");
	return x;
}

static void spinOn(const char *what, ULONG low, ULONG high) {
	struct StackSwapStruct sss;
	struct PPCStackSwapArgs args;
	ULONG result;

	logLine("self-test: spinning on %s ($%08lx-$%08lx)...", (ULONG) what, low, high);
	if (low) {
		sss.stk_Lower = (APTR) low;
		sss.stk_Upper = high;
		sss.stk_Pointer = (APTR) (high - 64);
		memset(&args, 0, sizeof args);
		args.Args[0] = 20;
		result = NewPPCStackSwap(&sss, (APTR) spin, &args);
	} else {
		result = spin(20);
	}
	logLine("self-test: ...done on %s (%ld)", (ULONG) what, result);
}

static void runSelfTest(struct mirror *m) {
	APTR own;
	ULONG size = m->stackHigh - m->stackLow;

	spinOn("the task's own stack", 0, 0);
	own = AllocVec(size, MEMF_PUBLIC | MEMF_CLEAR);
	if (own) {
		spinOn("an AllocVec stack", (ULONG) own, (ULONG) own + size);
		FreeVec(own);
	}
	spinOn("the card stack", m->stackLow, m->stackHigh);
	logLine("self-test: spinning on the task's own stack with r2 = 0...");
	logLine("self-test: ...done with r2 = 0 (%ld)", spinR2(40));
	logLine("self-test: all four finished");
}

/* wosentry.S (ppcn_enter_ret) reads these with fixed offsets. */
_Static_assert(offsetof(struct mirror, active) == 4, "mirror.active at 4");
_Static_assert(offsetof(struct wosRegs, hostSP) == 200, "wosRegs.hostSP at 200");
_Static_assert(offsetof(struct ExecBase, ThisTask) == 276, "ExecBase.ThisTask at 276");
_Static_assert(offsetof(struct Task, tc_UserData) == 88, "Task.tc_UserData at 88");

static struct mirror *findMirror(ULONG task) {
	struct mirror *m;
	for (m = mirrors; m; m = m->next)
		if (m->task68k == task && !m->quit && !m->dead)
			return m;
	return NULL;
}

/* The mirror whose process this is: PPC code and the functions it calls
 * run in it. Reads memory only, so it works before r2 is set. */
static struct mirror *current(void) {
	return (struct mirror *) SysBase->ThisTask->tc_UserData;
}

APTR ppcn_wos_emulhandle(void) {
	struct mirror *m = current();
	return m ? m->emulHandle : NULL;
}

static void mirrorMain(void) {
	struct mirror *m = current();
	APTR r2;
	int depth;

	__asm__ volatile ("mr %0,2" : "=r" (r2));
	m->emulHandle = r2;

	/* Exceptions go to the monitor instead of MorphOS's requester. */
	if (trapPort) {
		struct MsgPort *port = trapPort, *check = NULL;
		ULONG set = NewSetTaskAttrs(FindTask(NULL), &port, sizeof port, TASKINFOTYPE_TRAPMSGPORT, TAG_DONE);
		NewGetTaskAttrs(FindTask(NULL), &check, sizeof check, TASKINFOTYPE_TRAPMSGPORT, TAG_DONE);
		logLine("%s: exceptions to the monitor's port $%08lx: set %ld, now $%08lx",
			(ULONG) m->name, (ULONG) port, set, (ULONG) check);
	} else {
		logLine("%s: no monitor: exceptions are not caught", (ULONG) m->name);
	}

	m->timerPort = CreateMsgPort();
	if (m->timerPort)
		m->timer = (struct timerequest *) CreateIORequest(m->timerPort, sizeof(struct timerequest));
	if (m->timer && OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_MICROHZ, &m->timer->tr_node, 0) == 0) {
		if (!TimerBase)
			TimerBase = (struct Library *) m->timer->tr_node.io_Device;
	} else if (m->timer) {
		DeleteIORequest(&m->timer->tr_node);
		m->timer = NULL;
	}

	if (selfTest)
		runSelfTest(m);

	for (;;) {
		waitWake(m);
		ObtainSemaphore(&lock);
		/* Here no call is running (a finished one may be left that the
		 * 68k side, gone when quitting, would have collected) */
		if (m->quit) {
			ReleaseSemaphore(&lock);
			break;
		}
		depth = m->start;
		m->start = 0;
		ReleaseSemaphore(&lock);
		if (depth)
			runOnCardStack(m, depth);
	}

	if (m->timer) {
		CloseDevice(&m->timer->tr_node);
		DeleteIORequest(&m->timer->tr_node);
	}
	if (m->timerPort)
		DeleteMsgPort(m->timerPort);
	if (m->jit) {
		FreeVec((APTR) m->jit->cacheBase);
		FreeVec(m->jit);
		m->jit = NULL;
	}
	/* The process ends in Forbid: wos_close may free the mirror and the
	 * library its code once "exited" is set. */
	Forbid();
	m->exited = 1;
}

static struct mirror *createMirror(ULONG task, ULONG stack, ULONG stackSize) {
	struct mirror *m;
	char taskName[32];
	UBYTE *taskPPC;
	int i, n;

	if (stackSize < TASKPPC_SIZE + 65536 || !inCard(stack, stackSize)) {
		logLine("RunPPC: the PPC stack $%08lx (%ld bytes) is not in the card's memory or too small", stack, stackSize);
		return NULL;
	}
	m = AllocVec(sizeof *m, MEMF_PUBLIC | MEMF_CLEAR);
	if (!m)
		return NULL;
	m->task68k = task;
	m->basePri = SysBase->ThisTask->tc_Node.ln_Pri;	/* the emulator's */
	m->taskPPC = stack;
	m->stackLow = stack + TASKPPC_SIZE;
	m->stackHigh = (stack + stackSize) & ~31UL;

	/* TaskPPC: a node named after the Amiga task, "_PPC" appended as
	 * WarpOS does; the 68k side cleared the block. */
	amigaString(taskName, amigaLong(task + 10), sizeof taskName);
	taskPPC = (UBYTE *) stack;
	for (n = 0; taskName[n]; n++)
		taskPPC[1720 + n] = taskName[n];
	memcpy(taskPPC + 1720 + n, "_PPC", 5);
	taskPPC[8] = NT_PPCTASK;
	*(ULONG *) (taskPPC + 10) = stack + 1720;
	*(ULONG *) (taskPPC + 58) = m->stackLow;	/* tc_SPLower */
	*(ULONG *) (taskPPC + 62) = m->stackHigh;	/* tc_SPUpper */
	*(ULONG *) (taskPPC + 92) = m->stackHigh - m->stackLow; /* TASKPPC_STACKSIZE */
	taskPPC[15] = 2;				/* tc_State: TS_RUN */
	*(ULONG *) (taskPPC + 18) = 0xffff;		/* tc_SigAlloc: exec's system signals */
	*(ULONG *) (taskPPC + 22) = 0;			/* tc_SigWait */
	*(ULONG *) (taskPPC + 26) = 0;			/* tc_SigRecvd */

	strcpy(m->name, "ppcnative: ");
	for (i = 0, n = strlen(m->name); taskName[i] && n < (int) sizeof m->name - 1; i++)
		m->name[n++] = taskName[i];
	m->name[n] = 0;

	/* The emulator's priority: the PPC code and the emulated Amiga share the
	 * CPU, as the card's PPC and the 68k did. */
	m->proc = CreateNewProcTags(
		NP_Entry, (ULONG) mirrorMain,
		NP_CodeType, CODETYPE_PPC,
		NP_Name, (ULONG) m->name,
		NP_StackSize, 65536,
		NP_UserData, (ULONG) m,
		NP_Priority, m->basePri,
		TAG_DONE);
	if (!m->proc) {
		logLine("RunPPC: could not start a host process for task \"%s\"", (ULONG) taskName);
		FreeVec(m);
		return NULL;
	}
	m->next = mirrors;
	mirrors = m;
	logLine("PPC task for \"%s\": stack $%08lx-$%08lx", (ULONG) taskName, m->stackLow, m->stackHigh - 1);
	return m;
}

/* ---- Running PPC code --------------------------------------------------- */

/* PPCArgs registers d0-d7/a0-a6 to the PPC's, as WarpOS maps them
 * (SonnetAmiga ppcfunctions.p): a4 = r2 (TOC), d0 = r3, d1 = r4, a0 = r5,
 * a1 = r6, d2-d7 = r22-r27, a2 = r28, a3 = r29, a5 = r30, a6 = r31;
 * PPF_LINEAR puts d2-d7 into r5-r10 instead. fp0-fp7 = f1-f8. */
static void toPPC(struct wosRegs *r, const ULONG *pp) {
	const ULONG *R = pp + PP_REGS / 4;
	int i;

	memset(r, 0, sizeof *r);
	r->gpr[2] = R[12];
	r->gpr[3] = R[0];
	r->gpr[4] = R[1];
	r->gpr[5] = R[8];
	r->gpr[6] = R[9];
	for (i = 0; i < 6; i++)
		r->gpr[22 + i] = R[2 + i];
	r->gpr[28] = R[10];
	r->gpr[29] = R[11];
	r->gpr[30] = R[13];
	r->gpr[31] = R[14];
	if (pp[PP_FLAGS / 4] & PPF_LINEAR)
		for (i = 0; i < 6; i++)
			r->gpr[5 + i] = R[2 + i];
	memcpy(&r->fpr[1], pp + PP_FREGS / 4, 8 * 8);
}

static void fromPPC(ULONG *pp, const struct wosRegs *r) {
	ULONG *R = pp + PP_REGS / 4;
	int i;

	R[12] = r->gpr[2];
	R[0] = r->gpr[3];
	R[1] = r->gpr[4];
	R[8] = r->gpr[5];
	R[9] = r->gpr[6];
	for (i = 0; i < 6; i++)
		R[2 + i] = (pp[PP_FLAGS / 4] & PPF_LINEAR) ? r->gpr[5 + i] : r->gpr[22 + i];
	R[10] = r->gpr[28];
	R[11] = r->gpr[29];
	R[13] = r->gpr[30];
	R[14] = r->gpr[31];
	memcpy(pp + PP_FREGS / 4, &r->fpr[1], 8 * 8);
}

/* Runs calls[depth] on the mirror's process, which is on the card stack
 * (runOnCardStack, or nested inside PPC code): the PPC code gets a frame
 * below the current one, leaving room for ppcn_enter's own. */
static void record(struct mirror *m, int kind, int index, ULONG a, ULONG b, ULONG c) {
	struct recent *r = &m->recent[m->recentCount++ % RECENT];
	r->kind = kind;
	r->depth = m->depth;
	r->index = index;
	r->a = a;
	r->b = b;
	r->c = c;
}

/* A library's name from its base (any Amiga memory), for the log. */
static ULONG flipHelper;	/* powerpc.library's ppcn_flip (WOS_SETFLIP), 0: older */

static const char *libName(char *buffer, int size, ULONG base) {
	ULONG name;
	buffer[0] = 0;
	if (base && base == flipHelper) {
		strncpy(buffer, "flip (unlock, flip, lock)", size - 1);
		buffer[size - 1] = 0;
		return buffer;
	}
	if (base && !(base & 1) && (name = amigaLong(base + 10)))
		amigaString(buffer, name, size);
	if (!buffer[0]) {
		buffer[0] = '?';
		buffer[1] = 0;
	}
	return buffer;
}

static void runCall(struct mirror *m, int depth) {
	struct call *c = &m->calls[depth];
	ULONG pp[PP_SIZE / 4], code, sp, stackArgs, stackSize, mask, task;
	struct wosRegs r;

	amigaRead(pp, c->args, PP_SIZE);
	code = pp[PP_CODE / 4] + pp[PP_OFFSET / 4];
	if (pp[PP_OFFSET / 4])
		code = amigaLong(code + 2); /* a PPC library: the JMP's address */

	sp = (ULONG) __builtin_frame_address(0) - 1024;
	stackArgs = pp[PP_STACK / 4];
	stackSize = pp[PP_STACKSIZE / 4];
	if (stackArgs && stackSize && stackSize < 65536) {
		/* as WarpOS: the arguments 24 bytes into the new frame */
		sp = (sp - ((stackSize + 3) & ~3UL) - 24) & ~31UL;
		amigaRead((void *) (sp + 24), stackArgs, (stackSize + 3) & ~3UL);
	} else {
		sp = (sp - 68) & ~31UL;
	}
	*(ULONG *) sp = 0; /* end of the frame chain */

	if (!engineB && !inCard(code, 4))
		logLine("RunPPC: the code ($%08lx) is not in the card's memory: it cannot run", code);

	record(m, REC_RUNPPC, 0, code, 0, 0);
	if (m->traced < TRACE_CALLS) {
		m->traced++;
		logLine("%s: RunPPC code $%08lx (depth %ld)", (ULONG) m->name, code, (LONG) depth);
	}
	if (engineB ? code != 0 : code && inCard(code, 4)) {
		struct wosRegs *outer = m->active;
		ULONG outerCode = m->activeCode, crashed = 1, entry = code;
		struct jit *j = engineB ? mirrorJit(m) : NULL;
		jaddr outerAbort = 0;
		int outerReturns = 0;
		uint32_t outerR2 = 0;

		if (!outer && m->statReports < 40)
			statStart(m);
		if (!outer)
			watchCount = 0;	/* memory check: a new program */
		toPPC(&r, pp);
		/* The emulator wrote the code as data: make the PPC see it (engine
		 * B reads it as data and needs nothing). */
		if (!engineB)
			ppcn_flush_card();
		if (j && !outer && m->jitCodeGeneration != codeGeneration) {
			/* PowerUP objects were loaded or unloaded: their memory may
			 * hold other code now */
			jit_flush(j);
			m->jitCodeGeneration = codeGeneration;
		}
		if (j) {
			outerAbort = j->abortSPAt;
			outerReturns = j->returnDepth;
			j->abortSPAt = (jaddr) &r.hostSP;
			/* r2 stays the EmulHandle; the PPC code's r2 is in the slot. */
			outerR2 = jit_get_r2(j);
			jit_set_r2(j, r.gpr[2]);
			r.gpr[2] = (ULONG) m->emulHandle;
			entry = jit_translate(j, code);
			if (!entry)
				logLine("%s: engine B cannot translate the RunPPC code at $%08lx: %s ($%08lx)",
					(ULONG) m->name, code, (ULONG) j->error, j->errorAddress);
		} else if (engineB) {
			entry = 0;
		}
		m->active = &r;
		if (!outer)
			startTicker();	/* RTG refresh while PPC code runs (after m->active) */
		m->activeCode = code;
		if (entry)
			crashed = ppcn_enter(&r, entry, sp);
		if (j) {
			r.gpr[2] = jit_get_r2(j);
			jit_set_r2(j, outerR2);
			j->abortSPAt = outerAbort;
			j->returnDepth = outerReturns;
		}
		m->active = outer;
		m->activeCode = outerCode;
		if (!outer && keptCount) {
			if (!crashed && !m->quit)
				flushKept(m);
			else
				keptCount = 0;	/* the 68k side may be gone */
		}
		if (!outer) {
			speedReport(m, 1);
			m->statActive = 0;
		}
		if (crashed == 1) {
			m->aborting = 0;
			m->recovered++;
			c->status = PPERR_MISCERR;
			logLine("%s: back from the crashed PPC code", (ULONG) m->name);
		} else if (crashed == 2) {
			/* DeleteTaskPPC of itself: ended, registers as at the start */
			c->status = PPERR_SUCCESS;
		} else {
			fromPPC(pp, &r);
			amigaWrite(c->args + PP_REGS, pp + PP_REGS / 4, PP_SIZE - PP_REGS);
			c->status = PPERR_SUCCESS;
		}
	} else {
		c->status = PPERR_MISCERR;
	}

	ObtainSemaphore(&lock);
	c->state = CALL_FINISHED;
	mask = c->mask;
	task = m->task68k;
	ReleaseSemaphore(&lock);
	if (uni_signal && !m->quit)	/* quit: the 68k side is gone */
		uni_signal(task, mask);
}

/* Run68K: the waiting 68k task does the call; meanwhile a RunPPC that the
 * 68k code makes runs here, nested. */
static void logTags(struct mirror *m, ULONG tags) {
	int n;
	for (n = 0; tags && n < 16; n++, tags += 8) {
		ULONG tag = amigaLong(tags), data = amigaLong(tags + 4);
		if (tag == 0)		/* TAG_DONE */
			break;
		if (tag == 2) {		/* TAG_MORE */
			tags = data - 8;
			continue;
		}
		logLine("%s:   tag $%08lx = $%08lx", (ULONG) m->name, tag, data);
	}
}

static ULONG run68KOnce(struct mirror *m, ULONG args);

#define LBMI_BASEADDRESS 0x84001007

/* One extra cybergraphics call of our own through the PPCArgs (the caller
 * saves and restores them): UnLockBitMap(handle), or LockBitMapTagList
 * (bitmap, LBMI_BASEADDRESS) with the tags in the FP register area (card
 * memory, which the 68k side reads). Returns d0; *base the address. */
static ULONG cgxCall(struct mirror *m, ULONG args, ULONG cgx, LONG lvo, ULONG a0, ULONG *base) {
	ULONG *regs = (ULONG *) (args + PP_REGS), *tags = (ULONG *) (args + PP_FREGS);
	memset((void *) args, 0, PP_SIZE);
	*(ULONG *) (args + PP_CODE) = cgx;
	*(LONG *) (args + PP_OFFSET) = lvo;
	regs[8] = a0;
	regs[14] = cgx;		/* a6: the 68k side takes it from the registers */
	if (lvo == -168) {
		tags[0] = LBMI_BASEADDRESS;
		tags[1] = (ULONG) &tags[4];
		tags[2] = 0;		/* TAG_DONE */
		tags[4] = 0;
		regs[9] = (ULONG) tags;
	}
	if (run68KOnce(m, args) != PPERR_SUCCESS)
		return 0;
	if (base)
		*base = tags[4];
	return regs[0];
}

/* PPCNative/KeepFreed = ON (diagnostic): FreeVec/FreeMem by Run68K from
 * PPC code are kept until its RunPPC ends, so memory it frees but still
 * reads (a table, "PowerUp"'s green specks?) is not reused meanwhile. */
#define KEPT_MAX 4096
static int keepFreed, keepFlushing;
static struct { ULONG base, a1, d0; LONG lvo; } kept[KEPT_MAX];
static ULONG call68K(struct mirror *m, ULONG base, LONG lvo, ULONG d0, ULONG d1, ULONG a0, ULONG a1);

static void flushKept(struct mirror *m) {
	int i, n = keptCount;
	keepFlushing = 1;
	for (i = 0; i < n; i++)
		call68K(m, kept[i].base, kept[i].lvo, kept[i].d0, 0, 0, kept[i].a1);
	keptCount = 0;
	keepFlushing = 0;
	if (n)
		logLine("%s: PPCNative/KeepFreed: %ld frees done at the end of the RunPPC", (ULONG) m->name, (LONG) n);
}

/* At most 50 display flips a second (ScrollVPort, ChangeVPBitMap,
 * ChangeScreenBuffer with the bitmap locked): one that comes sooner first
 * sleeps the rest of the 20 ms. "PowerUp" drew 100-160 frames a second,
 * each with three Run68K (unlock, ScrollVPort, lock), which kept the
 * emulator so busy that the sound broke up; the display shows 50 anyway.
 * The demo times itself with GetSysTimePPC, so it runs as fast as before.
 * PPCNative/FrameLimit = OFF: no limit. */
static int frameLimitOff;

static void flipPace(struct mirror *m) {
	struct timeval now;
	LONG since;
	if (frameLimitOff || !m->timer || !TimerBase)
		return;
	GetSysTime(&now);
	since = (LONG) (now.tv_secs - m->lastFlip.tv_secs) * 1000000
		+ (LONG) now.tv_micro - (LONG) m->lastFlip.tv_micro;
	if (since >= 0 && since < 19000) {
		m->timer->tr_node.io_Command = TR_ADDREQUEST;
		m->timer->tr_time.tv_secs = 0;
		m->timer->tr_time.tv_micro = 20000 - since;
		DoIO(&m->timer->tr_node);
		m->flipWaits++;
		GetSysTime(&now);
	}
	m->lastFlip = now;
}

/* The flip of run68K below in one Run68K: powerpc.library's ppcn_flip
 * unlocks, flips and locks again on the 68k side (each round trip costs
 * the emulator a task switch and the PPC a wait). 0 if it cannot (more
 * than PPCN_FLIP_MAX bitmaps, a nested lock): then the three calls. */
static ULONG flipOnce(struct mirror *m, ULONG args, const char *lib, LONG lvo, ULONG *result) {
	ULONG *b = (ULONG *) (args + PP_FREGS), fregs[16], code, offset;
	int i, n = 0, slot[PPCN_FLIP_MAX];
	static int told;

	for (i = 0; i < 4; i++)
		if (m->locks[i].bitmap) {
			if (n == PPCN_FLIP_MAX || m->locks[i].count > 1)
				return 0;
			slot[n++] = i;
		}
	code = *(ULONG *) (args + PP_CODE);
	offset = *(ULONG *) (args + PP_OFFSET);
	memcpy(fregs, b, sizeof fregs);
	b[PPCN_FLIP_FUNC] = code + offset;
	b[PPCN_FLIP_COUNT] = n;
	for (i = 0; i < n; i++) {
		ULONG *l = b + PPCN_FLIP_LOCKS + 4 * i;
		l[0] = m->locks[slot[i]].count > 0 ? m->locks[slot[i]].real : 0;
		l[1] = m->locks[slot[i]].bitmap;
		l[2] = 0;
		l[3] = m->locks[slot[i]].cgx;
	}
	*(ULONG *) (args + PP_CODE) = flipHelper;
	*(ULONG *) (args + PP_OFFSET) = 0;
	*result = run68KOnce(m, args);
	*(ULONG *) (args + PP_CODE) = code;
	*(ULONG *) (args + PP_OFFSET) = offset;
	for (i = 0; i < n; i++) {
		ULONG *l = b + PPCN_FLIP_LOCKS + 4 * i;
		int k = slot[i];
		if (!told) {
			told = 1;
			logLine("%s: %s %ld with bitmap $%08lx locked: unlocked, run and locked again in one Run68K (address $%08lx, was $%08lx)",
				(ULONG) m->name, (ULONG) lib, lvo, m->locks[k].bitmap, l[2], m->locks[k].base);
		} else if (l[0] && l[2] != m->locks[k].base)
			logLine("%s: bitmap $%08lx moved when locked again: $%08lx, was $%08lx (the PPC code still uses the old one)",
				(ULONG) m->name, m->locks[k].bitmap, l[2], m->locks[k].base);
		if (l[0]) {
			m->locks[k].real = l[0];
			m->locks[k].count = 1;
		} else {
			m->locks[k].bitmap = 0;
			m->locks[k].count = 0;
		}
	}
	memcpy(b, fregs, sizeof fregs);
	return 1;
}

/* Run68K, with CyberGraphX's lock semantics for PPC code:
 * - LockBitMapTagList (-168) of a bitmap already locked does not nest
 *   there: one UnLockBitMap (-174) frees it ("PowerUp" locks its screen
 *   twice and unlocks once; FreeBitMap then never returned). An
 *   UnLockBitMap frees every lock of that handle.
 * - A bitmap stays locked while the display moves: here ScrollVPort with
 *   the screen's bitmap locked never returns (BMTest SCROLL), and "PowerUp"
 *   scrolls between 3 buffers of its locked screen every frame. So
 *   ScrollVPort, ChangeVPBitMap and ChangeScreenBuffer run with the
 *   locks released, which are then taken again (the address is checked). */
static ULONG run68K(struct mirror *m, ULONG args) {
	LONG lvo = *(LONG *) (args + PP_OFFSET);
	ULONG *regs = (ULONG *) (args + PP_REGS), saved[15], result;
	char lib[32];
	int i, held = 0;

	if (keepFreed && !keepFlushing && m->active && (lvo == -690 || lvo == -210)
	    && keptCount < KEPT_MAX && regs[9]
	    && !strcmp(libName(lib, sizeof lib, *(ULONG *) (args + PP_CODE)), "exec.library")) {
		kept[keptCount].base = *(ULONG *) (args + PP_CODE);
		kept[keptCount].lvo = lvo;
		kept[keptCount].a1 = regs[9];
		kept[keptCount].d0 = regs[0];
		keptCount++;
		return PPERR_SUCCESS;
	}

	for (i = 0; i < 4; i++)
		held += m->locks[i].count;
	if (lvo == -168 || lvo == -174) {
		if (strcmp(libName(lib, sizeof lib, *(ULONG *) (args + PP_CODE)), "cybergraphics.library"))
			return run68KOnce(m, args);
	} else if (held && (lvo == -588 || lvo == -942 || lvo == -780)) {
		libName(lib, sizeof lib, *(ULONG *) (args + PP_CODE));
		if (!strcmp(lib, lvo == -780 ? "intuition.library" : "graphics.library")) {
			UBYTE copy[PP_SIZE], after[PP_SIZE];
			static int told;
			flipPace(m);
			if (flipHelper && flipOnce(m, args, lib, lvo, &result))
				return result;
			memcpy(copy, (void *) args, PP_SIZE);
			for (i = 0; i < 4; i++)
				while (m->locks[i].count > 0) {
					cgxCall(m, args, m->locks[i].cgx, -174, m->locks[i].real, NULL);
					m->locks[i].count--;
				}
			memcpy((void *) args, copy, PP_SIZE);
			result = run68KOnce(m, args);
			memcpy(after, (void *) args, PP_SIZE);
			for (i = 0; i < 4; i++)
				if (m->locks[i].bitmap) {
					ULONG base = 0, real = cgxCall(m, args, m->locks[i].cgx, -168, m->locks[i].bitmap, &base);
					if (!told) {
						told = 1;
						logLine("%s: %s %ld with bitmap $%08lx locked: run unlocked, then locked again (address $%08lx, was $%08lx)",
							(ULONG) m->name, (ULONG) lib, lvo, m->locks[i].bitmap, base, m->locks[i].base);
					} else if (base != m->locks[i].base)
						logLine("%s: bitmap $%08lx moved when locked again: $%08lx, was $%08lx (the PPC code still uses the old one)",
							(ULONG) m->name, m->locks[i].bitmap, base, m->locks[i].base);
					if (real) {
						m->locks[i].real = real;
						m->locks[i].count = 1;
					} else {
						m->locks[i].bitmap = 0;
					}
				}
			memcpy((void *) args, after, PP_SIZE);
			return result;
		}
		return run68KOnce(m, args);
	} else
		return run68KOnce(m, args);

	memcpy(saved, regs, sizeof saved);
	if (lvo == -174) {
		for (i = 0; i < 4; i++)
			if (m->locks[i].bitmap && m->locks[i].handle == saved[8]) {	/* a0 */
				UBYTE copy[PP_SIZE];
				memcpy(copy, (void *) args, PP_SIZE);
				while (m->locks[i].count > 0) {
					cgxCall(m, args, m->locks[i].cgx, -174, m->locks[i].real, NULL);
					m->locks[i].count--;
				}
				memcpy((void *) args, copy, PP_SIZE);
				m->locks[i].bitmap = 0;
				return PPERR_SUCCESS;
			}
		return run68KOnce(m, args);
	}
	result = run68KOnce(m, args);
	if (result != PPERR_SUCCESS || !regs[0])
		return result;
	for (i = 0; i < 4; i++)
		if (m->locks[i].bitmap && m->locks[i].handle == regs[0]) {
			if (m->locks[i].count++ == 1)
				logLine("%s: locks bitmap $%08lx again: one UnLockBitMap will free both (as with CyberGraphX)", (ULONG) m->name, saved[8]);
			return result;
		}
	for (i = 0; i < 4; i++)
		if (!m->locks[i].bitmap) {
			ULONG tags = saved[9], n;
			m->locks[i].handle = m->locks[i].real = regs[0];
			m->locks[i].bitmap = saved[8];
			m->locks[i].cgx = *(ULONG *) (args + PP_CODE);
			m->locks[i].count = 1;
			m->locks[i].base = 0;
			for (n = 0; tags && n < 16; n++, tags += 8)	/* the address it got */
				if (amigaLong(tags) == LBMI_BASEADDRESS) {
					m->locks[i].base = amigaLong(amigaLong(tags + 4));
					break;
				} else if (!amigaLong(tags))
					break;
			break;
		}
	return result;
}

/* Memory check (diagnostic, PPCNative/MemCheck = ON): the AllocVec/AllocMem blocks PPC code got
 * through Run68K, and its dos Reads: a Read that is not inside one live
 * block, or a new block overlapping a live one, is logged; Reads of 64 KB
 * or more are logged with their block. (PowerUp drew green specks: a
 * texture read over a table still in use?) */
#define WATCH_BLOCKS 1024
static struct { ULONG addr, size; } watchBlock[WATCH_BLOCKS];

static int watchFind(ULONG addr) {
	int i;
	for (i = 0; i < watchCount; i++)
		if (addr >= watchBlock[i].addr && addr - watchBlock[i].addr < watchBlock[i].size)
			return i;
	return -1;
}

static void memWatch(struct mirror *m, ULONG base, LONG lvo, const ULONG *in, const ULONG *out) {
	char lib[32];
	int i;
	if (!memCheck)
		return;
	if (lvo != -684 && lvo != -198 && lvo != -690 && lvo != -210 && lvo != -42)
		return;
	libName(lib, sizeof lib, base);
	if (!strcmp(lib, "exec.library")) {
		if ((lvo == -684 || lvo == -198) && out[0]) {
			ULONG a = out[0], n = in[0];
			for (i = 0; i < watchCount; i++)
				if (a < watchBlock[i].addr + watchBlock[i].size && watchBlock[i].addr < a + n)
					logLine("%s: memory check: %s gave $%08lx-$%08lx, overlapping the live block $%08lx-$%08lx",
						(ULONG) m->name, (ULONG) (lvo == -684 ? "AllocVec" : "AllocMem"), a, a + n,
						watchBlock[i].addr, watchBlock[i].addr + watchBlock[i].size);
			if (watchCount < WATCH_BLOCKS) {
				watchBlock[watchCount].addr = a;
				watchBlock[watchCount].size = n;
				watchCount++;
			}
		} else if (lvo == -690 || lvo == -210) {
			ULONG a = in[9];	/* a1 */
			for (i = 0; i < watchCount; i++)
				if (watchBlock[i].addr == a) {
					watchBlock[i] = watchBlock[--watchCount];
					break;
				}
		}
	} else if (!strcmp(lib, "dos.library") && lvo == -42) {
		ULONG buf = in[2], len = in[3], got = out[0];
		int k = watchFind(buf);
		if (k < 0 || buf + len > watchBlock[k].addr + watchBlock[k].size)
			logLine("%s: memory check: Read of %ld bytes (got %ld) to $%08lx-$%08lx is not inside one live block%s",
				(ULONG) m->name, len, got, buf, buf + len,
				(ULONG) (k < 0 ? " (none at its start)" : ""));
		else if (len >= 65536)
			logLine("%s: memory check: Read of %ld bytes (got %ld) to $%08lx, block $%08lx-$%08lx",
				(ULONG) m->name, len, got, buf, watchBlock[k].addr, watchBlock[k].addr + watchBlock[k].size);
	}
}

static ULONG run68KOnce(struct mirror *m, ULONG args) {
	ULONG watchIn[15], watchBase = *(ULONG *) (args + PP_CODE);
	LONG watchLvo = *(LONG *) (args + PP_OFFSET);
	struct call *c;
	ULONG task, mask;
	int depth, traced = 0;
	unsigned long long tb0, prevIn68K;

	if (!inCard(args, PP_SIZE)) {
		logLine("Run68K: the PPCArgs ($%08lx) are not in the card's memory, where the 68k side reads them", args);
		return PPERR_MISCERR;
	}
	memcpy(watchIn, (void *) (args + PP_REGS), sizeof watchIn);
	record(m, REC_RUN68K, 0, *(ULONG *) (args + PP_CODE), *(ULONG *) (args + PP_OFFSET), *(ULONG *) (args + PP_REGS));
	m->waitBase = *(ULONG *) (args + PP_CODE);
	m->waitLvo = *(LONG *) (args + PP_OFFSET);
	{
		ULONG b = *(ULONG *) (args + PP_CODE);
		LONG o = *(LONG *) (args + PP_OFFSET);
		int i;
		for (i = 0; i < m->seenCount; i++)
			if (m->seenBase[i] == b && m->seenLvo[i] == o)
				break;
		if (i == m->seenCount && m->seenCount < 64) {
			m->seenBase[i] = b;
			m->seenLvo[i] = o;
			m->seenCalls[i] = 0;
			m->seenCount++;
		}
		/* a function called 40 times or less so far is logged also
		 * after TRACE_CALLS: the rare ones (opening, ending) */
		if ((i == 64 || ++m->seenCalls[i] <= 40) && m->traced >= TRACE_CALLS)
			m->traced = TRACE_CALLS - 1;
	}
	if (m->traced < TRACE_CALLS) {
		char lib[32];
		m->traced++;
		traced = 1;
		const ULONG *rg = (const ULONG *) (args + PP_REGS);
		logLine("%s: Run68K %s %ld (base $%08lx, d0 $%08lx d1 $%08lx d2 $%08lx d3 $%08lx a0 $%08lx a1 $%08lx)", (ULONG) m->name,
			(ULONG) libName(lib, sizeof lib, *(ULONG *) (args + PP_CODE)), (LONG) *(ULONG *) (args + PP_OFFSET),
			*(ULONG *) (args + PP_CODE), rg[0], rg[1], rg[2], rg[3], rg[8], rg[9]);
		{
			/* The name it asks for: OpenLibrary/OldOpenLibrary (a1),
			 * Open/Lock/LoadSeg/DeleteFile (d1) */
			LONG lvo = *(LONG *) (args + PP_OFFSET);
			ULONG at = 0;
			char text[80];
			if (!strcmp(lib, "exec.library") && (lvo == -552 || lvo == -408 || lvo == -498))
				at = rg[9];
			else if (!strcmp(lib, "dos.library") && (lvo == -30 || lvo == -84 || lvo == -150 || lvo == -72))
				at = rg[1];
			if (at) {
				amigaString(text, at, sizeof text);
				logLine("%s:   name \"%s\"", (ULONG) m->name, (ULONG) text);
			}
			/* Tag lists that decide a screen or bitmap */
			if (!strcmp(lib, "cybergraphics.library") && lvo == -60)
				logTags(m, rg[8]);		/* BestCModeIDTagList(a0) */
			else if (!strcmp(lib, "intuition.library") && lvo == -612)
				logTags(m, rg[9]);		/* OpenScreenTagList(a0, a1) */
		}
	}
	{
		/* LockBitMapTagList: it draws into the screen itself (the RTG
		 * refresh follows it closely). Not GetCyberMapAttr: programs ask
		 * it for a screen's depth too (Amelinium). */
		LONG lvo = *(LONG *) (args + PP_OFFSET);
		if (!m->rtgDirect && lvo == -168) {
			char lib[32];
			if (!strcmp(libName(lib, sizeof lib, *(ULONG *) (args + PP_CODE)), "cybergraphics.library")) {
				m->rtgDirect = 1;
				logLine("%s: draws into RTG bitmaps itself: the screen is refreshed 50 times a second while it runs", (ULONG) m->name);
			}
		}
		/* AllocBitMap: flag bits 16-23 mean nothing to graphics.library
		 * (bits 24-31 are the RTG pixel format with BMF_SPECIALFMT), and
		 * CyberGraphX ignored them, but this graphics.library refuses
		 * the call. The demo "PowerUp" passes $00050017. */
		if (lvo == -918) {
			ULONG *flags = (ULONG *) (args + PP_REGS) + 3;	/* d3 */
			if (*flags & 0x00ff0000) {
				char lib[32];
				if (!strcmp(libName(lib, sizeof lib, *(ULONG *) (args + PP_CODE)), "graphics.library")) {
					static int told;
					if (!told) {
						told = 1;
						logLine("%s: AllocBitMap flags $%08lx: bits 16-23 removed (graphics.library refuses them, CyberGraphX ignored them)", (ULONG) m->name, *flags);
					}
					*flags &= ~0x00ff0000;
				}
			}
		}
	}
	ObtainSemaphore(&lock);
	c = &m->calls[m->depth];
	c->req = args;
	c->handed = 0;
	c->done68k = 0;
	c->tbHanded = c->tbDone = 0;
	c->state = CALL_WAIT68K;
	task = m->task68k;
	mask = c->mask;
	ReleaseSemaphore(&lock);
	tb0 = timeBase();
	prevIn68K = m->tbIn68K;
	m->tbIn68K = tb0;
	if (uni_signal)
		uni_signal(task, mask);

	for (;;) {
		APTR r2;
		__asm__ volatile ("mr %0,2" : "=r" (r2));
		m->whereR2 = (ULONG) r2;
		m->where = 0x301;
		waitWakeInCode(m);
		m->where = 0x302;
		ObtainSemaphore(&lock);
		if (c->done68k) {
			c->state = CALL_RUNNING;
			ReleaseSemaphore(&lock);
			break;
		}
		depth = m->start;
		m->start = 0;
		ReleaseSemaphore(&lock);
		if (depth)
			runCall(m, depth);
	}
	if (traced)
		logLine("%s:   -> d0 $%08lx", (ULONG) m->name, *(ULONG *) (args + PP_REGS));
	memWatch(m, watchBase, watchLvo, watchIn, (const ULONG *) (args + PP_REGS));
	{
		unsigned long long tb1 = timeBase();
		ULONG base = *(ULONG *) (args + PP_CODE);
		LONG lvo = *(LONG *) (args + PP_OFFSET);
		struct r68stat *r = NULL;
		int i;
		m->tbWait68K += tb1 - tb0;
		m->tbIn68K = prevIn68K;
		for (i = 0; i < R68_STATS; i++)
			if (!m->r68[i].count || (m->r68[i].base == base && m->r68[i].lvo == lvo)) {
				r = &m->r68[i];
				break;
			}
		if (!r)
			r = &m->r68[R68_STATS - 1];	/* full: the last one collects the rest */
		if (!r->count) {
			r->base = base;
			r->lvo = lvo;
			r->minTotal = ~0ULL;
		}
		r->count++;
		if (c->tbHanded >= tb0 && c->tbDone >= c->tbHanded && tb1 >= c->tbDone) {
			r->pickup += c->tbHanded - tb0;
			r->exec += c->tbDone - c->tbHanded;
			r->back += tb1 - c->tbDone;
		} else {
			r->exec += tb1 - tb0;
		}
		if (tb1 - tb0 < r->minTotal)
			r->minTotal = tb1 - tb0;
		if (tb1 - tb0 > r->maxTotal)
			r->maxTotal = tb1 - tb0;
	}
	m->run68KCount++;
	statCheck(m);
	/* The 68k code may have loaded or changed PPC code. */
	if (!engineB)
		ppcn_flush_card();
	return PPERR_SUCCESS;
}

/* A 68k function for the PPC-side functions: d0, d1, a0, a1, a6 = base.
 * The PPCArgs are on this stack, which is in the card's memory. */
static ULONG call68K(struct mirror *m, ULONG base, LONG lvo, ULONG d0, ULONG d1, ULONG a0, ULONG a1) {
	ULONG pp[PP_SIZE / 4];

	memset(pp, 0, sizeof pp);
	pp[PP_CODE / 4] = base;
	pp[PP_OFFSET / 4] = (ULONG) lvo;
	pp[PP_REGS / 4 + 0] = d0;
	pp[PP_REGS / 4 + 1] = d1;
	pp[PP_REGS / 4 + 8] = a0;
	pp[PP_REGS / 4 + 9] = a1;
	pp[PP_REGS / 4 + 14] = base;
	if (run68K(m, (ULONG) pp) != PPERR_SUCCESS)
		return 0;
	return pp[PP_REGS / 4];
}

/* ---- Crashes ------------------------------------------------------------ */

static const char *exceptionName(ULONG type) {
	switch (type) {
	/* MorphOS gives the vector / $100 */
	case 2:     return "machine check";
	case 3:     return "data access (DSI)";
	case 4:     return "instruction access (ISI)";
	case 6:     return "alignment";
	case 7:     return "program (illegal instruction or trap)";
	case 8:     return "FPU unavailable";
	case 0x200: return "machine check";
	case 0x300: return "data access (DSI)";
	case 0x400: return "instruction access (ISI)";
	case 0x600: return "alignment";
	case 0x700: return "program (illegal instruction or trap)";
	case 0x800: return "FPU unavailable";
	case 0xd00: return "trace";
	case 0xf20: return "AltiVec unavailable";
	case 0x1300: return "breakpoint";
	}
	return "exception";
}

static void logTaskState(const char *when, struct Task *task) {
	ULONG state = 0, sigWait = 0, sigRecvd = 0;
	NewGetTaskAttrs(task, &state, sizeof state, TASKINFOTYPE_STATE, TAG_DONE);
	NewGetTaskAttrs(task, &sigWait, sizeof sigWait, TASKINFOTYPE_SIGWAIT, TAG_DONE);
	NewGetTaskAttrs(task, &sigRecvd, sizeof sigRecvd, TASKINFOTYPE_SIGRECVD, TAG_DONE);
	logLine("  %s: task state %ld, waits for $%08lx, received $%08lx", (ULONG) when, state, sigWait, sigRecvd);
}

/* The crashed task stays stopped: finish all its calls with
 * PPERR_MISCERR, so the waiting 68k task goes on, and leave it out of
 * everything from now on. */
static void abandon(struct mirror *m, struct Task *task) {
	ULONG masks = 0, task68k;
	int depth;

	if (lock.ss_Owner == task) {
		logLine("  %s: it holds ppcnative's lock: PPC code cannot run until MorphUAE is restarted", (ULONG) m->name);
		return;
	}
	ObtainSemaphore(&lock);
	m->dead = 1;
	for (depth = 1; depth <= m->depth; depth++) {
		struct call *c = &m->calls[depth];
		if (c->state != CALL_FINISHED) {
			c->state = CALL_FINISHED;
			c->status = PPERR_MISCERR;
		}
		masks |= c->mask;
	}
	task68k = m->task68k;
	ReleaseSemaphore(&lock);
	if (masks && uni_signal)
		uni_signal(task68k, masks);
	logLine("  %s: the task stays stopped (MorphOS's task list); its RunPPC returns PPERR_MISCERR, the next one gets a new PPC task",
		(ULONG) m->name);
}

/* What an Amiga address outside the card is: an exec memory region by
 * name (walking the emulated SysBase->MemList), or a known area. */
static void amigaRegion(char *out, int size, ULONG address) { /* size: 128 */
	ULONG sysBase = amigaLong(4), mh;
	int n;

	if (sysBase && !(sysBase & 1)) {
		mh = amigaLong(sysBase + 322); /* MemList.lh_Head */
		for (n = 0; n < 32 && mh && amigaLong(mh); n++, mh = amigaLong(mh)) {
			ULONG lower = amigaLong(mh + 20), upper = amigaLong(mh + 24);
			if (address >= lower && address < upper) {
				char name[40];
				ULONG attr = amigaLong(mh + 14) >> 16; /* mh_Attributes, UWORD */
				name[0] = 0;
				if (amigaLong(mh + 10))
					amigaString(name, amigaLong(mh + 10), sizeof name);
				NewRawDoFmt((CONST_STRPTR) "memory \"%.40s\" ($%08lx-$%08lx, %s)", RAWFMTFUNC_STRING, out, (ULONG) name, lower, upper - 1,
					(ULONG) (attr & 2 ? "chip" : attr & 4 ? "fast" : "other"));
				return;
			}
		}
	}
	if (address < 0x200000)
		NewRawDoFmt((CONST_STRPTR) "chip RAM area", RAWFMTFUNC_STRING, out);
	else if (address >= 0xbf0000 && address < 0xc00000)
		NewRawDoFmt((CONST_STRPTR) "CIA registers", RAWFMTFUNC_STRING, out);
	else if (address >= 0xc00000 && address < 0xdc0000)
		NewRawDoFmt((CONST_STRPTR) "slow (ranger) memory area", RAWFMTFUNC_STRING, out);
	else if (address >= 0xdff000 && address < 0xe00000)
		NewRawDoFmt((CONST_STRPTR) "custom chip registers", RAWFMTFUNC_STRING, out);
	else if (address >= 0xf80000 && address < 0x1000000)
		NewRawDoFmt((CONST_STRPTR) "Kickstart ROM", RAWFMTFUNC_STRING, out);
	else
		NewRawDoFmt((CONST_STRPTR) "address space (no memory region found)", RAWFMTFUNC_STRING, out);
}

static void handleTrap(struct TaskTrapMessage *msg) {
	struct Task *task = msg->Task;
	struct mirror *m, *ours = NULL;
	ULONG pc = 0, lr = 0, ctr = 0, gpr[32], frame, abortPC = (ULONG) ppcn_enter_abort;
	int i;

	/* The crashed task may hold the lock: do not wait for it. */
	if (AttemptSemaphore(&lock)) {
		for (m = mirrors; m; m = m->next)
			if (&m->proc->pr_Task == task)
				ours = m;
		ReleaseSemaphore(&lock);
	} else {
		m = (struct mirror *) task->tc_UserData;
		for (ours = mirrors; ours && ours != m; ours = ours->next)
			;
		if (ours && &ours->proc->pr_Task != task)
			ours = NULL;
		logLine("(the crashed task holds ppcnative's lock: other PPC tasks may stop)");
	}

	logLine("%s: PPC %s (type $%lx), DAR $%08lx, DSISR $%08lx (task $%08lx, trap message version %ld)",
		(ULONG) (ours ? ours->name : "not a ppcnative task"), (ULONG) exceptionName(msg->Type), msg->Type,
		msg->DAR, msg->DSISR, (ULONG) task, msg->Version);

	memset(gpr, 0, sizeof gpr);
	NewGetTaskAttrs(task, &pc, sizeof pc, TASKINFOTYPE_PPC_SRR0, TAG_DONE);
	logLine("  PC $%08lx", pc);
	NewGetTaskAttrs(task, &lr, sizeof lr, TASKINFOTYPE_PPC_LR, TAG_DONE);
	NewGetTaskAttrs(task, &ctr, sizeof ctr, TASKINFOTYPE_PPC_CTR, TAG_DONE);
	NewGetTaskAttrs(task, gpr, sizeof gpr, TASKINFOTYPE_PPC_GPR,
		TASKINFOTAG_REGSTART, 0, TASKINFOTAG_REGCOUNT, 32, TAG_DONE);
	if (ours && ours->jit && pc >= ours->jit->cacheBase && pc < ours->jit->cacheBase + ours->jit->cacheSize) {
		jaddr block = jit_guest_for_host(ours->jit, pc);
		if (block)
			logLine("  PC is in engine B's translation of the PPC code at $%08lx (RunPPC code + $%lx)",
				block, block - ours->activeCode);
		else
			logLine("  PC is in engine B's own code (dispatcher)");
	} else if (ours && ours->activeCode && inCard(pc, 4))
		logLine("  PC is in the card's memory: RunPPC code $%08lx %s $%lx", ours->activeCode,
			(ULONG) (pc >= ours->activeCode ? "+" : "-"), pc >= ours->activeCode ? pc - ours->activeCode : ours->activeCode - pc);
	else if (!inCard(pc, 4))
		logLine("  PC is outside the card's memory: in the host (a WarpOS function of ppcnative.library, or MorphOS)");
	if (engineB && msg->DAR < 0x10000 && (msg->Type == 3 || msg->Type == 0x300)) {
		logLine("  DAR is in the host's page 0: engine B's address for Amiga memory that is not RAM"
			" (custom chips, CIA, or nothing): the PPC code accessed $xxxx%04lx of such a page", msg->DAR);
	} else if (!inCard(msg->DAR, 1) && (msg->Type == 3 || msg->Type == 0x300)) {
		char where[128];
		amigaRegion(where, sizeof where, msg->DAR);
		logLine("  DAR is outside the card's memory, in the Amiga's %s: PPC code can only reach the card's memory for now", (ULONG) where);
	}
	logLine("  LR $%08lx  CTR $%08lx", lr, ctr);
	for (i = 0; i < 32; i += 4)
		logLine("  r%-2ld $%08lx  r%-2ld $%08lx  r%-2ld $%08lx  r%-2ld $%08lx",
			(LONG) i, gpr[i], (LONG) i + 1, gpr[i + 1], (LONG) i + 2, gpr[i + 2], (LONG) i + 3, gpr[i + 3]);
	/* The stack's frames: WarpOS code saves LR at 8 in its caller's frame,
	 * SysV code at 4. */
	frame = gpr[1];
	for (i = 0; i < 10 && frame && inCard(frame, 12); i++) {
		ULONG next = *(ULONG *) frame;
		if (!next || !inCard(next, 12) || next <= frame)
			break;
		logLine("  frame $%08lx: return $%08lx (WarpOS) / $%08lx (SysV)", next, *(ULONG *) (next + 8), *(ULONG *) (next + 4));
		frame = next;
	}

	/* MorphOS cannot restart a task stopped by an exception (exec
	 * autodocs: "disabled until it's restarted", with no way given);
	 * changing its registers and replying to the trap message froze all
	 * of MorphOS once. So the task is left alone, unreplied. */
	if (ours) {
		abandon(ours, task);
	} else {
		logLine("  not a PPC task of ppcnative: left stopped");
	}
}

/* Once a second: a Run68K that has not returned after 2 s is logged (at 2,
 * 10 and 60 s), so a hang shows in the log even if the machine freezes
 * later. */
static void watchRun68K(void) {
	struct mirror *m;
	if (!AttemptSemaphore(&lock))
		return;
	for (m = mirrors; m; m = m->next) {
		if (m->where != 0x301 || m->quit || m->dead || m->watchCount != m->run68KCount) {
			m->watchCount = m->run68KCount;
			m->watchSeconds = 0;
			continue;
		}
		m->watchSeconds++;
		if (m->watchSeconds == 2 || m->watchSeconds == 10 || m->watchSeconds == 60) {
			char lib[32];
			logLine("%s: Run68K %s %ld has not returned after %ld s (the 68k side is still in it)",
				(ULONG) m->name, (ULONG) libName(lib, sizeof lib, m->waitBase), m->waitLvo,
				m->watchSeconds);
		}
	}
	ReleaseSemaphore(&lock);
}

static void monitorMain(void) {
	struct MsgPort *port = CreateMsgPort();
	struct MsgPort *timerPort = CreateMsgPort();
	struct timerequest *timer = NULL;
	struct Message *msg;
	ULONG signals, timerMask = 0;

	if (timerPort) {
		timer = (struct timerequest *) CreateIORequest(timerPort, sizeof(struct timerequest));
		if (timer && OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_VBLANK, &timer->tr_node, 0) != 0) {
			DeleteIORequest(&timer->tr_node);
			timer = NULL;
		}
		if (timer) {
			timerMask = 1UL << timerPort->mp_SigBit;
			timer->tr_node.io_Command = TR_ADDREQUEST;
			timer->tr_time.tv_secs = 1;
			timer->tr_time.tv_micro = 0;
			SendIO(&timer->tr_node);
		}
	}
	if (port) {
		logLine("ppcnative monitor: running, trap port $%08lx", (ULONG) port);
		trapPort = port;
		for (;;) {
			signals = Wait((1UL << port->mp_SigBit) | timerMask | SIGBREAKF_CTRL_C);
			while ((msg = GetMsg(port)))
				handleTrap((struct TaskTrapMessage *) msg);
			if (timer && (signals & timerMask) && CheckIO(&timer->tr_node)) {
				WaitIO(&timer->tr_node);
				watchRun68K();
				timer->tr_node.io_Command = TR_ADDREQUEST;
				timer->tr_time.tv_secs = 1;
				timer->tr_time.tv_micro = 0;
				SendIO(&timer->tr_node);
			}
			if (signals & SIGBREAKF_CTRL_C)
				break;
		}
		trapPort = NULL;
		DeleteMsgPort(port);
	}
	if (timer) {
		if (!CheckIO(&timer->tr_node))
			AbortIO(&timer->tr_node);
		WaitIO(&timer->tr_node);
		CloseDevice(&timer->tr_node);
		DeleteIORequest(&timer->tr_node);
	}
	if (timerPort)
		DeleteMsgPort(timerPort);
	Forbid();
	monitorExited = 1;
}

/* Started with the first mirror; its port must exist before a mirror
 * starts. */
static int monitorOff;	/* PPCNative/Monitor = OFF: MorphOS's own crash requester */

static void startMonitor(void) {
	int tries;

	if (monitorProc || monitorOff)
		return;
	monitorExited = 0;
	monitorProc = CreateNewProcTags(
		NP_Entry, (ULONG) monitorMain,
		NP_CodeType, CODETYPE_PPC,
		NP_Name, (ULONG) "ppcnative monitor",
		NP_StackSize, 32768,
		NP_Priority, 1,
		TAG_DONE);
	for (tries = 0; monitorProc && !trapPort && !monitorExited && tries < 100; tries++)
		Delay(1);
	if (!trapPort)
		logLine("ppcnative monitor did not start: crashes in PPC code will not be caught");
}

static void stopMonitor(void) {
	int tries;

	if (!monitorProc)
		return;
	Signal(&monitorProc->pr_Task, SIGBREAKF_CTRL_C);
	for (tries = 0; !monitorExited && tries < 100; tries++)
		Delay(1);
	monitorProc = NULL;
}

/* ---- Operations from the 68k side (MorphUAE's process) ------------------ */

void wos_init(void) {
	char value[8];

	if (!lockReady) {
		InitSemaphore(&lock);
		lockReady = 1;
	}
	engineB = !(GetVar((CONST_STRPTR) "PPCNative/Engine", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'A' || value[0] == 'a'));
	logLine("PPC code runs %s", (ULONG) (engineB ? "translated (engine B: all Amiga memory)"
		: "natively (engine A, PPCNative/Engine = A: card memory only)"));
	if (!engineB)
		logLine("engine A: WarpOS code changes r2, and MorphOS (3.22 at least) stops a task it interrupts"
			" with r2 not its EmulHandle: expect PPC tasks to hang");
	monitorOff = GetVar((CONST_STRPTR) "PPCNative/Monitor", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'O' || value[0] == 'o') && (value[1] == 'F' || value[1] == 'f');
	if (monitorOff)
		logLine("PPCNative/Monitor = OFF: no crash monitor, PPC exceptions go to MorphOS's requester");
	selfTest = GetVar((CONST_STRPTR) "PPCNative/SelfTest", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'O' || value[0] == 'o') && (value[1] == 'N' || value[1] == 'n');
	if (selfTest)
		logLine("PPCNative/SelfTest = ON: new PPC tasks spin on three stacks first");
	boostOff = GetVar((CONST_STRPTR) "PPCNative/Boost", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'O' || value[0] == 'o') && (value[1] == 'F' || value[1] == 'f');
	if (boostOff)
		logLine("PPCNative/Boost = OFF: PPC tasks wait at the emulator's priority");
	singleNative = GetVar((CONST_STRPTR) "PPCNative/SingleFP", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'N' || value[0] == 'n');
	logLine(singleNative ? "PPCNative/SingleFP = NATIVE: single-precision maths runs as it is on this CPU"
		: "single-precision maths as double + frsp (as the 604e; PPCNative/SingleFP = NATIVE: as it is)");
	memCheck = GetVar((CONST_STRPTR) "PPCNative/MemCheck", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'O' || value[0] == 'o') && (value[1] == 'N' || value[1] == 'n');
	if (memCheck)
		logLine("PPCNative/MemCheck = ON: allocations and dos Reads of PPC code are checked");
	keepFreed = GetVar((CONST_STRPTR) "PPCNative/KeepFreed", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'O' || value[0] == 'o') && (value[1] == 'N' || value[1] == 'n');
	if (keepFreed)
		logLine("PPCNative/KeepFreed = ON: memory PPC code frees is kept until its RunPPC ends");
	frameLimitOff = GetVar((CONST_STRPTR) "PPCNative/FrameLimit", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'O' || value[0] == 'o') && (value[1] == 'F' || value[1] == 'f');
	if (frameLimitOff)
		logLine("PPCNative/FrameLimit = OFF: display flips are not limited to 50 a second");
	ppcPriDelta = -1;
	if (GetVar((CONST_STRPTR) "PPCNative/Priority", (STRPTR) value, sizeof value, 0) > 0
		&& (value[0] == 'S' || value[0] == 's'))
		ppcPriDelta = 0;
	logLine(ppcPriDelta ? "PPC tasks that compute 200 ms without waiting go one below the emulator's priority (PPCNative/Priority = SAME: not)"
		: "PPCNative/Priority = SAME: PPC tasks compute at the emulator's priority");
}

ULONG wos_runPPC(ULONG args, ULONG task, ULONG mask, ULONG stack, ULONG stackSize) {
	struct mirror *m;
	struct call *c;
	int depth;

	if (!uni_signal) {
		logLine("RunPPC: MorphUAE too old (no uni_signal)");
		return PPERR_MISCERR;
	}
	startMonitor();
	if (engineB)
		buildPageTable();
	ObtainSemaphore(&lock);
	m = findMirror(task);
	if (!m)
		m = createMirror(task, stack, stackSize);
	if (!m) {
		ReleaseSemaphore(&lock);
		return PPERR_MISCERR;
	}
	/* Nested only from the 68k code of a Run68K; otherwise the task's PPC
	 * code is busy (an asynchronous RunPPC). */
	if (m->depth > 0) {
		c = &m->calls[m->depth];
		if (c->state != CALL_WAIT68K || !c->handed || m->depth >= MAX_DEPTH) {
			ReleaseSemaphore(&lock);
			return PPERR_ASYNCERR;
		}
	}
	depth = ++m->depth;
	c = &m->calls[depth];
	memset(c, 0, sizeof *c);
	c->args = args;
	c->mask = mask;
	c->state = CALL_RUNNING;
	m->start = depth;
	/* Ctrl-C..F already pending on the 68k task: for the PPC code from its
	 * start (the 68k side passes on only those that come later; the 68k
	 * task is in this call, so its signals can be read here). */
	if (depth == 1)
		childStarted(args, m);
	if (depth == 1) {
		ULONG breaks = amigaLong(task + 26) & 0xf000;	/* tc_SigRecvd */
		if (breaks) {
			m->breakCopies |= breaks;
			signalTaskPPC(m->taskPPC, breaks);
		}
	}
	ReleaseSemaphore(&lock);
	Signal(&m->proc->pr_Task, WAKE);
	return PPERR_SUCCESS;
}

ULONG wos_poll(ULONG task) {
	struct mirror *m;
	struct call *c;
	ULONG result = PPCN_POLL_FINISHED;

	ObtainSemaphore(&lock);
	m = findMirror(task);
	if (m && m->depth) {
		c = &m->calls[m->depth];
		if (c->state == CALL_FINISHED)
			result = PPCN_POLL_FINISHED;
		else if (c->state == CALL_WAIT68K && !c->handed) {
			c->handed = 1;
			c->tbHanded = timeBase();
			result = c->req;
		} else
			result = PPCN_POLL_WAIT;
	}
	ReleaseSemaphore(&lock);
	return result;
}

ULONG wos_result(ULONG task) {
	struct mirror *m;
	ULONG status = PPERR_MISCERR;

	ObtainSemaphore(&lock);
	m = findMirror(task);
	if (m && m->depth) {
		if (m->calls[m->depth].state == CALL_FINISHED)
			status = m->calls[m->depth].status;
		m->depth--;
	}
	ReleaseSemaphore(&lock);
	return status;
}

void wos_done68k(ULONG task) {
	struct mirror *m;

	ObtainSemaphore(&lock);
	m = findMirror(task);
	if (m && m->depth) {
		m->calls[m->depth].done68k = 1;
		m->calls[m->depth].tbDone = timeBase();
	}
	ReleaseSemaphore(&lock);
	if (m)
		Signal(&m->proc->pr_Task, WAKE);
}

ULONG wos_ppcFunction(ULONG index) {
	return index < PPCN_WOS_PPCFUNCS ? ppcn_wos_stubs[index] : 0;
}

/* GetPPCState: PPC tasks exist, and one of them runs. */
ULONG wos_state(void) {
	struct mirror *m;
	ULONG state = 0;

	ObtainSemaphore(&lock);
	for (m = mirrors; m; m = m->next) {
		if (m->dead)
			continue;
		state |= PPCSTATEF_APPACTIVE;
		if (m->depth)
			state |= PPCSTATEF_APPRUNNING;
	}
	ReleaseSemaphore(&lock);
	return state;
}

static const char *wosName(int index);

/* PPC tasks or the monitor exist (they run this library's code). */
int wos_busy(void) {
	return mirrors != NULL || monitorProc != NULL;
}

/* Where a PPC task that does not come back is: its last calls, and its PC
 * a few times. */
static void reportHang(struct mirror *m) {
	struct call *c = &m->calls[m->depth];
	ULONG n, first;
	int i;
	char lib[32];

	logLine("  innermost call (depth %ld): %s", (LONG) m->depth,
		(ULONG) (c->state == CALL_WAIT68K ? (c->handed ? "Run68K: the 68k side is running it" : "Run68K: not taken by the 68k side yet")
			: c->state == CALL_FINISHED ? "finished, not collected" : "running PPC code"));
	first = m->recentCount > RECENT ? m->recentCount - RECENT : 0;
	logLine("  its last %ld of %ld calls:", m->recentCount - first, m->recentCount);
	for (n = first; n < m->recentCount; n++) {
		struct recent *r = &m->recent[n % RECENT];
		if (r->kind == REC_RUNPPC)
			logLine("   %4ld [%ld] RunPPC code $%08lx", n + 1, (LONG) r->depth, r->a);
		else if (r->kind == REC_RUN68K)
			logLine("   %4ld [%ld] Run68K %s %ld (base $%08lx, d0 $%08lx)", n + 1, (LONG) r->depth,
				(ULONG) libName(lib, sizeof lib, r->a), (LONG) r->b, r->a, r->c);
		else
			logLine("   %4ld [%ld] %s($%08lx, $%08lx, $%08lx)", n + 1, (LONG) r->depth,
				(ULONG) wosName(r->index), r->a, r->b, r->c);
	}
	if (m->proc) {
		struct Task *t = &m->proc->pr_Task;
		ULONG counts[5] = { 0, 0, 0, 0, 0 }, gpr[32];
		static const ULONG types[5] = { TASKINFOTYPE_EXCEPTIONCOUNT, TASKINFOTYPE_HITCOUNT,
			TASKINFOTYPE_MAXHITCOUNT, TASKINFOTYPE_ALERTCOUNT, TASKINFOTYPE_MAXALERTCOUNT };

		logTaskState("PPC task", t);
		for (i = 0; i < 5; i++)
			NewGetTaskAttrs(t, &counts[i], sizeof counts[i], types[i], TAG_DONE);
		logLine("  MorphOS counts for it: exceptions %ld, illegal address hits %ld (max %ld), alerts %ld (max %ld)",
			counts[0], counts[1], counts[2], counts[3], counts[4]);
		memset(gpr, 0, sizeof gpr);
		NewGetTaskAttrs(t, gpr, sizeof gpr, TASKINFOTYPE_PPC_GPR,
			TASKINFOTAG_REGSTART, 0, TASKINFOTAG_REGCOUNT, 32, TAG_DONE);
		for (i = 0; i < 32; i += 8)
			logLine("  r%-2ld %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx", (LONG) i,
				gpr[i], gpr[i + 1], gpr[i + 2], gpr[i + 3], gpr[i + 4], gpr[i + 5], gpr[i + 6], gpr[i + 7]);
		if (m->jit) {
			struct jit *j = m->jit;
			unsigned n, first = j->recentCount > 16 ? j->recentCount - 16 : 0;
			logLine("  engine B: %ld blocks, %ld flushes; last guest targets of its slow path (oldest first):",
				(ULONG) j->blocks, (ULONG) j->flushes);
			for (n = first; n < j->recentCount; n++)
				logLine("    $%08lx (RunPPC code + $%lx)", j->recentTargets[n & 15], j->recentTargets[n & 15] - m->activeCode);
		}
		logLine("  (ppcnative.library's ppcn_enter_abort is at $%08lx, for host addresses)", (ULONG) ppcn_enter_abort);
		{
			struct Task *owner = lock.ss_Owner, *logOwner = ppcn_log_owner();
			logLine("  ppcnative's lock: owner $%08lx %s, nest %ld; log lock: owner $%08lx %s",
				(ULONG) owner, (ULONG) (owner && owner->tc_Node.ln_Name ? owner->tc_Node.ln_Name : ""),
				(LONG) lock.ss_NestCount,
				(ULONG) logOwner, (ULONG) (logOwner && logOwner->tc_Node.ln_Name ? logOwner->tc_Node.ln_Name : ""));
		}
		logLine("  breadcrumb $%04lx (1xxx/2xxx: in/after WarpOS function xxx, 301: run68K's Wait), r2 there $%08lx",
			m->where, m->whereR2);
		{
			ULONG *eh = (ULONG *) m->emulHandle, k;
			if (eh)
				logLine("  EmulHandle $%08lx: D0 $%08lx D1 $%08lx A6(+56) $%08lx +100 $%08lx", (ULONG) eh, eh[0], eh[1], eh[14], eh[25]);
			for (k = 0; k < 16 && gpr[1] >= m->stackLow && gpr[1] + 64 <= m->stackHigh; k += 8)
				logLine("  r1+$%02lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx", 4 * k,
					((ULONG *) gpr[1])[k], ((ULONG *) gpr[1])[k + 1], ((ULONG *) gpr[1])[k + 2], ((ULONG *) gpr[1])[k + 3],
					((ULONG *) gpr[1])[k + 4], ((ULONG *) gpr[1])[k + 5], ((ULONG *) gpr[1])[k + 6], ((ULONG *) gpr[1])[k + 7]);
		}
		/* The monitor and its port: is a trap message waiting there?
		 * Copied under Forbid, logged after (logging may Wait). */
		{
			struct Node *n;
			ULONG count = 0, k, info[8][4], mState = 0, mWait = 0, mRecvd = 0;
			Forbid();
			if (monitorProc) {
				mState = monitorProc->pr_Task.tc_State;
				mWait = monitorProc->pr_Task.tc_SigWait;
				mRecvd = monitorProc->pr_Task.tc_SigRecvd;
			}
			if (trapPort)
				for (n = trapPort->mp_MsgList.lh_Head; n->ln_Succ; n = n->ln_Succ) {
					struct TaskTrapMessage *tm = (struct TaskTrapMessage *) n;
					if (count < 8) {
						info[count][0] = (ULONG) tm;
						info[count][1] = (ULONG) tm->Task;
						info[count][2] = tm->Type;
						info[count][3] = tm->DAR;
					}
					count++;
				}
			Permit();
			if (monitorProc)
				logLine("  monitor: state %ld, waits for $%08lx, received $%08lx", mState, mWait, mRecvd);
			for (k = 0; k < count && k < 8; k++)
				logLine("  trap message $%08lx waiting at the port: task $%08lx%s, type %ld, DAR $%08lx",
					info[k][0], info[k][1], (ULONG) (info[k][1] == (ULONG) t ? " (this one)" : ""), info[k][2], info[k][3]);
			logLine("  %ld trap messages waiting at the monitor's port", count);
		}
		/* The task's current register frame (MorphOS's crash dump calls
		 * TASKINFOTYPE_PPC_* "last saved PPCThread state": an old one). */
		if ((t->tc_Flags & TF_ETASK) && t->tc_ETask) {
			ULONG *f = (ULONG *) t->tc_ETask->PPCRegFrame, k;
			logLine("  ETask $%08lx: PPCRegFrame $%08lx, PPCTrapMsgPort $%08lx, PPCTrapMessage $%08lx",
				(ULONG) t->tc_ETask, (ULONG) f, (ULONG) t->tc_ETask->PPCTrapMsgPort, (ULONG) t->tc_ETask->PPCTrapMessage);
			if (f && !((ULONG) f & 3))
				for (k = 0; k < 48; k += 8)
					logLine("  frame+$%03lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx", 4 * k,
						f[k], f[k + 1], f[k + 2], f[k + 3], f[k + 4], f[k + 5], f[k + 6], f[k + 7]);
		}
		/* Is it really stopped, or running (a loop)? CPU time twice, 1 s apart. */
		{
			ULONG pass, k, state;
			for (pass = 0; pass < 2; pass++) {
				ULONG cpu[4], last[4], vol = 0, invol = 0, lastInvol = 0;
				memset(cpu, 0, sizeof cpu);
				memset(last, 0, sizeof last);
				state = 0;
				NewGetTaskAttrs(t, cpu, sizeof cpu, TASKINFOTYPE_CPUTIME, TAG_DONE);
				NewGetTaskAttrs(t, last, sizeof last, TASKINFOTYPE_LASTSECCPUTIME, TAG_DONE);
				NewGetTaskAttrs(t, &vol, sizeof vol, TASKINFOTYPE_VOLUNTARYCSW, TAG_DONE);
				NewGetTaskAttrs(t, &invol, sizeof invol, TASKINFOTYPE_INVOLUNTARYCSW, TAG_DONE);
				NewGetTaskAttrs(t, &lastInvol, sizeof lastInvol, TASKINFOTYPE_LASTSECINVOLUNTARYCSW, TAG_DONE);
				NewGetTaskAttrs(t, &state, sizeof state, TASKINFOTYPE_STATE, TAG_DONE);
				logLine("  CPU time %08lx %08lx (last second %08lx %08lx), switches: voluntary %ld, involuntary %ld (last second %ld), state %ld",
					cpu[0], cpu[1], last[0], last[1], vol, invol, lastInvol, state);
				if (!pass)
					Delay(50);
			}
			(void) k;
		}
		/* What else MorphOS keeps about the stopped task. */
		{
			static const ULONG more[] = { TASKINFOTYPE_FLAGS, TASKINFOTYPE_SIGEXCEPT, TASKINFOTYPE_EXCEPTCODE,
				TASKINFOTYPE_SPLOWER, TASKINFOTYPE_SPUPPER, TASKINFOTYPE_EMULHANDLE, TASKINFOTYPE_PPC_SRR1,
				TASKINFOTYPE_PPC_CTR, TASKINFOTYPE_PPC_CR, TASKINFOTYPE_PPC_FRAME };
			ULONG v[10], k;
			for (k = 0; k < 10; k++) {
				v[k] = 0;
				NewGetTaskAttrs(t, &v[k], sizeof v[k], more[k], TAG_DONE);
			}
			logLine("  flags $%02lx, SigExcept $%08lx, ExceptCode $%08lx, PPC stack (MorphOS) $%08lx-$%08lx, EmulHandle $%08lx",
				v[0], v[1], v[2], v[3], v[4], v[5]);
			logLine("  SRR1 (MSR) $%08lx, CTR $%08lx, CR $%08lx, frame $%08lx; tc_SPReg $%08lx, tc_SigAlloc $%08lx",
				v[6], v[7], v[8], v[9], (ULONG) t->tc_SPReg, t->tc_SigAlloc);
		}
		/* The kernel code it stopped in (to disassemble later). */
		{
			ULONG pc = 0, lr = 0, a, k;
			NewGetTaskAttrs(t, &pc, sizeof pc, TASKINFOTYPE_PPC_SRR0, TAG_DONE);
			NewGetTaskAttrs(t, &lr, sizeof lr, TASKINFOTYPE_PPC_LR, TAG_DONE);
			for (a = 0; a < 2; a++) {
				ULONG at = ((a ? lr : pc) & ~3) - 0x80;
				if (TypeOfMem((APTR) at) == 0 && (a ? lr : pc) < 0x10000000)
					continue;
				for (k = 0; k < 0x100; k += 32)
					logLine("  code $%08lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx", at + k,
						*(ULONG *) (at + k), *(ULONG *) (at + k + 4), *(ULONG *) (at + k + 8), *(ULONG *) (at + k + 12),
						*(ULONG *) (at + k + 16), *(ULONG *) (at + k + 20), *(ULONG *) (at + k + 24), *(ULONG *) (at + k + 28));
			}
		}
		/* Raw stack above r1: return addresses of the kernel's callers. */
		{
			ULONG sp = gpr[1], k, lib = (ULONG) ppcn_enter_abort;
			for (k = 0; k < 256 && sp + 4 * k + 4 <= m->stackHigh; k++) {
				ULONG v = *(ULONG *) (sp + 4 * k);
				jaddr block = m->jit && inCard(v, 4) ? jit_guest_for_host(m->jit, v) : 0;
				if (v - lib + 0x40000 < 0x80000)
					logLine("  r1+$%03lx: $%08lx library (ppcn_enter_abort %+ld)", 4 * k, v, (LONG) (v - lib));
				else if (v >= 0x10000000 && v < 0x10800000)
					logLine("  r1+$%03lx: $%08lx kernel?", 4 * k, v);
				else if (block)
					logLine("  r1+$%03lx: $%08lx engine B (guest RunPPC code + $%lx)", 4 * k, v, block - m->activeCode);
			}
		}
		/* The stopped task's stack frames: who called into the kernel. */
		{
			ULONG sp = gpr[1], low = m->stackLow, high = m->stackHigh;
			for (i = 0; i < 16 && sp >= low && sp + 8 <= high && !(sp & 3); i++) {
				ULONG back = *(ULONG *) sp, lr = back >= low && back + 8 <= high ? *(ULONG *) (back + 4) : 0;
				jaddr block = m->jit && lr ? jit_guest_for_host(m->jit, lr) : 0;
				if (block)
					logLine("  frame $%08lx: return $%08lx (engine B, guest $%08lx = RunPPC code + $%lx)",
						sp, lr, block, block - m->activeCode);
				else
					logLine("  frame $%08lx: return $%08lx (ppcn_enter_abort %+ld)", sp, lr,
						(LONG) (lr - (ULONG) ppcn_enter_abort));
				if (back <= sp)
					break;
				sp = back;
			}
		}
		for (i = 0; i < 6; i++) {
			ULONG pc = 0, lr = 0;
			NewGetTaskAttrs(&m->proc->pr_Task, &pc, sizeof pc, TASKINFOTYPE_PPC_SRR0, TAG_DONE);
			NewGetTaskAttrs(&m->proc->pr_Task, &lr, sizeof lr, TASKINFOTYPE_PPC_LR, TAG_DONE);
			jaddr block = m->jit ? jit_guest_for_host(m->jit, pc) : 0;
			if (block)
				logLine("  PC $%08lx in the translation of $%08lx (RunPPC code + $%lx), LR $%08lx",
					pc, block, block - m->activeCode, lr);
			else if (m->activeCode && inCard(pc, 4) && pc >= m->activeCode)
				logLine("  PC $%08lx (RunPPC code + $%lx), LR $%08lx", pc, pc - m->activeCode, lr);
			else
				logLine("  PC $%08lx%s, LR $%08lx", pc, (ULONG) (inCard(pc, 4) ? "" : " (host)"), lr);
			Delay(3);
		}
	}
}

/* The Amiga side is gone (reset, quit): idle mirrors end; one still in PPC
 * code cannot be stopped and is left. */
void wos_close(void) {
	struct mirror *m, **link;
	int tries;

	if (!lockReady)
		return;
	pupClose();
	ObtainSemaphore(&lock);
	for (m = mirrors; m; m = m->next) {
		m->quit = 1;
		Signal(&m->proc->pr_Task, WAKE);
	}
	ReleaseSemaphore(&lock);

	for (tries = 0; tries < 100; tries++) {
		int waiting = 0;
		ObtainSemaphore(&lock);
		for (link = &mirrors; (m = *link);) {
			if (m->exited) {
				*link = m->next;
				FreeVec(m);
			} else {
				/* also those in PPC code: one waiting in a host
				 * function leaves it (waitWakeInCode); one that
				 * computes cannot be stopped (2 s, then left) */
				if (!m->dead)
					waiting = 1;
				link = &m->next;
			}
		}
		ReleaseSemaphore(&lock);
		if (!waiting)
			break;
		Delay(1);
	}
	pageTableReady = 0;	/* MorphUAE's memory may differ next time */
	for (m = mirrors; m; m = m->next) {
		logLine(m->dead ? "%s: crashed, left stopped" : "%s: still in PPC code, left running", (ULONG) m->name);
		if (!m->dead && uni_resolve)
			reportHang(m);
	}
	/* The monitor stays for mirrors that are left. */
	if (!mirrors)
		stopMonitor();
}

/* ---- PPC-side functions ------------------------------------------------- */

static UBYTE amigaByte(ULONG address) {
	const UBYTE *p = uni_resolve(address);
	return p ? *p : 0;
}

/* Lists (exec's layout: ln_Succ 0, ln_Pred 4, ln_Type 8, ln_Pri 9,
 * ln_Name 10; lh_Head 0, lh_Tail 4, lh_TailPred 8), in any Amiga memory. */
#define L(a) amigaLong(a)
#define S(a, v) amigaSetLong((a), (v))

static ULONG newList(ULONG list) {
	S(list, list + 4);
	S(list + 4, 0);
	S(list + 8, list);
	return 0;
}

static ULONG addHead(ULONG list, ULONG node) {
	ULONG head = L(list);
	S(node, head);
	S(node + 4, list);
	S(head + 4, node);
	S(list, node);
	return 0;
}

static ULONG addTail(ULONG list, ULONG node) {
	ULONG last = L(list + 8);
	S(node, list + 4);
	S(node + 4, last);
	S(last, node);
	S(list + 8, node);
	return 0;
}

static ULONG removeNode(ULONG node) {
	ULONG succ = L(node), pred = L(node + 4);
	S(pred, succ);
	S(succ + 4, pred);
	return 0;
}

static ULONG remHead(ULONG list) {
	ULONG node = L(list);
	if (!L(node))
		return 0;
	removeNode(node);
	return node;
}

static ULONG remTail(ULONG list) {
	ULONG node = L(list + 8);
	if (!L(node + 4))
		return 0;
	removeNode(node);
	return node;
}

static ULONG insertNode(ULONG list, ULONG node, ULONG pred) {
	ULONG succ;
	if (!pred)
		return addHead(list, node);
	succ = L(pred);
	if (!succ) /* pred is the list's lh_Tail */
		return addTail(pred - 4, node);
	S(node, succ);
	S(node + 4, pred);
	S(succ + 4, node);
	S(pred, node);
	return 0;
}

static ULONG enqueue(ULONG list, ULONG node) {
	BYTE pri = (BYTE) amigaByte(node + 9);
	ULONG next;
	for (next = L(list); L(next); next = L(next))
		if ((BYTE) amigaByte(next + 9) < pri)
			break;
	return insertNode(list, node, L(next + 4));
}

static int sameAmigaName(ULONG a, ULONG b) {
	UBYTE ca, cb;
	do {
		ca = amigaByte(a++);
		cb = amigaByte(b++);
		if (ca != cb)
			return 0;
	} while (ca);
	return 1;
}

static ULONG findName(ULONG start, ULONG name) {
	ULONG node, succ;
	for (node = L(start); (succ = L(node)); node = succ) {
		ULONG nodeName = L(node + 10);
		if (nodeName && sameAmigaName(nodeName, name))
			return node;
	}
	return 0;
}

/* Tags (utility.library's rules; TAG_DONE etc. from utility/tagitem.h) */

static ULONG nextTag(ULONG *state) {
	ULONG tag, item = *state;
	while (item) {
		tag = L(item);
		switch (tag) {
		case TAG_DONE:
			item = 0;
			break;
		case TAG_IGNORE:
			item += 8;
			break;
		case TAG_MORE:
			item = L(item + 4);
			break;
		case TAG_SKIP:
			item += 8 * (L(item + 4) + 1);
			break;
		default:
			*state = item + 8;
			return item;
		}
	}
	*state = 0;
	return 0;
}

static ULONG findTag(ULONG value, ULONG tags) {
	ULONG item;
	while ((item = nextTag(&tags)))
		if (L(item) == value)
			return item;
	return 0;
}

/* RawDoFmt's format into a buffer (%s strings read from Amiga memory):
 * flags -, 0, width, l, and b, c, d, s, u, x, X, %. */
static void format(char *out, int size, ULONG fmt, ULONG values) {
	int n = 0;
	char c;

#define PUT(ch) do { if (n < size - 1) out[n++] = (ch); } while (0)
	while ((c = amigaByte(fmt++))) {
		char digits[16], *text;
		int left = 0, zero = 0, width = 0, isLong = 0, len, i;
		ULONG v;
		LONG sv;

		if (c != '%') {
			PUT(c);
			continue;
		}
		c = amigaByte(fmt++);
		if (c == '-') {
			left = 1;
			c = amigaByte(fmt++);
		}
		if (c == '0') {
			zero = 1;
			c = amigaByte(fmt++);
		}
		while (c >= '0' && c <= '9') {
			width = width * 10 + c - '0';
			c = amigaByte(fmt++);
		}
		if (c == '.') /* precision: skipped */
			for (c = amigaByte(fmt++); c >= '0' && c <= '9'; c = amigaByte(fmt++))
				;
		if (c == 'l') {
			isLong = 1;
			c = amigaByte(fmt++);
		}
		text = digits;
		len = 0;
		switch (c) {
		case 'd': case 'u': case 'x': case 'X': case 'c':
			if (isLong) {
				v = L(values);
				values += 4;
			} else {
				v = (amigaByte(values) << 8) | amigaByte(values + 1);
				values += 2;
				if (c == 'd')
					v = (ULONG) (LONG) (WORD) v;
			}
			if (c == 'c') {
				digits[0] = (char) v;
				len = 1;
				break;
			}
			if (c == 'd' && (sv = (LONG) v) < 0) {
				PUT('-');
				v = (ULONG) -sv;
				if (width)
					width--;
			}
			{
				char rev[12];
				int base = (c == 'x' || c == 'X') ? 16 : 10, k = 0;
				const char *hex = c == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
				do {
					rev[k++] = hex[v % base];
					v /= base;
				} while (v);
				while (k)
					digits[len++] = rev[--k];
			}
			break;
		case 's':
		case 'b': {
			ULONG s = L(values);
			values += 4;
			if (c == 'b') /* BSTR */
				s = s << 2;
			if (c == 'b') {
				int blen = amigaByte(s);
				for (i = 0; i < blen; i++)
					PUT(amigaByte(s + 1 + i));
				continue;
			}
			if (!s)
				continue;
			/* written directly: strings may be long */
			{
				int l = 0;
				while (amigaByte(s + l))
					l++;
				if (!left)
					for (i = l; i < width; i++)
						PUT(' ');
				for (i = 0; i < l; i++)
					PUT(amigaByte(s + i));
				if (left)
					for (i = l; i < width; i++)
						PUT(' ');
			}
			continue;
		}
		case 0:
			fmt--;
			continue;
		default:
			PUT(c);
			continue;
		}
		if (!left)
			for (i = len; i < width; i++)
				PUT(zero ? '0' : ' ');
		for (i = 0; i < len; i++)
			PUT(text[i]);
		if (left)
			for (i = len; i < width; i++)
				PUT(' ');
	}
	out[n] = 0;
#undef PUT
}

/* The emulated Amiga's exec (its SysBase is at address 4). */
#define EXEC_ALLOCVEC (-684)
#define EXEC_FREEVEC  (-690)
#define MEMF_EXEC     0x800F0707UL

typedef ULONG (*wosFunction)(struct mirror *m, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e);

static ULONG fRun68K(struct mirror *m, ULONG args, ULONG b, ULONG c, ULONG d, ULONG e) {
	return run68K(m, args);
}

static ULONG fWaitFor68K(struct mirror *m, ULONG args, ULONG b, ULONG c, ULONG d, ULONG e) {
	return PPERR_WAITERR; /* no asynchronous Run68K */
}

static ULONG fSPrintF(struct mirror *m, ULONG fmt, ULONG values, ULONG c, ULONG d, ULONG e) {
	char text[256];
	format(text, sizeof text, fmt, values);
	logLine("PPC: %s", (ULONG) text);
	return 0;
}

/* AllocVecPPC(size, attributes, alignment): card memory unless chip memory
 * is asked for, aligned to 32 bytes or more; the AllocVec block's address
 * is kept in the long before the aligned one. */
static ULONG fAllocVecPPC(struct mirror *m, ULONG size, ULONG flags, ULONG align, ULONG d, ULONG e) {
	ULONG attributes, block, aligned;

	if (align < 32)
		align = 32;
	while (align & (align - 1))
		align += align & -align;
	if (flags & MEMF_CHIP)
		attributes = flags & MEMF_EXEC;
	else
		attributes = (flags & MEMF_CLEAR) | MEMF_PUBLIC | MEMF_PPC;
	block = call68K(m, L(4), EXEC_ALLOCVEC, size + align + 4, attributes, 0, 0);
	if (!block)
		return 0;
	aligned = (block + 4 + align - 1) & ~(align - 1);
	S(aligned - 4, block);
	return aligned;
}

static ULONG fFreeVecPPC(struct mirror *m, ULONG memory, ULONG b, ULONG c, ULONG d, ULONG e) {
	if (memory)
		call68K(m, L(4), EXEC_FREEVEC, 0, 0, 0, L(memory - 4));
	return 0;
}

static ULONG fFindTaskPPC(struct mirror *m, ULONG name, ULONG b, ULONG c, ULONG d, ULONG e) {
	if (!name)
		return m->taskPPC;
	if (sameAmigaName(L(m->taskPPC + 10), name))
		return m->taskPPC;
	return 0;
}

static ULONG fInsertPPC(struct mirror *m, ULONG list, ULONG node, ULONG pred, ULONG d, ULONG e) {
	return insertNode(list, node, pred);
}

static ULONG fAddHeadPPC(struct mirror *m, ULONG list, ULONG node, ULONG c, ULONG d, ULONG e) {
	return addHead(list, node);
}

static ULONG fAddTailPPC(struct mirror *m, ULONG list, ULONG node, ULONG c, ULONG d, ULONG e) {
	return addTail(list, node);
}

static ULONG fRemovePPC(struct mirror *m, ULONG node, ULONG b, ULONG c, ULONG d, ULONG e) {
	return removeNode(node);
}

static ULONG fRemHeadPPC(struct mirror *m, ULONG list, ULONG b, ULONG c, ULONG d, ULONG e) {
	return remHead(list);
}

static ULONG fRemTailPPC(struct mirror *m, ULONG list, ULONG b, ULONG c, ULONG d, ULONG e) {
	return remTail(list);
}

static ULONG fEnqueuePPC(struct mirror *m, ULONG list, ULONG node, ULONG c, ULONG d, ULONG e) {
	return enqueue(list, node);
}

static ULONG fFindNamePPC(struct mirror *m, ULONG list, ULONG name, ULONG c, ULONG d, ULONG e) {
	return findName(list, name);
}

static ULONG fFindTagItemPPC(struct mirror *m, ULONG value, ULONG tags, ULONG c, ULONG d, ULONG e) {
	return findTag(value, tags);
}

static ULONG fGetTagDataPPC(struct mirror *m, ULONG value, ULONG def, ULONG tags, ULONG d, ULONG e) {
	ULONG item = findTag(value, tags);
	return item ? L(item + 4) : def;
}

/* NextTagItemPPC(&tagitem): its argument is the address of the pointer. */
static ULONG fNextTagItemPPC(struct mirror *m, ULONG state, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG item = L(state), next = nextTag(&item);
	S(state, item);
	return next;
}

static ULONG fSignal68K(struct mirror *m, ULONG task, ULONG signals, ULONG c, ULONG d, ULONG e) {
	if (task && signals)
		uni_signal(task, signals);
	return 0;
}

static ULONG fSetCache(struct mirror *m, ULONG flags, ULONG start, ULONG length, ULONG d, ULONG e) {
	APTR p = start ? uni_resolve(start) : NULL;

	switch (flags) {
	case CACHE_DCACHEFLUSH:
	case CACHE_DCACHEINV:
		if (p && length)
			CacheFlushDataArea(p, length);
		else
			CacheFlushDataArea(NULL, 0xffffffff);
		break;
	case CACHE_ICACHEINV:
		if (p && length)
			CacheFlushDataInstArea(p, length);
		else
			CacheFlushDataInstArea(NULL, 0xffffffff);
		/* The code may have changed: translate it again. */
		if (m && m->jit)
			jit_flush(m->jit);
		break;
	}
	return 0;
}

/* ChangeStack(size): -1 if the task's stack has that size (WarpOS would
 * move the task to a new stack; the mirror's is 1 MB or more already). */
static ULONG fChangeStack(struct mirror *m, ULONG size, ULONG b, ULONG c, ULONG d, ULONG e) {
	if (size <= m->stackHigh - m->stackLow)
		return (ULONG) -1;
	logLine("%s: ChangeStack(%ld): more than its stack (%ld bytes): not implemented yet",
		(ULONG) m->name, size, m->stackHigh - m->stackLow);
	return 0;
}

/* Super/User: nothing runs in supervisor mode here. */
static ULONG fSuper(struct mirror *m, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e) {
	return 0;
}

static ULONG fUser(struct mirror *m, ULONG key, ULONG b, ULONG c, ULONG d, ULONG e) {
	return 0;
}

/* WaitTime(signals, microseconds): no PPC signals yet, so just the time. */
static ULONG fWaitTime(struct mirror *m, ULONG signals, ULONG time, ULONG c, ULONG d, ULONG e) {
	if (m->timer && time) {
		m->timer->tr_node.io_Command = TR_ADDREQUEST;
		m->timer->tr_time.tv_secs = time / 1000000;
		m->timer->tr_time.tv_micro = time % 1000000;
		DoIO(&m->timer->tr_node);
	}
	return 0;
}

static ULONG fGetInfo(struct mirror *m, ULONG tags, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG item, state = tags, value;

	while ((item = nextTag(&state))) {
		switch (L(item)) {
		case GETINFO_CPU:       value = card->wosCpu; break;
		case GETINFO_PVR:       value = card->pvr; break;
		case GETINFO_ICACHE:
		case GETINFO_DCACHE:    value = CACHEF_ON_UNLOCKED; break;
		case GETINFO_BUSCLOCK:  value = card->busClock; break;
		case GETINFO_CPUCLOCK:  value = card->clock; break;
		case GETINFO_PAGETABLE:
		case GETINFO_TABLESIZE:
		case GETINFO_CPULOAD:
		case GETINFO_SYSTEMLOAD:
		case GETINFO_L2CACHE:
		case GETINFO_L2STATE:
		case GETINFO_L2SIZE:    value = 0; break;
		default:                continue;
		}
		S(item + 4, value);
	}
	return 0;
}

static ULONG fCopyMemPPC(struct mirror *m, ULONG source, ULONG dest, ULONG size, ULONG d, ULONG e) {
	ULONG i;
	if (!size)
		return 0;
	if (inCard(source, size) && inCard(dest, size)) {
		memmove((void *) dest, (const void *) source, size);
	} else {
		for (i = 0; i < size; i++) {
			UBYTE *to = uni_resolve(dest + i);
			if (to)
				*to = amigaByte(source + i);
		}
	}
	return 0;
}

static ULONG fGetSysTimePPC(struct mirror *m, ULONG tv, ULONG b, ULONG c, ULONG d, ULONG e) {
	struct timeval now = {0, 0};
	if (TimerBase)
		GetSysTime(&now);
	/* Polling: called again within 300 us, 8 times in a row (a busy wait
	 * for the next frame). With the emulator's priority that takes half
	 * the CPU from the emulator (choppy sound): from then on each call
	 * first sleeps 1 ms, until it computes again (a longer gap). */
	if (ppcPriDelta && !m->lowered && TimerBase && !boostOff) {
		LONG since = (LONG) (now.tv_secs - m->lastWake.tv_secs) * 1000
			+ ((LONG) now.tv_micro - (LONG) m->lastWake.tv_micro) / 1000;
		if (since > 200 || since < 0) {
			SetTaskPri(SysBase->ThisTask, m->basePri + ppcPriDelta);
			m->lowered = 1;
			m->lowerings++;
		}
	}
	if (!boostOff && m->timer) {
		LONG gap = (LONG) (now.tv_secs - m->pollLast.tv_secs) * 1000000
			+ (LONG) now.tv_micro - (LONG) m->pollLast.tv_micro;
		m->pollLast = now;
		if (gap >= 0 && gap < 1300) {
			if (m->pollCount < 8) {
				if (gap < 300)
					m->pollCount++;
				else
					m->pollCount = 0;
			}
		} else {
			m->pollCount = 0;
		}
		if (m->pollCount >= 8) {
			m->timer->tr_node.io_Command = TR_ADDREQUEST;
			m->timer->tr_time.tv_secs = 0;
			m->timer->tr_time.tv_micro = 1000;
			DoIO(&m->timer->tr_node);
			m->pollSleeps++;
			GetSysTime(&now);
			m->pollLast = now;
		}
	}
	S(tv, now.tv_secs);
	S(tv + 4, now.tv_micro);
	return 0;
}

static ULONG fAddTimePPC(struct mirror *m, ULONG dest, ULONG source, ULONG c, ULONG d, ULONG e) {
	ULONG secs = L(dest) + L(source), micro = L(dest + 4) + L(source + 4);
	if (micro >= 1000000) {
		micro -= 1000000;
		secs++;
	}
	S(dest, secs);
	S(dest + 4, micro);
	return 0;
}

static ULONG fSubTimePPC(struct mirror *m, ULONG dest, ULONG source, ULONG c, ULONG d, ULONG e) {
	ULONG secs = L(dest) - L(source);
	LONG micro = (LONG) L(dest + 4) - (LONG) L(source + 4);
	if (micro < 0) {
		micro += 1000000;
		secs--;
	}
	S(dest, secs);
	S(dest + 4, (ULONG) micro);
	return 0;
}

/* As timer.device's CmpTime: -1 if dest is later, 1 if earlier. */
static ULONG fCmpTimePPC(struct mirror *m, ULONG dest, ULONG source, ULONG c, ULONG d, ULONG e) {
	ULONG ds = L(dest), ss = L(source), dm = L(dest + 4), sm = L(source + 4);
	if (ds != ss)
		return ds > ss ? (ULONG) -1 : 1;
	if (dm != sm)
		return dm > sm ? (ULONG) -1 : 1;
	return 0;
}

static ULONG fNewListPPC(struct mirror *m, ULONG list, ULONG b, ULONG c, ULONG d, ULONG e) {
	return newList(list);
}

/* Pools, as exec's: puddles from AllocVecPPC (card memory, one Run68K
 * each), allocations carved from them here without the 68k side. Sizes
 * are rounded up to 32 bytes and allocations are 32-byte aligned (cache
 * lines: PPC code may use dcbz on them). Each allocation has a 32-byte
 * header in front: its size (with the header) and ~size as a check, since
 * WarpOS's FreePooledPPC does not need the size (Amelinium passes 0).
 * Allocations above the threshold get their own block (header: next,
 * previous, 0, 0).
 *
 * Pool header (32 bytes): flags, puddle size, threshold, first puddle,
 *   first large block.
 * Puddle (32-byte header): next puddle, first free chunk, data start, data
 *   end. Free chunks (address order, merged on free): next, size. */
#define POOL_FLAGS	0
#define POOL_PUDDLE	4
#define POOL_THRESH	8
#define POOL_PUDDLES	12
#define POOL_LARGE	16
#define PUD_NEXT	0
#define PUD_FREE	4
#define PUD_START	8
#define PUD_END		12

static ULONG fCreatePoolPPC(struct mirror *m, ULONG flags, ULONG puddle, ULONG threshold, ULONG d, ULONG e) {
	ULONG pool;
	if (threshold > puddle)
		return 0;			/* as exec */
	pool = fAllocVecPPC(m, 32, MEMF_PUBLIC | MEMF_CLEAR, 32, 0, 0);
	if (!pool)
		return 0;
	puddle = (puddle + 31) & ~31UL;
	if (puddle < 4096)
		puddle = 4096;
	S(pool + POOL_FLAGS, flags);
	S(pool + POOL_PUDDLE, puddle);
	S(pool + POOL_THRESH, threshold);
	S(pool + POOL_PUDDLES, 0);
	S(pool + POOL_LARGE, 0);
	return pool;
}

/* First fit in one puddle; 0 if none. */
static ULONG puddleAlloc(ULONG pud, ULONG size) {
	ULONG prev = pud + PUD_FREE, chunk;
	for (chunk = L(prev); chunk; prev = chunk, chunk = L(chunk)) {
		ULONG csize = L(chunk + 4);
		if (csize < size)
			continue;
		if (csize == size) {
			S(prev, L(chunk));
		} else {
			S(chunk + size, L(chunk));
			S(chunk + size + 4, csize - size);
			S(prev, chunk + size);
		}
		return chunk;
	}
	return 0;
}

static void puddleFree(ULONG pud, ULONG memory, ULONG size) {
	ULONG prev = pud + PUD_FREE, chunk = L(prev);
	while (chunk && chunk < memory) {
		prev = chunk;
		chunk = L(chunk);
	}
	/* merge with the next chunk */
	if (chunk && memory + size == chunk) {
		S(memory, L(chunk));
		S(memory + 4, size + L(chunk + 4));
	} else {
		S(memory, chunk);
		S(memory + 4, size);
	}
	/* and with the previous one */
	if (prev != pud + PUD_FREE && prev + L(prev + 4) == memory) {
		S(prev, L(memory));
		S(prev + 4, L(prev + 4) + L(memory + 4));
	} else {
		S(prev, memory);
	}
}

static ULONG fAllocPooledPPC(struct mirror *m, ULONG pool, ULONG size, ULONG c, ULONG d, ULONG e) {
	ULONG flags, pud, memory = 0, psize;
	if (!pool || !size)
		return 0;
	flags = L(pool + POOL_FLAGS);
	size = (size + 31) & ~31UL;
	if (size > L(pool + POOL_THRESH)) {
		ULONG block = fAllocVecPPC(m, size + 32, flags, 32, 0, 0), first;
		if (!block)
			return 0;
		first = L(pool + POOL_LARGE);
		S(block, first);
		S(block + 4, 0);
		S(block + 8, 0);
		S(block + 12, 0);
		if (first)
			S(first + 4, block);
		S(pool + POOL_LARGE, block);
		return block + 32;
	}
	size += 32;					/* the header */
	for (pud = L(pool + POOL_PUDDLES); pud && !memory; pud = L(pud + PUD_NEXT))
		memory = puddleAlloc(pud, size);
	if (!memory) {
		psize = L(pool + POOL_PUDDLE);
		if (psize < size)
			psize = size;
		pud = fAllocVecPPC(m, psize + 32, flags & ~MEMF_CLEAR, 32, 0, 0);
		if (!pud)
			return 0;
		S(pud + PUD_NEXT, L(pool + POOL_PUDDLES));
		S(pud + PUD_FREE, pud + 32);
		S(pud + PUD_START, pud + 32);
		S(pud + PUD_END, pud + 32 + psize);
		S(pud + 32, 0);
		S(pud + 36, psize);
		S(pool + POOL_PUDDLES, pud);
		memory = puddleAlloc(pud, size);
		if (!memory)
			return 0;
	}
	S(memory + 8, size);
	S(memory + 12, ~size);
	memory += 32;
	size -= 32;
	if (flags & MEMF_CLEAR) {
		if (inCard(memory, size)) {
			memset((void *) memory, 0, size);	/* Amiga = host */
		} else {
			ULONG i;
			for (i = 0; i < size; i += 4)
				S(memory + i, 0);
		}
	}
	return memory;
}

static ULONG fFreePooledPPC(struct mirror *m, ULONG pool, ULONG memory, ULONG size, ULONG d, ULONG e) {
	ULONG pud, block, next, prev;
	if (!pool || !memory)
		return 0;
	for (pud = L(pool + POOL_PUDDLES); pud; pud = L(pud + PUD_NEXT))
		if (memory > L(pud + PUD_START) && memory < L(pud + PUD_END)) {
			ULONG chunk = memory - 32, total = L(chunk + 8);
			if ((memory & 31) || L(chunk + 12) != ~total || total < 64 || (total & 31)
			    || chunk + total > L(pud + PUD_END)) {
				logLine("%s: FreePooledPPC($%08lx, $%08lx): not an allocation of this pool (freed twice?), left alone",
					(ULONG) m->name, pool, memory);
				return 0;
			}
			S(chunk + 12, 0);		/* a second free is caught */
			puddleFree(pud, chunk, total);
			return 0;
		}
	/* a large block */
	block = memory - 32;
	for (next = L(pool + POOL_LARGE); next && next != block; next = L(next))
		;
	if (!next) {
		logLine("%s: FreePooledPPC($%08lx, $%08lx, %ld): not from this pool, not freed",
			(ULONG) m->name, pool, memory, size);
		return 0;
	}
	next = L(block);
	prev = L(block + 4);
	if (prev)
		S(prev, next);
	else
		S(pool + POOL_LARGE, next);
	if (next)
		S(next + 4, prev);
	return fFreeVecPPC(m, block, 0, 0, 0, 0);
}

static ULONG fDeletePoolPPC(struct mirror *m, ULONG pool, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG block, next;
	if (!pool)
		return 0;
	for (block = L(pool + POOL_PUDDLES); block; block = next) {
		next = L(block + PUD_NEXT);
		fFreeVecPPC(m, block, 0, 0, 0, 0);
	}
	for (block = L(pool + POOL_LARGE); block; block = next) {
		next = L(block);
		fFreeVecPPC(m, block, 0, 0, 0, 0);
	}
	return fFreeVecPPC(m, pool, 0, 0, 0, 0);
}

/* ---- Signals, semaphores, ports (step 3b) ------------------------------ */

/* Exec's Task fields in the TaskPPC (as SonnetAmiga keeps them). */
#define TC_SIGALLOC	18
#define TC_SIGWAIT	22
#define TC_SIGRECVD	26
#define NT_TASK		1
#define NT_MSGPORT	4
#define NT_MESSAGE	5
#define NT_FREEMSG	6
#define NT_REPLYMSG	7
#define NT_PROCESS	13
#define NT_SIGNALSEM	15
#define SIGBREAKS	0xf000UL	/* Ctrl-C to Ctrl-F */
#define TS_RUN		2
#define TS_WAIT		4
#define EXEC_SETSIGNAL	(-306)
#define EXEC_PUTMSG	(-366)
#define EXEC_REPLYMSG	(-378)

static ULONG getByte(ULONG a) {
	return (L(a & ~3UL) >> (24 - 8 * (a & 3))) & 0xff;
}

static void setByte(ULONG a, ULONG v) {
	ULONG shift = 24 - 8 * (a & 3), w = L(a & ~3UL);
	S(a & ~3UL, (w & ~(0xffUL << shift)) | ((v & 0xff) << shift));
}

static ULONG getWord(ULONG a) {
	return (getByte(a) << 8) | getByte(a + 1);
}

static void setWord(ULONG a, ULONG v) {
	setByte(a, v >> 8);
	setByte(a + 1, v);
}

/* The mirror running a TaskPPC; under lock. */
static struct mirror *mirrorOfTaskPPC(ULONG taskPPC) {
	struct mirror *t;
	for (t = mirrors; t; t = t->next)
		if (t->taskPPC == taskPPC && !t->quit && !t->dead)
			return t;
	return NULL;
}

/* Signals for a PPC task; under lock. Wakes it if it waits for them. */
static void signalTaskPPC(ULONG taskPPC, ULONG signals) {
	struct mirror *t;
	S(taskPPC + TC_SIGRECVD, L(taskPPC + TC_SIGRECVD) | signals);
	if ((L(taskPPC + TC_SIGWAIT) & signals) && (t = mirrorOfTaskPPC(taskPPC)) && t->proc)
		Signal(&t->proc->pr_Task, WAKE);
}

/* Ctrl-C to F the 68k task got while it waited for its PPC code (the 68k
 * side of powerpc.library): a copy for the PPC task. The 68k task keeps
 * them, so 68k code (Run68K CheckSignal) sees them too; when the PPC code
 * takes them, the 68k copy is cleared (breaksTaken). */
void wos_signalFrom68K(ULONG task, ULONG signals) {
	struct mirror *m;
	ObtainSemaphore(&lock);
	m = findMirror(task);
	if (m) {
		/* one the PPC task has a copy of already (the 68k copy is still
		 * set, so this is the same one again): nothing new */
		signals &= SIGBREAKS & ~m->breakCopies;
		m->breakCopies |= signals;
		if (signals)
			signalTaskPPC(m->taskPPC, signals);
	}
	ReleaseSemaphore(&lock);
	logLine("68k task $%08lx got signals $%08lx while waiting for PPC code: %s", task, signals,
		(ULONG) (m ? "passed to its PPC task" : "no PPC task"));
}

static void breaksTaken(struct mirror *m, ULONG taken) {
	taken &= m->breakCopies;
	if (taken) {
		logLine("%s: PPC code took signals $%08lx: cleared on the 68k task too", (ULONG) m->name, taken);
		m->breakCopies &= ~taken;
		call68K(m, L(4), EXEC_SETSIGNAL, 0, taken, 0, 0);
	}
}

static ULONG fAllocSignalPPC(struct mirror *m, ULONG number, ULONG b, ULONG c, ULONG d, ULONG e) {
	LONG n = (BYTE) number;
	ULONG alloc, bit;
	ObtainSemaphore(&lock);
	alloc = L(m->taskPPC + TC_SIGALLOC);
	if (n == -1) {
		for (n = 31; n >= 0 && (alloc & (1UL << n)); n--)
			;
	} else if (n < 0 || n > 31 || (alloc & (1UL << n))) {
		n = -1;
	}
	if (n >= 0) {
		bit = 1UL << n;
		S(m->taskPPC + TC_SIGALLOC, alloc | bit);
		S(m->taskPPC + TC_SIGRECVD, L(m->taskPPC + TC_SIGRECVD) & ~bit);
		S(m->taskPPC + TC_SIGWAIT, L(m->taskPPC + TC_SIGWAIT) & ~bit);
	}
	ReleaseSemaphore(&lock);
	return (ULONG) n;
}

static ULONG fFreeSignalPPC(struct mirror *m, ULONG number, ULONG b, ULONG c, ULONG d, ULONG e) {
	LONG n = (BYTE) number;
	if (n >= 0 && n <= 31) {
		ObtainSemaphore(&lock);
		S(m->taskPPC + TC_SIGALLOC, L(m->taskPPC + TC_SIGALLOC) & ~(1UL << n));
		ReleaseSemaphore(&lock);
	}
	return 0;
}

/* SetSignalPPC(newSignals, mask): the old signals. */
static ULONG fSetSignalPPC(struct mirror *m, ULONG newSignals, ULONG mask, ULONG c, ULONG d, ULONG e) {
	ULONG old;
	ObtainSemaphore(&lock);
	old = L(m->taskPPC + TC_SIGRECVD);
	S(m->taskPPC + TC_SIGRECVD, (old & ~mask) | (newSignals & mask));
	ReleaseSemaphore(&lock);
	breaksTaken(m, old & mask & ~newSignals);
	return old;
}

/* SignalPPC(task, signals): a PPC task, or an Amiga task (exec Signal). */
static ULONG fSignalPPC(struct mirror *m, ULONG task, ULONG signals, ULONG c, ULONG d, ULONG e) {
	ULONG type;
	if (!task || !signals)
		return 0;
	type = getByte(task + 8);
	if (type == NT_PPCTASK) {
		ObtainSemaphore(&lock);
		signalTaskPPC(task, signals);
		ReleaseSemaphore(&lock);
	} else if (type == NT_TASK || type == NT_PROCESS) {
		uni_signal(task, signals);
	}
	return 0;
}

/* WaitPPC(mask): the signals of mask that came, taken. */
static ULONG fWaitPPC(struct mirror *m, ULONG mask, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG got, recvd;
	if (!mask)
		return 0;
	for (;;) {
		ObtainSemaphore(&lock);
		recvd = L(m->taskPPC + TC_SIGRECVD);
		got = recvd & mask;
		if (got) {
			S(m->taskPPC + TC_SIGRECVD, recvd & ~got);
			S(m->taskPPC + TC_SIGWAIT, 0);
			ReleaseSemaphore(&lock);
			breaksTaken(m, got);
			return got;
		}
		S(m->taskPPC + TC_SIGWAIT, mask);
		setByte(m->taskPPC + 15, TS_WAIT);
		ReleaseSemaphore(&lock);
		m->where = 0x303;
		waitWakeInCode(m);
		setByte(m->taskPPC + 15, TS_RUN);
	}
}

static ULONG fSetTaskPriPPC(struct mirror *m, ULONG task, ULONG pri, ULONG c, ULONG d, ULONG e) {
	ULONG old = (ULONG) (LONG) (BYTE) getByte(task + 9);
	if (task)
		setByte(task + 9, pri);
	return old;
}

/* Semaphores (SignalSemaphorePPC: exec's SignalSemaphore and 6 bytes).
 * Exclusive only: shared obtains are exclusive too. Waiters sleep in
 * waitWake; a release wakes all mirrors waiting for that semaphore. */
#define SS_NESTCOUNT	14
#define SS_WAITQUEUE	16
#define SS_OWNER	40
#define SS_QUEUECOUNT	44
#define SSPPC_SIZE	52
#define SSPPC_SUCCESS	((ULONG) -1)
#define ATTEMPT_SUCCESS	((ULONG) -1)
#define ATTEMPT_FAILURE	0

static ULONG fInitSemaphorePPC(struct mirror *m, ULONG sem, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG i;
	if (!sem)
		return 0;
	setByte(sem + 8, NT_SIGNALSEM);
	for (i = 14; i < SSPPC_SIZE; i += 2)
		setWord(sem + i, 0);
	newList(sem + SS_WAITQUEUE);
	setWord(sem + SS_QUEUECOUNT, 0xffff);		/* -1: free, as exec */
	return SSPPC_SUCCESS;
}

static ULONG fFreeSemaphorePPC(struct mirror *m, ULONG sem, ULONG b, ULONG c, ULONG d, ULONG e) {
	return 0;
}

static int takeSemaphore(struct mirror *m, ULONG sem) {
	ULONG owner = L(sem + SS_OWNER);
	if (owner && owner != m->taskPPC)
		return 0;
	S(sem + SS_OWNER, m->taskPPC);
	setWord(sem + SS_NESTCOUNT, getWord(sem + SS_NESTCOUNT) + 1);
	setWord(sem + SS_QUEUECOUNT, getWord(sem + SS_QUEUECOUNT) + 1);
	return 1;
}

static ULONG fObtainSemaphorePPC(struct mirror *m, ULONG sem, ULONG b, ULONG c, ULONG d, ULONG e) {
	if (!sem)
		return 0;
	for (;;) {
		ObtainSemaphore(&lock);
		if (takeSemaphore(m, sem)) {
			m->waitSem = 0;
			ReleaseSemaphore(&lock);
			return 0;
		}
		m->waitSem = sem;
		ReleaseSemaphore(&lock);
		m->where = 0x304;
		waitWakeInCode(m);
	}
}

static ULONG fAttemptSemaphorePPC(struct mirror *m, ULONG sem, ULONG b, ULONG c, ULONG d, ULONG e) {
	int ok;
	if (!sem)
		return ATTEMPT_FAILURE;
	ObtainSemaphore(&lock);
	ok = takeSemaphore(m, sem);
	ReleaseSemaphore(&lock);
	return ok ? ATTEMPT_SUCCESS : ATTEMPT_FAILURE;
}

static ULONG fReleaseSemaphorePPC(struct mirror *m, ULONG sem, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG nest;
	struct mirror *t;
	if (!sem)
		return 0;
	ObtainSemaphore(&lock);
	if (L(sem + SS_OWNER) != m->taskPPC) {
		ReleaseSemaphore(&lock);
		logLine("%s: ReleaseSemaphorePPC($%08lx): not obtained by this task", (ULONG) m->name, sem);
		return 0;
	}
	nest = getWord(sem + SS_NESTCOUNT) - 1;
	setWord(sem + SS_NESTCOUNT, nest);
	setWord(sem + SS_QUEUECOUNT, getWord(sem + SS_QUEUECOUNT) - 1);
	if (!(nest & 0xffff)) {
		S(sem + SS_OWNER, 0);
		for (t = mirrors; t; t = t->next)
			if (t->waitSem == sem && t->proc)
				Signal(&t->proc->pr_Task, WAKE);
	}
	ReleaseSemaphore(&lock);
	return 0;
}

/* TrySemaphorePPC(sem, timeout in us): ATTEMPT_SUCCESS or ATTEMPT_FAILURE
 * (polls every 1 ms). */
static ULONG fTrySemaphorePPC(struct mirror *m, ULONG sem, ULONG timeout, ULONG c, ULONG d, ULONG e) {
	for (;;) {
		if (fAttemptSemaphorePPC(m, sem, 0, 0, 0, 0) == ATTEMPT_SUCCESS)
			return ATTEMPT_SUCCESS;
		if (timeout < 1000 || !m->timer)
			return ATTEMPT_FAILURE;
		timeout -= 1000;
		m->timer->tr_node.io_Command = TR_ADDREQUEST;
		m->timer->tr_time.tv_secs = 0;
		m->timer->tr_time.tv_micro = 1000;
		DoIO(&m->timer->tr_node);
	}
}

/* Public semaphores and ports: by name, in tables here. */
#define PUBLIC_MAX 128
static ULONG pubSems[PUBLIC_MAX], pubPorts[PUBLIC_MAX];

static int nameIs(ULONG node, const char *name) {
	char a[64];
	amigaString(a, L(node + 10), sizeof a);
	return strcmp(a, name) == 0;
}

static ULONG findPublic(ULONG *table, ULONG nameAddress) {
	char name[64];
	int i;
	if (!nameAddress)
		return 0;
	amigaString(name, nameAddress, sizeof name);
	for (i = 0; i < PUBLIC_MAX; i++)
		if (table[i] && nameIs(table[i], name))
			return table[i];
	return 0;
}

/* 1 if added; 0 if the table is full, or "unique" and the name is used. */
static int addPublic(ULONG *table, ULONG node, int unique) {
	int i, free = -1;
	char name[64];
	amigaString(name, L(node + 10), sizeof name);
	for (i = 0; i < PUBLIC_MAX; i++) {
		if (table[i] == node)
			return 1;
		if (unique && table[i] && nameIs(table[i], name))
			return 0;
		if (!table[i] && free < 0)
			free = i;
	}
	if (free < 0)
		return 0;
	table[free] = node;
	return 1;
}

static void remPublic(ULONG *table, ULONG node) {
	int i;
	for (i = 0; i < PUBLIC_MAX; i++)
		if (table[i] == node)
			table[i] = 0;
}

static ULONG fAddSemaphorePPC(struct mirror *m, ULONG sem, ULONG b, ULONG c, ULONG d, ULONG e) {
	int ok;
	fInitSemaphorePPC(m, sem, 0, 0, 0, 0);
	ObtainSemaphore(&lock);
	ok = addPublic(pubSems, sem, 0);
	ReleaseSemaphore(&lock);
	return ok ? SSPPC_SUCCESS : 0;
}

static ULONG fAddUniqueSemaphorePPC(struct mirror *m, ULONG sem, ULONG b, ULONG c, ULONG d, ULONG e) {
	int ok;
	fInitSemaphorePPC(m, sem, 0, 0, 0, 0);
	ObtainSemaphore(&lock);
	ok = addPublic(pubSems, sem, 1);
	ReleaseSemaphore(&lock);
	return ok ? (ULONG) -1 : 0;		/* UNISEM_SUCCESS, UNISEM_NOTUNIQUE */
}

static ULONG fRemSemaphorePPC(struct mirror *m, ULONG sem, ULONG b, ULONG c, ULONG d, ULONG e) {
	ObtainSemaphore(&lock);
	remPublic(pubSems, sem);
	ReleaseSemaphore(&lock);
	return 0;
}

static ULONG fFindSemaphorePPC(struct mirror *m, ULONG name, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG sem;
	ObtainSemaphore(&lock);
	sem = findPublic(pubSems, name);
	ReleaseSemaphore(&lock);
	return sem;
}

/* Ports (MsgPortPPC: exec's MsgPort, a List at 34 and a SignalSemaphorePPC
 * at 48; 100 bytes). A port whose mp_SigTask is an Amiga task is a 68k
 * port: messages go to it through exec. */
#define MP_FLAGS	14
#define MP_SIGBIT	15
#define MP_SIGTASK	16
#define MP_MSGLIST	20
#define MP_PPC_INTMSG	34
#define MP_PPC_SEM	48
#define MSGPORTPPC_SIZE	100
#define MN_REPLYPORT	14
#define MN_LENGTH	18

static int portIsPPC(ULONG port) {
	ULONG task = L(port + MP_SIGTASK);
	return task && getByte(task + 8) == NT_PPCTASK;
}

static ULONG fCreateMsgPortPPC(struct mirror *m, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG port = fAllocVecPPC(m, MSGPORTPPC_SIZE, MEMF_PUBLIC | MEMF_CLEAR, 32, 0, 0);
	LONG bit;
	if (!port)
		return 0;
	bit = (LONG) fAllocSignalPPC(m, (ULONG) -1, 0, 0, 0, 0);
	if (bit < 0) {
		fFreeVecPPC(m, port, 0, 0, 0, 0);
		return 0;
	}
	setByte(port + 8, NT_MSGPORT);
	setByte(port + MP_FLAGS, 0);			/* PA_SIGNAL */
	setByte(port + MP_SIGBIT, bit);
	S(port + MP_SIGTASK, m->taskPPC);
	newList(port + MP_MSGLIST);
	newList(port + MP_PPC_INTMSG);
	fInitSemaphorePPC(m, port + MP_PPC_SEM, 0, 0, 0, 0);
	return port;
}

static ULONG fDeleteMsgPortPPC(struct mirror *m, ULONG port, ULONG b, ULONG c, ULONG d, ULONG e) {
	if (!port)
		return 0;
	ObtainSemaphore(&lock);
	remPublic(pubPorts, port);
	ReleaseSemaphore(&lock);
	fFreeSignalPPC(m, getByte(port + MP_SIGBIT), 0, 0, 0, 0);
	return fFreeVecPPC(m, port, 0, 0, 0, 0);
}

static ULONG fAddPortPPC(struct mirror *m, ULONG port, ULONG b, ULONG c, ULONG d, ULONG e) {
	ObtainSemaphore(&lock);
	addPublic(pubPorts, port, 0);
	ReleaseSemaphore(&lock);
	return 0;
}

static ULONG fAddUniquePortPPC(struct mirror *m, ULONG port, ULONG b, ULONG c, ULONG d, ULONG e) {
	int ok;
	ObtainSemaphore(&lock);
	ok = addPublic(pubPorts, port, 1);
	ReleaseSemaphore(&lock);
	return ok ? (ULONG) -1 : 0;		/* UNIPORT_SUCCESS, UNIPORT_NOTUNIQUE */
}

static ULONG fRemPortPPC(struct mirror *m, ULONG port, ULONG b, ULONG c, ULONG d, ULONG e) {
	ObtainSemaphore(&lock);
	remPublic(pubPorts, port);
	ReleaseSemaphore(&lock);
	return 0;
}

static ULONG fFindPortPPC(struct mirror *m, ULONG name, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG port;
	ObtainSemaphore(&lock);
	port = findPublic(pubPorts, name);
	ReleaseSemaphore(&lock);
	return port;
}

/* A message onto a PPC port's list, its task signalled; under no lock. */
static void putPPC(ULONG port, ULONG msg) {
	ObtainSemaphore(&lock);
	setByte(msg + 8, NT_MESSAGE);
	addTail(port + MP_MSGLIST, msg);
	if ((getByte(port + MP_FLAGS) & 3) == 0)	/* PA_SIGNAL */
		signalTaskPPC(L(port + MP_SIGTASK), 1UL << getByte(port + MP_SIGBIT));
	ReleaseSemaphore(&lock);
}

static ULONG fPutMsgPPC(struct mirror *m, ULONG port, ULONG msg, ULONG c, ULONG d, ULONG e) {
	if (!port || !msg)
		return 0;
	if (portIsPPC(port))
		putPPC(port, msg);
	else
		call68K(m, L(4), EXEC_PUTMSG, 0, 0, port, msg);
	return 0;
}

static ULONG fGetMsgPPC(struct mirror *m, ULONG port, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG msg;
	if (!port)
		return 0;
	ObtainSemaphore(&lock);
	msg = remHead(port + MP_MSGLIST);
	ReleaseSemaphore(&lock);
	return msg;
}

static ULONG fReplyMsgPPC(struct mirror *m, ULONG msg, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG port;
	if (!msg)
		return 0;
	port = L(msg + MN_REPLYPORT);
	if (!port) {
		setByte(msg + 8, NT_FREEMSG);
	} else if (portIsPPC(port)) {
		putPPC(port, msg);
		setByte(msg + 8, NT_REPLYMSG);
	} else {
		call68K(m, L(4), EXEC_REPLYMSG, 0, 0, 0, msg);
	}
	return 0;
}

static ULONG fWaitPortPPC(struct mirror *m, ULONG port, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG head;
	if (!port)
		return 0;
	for (;;) {
		ObtainSemaphore(&lock);
		head = L(port + MP_MSGLIST);
		ReleaseSemaphore(&lock);
		if (L(head))
			return head;
		fWaitPPC(m, 1UL << getByte(port + MP_SIGBIT), 0, 0, 0, 0);
	}
}

/* SetReplyPortPPC(msg, port): the old reply port. */
static ULONG fSetReplyPortPPC(struct mirror *m, ULONG msg, ULONG port, ULONG c, ULONG d, ULONG e) {
	ULONG old = L(msg + MN_REPLYPORT);
	S(msg + MN_REPLYPORT, port);
	return old;
}

/* Messages between the PPC and the 68k side (XMsg): a message header and
 * the body, in the card's memory. */
static ULONG fAllocXMsgPPC(struct mirror *m, ULONG bodySize, ULONG replyPort, ULONG c, ULONG d, ULONG e) {
	ULONG length = 20 + bodySize, msg;
	if (length > 0xffff)
		return 0;
	msg = fAllocVecPPC(m, length, MEMF_PUBLIC | MEMF_CLEAR, 32, 0, 0);
	if (!msg)
		return 0;
	setByte(msg + 8, NT_MESSAGE);
	S(msg + MN_REPLYPORT, replyPort);
	setWord(msg + MN_LENGTH, length);
	return msg;
}

static ULONG fFreeXMsgPPC(struct mirror *m, ULONG msg, ULONG b, ULONG c, ULONG d, ULONG e) {
	return fFreeVecPPC(m, msg, 0, 0, 0, 0);
}

/* PutXMsgPPC(port, msg): to a 68k port. */
static ULONG fPutXMsgPPC(struct mirror *m, ULONG port, ULONG msg, ULONG c, ULONG d, ULONG e) {
	if (port && msg)
		call68K(m, L(4), EXEC_PUTMSG, 0, 0, port, msg);
	return 0;
}

/* The 68k side's PutXMsg: a 68k message to a PPC port. */
void wos_putXMsg(ULONG port, ULONG msg) {
	if (port && msg)
		putPPC(port, msg);
}

/* ---- CreateTaskPPC / DeleteTaskPPC ------------------------------------- */

/* A new PPC task gets a 68k helper process (powerpc.library's childEntry,
 * started through its createChild by Run68K) that does an ordinary RunPPC
 * of the task's code: so it has a 68k task for its Run68K calls, like any
 * other. The creator waits until the helper's RunPPC has made the TaskPPC.
 * Helpers take the starts in the order they were queued. */
#define TASKATTR_CODE		0x80100000
#define TASKATTR_EXITCODE	0x80100001
#define TASKATTR_NAME		0x80100002
#define TASKATTR_PRI		0x80100003
#define TASKATTR_STACKSIZE	0x80100004
#define TASKATTR_R2		0x80100005
#define TASKATTR_R3		0x80100006
#define TASKATTR_INHERITR2	0x80100013

struct childStart {
	struct childStart *next;
	ULONG args;		/* PPCArgs and the name (card memory, AllocVecPPC) */
	struct mirror *creator;
	ULONG taskPPC;		/* set by wos_runPPC once the helper's RunPPC made it */
	int taken, failed;
	ULONG startMsg;		/* PowerUP: a message for the task, replied at its end */
};
static ULONG replyMessage(ULONG msg);

static struct childStart *childStarts;	/* under lock */
static ULONG childCreate, childEntry;	/* powerpc.library's (WOS_SETCHILD) */

void wos_setFlip(ULONG flip) {
	flipHelper = flip;
}

void wos_setChild(ULONG create, ULONG entry) {
	childCreate = create;
	childEntry = entry;
}

/* The helper: the PPCArgs to RunPPC, 0 if none. */
ULONG wos_childStart(void) {
	struct childStart *cs;
	ULONG args = 0;
	ObtainSemaphore(&lock);
	for (cs = childStarts; cs; cs = cs->next)
		if (!cs->taken) {
			cs->taken = 1;
			args = cs->args;
			break;
		}
	ReleaseSemaphore(&lock);
	return args;
}

/* Under lock, from wos_runPPC: a helper's RunPPC has its TaskPPC. */
static void childStarted(ULONG args, struct mirror *m) {
	struct childStart *cs;
	for (cs = childStarts; cs; cs = cs->next)
		if (cs->args == args && !cs->taskPPC) {
			cs->taskPPC = m->taskPPC;
			m->startMsg = cs->startMsg;
			if (cs->creator && cs->creator->proc)
				Signal(&cs->creator->proc->pr_Task, WAKE);
		}
}

/* The helper's RunPPC returned (or could not start). */
void wos_childEnd(ULONG args) {
	struct childStart **p, *cs;
	ObtainSemaphore(&lock);
	for (p = &childStarts; (cs = *p); p = &cs->next)
		if (cs->args == args) {
			if (!cs->taskPPC) {
				cs->failed = 1;		/* the creator still waits */
				if (cs->creator && cs->creator->proc)
					Signal(&cs->creator->proc->pr_Task, WAKE);
			} else {
				*p = cs->next;
				if (cs->startMsg) {
					struct mirror *t = mirrorOfTaskPPC(cs->taskPPC);
					if (t)
						t->startMsg = 0;
					replyMessage(cs->startMsg);	/* takes the lock too: a semaphore nests */
				}
				FreeVec(cs);
			}
			break;
		}
	ReleaseSemaphore(&lock);
}

/* A new PPC task running code (r2, r3-r10 = regs) with its own 68k
 * helper; its TaskPPC, 0 if it could not start. who: for the log. */
static ULONG startTask(struct mirror *m, ULONG code, ULONG r2, const ULONG *regs, const char *text,
		ULONG pri, ULONG stackSize, const char *who, ULONG startMsg) {
	ULONG args, param[3], proc, taskPPC, *pp;
	struct childStart *cs, **p;
	int i, failed;

	if (!childCreate) {
		logLine("%s: %s: powerpc.library (68k) too old or not open: no helper for PPC tasks", (ULONG) m->name, (ULONG) who);
		return 0;
	}
	/* PPCArgs, then the name (the helper process's; the TaskPPC gets
	 * "_PPC" appended, as for other tasks) */
	args = fAllocVecPPC(m, PP_SIZE + 64, MEMF_PUBLIC | MEMF_CLEAR, 32, 0, 0);
	if (!args)
		return 0;
	pp = (ULONG *) args;				/* card memory: Amiga = host */
	pp[PP_CODE / 4] = code;
	pp[PP_FLAGS / 4] = PPF_LINEAR;
	pp[PP_REGS / 4 + 12] = r2;			/* a4 = r2 */
	for (i = 0; i < 8; i++)				/* r3-r10: d0, d1, d2-d7 */
		pp[PP_REGS / 4 + i] = regs[i];
	strncpy((char *) (args + PP_SIZE), text, 63);

	cs = AllocVec(sizeof *cs, MEMF_PUBLIC | MEMF_CLEAR);
	if (!cs) {
		fFreeVecPPC(m, args, 0, 0, 0, 0);
		return 0;
	}
	cs->args = args;
	cs->creator = m;
	cs->startMsg = startMsg;
	ObtainSemaphore(&lock);
	for (p = &childStarts; *p; p = &(*p)->next)
		;
	*p = cs;					/* queued in order */
	ReleaseSemaphore(&lock);

	param[0] = args + PP_SIZE;			/* name */
	param[1] = pri;
	param[2] = stackSize;
	/* param is on this host stack, which is in the card's memory */
	proc = call68K(m, childCreate, 0, 0, 0, (ULONG) param, 0);

	taskPPC = 0;
	failed = !proc;
	for (;;) {
		ObtainSemaphore(&lock);
		if (cs->taskPPC || cs->failed || failed) {
			taskPPC = cs->taskPPC;
			if (!taskPPC) {
				for (p = &childStarts; *p; p = &(*p)->next)
					if (*p == cs) {
						*p = cs->next;
						break;
					}
			}
			cs->creator = NULL;
			ReleaseSemaphore(&lock);
			break;
		}
		ReleaseSemaphore(&lock);
		m->where = 0x305;
		waitWake(m);
	}
	if (!taskPPC) {
		FreeVec(cs);
		if (failed)
			fFreeVecPPC(m, args, 0, 0, 0, 0);	/* else the helper frees it */
		logLine("%s: %s \"%s\": the task could not be started", (ULONG) m->name, (ULONG) who, (ULONG) text);
		return 0;
	}
	logLine("%s: %s \"%s\": TaskPPC $%08lx", (ULONG) m->name, (ULONG) who, (ULONG) text, taskPPC);
	return taskPPC;
}

static ULONG fCreateTaskPPC(struct mirror *m, ULONG tags, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG code, name, r2, regs[8], item;
	char text[48];
	int i;

	item = findTag(TASKATTR_CODE, tags);
	code = item ? L(item + 4) : 0;
	if (!code) {
		logLine("%s: CreateTaskPPC: no TASKATTR_CODE", (ULONG) m->name);
		return 0;
	}
	if (findTag(TASKATTR_EXITCODE, tags))
		logLine("%s: CreateTaskPPC: TASKATTR_EXITCODE is not supported yet", (ULONG) m->name);
	/* r2: given, or the creator's (TASKATTR_INHERITR2, and by default) */
	r2 = m->jit ? jit_get_r2(m->jit) : 0;
	if (findTag(TASKATTR_R2, tags))
		r2 = L(findTag(TASKATTR_R2, tags) + 4);
	for (i = 0; i < 8; i++) {
		item = findTag(TASKATTR_R3 + i, tags);
		regs[i] = item ? L(item + 4) : 0;
	}
	item = findTag(TASKATTR_NAME, tags);
	name = item ? L(item + 4) : 0;
	if (name)
		amigaString(text, name, sizeof text);
	else
		strcpy(text, "PPC task");
	item = findTag(TASKATTR_PRI, tags);
	{
		ULONG pri = item ? L(item + 4) : 0, stack;
		item = findTag(TASKATTR_STACKSIZE, tags);
		stack = item ? L(item + 4) : 0;
		return startTask(m, code, r2, regs, text, pri, stack, "CreateTaskPPC", 0);
	}
}

/* DeleteTaskPPC(task): NULL or itself ends the calling task (its RunPPC
 * returns); other tasks cannot be ended yet. */
static ULONG fDeleteTaskPPC(struct mirror *m, ULONG task, ULONG b, ULONG c, ULONG d, ULONG e) {
	if (task && task != m->taskPPC) {
		logLine("%s: DeleteTaskPPC($%08lx): ending another task is not supported yet", (ULONG) m->name, task);
		return 0;
	}
	if (!m->active)
		return 0;
	ppcn_enter_exit(m->active->hostSP);
}

/* By index: LVO -300 - 6 * index. Names: SonnetAmiga common/sonnet_lib.fd. */
static const char *const wosNames[] = {
	"Run68K", "WaitFor68K", "SPrintF", "Run68KLowLevel", "AllocVecPPC", "FreeVecPPC",
	"CreateTaskPPC", "DeleteTaskPPC", "FindTaskPPC", "InitSemaphorePPC", "FreeSemaphorePPC",
	"AddSemaphorePPC", "RemSemaphorePPC", "ObtainSemaphorePPC", "AttemptSemaphorePPC",
	"ReleaseSemaphorePPC", "FindSemaphorePPC", "InsertPPC", "AddHeadPPC", "AddTailPPC",
	"RemovePPC", "RemHeadPPC", "RemTailPPC", "EnqueuePPC", "FindNamePPC", "FindTagItemPPC",
	"GetTagDataPPC", "NextTagItemPPC", "AllocSignalPPC", "FreeSignalPPC", "SetSignalPPC",
	"SignalPPC", "WaitPPC", "SetTaskPriPPC", "Signal68K", "SetCache", "SetExcHandler",
	"RemExcHandler", "Super", "User", "SetHardware", "ModifyFPExc", "WaitTime", "ChangeStack",
	"LockTaskList", "UnLockTaskList", "SetExcMMU", "ClearExcMMU", "ChangeMMU", "GetInfo",
	"CreateMsgPortPPC", "DeleteMsgPortPPC", "AddPortPPC", "RemPortPPC", "FindPortPPC",
	"WaitPortPPC", "PutMsgPPC", "GetMsgPPC", "ReplyMsgPPC", "FreeAllMem", "CopyMemPPC",
	"AllocXMsgPPC", "FreeXMsgPPC", "PutXMsgPPC", "GetSysTimePPC", "AddTimePPC", "SubTimePPC",
	"CmpTimePPC", "SetReplyPortPPC", "SnoopTask", "EndSnoopTask", "GetHALInfo", "SetScheduling",
	"FindTaskByID", "SetNiceValue", "TrySemaphorePPC", "AllocPrivateMem", "FreePrivateMem",
	"ResetPPC", "NewListPPC", "SetExceptPPC", "ObtainSemaphoreSharedPPC",
	"AttemptSemaphoreSharedPPC", "ProcurePPC", "VacatePPC", "CauseInterrupt", "CreatePoolPPC",
	"DeletePoolPPC", "AllocPooledPPC", "FreePooledPPC", "RawDoFmtPPC", "PutPublicMsgPPC",
	"AddUniquePortPPC", "AddUniqueSemaphorePPC", "IsExceptionMode", "CreateMsgFramePPC",
	"SendMsgFramePPC", "FreeMsgFramePPC", "StartSystem",
};

static const wosFunction wosFunctions[PPCN_WOS_PPCFUNCS] = {
	[0] = fRun68K,
	[1] = fWaitFor68K,
	[2] = fSPrintF,
	[4] = fAllocVecPPC,
	[5] = fFreeVecPPC,
	[8] = fFindTaskPPC,
	[17] = fInsertPPC,
	[18] = fAddHeadPPC,
	[19] = fAddTailPPC,
	[20] = fRemovePPC,
	[21] = fRemHeadPPC,
	[22] = fRemTailPPC,
	[23] = fEnqueuePPC,
	[24] = fFindNamePPC,
	[25] = fFindTagItemPPC,
	[26] = fGetTagDataPPC,
	[27] = fNextTagItemPPC,
	[6] = fCreateTaskPPC,
	[7] = fDeleteTaskPPC,
	[9] = fInitSemaphorePPC,
	[10] = fFreeSemaphorePPC,
	[11] = fAddSemaphorePPC,
	[12] = fRemSemaphorePPC,
	[13] = fObtainSemaphorePPC,
	[14] = fAttemptSemaphorePPC,
	[15] = fReleaseSemaphorePPC,
	[16] = fFindSemaphorePPC,
	[28] = fAllocSignalPPC,
	[29] = fFreeSignalPPC,
	[30] = fSetSignalPPC,
	[31] = fSignalPPC,
	[32] = fWaitPPC,
	[33] = fSetTaskPriPPC,
	[50] = fCreateMsgPortPPC,
	[51] = fDeleteMsgPortPPC,
	[52] = fAddPortPPC,
	[53] = fRemPortPPC,
	[54] = fFindPortPPC,
	[55] = fWaitPortPPC,
	[56] = fPutMsgPPC,
	[57] = fGetMsgPPC,
	[58] = fReplyMsgPPC,
	[61] = fAllocXMsgPPC,
	[62] = fFreeXMsgPPC,
	[63] = fPutXMsgPPC,
	[68] = fSetReplyPortPPC,
	[75] = fTrySemaphorePPC,
	[81] = fObtainSemaphorePPC,	/* shared: exclusive here */
	[82] = fAttemptSemaphorePPC,
	[92] = fAddUniquePortPPC,
	[93] = fAddUniqueSemaphorePPC,
	[34] = fSignal68K,
	[35] = fSetCache,
	[38] = fSuper,
	[39] = fUser,
	[42] = fWaitTime,
	[43] = fChangeStack,
	[49] = fGetInfo,
	[60] = fCopyMemPPC,
	[64] = fGetSysTimePPC,
	[65] = fAddTimePPC,
	[66] = fSubTimePPC,
	[67] = fCmpTimePPC,
	[79] = fNewListPPC,
	[86] = fCreatePoolPPC,
	[87] = fDeletePoolPPC,
	[88] = fAllocPooledPPC,
	[89] = fFreePooledPPC,
};

static UBYTE wosReported[PPCN_WOS_PPCFUNCS];

/* From ppcn_wos_common (wosentry.S): r2 is set, the arguments follow
 * PowerPCBase. */
static const char *wosName(int index) {
	if (index >= 0x8000)
		return pupName(index - 0x8000);
	return index < (int) (sizeof wosNames / sizeof wosNames[0]) && wosNames[index] ? wosNames[index] : "(private)";
}

ULONG ppcn_wos_dispatch(ULONG index, ULONG base, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e) {
	struct mirror *m = current();

	ULONG result;
	int traced = 0;

	if (index >= PPCN_WOS_PPCFUNCS)
		return 0;
	if (m) {
		m->where = 0x1000 + index;
		statCheck(m);
	}
	if (m && index != 0)
		record(m, REC_FUNC, index, a, b, c);
	if (m && index != 0 && m->traced < TRACE_CALLS) {
		m->traced++;
		traced = 1;
		logLine("%s: %s($%08lx, $%08lx, $%08lx)", (ULONG) m->name,
			(ULONG) (index < sizeof wosNames / sizeof wosNames[0] ? wosNames[index] : "(private)"), a, b, c);
	}
	if (wosFunctions[index]) {
		result = wosFunctions[index](m, a, b, c, d, e);
		if (m)
			m->where = 0x2000 + index;
		if (traced && index != 0)
			logLine("%s:   -> $%08lx", (ULONG) m->name, result);
		return result;
	}
	if (!wosReported[index]) {
		wosReported[index] = 1;
		logLine("WarpOS %s (LVO %ld) called by PPC code: not implemented yet",
			(ULONG) (index < sizeof wosNames / sizeof wosNames[0] ? wosNames[index] : "(private)"),
			(LONG) PPCN_WOS_PPCLVO(index));
	}
	return 0;
}

/* PowerUP (ppc.library): the ELF loader and its PPC-side functions. */
#include "pup.c"
