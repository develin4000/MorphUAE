/*
 * powerpc.library (WarpOS) for MorphUAE: the 68k side.
 *
 * Functions that need no PPC (memory, messages, debug output) are done here;
 * the others go to ppcnative.library on the host. The library refuses to
 * load without the host (native code off in MorphUAE, or ppcnative.library
 * missing), so programs see a machine without a PPC card.
 *
 * RunPPC: the host runs the PPC code in a process of its own while the
 * calling task waits here, doing the Run68K calls the PPC code makes
 * (host/wos.c). Each task gets a PPC stack in the card's memory, kept
 * until the library is expunged.
 *
 * PPC code calls the PPC-side functions (LVO -300 and below) through the
 * address in each slot's JMP; lib_init puts the host's there.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "host.h"

APTR wos_AllocVec32(__REGD0(ULONG size), __REGD1(ULONG attributes));
void wos_FreeVec32(__REGA1(APTR memory));
ULONG wos_RunPPC(__REGA0(ULONG *args));
static void childEntry(void);
static ULONG createChild(__REGA0(ULONG *param));
void ppcn_flip(void);

/* A task that has called RunPPC: its PPC stack (TaskPPC first). */
struct ppcTask {
	struct MinNode node;
	struct Task *task;
	APTR stack;
	ULONG stackSize;
	BYTE asyncSignal; /* an asynchronous RunPPC's, -1 if none */
};

static struct SignalSemaphore tasksLock;
static struct MinList tasks;

int lib_init(struct Library *base) {
	ULONG start, size, low, high;
	int i;

	if (!host_open()) return 0;

	/* PPC code reads the slots at the base's address: in card memory, the
	 * Amiga address is the host's. */
	start = host_call(PPCN_OP_INFO, PPCN_INFO_MEM_START, 0, 0, 0, 0);
	size = host_call(PPCN_OP_INFO, PPCN_INFO_MEM_SIZE, 0, 0, 0, 0);
	low = (ULONG) base - base->lib_NegSize;
	high = (ULONG) base + base->lib_PosSize;
	if (low < start || high > start + size) {
		host_log("powerpc.library: its base ($%08lx) is not in the card's memory ($%08lx, %ld bytes): PPC code could not call it",
			(ULONG) base, start, size);
		host_close();
		return 0;
	}
	for (i = 0; i < PPCN_WOS_PPCFUNCS; i++)
		*(ULONG *) ((UBYTE *) base + PPCN_WOS_PPCLVO(i) + 2) = HOST1(WOS_PPCFUNC, i);
	CacheClearU();

	HOST2(WOS_SETCHILD, createChild, childEntry);
	HOST1(WOS_SETFLIP, ppcn_flip);
	InitSemaphore(&tasksLock);
	tasks.mlh_Head = (struct MinNode *) &tasks.mlh_Tail; /* NewList (amiga.lib) */
	tasks.mlh_Tail = NULL;
	tasks.mlh_TailPred = (struct MinNode *) &tasks.mlh_Head;
	host_log("powerpc.library " LIB_VERSION_STRING " opened the host, base $%08lx", (ULONG) base);
	return 1;
}

void lib_exit(void) {
	struct ppcTask *t;

	host_close();
	while ((t = (struct ppcTask *) RemHead((struct List *) &tasks))) {
		wos_FreeVec32(t->stack);
		FreeVec(t);
	}
}

/* The task's entry, with a new PPC stack if it has none: 1 MB and twice
 * its 68k stack (WarpOS gives 512 KB and that; ChangeStack cannot make it
 * bigger yet). */
static struct ppcTask *ppcTask(struct Task *task) {
	struct ppcTask *t;
	ULONG size;

	ObtainSemaphore(&tasksLock);
	for (t = (struct ppcTask *) tasks.mlh_Head; t->node.mln_Succ; t = (struct ppcTask *) t->node.mln_Succ)
		if (t->task == task) {
			ReleaseSemaphore(&tasksLock);
			return t;
		}
	t = AllocVec(sizeof *t, MEMF_PUBLIC | MEMF_CLEAR);
	if (t) {
		size = (0x100000 + 2 * ((ULONG) task->tc_SPUpper - (ULONG) task->tc_SPLower) + TASKPPC_SIZE + 4095) & ~4095UL;
		t->stack = wos_AllocVec32(size, MEMF_PUBLIC | MEMF_PPC | MEMF_CLEAR);
		if (t->stack) {
			t->task = task;
			t->stackSize = size;
			t->asyncSignal = -1;
			AddTail((struct List *) &tasks, (struct Node *) t);
		} else {
			FreeVec(t);
			t = NULL;
		}
	}
	ReleaseSemaphore(&tasksLock);
	return t;
}

/* ULONG ppcn_run68k(APTR args): a Run68K for the PPC code. d0-d7/a0-a6
 * from PP_REGS, the function at PP_CODE + PP_OFFSET (a library's LVO when
 * PP_OFFSET is set), up to 1 KB of stack arguments from PP_STACK + 24; the
 * registers go back into PP_REGS. (fp0-fp7 are not passed yet.) */
ULONG ppcn_run68k(APTR args);

__asm__(
	"	.text\n"
	"	.even\n"
	"	.globl	_ppcn_run68k\n"
	"_ppcn_run68k:\n"
	"	movem.l	d2-d7/a2-a6,-(sp)\n"
	"	move.l	48(sp),a0\n"
	"	move.l	a0,-(sp)\n"
	"	move.l	12(a0),d0\n"		/* PP_STACK */
	"	beq.s	ppcn_r68_nostack\n"
	"	move.l	16(a0),d1\n"		/* PP_STACKSIZE */
	"	beq.s	ppcn_r68_nostack\n"
	"	cmp.l	#1024,d1\n"
	"	bls.s	ppcn_r68_size\n"
	"	move.l	#1024,d1\n"
	"ppcn_r68_size:\n"
	"	lea	-1024(sp),sp\n"
	"	move.l	d0,a1\n"
	"	lea	24(a1),a1\n"
	"	move.l	sp,a2\n"
	"	addq.l	#3,d1\n"
	"	lsr.l	#2,d1\n"
	"	subq.l	#1,d1\n"
	"ppcn_r68_copy:\n"
	"	move.l	(a1)+,(a2)+\n"
	"	dbf	d1,ppcn_r68_copy\n"
	"	pea	ppcn_r68_back1k(pc)\n"
	"	bra.s	ppcn_r68_call\n"
	"ppcn_r68_nostack:\n"
	"	pea	ppcn_r68_back(pc)\n"
	"ppcn_r68_call:\n"
	"	move.l	(a0),a1\n"		/* PP_CODE */
	"	add.l	4(a0),a1\n"		/* + PP_OFFSET */
	"	move.l	a1,-(sp)\n"
	"	lea	20(a0),a6\n"		/* PP_REGS */
	"	movem.l	(a6)+,d0-d7/a0-a5\n"
	"	move.l	(a6),a6\n"
	"	rts\n"				/* to the function, which returns below */
	"ppcn_r68_back1k:\n"
	"	lea	1024(sp),sp\n"
	"ppcn_r68_back:\n"
	"	move.l	a6,-(sp)\n"
	"	move.l	4(sp),a6\n"
	"	movem.l	d0-d7/a0-a5,20(a6)\n"
	"	move.l	(sp)+,76(a6)\n"	/* a6: PP_REGS + 56 */
	"	addq.l	#4,sp\n"
	"	movem.l	(sp)+,d2-d7/a2-a6\n"
	"	moveq	#0,d0\n"
	"	rts\n"
);

/* void callRegs(ULONG regs[15], ULONG function): calls the function with
 * d0-d7/a0-a6 from regs, which get the registers it returns with. */
void callRegs(ULONG *regs, ULONG function);

__asm__(
	"	.text\n"
	"	.even\n"
	"	.globl	_callRegs\n"
	"_callRegs:\n"
	"	movem.l	d2-d7/a2-a6,-(sp)\n"	/* 44 bytes */
	"	move.l	48(sp),a0\n"		/* regs */
	"	move.l	a0,-(sp)\n"
	"	pea	callregs_back(pc)\n"
	"	move.l	60(sp),-(sp)\n"	/* function */
	"	movem.l	(a0),d0-d7/a0-a6\n"
	"	rts\n"				/* to the function, which returns below */
	"callregs_back:\n"
	"	move.l	a6,-(sp)\n"
	"	move.l	4(sp),a6\n"
	"	movem.l	d0-d7/a0-a5,(a6)\n"
	"	move.l	(sp)+,56(a6)\n"
	"	addq.l	#4,sp\n"
	"	movem.l	(sp)+,d2-d7/a2-a6\n"
	"	rts\n"
);

/* One Run68K for a display flip of a locked bitmap (host/wos.c run68K):
 * UnLockBitMap, the flip (ScrollVPort, ChangeVPBitMap, ChangeScreenBuffer)
 * and LockBitMapTagList again, instead of a round trip each. */
void flipC(ULONG *args) __attribute__((used));
void flipC(ULONG *args) {
	ULONG *regs = args + PP_REGS / 4, *b = args + PP_FREGS / 4, r[15], base, tags[3];
	ULONG i, n = b[PPCN_FLIP_COUNT];
	if (n > PPCN_FLIP_MAX)
		n = PPCN_FLIP_MAX;
	for (i = 0; i < n; i++) {
		ULONG *l = b + PPCN_FLIP_LOCKS + 4 * i;
		if (l[0]) {
			ULONG k;
			for (k = 0; k < 15; k++)
				r[k] = 0;
			r[8] = l[0];		/* a0: the handle */
			r[14] = l[3];		/* a6: cybergraphics */
			callRegs(r, l[3] - 174);
		}
	}
	callRegs(regs, b[PPCN_FLIP_FUNC]);
	for (i = 0; i < n; i++) {
		ULONG *l = b + PPCN_FLIP_LOCKS + 4 * i;
		base = 0;
		tags[0] = 0x84001007;		/* LBMI_BASEADDRESS */
		tags[1] = (ULONG) &base;
		tags[2] = 0;			/* TAG_DONE */
		for (base = 0; base < 15; base++)
			r[base] = 0;
		base = 0;
		r[8] = l[1];			/* a0: the bitmap */
		r[9] = (ULONG) tags;		/* a1 */
		r[14] = l[3];
		callRegs(r, l[3] - 168);
		l[0] = r[0];
		l[2] = base;
	}
}

/* Entered by ppcn_run68k with the flip's registers and the PPCArgs at
 * 4(sp); returns with the registers the flip returned (ppcn_r68_back
 * stores them into PP_REGS). */
__asm__(
	"	.text\n"
	"	.even\n"
	"	.globl	_ppcn_flip\n"
	"_ppcn_flip:\n"
	"	move.l	4(sp),-(sp)\n"
	"	jsr	_flipC\n"
	"	addq.l	#4,sp\n"
	"	move.l	4(sp),a6\n"
	"	lea	20(a6),a6\n"		/* PP_REGS */
	"	movem.l	(a6)+,d0-d7/a0-a5\n"
	"	move.l	(a6),a6\n"
	"	rts\n"
);

/* Waits for the RunPPC to end, doing its Run68K calls meanwhile.
 * Ctrl-C to F that come meanwhile are passed to the PPC task (its
 * SetSignalPPC / WaitPPC see them) and stay set here too, for 68k code
 * that checks them (CheckSignal through Run68K); a pending one is not
 * waited for again until it is taken (the host clears it here when the PPC
 * code takes it). Other signals stay with the 68k task: PPC programs wait
 * for their windows' signals with exec Wait through Run68K. */
#define BREAKS (SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_D | SIGBREAKF_CTRL_E | SIGBREAKF_CTRL_F)

static ULONG waitPPC(struct Task *task, BYTE signal) {
	ULONG next, status, own = 1UL << signal, pending, got;

	/* those pending at the RunPPC: the host took them already */
	for (;;) {
		pending = SetSignal(0, 0) & BREAKS;
		got = Wait(own | (BREAKS & ~pending));
		if (got & BREAKS) {
			SetSignal(got & BREAKS, got & BREAKS);
			HOST2(WOS_SIGNAL, task, got & BREAKS);
		}
		if (!(got & own))
			continue;
		while ((next = HOST1(WOS_POLL, task)) != PPCN_POLL_WAIT) {
			if (next == PPCN_POLL_FINISHED) {
				status = HOST1(WOS_RESULT, task);
				FreeSignal(signal);
				return status;
			}
			ppcn_run68k((APTR) next);
			HOST1(WOS_DONE68K, task);
		}
	}
}

/* CreateTaskPPC (PPC side, host/wos.c): a helper process for the new PPC
 * task, which RunPPCs its code like any 68k task and so does its Run68K
 * calls. The host gives it the PPCArgs (card memory, AllocVecPPC: freed
 * here). */
static void childEntry(void) {
	struct Library *base = OpenLibrary("powerpc.library", 0); /* stays loaded */
	ULONG *args = (ULONG *) HOST0(WOS_CHILDSTART);
	if (args) {
		wos_RunPPC(args);
		HOST1(WOS_CHILDEND, args);
		wos_FreeVec32(args);
	}
	if (base) CloseLibrary(base);
}

/* By Run68K from the host: a0 = name, priority, PPC stack size (0: the
 * default). The 68k stack: half the PPC one asks for, at least 16 KB (the
 * PPC stack is 1 MB and twice that). */
static ULONG createChild(__REGA0(ULONG *param)) {
	struct Library *DOSBase = OpenLibrary("dos.library", 36);
	ULONG stack = param[2] / 2, proc;
	if (!DOSBase) return 0;
	if (stack < 16384) stack = 16384;
	proc = (ULONG) CreateNewProcTags(NP_Entry, (ULONG) childEntry, NP_Name, param[0],
		NP_Priority, param[1], NP_StackSize, stack, TAG_DONE);
	CloseLibrary(DOSBase);
	return proc;
}

/* -30: run PPC code; PPF_ASYNC returns at once, WaitForPPC then waits. */
ULONG wos_RunPPC(__REGA0(ULONG *args)) {
	struct Task *task = FindTask(NULL);
	struct ppcTask *t = ppcTask(task);
	ULONG status;
	BYTE signal;

	if (!t) return PPERR_MISCERR;
	if (t->asyncSignal >= 0) return PPERR_ASYNCERR;
	signal = AllocSignal(-1);
	if (signal < 0) return PPERR_MISCERR;
	status = HOST5(WOS_RUNPPC, args, task, 1UL << signal, t->stack, t->stackSize);
	if (status != PPERR_SUCCESS) {
		FreeSignal(signal);
		return status;
	}
	if (args[PP_FLAGS / 4] & PPF_ASYNC) {
		t->asyncSignal = signal;
		return PPERR_SUCCESS;
	}
	return waitPPC(task, signal);
}

/* -36: the end of an asynchronous RunPPC */
ULONG wos_WaitForPPC(__REGA0(ULONG *args)) {
	struct Task *task = FindTask(NULL);
	struct ppcTask *t = ppcTask(task);
	BYTE signal;

	if (!t || t->asyncSignal < 0) return PPERR_WAITERR;
	signal = t->asyncSignal;
	t->asyncSignal = -1;
	return waitPPC(task, signal);
}

/* -42: CPUF_* of the card's CPU */
ULONG wos_GetCPU(void) {
	return host_call(PPCN_OP_INFO, PPCN_INFO_WOS_CPU, 0, 0, 0, 0);
}

/* -48: the debug level of the original's serial output: nothing to do. */
void wos_PowerDebugMode(__REGD0(ULONG level)) {
}

/* -54: memory aligned to 32 bytes (the PPC's cache line). The address of
 * the AllocVec block is kept in the long before the aligned one. */
APTR wos_AllocVec32(__REGD0(ULONG size), __REGD1(ULONG attributes)) {
	UBYTE *block, *aligned;
	block = AllocVec(size + 32 + 4, attributes & PPCN_EXEC_MEMF);
	if (!block) return NULL;
	aligned = (UBYTE *) (((ULONG) block + 4 + 31) & ~31UL);
	((APTR *) aligned)[-1] = block;
	return aligned;
}

/* -60 */
void wos_FreeVec32(__REGA1(APTR memory)) {
	if (memory) FreeVec(((APTR *) memory)[-1]);
}

/* -66: formatted output to the original's serial debug: to the host log. */
void wos_SPrintF68K(__REGA0(STRPTR format), __REGA1(APTR values)) {
	host_logv((const char *) format, values);
}

/* -72: a message for PPC ports (PutXMsg); its body follows the header. */
struct Message *wos_AllocXMsg(__REGD0(ULONG bodySize), __REGA0(struct MsgPort *replyPort)) {
	ULONG length = sizeof(struct Message) + bodySize;
	struct Message *msg;
	if (length > 0xffff) return NULL;
	msg = AllocVec(length, MEMF_PUBLIC | MEMF_CLEAR);
	if (!msg) return NULL;
	msg->mn_Node.ln_Type = NT_MESSAGE;
	msg->mn_ReplyPort = replyPort;
	msg->mn_Length = (UWORD) length;
	return msg;
}

/* -78 */
void wos_FreeXMsg(__REGA0(struct Message *msg)) {
	if (msg) FreeVec(msg);
}

/* -84: send a message to a PPC task's port */
void wos_PutXMsg(__REGA0(APTR port), __REGA1(struct Message *msg)) {
	HOST2(WOS_PUTXMSG, port, msg);
}

/* -90: PPCSTATEF_* */
ULONG wos_GetPPCState(void) {
	return HOST0(WOS_GETPPCSTATE);
}

/* -96: the PPC's caches; only the flushes and invalidations matter on the
 * host. */
void wos_SetCache68K(__REGD0(ULONG flags), __REGA0(APTR address), __REGD1(ULONG length)) {
	switch (flags) {
	case CACHE_DCACHEFLUSH:
		HOST3(CACHE, address, length, PPCN_CACHE_FLUSH_DATA);
		break;
	case CACHE_DCACHEINV:
		HOST3(CACHE, address, length, PPCN_CACHE_INVALIDATE_DATA);
		break;
	case CACHE_ICACHEINV:
		HOST3(CACHE, address, length, PPCN_CACHE_INVALIDATE_INSTR);
		break;
	}
}

/* -102 */
APTR wos_CreatePPCTask(__REGA0(APTR tags)) {
	return (APTR) HOST1(WOS_CREATEPPCTASK, tags);
}

/* -108 */
void wos_CausePPCInterrupt(void) {
	HOST0(WOS_CAUSEPPCINTERRUPT);
}
