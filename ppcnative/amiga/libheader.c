/*
 * 68k library skeleton (resident tag, Open/Close/Expunge), shared by
 * powerpc.library and ppc.library. Configured by the Makefile:
 *   LIB_NAME, LIB_VERSION, LIB_REVISION, LIB_IDSTRING  identification
 *   functable.h  LIB_FUNC(name) per entry and LIB_PAD for an unused one,
 *                in LVO order from -30
 * and by the library:
 *   int  lib_init(struct Library *base)  when loaded; 0 refuses the
 *                        library (OpenLibrary then fails, as without a card)
 *   void lib_exit(void)  when expunged
 */
#include <exec/types.h>
#include <exec/nodes.h>
#include <exec/resident.h>
#include <exec/libraries.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <proto/exec.h>

/* Running the library from the shell just fails. */
__asm__(
	"	.text\n"
	"	moveq	#-1,d0\n"
	"	rts\n"
);

struct PPCNLibBase {
	struct Library lib;
	BPTR segList;
};

struct ExecBase *SysBase;
struct Library *UtilityBase;

int lib_init(struct Library *base);
void lib_exit(void);

#define LIB_FUNC(name) void name(void);
#define LIB_PAD
#include "functable.h"
#undef LIB_FUNC
#undef LIB_PAD

static const char libName[] = LIB_NAME;
static const char libId[] = LIB_IDSTRING;
const char libVersionString[] __attribute__((used)) = "$VER: " LIB_IDSTRING;

static void freeBase(struct PPCNLibBase *base) {
	FreeMem((UBYTE *) base - base->lib.lib_NegSize, base->lib.lib_NegSize + base->lib.lib_PosSize);
}

static struct PPCNLibBase *LibOpen(__REGA6(struct PPCNLibBase *base)) {
	base->lib.lib_OpenCnt++;
	base->lib.lib_Flags &= ~LIBF_DELEXP;
	return base;
}

static BPTR LibExpunge(__REGA6(struct PPCNLibBase *base)) {
	BPTR segList;
	if (base->lib.lib_OpenCnt) {
		base->lib.lib_Flags |= LIBF_DELEXP;
		return 0;
	}
	segList = base->segList;
	Remove(&base->lib.lib_Node);
	lib_exit();
	if (UtilityBase) CloseLibrary(UtilityBase);
	freeBase(base);
	return segList;
}

static BPTR LibClose(__REGA6(struct PPCNLibBase *base)) {
	if (--base->lib.lib_OpenCnt == 0 && (base->lib.lib_Flags & LIBF_DELEXP)) return LibExpunge(base);
	return 0;
}

static ULONG LibNull(void) {
	return 0;
}

static const APTR LibFuncTable[] = {
	(APTR) LibOpen,
	(APTR) LibClose,
	(APTR) LibExpunge,
	(APTR) LibNull,
#define LIB_FUNC(name) (APTR) name,
#define LIB_PAD (APTR) LibNull,
#include "functable.h"
#undef LIB_FUNC
#undef LIB_PAD
	(APTR) -1
};

static struct PPCNLibBase *LibInit(__REGD0(struct PPCNLibBase *base), __REGA0(BPTR segList), __REGA6(struct ExecBase *sysBase)) {
	SysBase = sysBase;
	base->lib.lib_Node.ln_Type = NT_LIBRARY;
	base->lib.lib_Node.ln_Name = (char *) libName;
	base->lib.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
	base->lib.lib_Version = LIB_VERSION;
	base->lib.lib_Revision = LIB_REVISION;
	base->lib.lib_IdString = (APTR) libId;
	base->segList = segList;
	UtilityBase = OpenLibrary("utility.library", 39);
	if (!UtilityBase || !lib_init(&base->lib)) {
		/* The base is not in the library list yet: free it here. */
		if (UtilityBase) CloseLibrary(UtilityBase);
		UtilityBase = NULL;
		freeBase(base);
		return NULL;
	}
	return base;
}

static const ULONG LibInitTable[4] = {
	sizeof(struct PPCNLibBase),
	(ULONG) LibFuncTable,
	0,
	(ULONG) LibInit
};

const struct Resident RomTag __attribute__((used)) = {
	RTC_MATCHWORD,
	(struct Resident *) &RomTag,
	(APTR) (&RomTag + 1),
	RTF_AUTOINIT,
	LIB_VERSION,
	NT_LIBRARY,
	0,
	(char *) libName,
	(char *) libId,
	(APTR) LibInitTable
};
