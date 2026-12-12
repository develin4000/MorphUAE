/*
 * ppcnative.library: the host side of powerpc.library and ppc.library for
 * MorphUAE on MorphOS (docs/ppc-native.md).
 *
 * MorphUAE's uaenative.library loads it (uni_morphos.h). Its base is a
 * struct UniMorphOSBase, whose uni_symbol gives the emulator the address of
 * ppcn_call (ppcnative.c), which the emulator then calls directly. The
 * library has no 68k entries besides the standard four, and no startup code.
 */

#include <exec/types.h>
#include <dos/dos.h>
#include <exec/resident.h>
#include <exec/libraries.h>
#include <exec/execbase.h>
#include <emul/emulregs.h>
#include <proto/exec.h>

#include "uni_morphos.h"

#define LIBNAME  "ppcnative.library"
#define VERSION  1
#define REVISION 0
#define VSTRING  "ppcnative.library 1.0 (" PPCN_DATE ") WarpOS and PowerUP host for MorphUAE"

/* The library must not run as a program: this is its first code. */
LONG NoExecute(void)
{
	return -1;
}

struct PPCNBase
{
	struct UniMorphOSBase uni;
	BPTR seglist;
};

struct ExecBase *SysBase = NULL;

/* Marks the file as native MorphOS code. */
ULONG __abox__ = 1;

/* ppcnative.c */
extern void *ppcn_uni_symbol(const char *name);
extern void ppcn_library_close(void);
extern void ppcn_library_expunge(void);
extern int ppcn_library_busy(void);

static const char libName[] = LIBNAME;
static const char libId[] = "$VER: " VSTRING;

static struct Library *LibInit(struct PPCNBase *base, BPTR seglist, struct ExecBase *sysbase);
static struct Library *LibOpen(void);
static BPTR LibClose(void);
static BPTR LibExpunge(void);
static ULONG LibReserved(void);

static const ULONG FuncTable[] =
{
	FUNCARRAY_32BIT_NATIVE,
	(ULONG) LibOpen,
	(ULONG) LibClose,
	(ULONG) LibExpunge,
	(ULONG) LibReserved,
	0xffffffff
};

static const ULONG InitTable[] =
{
	sizeof(struct PPCNBase),
	(ULONG) FuncTable,
	0,
	(ULONG) LibInit
};

const struct Resident RomTag =
{
	RTC_MATCHWORD,
	(struct Resident *) &RomTag,
	(APTR) (&RomTag + 1),
	RTF_AUTOINIT | RTF_PPC | RTF_EXTENDED,
	VERSION,
	NT_LIBRARY,
	0,
	(char *) libName,
	(char *) libId + 6,
	(APTR) InitTable,
	REVISION,
	NULL
};

static struct Library *LibInit(struct PPCNBase *base, BPTR seglist, struct ExecBase *sysbase)
{
	struct Library *lib = &base->uni.lib;

	SysBase = sysbase;
	base->seglist = seglist;

	lib->lib_Node.ln_Type = NT_LIBRARY;
	lib->lib_Node.ln_Pri = 0;
	lib->lib_Node.ln_Name = (char *) libName;
	lib->lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
	lib->lib_Version = VERSION;
	lib->lib_Revision = REVISION;
	lib->lib_IdString = (char *) libId + 6;

	base->uni.uni_magic = UNI_MORPHOS_MAGIC;
	base->uni.uni_abi = UNI_MORPHOS_ABI;
	base->uni.uni_symbol = ppcn_uni_symbol;
	return lib;
}

static BPTR expunge(struct PPCNBase *base)
{
	struct Library *lib = &base->uni.lib;
	BPTR seglist;

	if (lib->lib_OpenCnt || ppcn_library_busy())
	{
		lib->lib_Flags |= LIBF_DELEXP;
		return 0;
	}
	ppcn_library_expunge();
	seglist = base->seglist;
	Remove(&lib->lib_Node);
	FreeMem((UBYTE *) base - lib->lib_NegSize, lib->lib_NegSize + lib->lib_PosSize);
	return seglist;
}

static struct Library *LibOpen(void)
{
	struct PPCNBase *base = (struct PPCNBase *) REG_A6;
	struct Library *lib = &base->uni.lib;

	lib->lib_OpenCnt++;
	lib->lib_Flags &= ~LIBF_DELEXP;
	return lib;
}

static BPTR LibClose(void)
{
	struct PPCNBase *base = (struct PPCNBase *) REG_A6;
	struct Library *lib = &base->uni.lib;

	/* The emulator closes the library when the Amiga side does, at a reset
	 * and when it quits: the last close ends everything the host keeps. */
	if (--lib->lib_OpenCnt == 0)
	{
		ppcn_library_close();
		if (lib->lib_Flags & LIBF_DELEXP)
			return expunge(base);
	}
	return 0;
}

static BPTR LibExpunge(void)
{
	return expunge((struct PPCNBase *) REG_A6);
}

static ULONG LibReserved(void)
{
	return 0;
}
