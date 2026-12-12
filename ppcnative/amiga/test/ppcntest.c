/*
 * ppcntest: checks steps 1 and 2 from the emulated Amiga's shell.
 * Step 2: the PPC card's memory in exec's memory list (MEMF_PPC), its
 * IDTag resident and its phase5 autoconfig entry.
 * Step 1: opens powerpc.library and ppc.library, prints what they report and
 * calls RunPPC with code outside the card memory, which must fail with
 * PPERR_MISCERR. wostest runs real PPC code.
 * The host side writes PPCNativeLog.txt next to MorphUAE.
 *
 * No C library (this toolchain has no libnix): its own entry, dos output.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <exec/execbase.h>
#include <exec/resident.h>
#include <libraries/configvars.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <dos/dos.h>
#include <proto/dos.h>
#include <inline/macros.h>
#include <stdarg.h>

#include "ppcnative.h"

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct Library *PowerPCBase, *PPCLibBase, *ExpansionBase;

static int run(void);

/* The first code: the entry point. */
__asm__(
	"	.text\n"
	"	.globl	_start\n"
	"_start:\n"
	"	jmp	_entry\n"
);

int entry(void) {
	int result = RETURN_FAIL;
	SysBase = *(struct ExecBase **) 4;
	DOSBase = (struct DosLibrary *) OpenLibrary("dos.library", 37);
	if (DOSBase) {
		result = run();
		CloseLibrary((struct Library *) DOSBase);
	}
	return result;
}

/* RawDoFmt formats: %ld for numbers. */
static void out(const char *format, ...) {
	va_list args;
	va_start(args, format);
	VPrintf((STRPTR) format, (APTR) args);
	va_end(args);
}

/* powerpc.library */
#define RunPPC(args) LP1(30, ULONG, RunPPC, APTR, args, a0, , PowerPCBase)
#define GetCPU() LP0(42, ULONG, GetCPU, , PowerPCBase)
#define AllocVec32(size, attr) LP2(54, APTR, AllocVec32, ULONG, size, d0, ULONG, attr, d1, , PowerPCBase)
#define FreeVec32(mem) LP1NR(60, FreeVec32, APTR, mem, a1, , PowerPCBase)
#define SPrintF68K(fmt, values) LP2NR(66, SPrintF68K, STRPTR, fmt, a0, APTR, values, a1, , PowerPCBase)
#define AllocXMsg(size, port) LP2(72, struct Message *, AllocXMsg, ULONG, size, d0, struct MsgPort *, port, a0, , PowerPCBase)
#define FreeXMsg(msg) LP1NR(78, FreeXMsg, struct Message *, msg, a0, , PowerPCBase)
#define GetPPCState() LP0(90, ULONG, GetPPCState, , PowerPCBase)

/* ppc.library */
#define PPCGetAttrs(tags) LP1(138, ULONG, PPCGetAttrs, struct TagItem *, tags, a0, , PPCLibBase)
#define PPCAllocVec(size, attr) LP2(60, APTR, PPCAllocVec, ULONG, size, d0, ULONG, attr, d1, , PPCLibBase)
#define PPCFreeVec(mem) LP1NR(66, PPCFreeVec, APTR, mem, a1, , PPCLibBase)
#define PPCReadLong(addr) LP1(156, ULONG, PPCReadLong, ULONG *, addr, a0, , PPCLibBase)
#define PPCLoadObject(name) LP1(30, APTR, PPCLoadObject, STRPTR, name, a0, , PPCLibBase)

/* expansion.library */
#define FindConfigDev(old, manufacturer, product) LP3(72, struct ConfigDev *, FindConfigDev, struct ConfigDev *, old, a0, LONG, manufacturer, d0, LONG, product, d1, , ExpansionBase)

/* The card's memory: the memory list entry with MEMF_PPC. */
static ULONG cardStart, cardEnd;

static int failures;

static void check(int ok, const char *what) {
	out("%s %s\n", (LONG) (ok ? "ok  " : "FAIL"), (LONG) what);
	if (!ok) failures++;
}

static ULONG pupAttr(ULONG tag) {
	struct TagItem tags[] = {{tag, 0}, {TAG_DONE, 0}};
	return PPCGetAttrs(tags);
}

static void testCard(void) {
	struct MemHeader *mh;
	struct ConfigDev *cd = NULL;
	const char *tagName = NULL;

	Forbid();
	for (mh = (struct MemHeader *) SysBase->MemList.lh_Head; mh->mh_Node.ln_Succ; mh = (struct MemHeader *) mh->mh_Node.ln_Succ) {
		if (mh->mh_Attributes & MEMF_PPC) {
			cardStart = (ULONG) mh->mh_Lower;
			cardEnd = (ULONG) mh->mh_Upper;
			break;
		}
	}
	Permit();
	if (cardStart)
		out("card memory: $%08lx-$%08lx (%ld MB), priority %ld\n", cardStart, cardEnd - 1, (cardEnd - cardStart + 0x80000) >> 20,
			(LONG) mh->mh_Node.ln_Pri);
	check(cardStart != 0, "card memory is in exec's memory list (MEMF_PPC)");

	if (FindResident((STRPTR) "CyberstormPPC.IDTag"))
		tagName = "CyberstormPPC.IDTag";
	else if (FindResident((STRPTR) "BlizzardPPC.IDTag"))
		tagName = "BlizzardPPC.IDTag";
	if (tagName)
		out("IDTag resident: %s\n", (LONG) tagName);
	check(tagName != NULL, "IDTag resident (CyberstormPPC.IDTag or BlizzardPPC.IDTag)");

	ExpansionBase = OpenLibrary("expansion.library", 37);
	if (ExpansionBase) {
		cd = FindConfigDev(NULL, 8512, -1);
		if (cd)
			out("autoconfig: phase5 (8512), product %ld at $%08lx\n", (LONG) cd->cd_Rom.er_Product, (LONG) cd->cd_BoardAddr);
		CloseLibrary(ExpansionBase);
	}
	check(cd && (cd->cd_Rom.er_Product == 0x64 || cd->cd_Rom.er_Product == 0x6e), "phase5 autoconfig entry (CyberStorm 100 or Blizzard 110)");
}

static int inCard(APTR p) {
	return (ULONG) p >= cardStart && (ULONG) p < cardEnd;
}

static void testWarpOS(void) {
	ULONG cpu, args[PP_SIZE / 4] = {0}, values[1] = {42};
	UBYTE *mem;
	struct Message *msg;

	cpu = GetCPU();
	out("powerpc.library %ld.%ld: GetCPU $%08lx (%s)\n", (LONG) PowerPCBase->lib_Version, (LONG) PowerPCBase->lib_Revision, cpu,
		(LONG) (cpu == CPUF_604E ? "604e, CyberStorm PPC" : cpu == CPUF_603E ? "603e, Blizzard PPC" : "?"));
	check(cpu == CPUF_604E || cpu == CPUF_603E, "GetCPU is a 603e or 604e");
	check(GetPPCState() == 0, "GetPPCState is 0 (nothing running)");

	mem = AllocVec32(1000, MEMF_PUBLIC | MEMF_PPC | MEMF_CLEAR);
	check(mem && !((ULONG) mem & 31) && mem[0] == 0 && mem[999] == 0, "AllocVec32 with MEMF_PPC: 32-byte aligned, cleared");
	check(inCard(mem), "AllocVec32 with MEMF_PPC is in the card's memory");
	FreeVec32(mem);

	msg = AllocXMsg(100, NULL);
	check(msg && msg->mn_Length == sizeof(struct Message) + 100, "AllocXMsg: length is header + body");
	FreeXMsg(msg);

	SPrintF68K((STRPTR) "ppcntest: SPrintF68K %ld", values);
	out("     (PPCNativeLog.txt should now have \"68k: ppcntest: SPrintF68K 42\")\n");

	args[PP_CODE / 4] = 0x12345678;
	check(RunPPC(args) == PPERR_MISCERR, "RunPPC of code outside the card memory fails with PPERR_MISCERR");
}

static void testPowerUP(void) {
	ULONG cpu = pupAttr(PPCINFOTAG_CPU), value = 0x11223344;
	APTR mem;

	out("ppc.library %ld.%ld: CPU %ld, %ld MHz, bus %ld MHz, %ld CPU\n", (LONG) PPCLibBase->lib_Version, (LONG) PPCLibBase->lib_Revision,
		cpu, pupAttr(PPCINFOTAG_CPUCLOCK) / 1000000, pupAttr(PPCINFOTAG_CPUBUSCLOCK) / 1000000, pupAttr(PPCINFOTAG_CPUCOUNT));
	check(cpu == CPU_604e || cpu == CPU_603p, "PPCINFOTAG_CPU is a 604e or 603e+");
	check(PPCReadLong(&value) == 0x11223344, "PPCReadLong");
	mem = PPCAllocVec(100, MEMF_PUBLIC);
	check(mem != NULL, "PPCAllocVec");
	check(inCard(mem), "PPCAllocVec (MEMF_PUBLIC) is in the card's memory (highest priority)");
	PPCFreeVec(mem);
	check(PPCLoadObject((STRPTR) "nonexistent") == NULL, "PPCLoadObject fails (not implemented yet)");
}

static int run(void) {
	testCard();

	PowerPCBase = OpenLibrary("powerpc.library", 7);
	if (PowerPCBase) {
		testWarpOS();
		CloseLibrary(PowerPCBase);
	} else {
		check(0, "open powerpc.library (native code on? PPC card chosen? ppcnative.library in MorphUAE's Libs/?)");
	}

	PPCLibBase = OpenLibrary("ppc.library", 46);
	if (PPCLibBase) {
		testPowerUP();
		CloseLibrary(PPCLibBase);
	} else {
		check(0, "open ppc.library");
	}

	out(failures ? "%ld failed\n" : "all passed\n", (LONG) failures);
	return failures ? 10 : 0;
}
