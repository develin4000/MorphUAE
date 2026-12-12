/*
 * wostest: runs PPC code through powerpc.library (step 3) from the emulated
 * Amiga's shell and prints ok/FAIL per check.
 *
 * The PPC code (wostest_ppc.c) is in this program's code hunk, which
 * LoadSeg puts into the card's memory (the fastest memory). It sums 1 to
 * 1000 natively, then calls back into the 68k side with Run68K (dos
 * PutStr and Output), and uses AllocVecPPC/FreeVecPPC, GetInfo,
 * FindTaskPPC, GetSysTimePPC and SPrintF. Then the same once more, to see
 * that the PPC task is kept; then PPC code that crashes (an illegal
 * instruction), which the host's monitor must stop, so RunPPC fails; then
 * a normal run again.
 *
 * No C library (this toolchain has no libnix): its own entry, dos output.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <dos/dos.h>
#include <proto/dos.h>
#include <inline/macros.h>
#include <stdarg.h>

#include "ppcnative.h"

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct Library *PowerPCBase;

static int run(void);
static int spin;	/* "wostest SPIN": also the r2/r13 test (may hang) */
static int noSignals;	/* "wostest NOSIG": without the step 3b test */

/* The first code: the entry point. */
__asm__(
	"	.text\n"
	"	.globl	_start\n"
	"_start:\n"
	"	jmp	_entry\n"
);

/* The PPC code, 32-byte aligned, in this code hunk. */
extern const UBYTE wostest_ppc[];
__asm__(
	"	.text\n"
	"	.balign	32\n"
	"	.globl	_wostest_ppc\n"
	"_wostest_ppc:\n"
	"	.incbin	\"" WOSTEST_PPC_BIN "\"\n"
	"	.balign	4\n"
);

int entry(void) {
	int result = RETURN_FAIL;
	SysBase = *(struct ExecBase **) 4;
	DOSBase = (struct DosLibrary *) OpenLibrary("dos.library", 37);
	if (DOSBase) {
		STRPTR a = GetArgStr();
		while (a && (*a == ' ' || *a == '\t'))
			a++;
		spin = a && (*a == 'S' || *a == 's');
		noSignals = a && (*a == 'N' || *a == 'n');
		result = run();
		CloseLibrary((struct Library *) DOSBase);
	}
	return result;
}

static void out(const char *format, ...) {
	va_list args;
	va_start(args, format);
	VPrintf((STRPTR) format, (APTR) args);
	va_end(args);
}

#define RunPPC(args) LP1(30, ULONG, RunPPC, APTR, args, a0, , PowerPCBase)
#define GetCPU() LP0(42, ULONG, GetCPU, , PowerPCBase)

static int failures;

static void check(int ok, const char *what) {
	out("%s %s\n", (LONG) (ok ? "ok  " : "FAIL"), (LONG) what);
	if (!ok) failures++;
}

static ULONG cardStart, cardEnd;

static int inCard(ULONG address) {
	return address >= cardStart && address < cardEnd;
}

static void findCard(void) {
	struct MemHeader *mh;
	Forbid();
	for (mh = (struct MemHeader *) SysBase->MemList.lh_Head; mh->mh_Node.ln_Succ; mh = (struct MemHeader *) mh->mh_Node.ln_Succ)
		if (mh->mh_Attributes & MEMF_PPC) {
			cardStart = (ULONG) mh->mh_Lower;
			cardEnd = (ULONG) mh->mh_Upper;
		}
	Permit();
}

static const char text[] = "     (PPC code via Run68K: PutStr works)\n";

static void runOnce(int pass) {
	ULONG args[PP_SIZE / 4], results[16];
	ULONG status, cpu = GetCPU(), chipSum = 0;
	ULONG *chip = AllocMem(17 * 4, MEMF_CHIP);
	int i;

	for (i = 0; i < PP_SIZE / 4; i++) args[i] = 0;
	for (i = 0; i < 16; i++) results[i] = 0xdeadbeef;
	results[15] = (ULONG) chip;
	if (chip) {
		for (i = 0; i < 16; i++) {
			chip[i] = 0x01020304 * (i + 1) + pass;
			chipSum += chip[i];
		}
		chip[16] = 0;
	}
	args[PP_CODE / 4] = (ULONG) wostest_ppc;
	args[PP_REGS / 4 + 0] = (ULONG) PowerPCBase; /* d0 -> r3 */
	args[PP_REGS / 4 + 1] = (ULONG) DOSBase;     /* d1 -> r4 */
	args[PP_REGS / 4 + 8] = (ULONG) text;        /* a0 -> r5 */
	args[PP_REGS / 4 + 9] = (ULONG) results;     /* a1 -> r6 */

	out("RunPPC, pass %ld:\n", (LONG) pass);
	status = RunPPC(args);
	check(status == PPERR_SUCCESS, "RunPPC returns PPERR_SUCCESS");
	check(args[PP_REGS / 4] == 500500, "the PPC code's result (r3) comes back in d0: 500500");
	check(results[0] == 500500, "native PPC code: sum of 1..1000");
	check(results[1] == PPERR_SUCCESS && results[2] == 0, "Run68K: dos PutStr from PPC code");
	check(results[3] == (ULONG) Output(), "Run68K with a result: dos Output()");
	check(results[4] && !(results[4] & 31) && inCard(results[4]), "AllocVecPPC: 32-byte aligned, in card memory");
	check(results[5] == 1, "AllocVecPPC with MEMF_CLEAR: cleared");
	check(results[6] == cpu, "GetInfo GETINFO_CPU is GetCPU's value");
	check(results[7] == 233000000 || results[7] == 240000000, "GetInfo GETINFO_CPUCLOCK: 233 or 240 MHz");
	check(results[8] && inCard(results[8]), "FindTaskPPC(NULL): a TaskPPC in card memory");
	check(results[9] > 0 && results[9] != 0xdeadbeef, "GetSysTimePPC: seconds");
	if (results[8] && inCard(results[8]))
		out("     PPC task: \"%s\"\n", *(LONG *) (results[8] + 10));
	if (chip) {
		check(results[10] == chipSum, "engine B: PPC code reads chip RAM");
		check(chip[16] == (chipSum ^ 0x5a5a5a5a), "engine B: PPC code writes chip RAM");
		FreeMem(chip, 17 * 4);
	}
	out("     (PPCNativeLog.txt should now have \"PPC: sum 500500\")\n");
}

/* PPF_LINEAR: d2-d4 = r5-r7; d4 = 1 makes the PPC code crash. */
static void runCrash(void) {
	ULONG args[PP_SIZE / 4], results[16];
	ULONG status;
	int i;

	for (i = 0; i < PP_SIZE / 4; i++) args[i] = 0;
	results[0] = 0;
	args[PP_CODE / 4] = (ULONG) wostest_ppc;
	args[PP_FLAGS / 4] = PPF_LINEAR;
	args[PP_REGS / 4 + 0] = (ULONG) PowerPCBase;
	args[PP_REGS / 4 + 1] = (ULONG) DOSBase;
	args[PP_REGS / 4 + 2] = (ULONG) text;
	args[PP_REGS / 4 + 3] = (ULONG) results;
	args[PP_REGS / 4 + 4] = 1;

	out("RunPPC of PPC code that crashes:\n");
	status = RunPPC(args);
	check(results[0] == 1, "the PPC code ran up to the illegal instruction (PPF_LINEAR arguments)");
	check(status == PPERR_MISCERR, "RunPPC returns PPERR_MISCERR after the crash");
	out("     (PPCNativeLog.txt should now show the exception, PC and registers)\n");
}

/* Pure computation with r2/r13 used as WarpOS code does (d4 = 2), or kept
 * (d4 = 3): Amelinium_WOS's PPC task stopped in the kernel like this. */
static void runSpin(int mode) {
	ULONG args[PP_SIZE / 4], results[16];
	ULONG status;
	int i;

	for (i = 0; i < PP_SIZE / 4; i++) args[i] = 0;
	results[0] = 0;
	args[PP_CODE / 4] = (ULONG) wostest_ppc;
	args[PP_FLAGS / 4] = PPF_LINEAR;
	args[PP_REGS / 4 + 0] = (ULONG) PowerPCBase;
	args[PP_REGS / 4 + 1] = (ULONG) DOSBase;
	args[PP_REGS / 4 + 2] = (ULONG) text;
	args[PP_REGS / 4 + 3] = (ULONG) results;
	args[PP_REGS / 4 + 4] = mode;

	out(mode == 2 ? "300 rounds of computation with r2/r13 changed, Run68K between (a hang here is the bug):\n"
		: "the same with r2/r13 kept:\n");
	status = RunPPC(args);
	check(status == PPERR_SUCCESS && results[0] == 300, mode == 2 ? "r2/r13 changed: all 300 rounds" : "r2/r13 kept: all 300 rounds");
}

/* Step 3b (d4 = 4): signals, Ctrl-C from the 68k side, semaphores,
 * ports. */
static void runSignals(void) {
	static const char *const what[15] = {
		"Ctrl-C sent to the 68k task reaches the PPC task (SetSignalPPC)",
		"SetSignalPPC clears it",
		"AllocSignalPPC(-1): a signal 16-31",
		"SignalPPC to itself: SetSignalPPC sees it",
		"WaitPPC returns it and takes it",
		"InitSemaphorePPC returns SSPPC_SUCCESS",
		"ObtainSemaphorePPC, then AttemptSemaphorePPC by the owner (nested); ss_Owner = its TaskPPC",
		"ReleaseSemaphorePPC twice frees it",
		"AddSemaphorePPC, FindSemaphorePPC by name",
		"RemSemaphorePPC: not found any more",
		"CreateMsgPortPPC (two ports)",
		"PutMsgPPC, WaitPortPPC, GetMsgPPC (and then empty)",
		"ReplyMsgPPC to the reply port (NT_REPLYMSG)",
		"AddPortPPC, FindPortPPC by name",
		"RemPortPPC: not found any more"
	};
	ULONG args[PP_SIZE / 4], results[16];
	ULONG status;
	int i;

	for (i = 0; i < PP_SIZE / 4; i++) args[i] = 0;
	for (i = 0; i < 16; i++) results[i] = 0;
	args[PP_CODE / 4] = (ULONG) wostest_ppc;
	args[PP_FLAGS / 4] = PPF_LINEAR;
	args[PP_REGS / 4 + 0] = (ULONG) PowerPCBase;
	args[PP_REGS / 4 + 1] = (ULONG) DOSBase;
	args[PP_REGS / 4 + 2] = (ULONG) text;
	args[PP_REGS / 4 + 3] = (ULONG) results;
	args[PP_REGS / 4 + 4] = 4;

	out("Signals, semaphores, ports:\n");
	Flush(Output());
	SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
	status = RunPPC(args);
	out("     (back from the PPC code)\n");
	Flush(Output());
	check(status == PPERR_SUCCESS, "RunPPC returns PPERR_SUCCESS");
	for (i = 0; i < 15; i++)
		check(results[i] == 1, what[i]);
	check(!(SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C), "the PPC code took Ctrl-C: cleared on the 68k side too");
}

/* CreateTaskPPC (d4 = 6, d5 = the code's address): a second PPC task. */
static void runChild(void) {
	ULONG args[PP_SIZE / 4], results[16];
	ULONG status;
	int i;

	for (i = 0; i < PP_SIZE / 4; i++) args[i] = 0;
	for (i = 0; i < 16; i++) results[i] = 0;
	args[PP_CODE / 4] = (ULONG) wostest_ppc;
	args[PP_FLAGS / 4] = PPF_LINEAR;
	args[PP_REGS / 4 + 0] = (ULONG) PowerPCBase;
	args[PP_REGS / 4 + 1] = (ULONG) DOSBase;
	args[PP_REGS / 4 + 2] = (ULONG) text;
	args[PP_REGS / 4 + 3] = (ULONG) results;
	args[PP_REGS / 4 + 4] = 6;
	args[PP_REGS / 4 + 5] = (ULONG) wostest_ppc;

	out("CreateTaskPPC:\n");
	Flush(Output());
	status = RunPPC(args);
	check(status == PPERR_SUCCESS, "RunPPC returns PPERR_SUCCESS");
	check(results[0] == 1, "CreateTaskPPC returns a TaskPPC");
	check(results[1] == 1, "the new task signals its creator (SignalPPC / WaitPPC between two PPC tasks)");
	check(results[2] == 1, "the new task runs (with the registers from the tags)");
	check(results[3] == 1, "the new task does a Run68K");
	check(results[4] == 1, "FindTaskPPC(NULL) in the new task: its own TaskPPC");
	Delay(10);
	check(results[6] == 0, "DeleteTaskPPC(NULL) ends the new task");
}

static int run(void) {
	findCard();
	check(cardStart != 0, "card memory in exec's list (MEMF_PPC)");
	check(inCard((ULONG) wostest_ppc), "the PPC code was loaded into card memory");

	PowerPCBase = OpenLibrary("powerpc.library", 7);
	if (!PowerPCBase) {
		check(0, "open powerpc.library (native code on? PPC card chosen? ppcnative.library in MorphUAE's Libs/?)");
	} else {
		check(inCard((ULONG) PowerPCBase), "powerpc.library's base is in card memory");
		runOnce(1);
		runOnce(2);
		runCrash();
		runOnce(3);
		if (!noSignals) {
			runSignals();
			runChild();
		}
		if (spin) {
			runSpin(3);
			runSpin(2);
		}
		CloseLibrary(PowerPCBase);
	}
	out(failures ? "%ld failed\n" : "all passed\n", (LONG) failures);
	return failures ? 10 : 0;
}
