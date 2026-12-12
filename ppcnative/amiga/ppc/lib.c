/*
 * ppc.library (PowerUP) for MorphUAE: the 68k side.
 *
 * Memory, pools, the Read/Write calls and PPCGetAttrs are done here; ELF
 * objects, tasks, ports and messages go to ppcnative.library on the host.
 * PPCLoadObject reads the file here and the host links it; PPCRunObject
 * runs it through powerpc.library's RunPPC (the same 68k side as WarpOS
 * code: Run68K, Ctrl-C, its PPC task).
 * The library refuses to load without the host (native code off in
 * MorphUAE, or ppcnative.library missing).
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <utility/tagitem.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/utility.h>
#include <dos/dostags.h>
#include <dos/dosextens.h>
#include <workbench/startup.h>
#include <proto/dos.h>
#include <inline/macros.h>

#include "host.h"

static void installLoader(struct Library *base);

int lib_init(struct Library *base) {
	if (!host_open()) return 0;
	host_log("ppc.library " LIB_VERSION_STRING " opened the host");
	installLoader(base);
	return 1;
}

/* powerpc.library, opened by the first PPCRunObject (not in lib_init:
 * loading a library from another's init can deadlock ramlib). */
static struct Library *PowerPCBase;
#define RunPPC(args) LP1(30, ULONG, RunPPC, APTR, args, a0, , PowerPCBase)
#define AllocVec32(size, attr) LP2(54, APTR, AllocVec32, ULONG, size, d0, ULONG, attr, d1, , PowerPCBase)
#define FreeVec32(mem) LP1NR(60, FreeVec32, APTR, mem, a1, , PowerPCBase)

void lib_exit(void) {
	host_close();
	if (PowerPCBase) CloseLibrary(PowerPCBase);
}

static int openPowerPC(void) {
	struct Library *base;
	if (PowerPCBase) return 1;
	base = OpenLibrary("powerpc.library", 0);
	if (!base) {
		host_log("ppc.library: powerpc.library (ppcnative's) is needed to run PowerUP code");
		return 0;
	}
	Forbid();
	if (!PowerPCBase) {
		PowerPCBase = base;
		base = NULL;
	}
	Permit();
	if (base) CloseLibrary(base);
	return 1;
}

static void flushData(APTR address, ULONG length) {
	CacheClearE(address, length, CACRF_ClearD);
	HOST3(CACHE, address, length, PPCN_CACHE_FLUSH_DATA);
}

/* ---- ELF objects -------------------------------------------------------- */

/* The file into card memory, then the host: the image's size, then the
 * link into an image allocated here (card memory, cleared). */
static APTR loadObject(BPTR fh, STRPTR name) {
	struct Library *DOSBase = OpenLibrary("dos.library", 36);
	APTR file = NULL, image = NULL;
	LONG length = 0;
	ULONG size, object = 0;

	if (!DOSBase) return NULL;
	if (!fh) {
		BPTR own = Open(name, MODE_OLDFILE);
		if (own) {
			object = (ULONG) loadObject(own, name);
			Close(own);
		} else {
			host_log("PPCLoadObject: cannot open \"%s\"", (ULONG) name);
		}
		CloseLibrary(DOSBase);
		return (APTR) object;
	}
	if (Seek(fh, 0, OFFSET_END) >= 0) length = Seek(fh, 0, OFFSET_BEGINNING);
	if (length > 52) file = AllocVec(length, MEMF_PUBLIC | MEMF_PPC);
	if (!file) {
		host_log("PPCLoadObject: \"%s\": %ld bytes, no card memory for it", (ULONG) name, length);
	} else if (Read(fh, file, length) != length) {
		host_log("PPCLoadObject: \"%s\": read error", (ULONG) name);
	} else {
		size = HOST3(PUP_LOADOBJECT, file, length, 0);
		if (size) {
			image = AllocVec(size, MEMF_PUBLIC | MEMF_PPC | MEMF_CLEAR);
			if (!image)
				host_log("PPCLoadObject: \"%s\": no card memory for its %ld bytes", (ULONG) name, size);
		}
		if (image) {
			object = HOST3(PUP_LOADOBJECT, file, length, image);
			if (!object) FreeVec(image);
		}
	}
	if (file) FreeVec(file);
	CloseLibrary(DOSBase);
	return (APTR) object;
}

APTR pup_PPCLoadObject(__REGA0(STRPTR name)) {
	return loadObject(0, name);
}

void pup_PPCUnLoadObject(__REGA0(APTR object)) {
	APTR image = (APTR) HOST1(PUP_UNLOADOBJECT, object);
	if (image) FreeVec(image);
}

/* The object's code with r3, r4, in this task; r3 when it returns. */
static ULONG runObject(APTR object, ULONG r3, ULONG r4) {
	ULONG args[PP_SIZE / 4], entry;
	int i;

	entry = HOST1(PUP_RUNOBJECT, object);
	if (!entry || !openPowerPC()) return 0;
	for (i = 0; i < PP_SIZE / 4; i++) args[i] = 0;
	args[PP_CODE / 4] = entry;
	args[PP_FLAGS / 4] = PPF_LINEAR;
	args[PP_REGS / 4] = r3;		/* d0 = r3 */
	args[PP_REGS / 4 + 1] = r4;	/* d1 = r4 */
	if (RunPPC(args) != PPERR_SUCCESS) return 0;
	return args[PP_REGS / 4];
}

ULONG pup_PPCRunObject(__REGA0(APTR object), __REGA1(APTR argument)) {
	return runObject(object, (ULONG) argument, 0);
}

/* ---- Starting PowerUP programs like any other ---------------------------- */

/* As phase5's ppc.library did: dos.library's LoadSeg and NewLoadSeg
 * patched. When they refuse a file that is a PPC ELF object, the "seglist"
 * is a small 68k segment that, when run, loads the object (by its full
 * path) and runs it in the process: from the shell with "<name> <args>" in
 * r3, from Workbench with r3 = 0 and the WBStartup in r4 (vbcc's startup
 * opens its own window then). The shell and Workbench set the program's
 * name and PROGDIR: as for 68k programs. The library stays loaded. */
static struct Library *LoaderDOS;
static APTR oldLoadSeg, oldNewLoadSeg;

static BPTR callLoadSeg(STRPTR name) {
	register BPTR d0 __asm("d0");
	register STRPTR d1 __asm("d1") = name;
	register APTR a0 __asm("a0") = oldLoadSeg;
	register struct Library *a6 __asm("a6") = LoaderDOS;
	__asm volatile ("jsr a0@" : "=r" (d0), "+r" (d1), "+r" (a0) : "r" (a6) : "a1", "cc", "memory");
	return d0;
}

static BPTR callNewLoadSeg(STRPTR name, struct TagItem *tags) {
	register BPTR d0 __asm("d0");
	register STRPTR d1 __asm("d1") = name;
	register struct TagItem *d2 __asm("d2") = tags;
	register APTR a0 __asm("a0") = oldNewLoadSeg;
	register struct Library *a6 __asm("a6") = LoaderDOS;
	__asm volatile ("jsr a0@" : "=r" (d0), "+r" (d1), "+r" (a0), "+r" (d2) : "r" (a6) : "a1", "cc", "memory");
	return d0;
}

/* Run by the stub segment: a0/d0 = the arguments, a1 = the path */
static ULONG runELF(__REGA0(STRPTR arguments), __REGD0(ULONG length), __REGA1(STRPTR path)) {
	struct Library *DOSBase = LoaderDOS;
	struct Process *me = (struct Process *) FindTask(NULL);
	struct WBStartup *wb = NULL;
	BPTR oldDir = 0;
	APTR object;
	ULONG rc = RETURN_FAIL, n, i;
	char *line = NULL;

	if (!me->pr_CLI) {
		WaitPort(&me->pr_MsgPort);
		wb = (struct WBStartup *) GetMsg(&me->pr_MsgPort);
		if (wb && wb->sm_NumArgs && wb->sm_ArgList[0].wa_Lock)
			oldDir = CurrentDir(wb->sm_ArgList[0].wa_Lock);
	}
	object = loadObject(0, path);
	if (!object) {
		if (!wb) {
			PutStr((STRPTR) "cannot load the PowerUP program ");
			PutStr(path);
			PutStr((STRPTR) " (see PPCNativeLog.txt)\n");
		}
	} else {
		if (!wb) {
			/* "<name> <arguments>" without the newline */
			char name[256];
			if (!GetProgramName((STRPTR) name, sizeof name) || !name[0]) {
				STRPTR f = FilePart(path);
				for (i = 0; i < sizeof name - 1 && f[i]; i++) name[i] = f[i];
				name[i] = 0;
			}
			while (length && (arguments[length - 1] == '\n' || arguments[length - 1] == ' '))
				length--;
			while (length && *arguments == ' ') {
				arguments++;
				length--;
			}
			for (n = 0; name[n]; n++)
				;
			line = AllocVec(n + length + 2, MEMF_PUBLIC);
			if (line) {
				CopyMem(name, line, n);
				line[n] = ' ';
				CopyMem(arguments, line + n + 1, length);
				line[n + 1 + length] = 0;
			}
		}
		if (wb || line)
			rc = runObject(object, (ULONG) line, (ULONG) wb);
		pup_PPCUnLoadObject(object);
		if (line) FreeVec(line);
	}
	if (wb) {
		if (oldDir) CurrentDir(oldDir);
		Forbid();
		ReplyMsg(&wb->sm_Message);
	}
	return rc;
}

/* The stub: a segment (size, next BPTR, code) whose code is
 *   movea.l #path,a1 ; jmp runELF
 * and the path after it. UnLoadSeg frees it like any segment. */
static BPTR elfStub(STRPTR name) {
	struct Library *DOSBase = LoaderDOS;
	char path[512];
	BPTR lock, fh;
	ULONG magic = 0, size, n, *seg;
	UWORD *code;

	fh = Open(name, MODE_OLDFILE);
	if (!fh) return 0;
	if (Read(fh, &magic, 4) != 4) magic = 0;
	Close(fh);
	if (magic != 0x7f454c46) return 0;
	path[0] = 0;
	if ((lock = Lock(name, SHARED_LOCK))) {
		if (!NameFromLock(lock, (STRPTR) path, sizeof path)) path[0] = 0;
		UnLock(lock);
	}
	if (!path[0])
		for (n = 0; n < sizeof path - 1 && (path[n] = name[n]); n++)
			;
	for (n = 0; path[n]; n++)
		;
	size = 8 + 12 + n + 1;
	seg = AllocMem(size, MEMF_PUBLIC | MEMF_CLEAR);
	if (!seg) return 0;
	seg[0] = size;
	seg[1] = 0;				/* no next segment */
	code = (UWORD *) (seg + 2);
	code[0] = 0x227c;			/* movea.l #path,a1 */
	*(ULONG *) (code + 1) = (ULONG) (code + 6);
	code[3] = 0x4ef9;			/* jmp runELF */
	*(ULONG *) (code + 4) = (ULONG) runELF;
	CopyMem(path, code + 6, n + 1);
	CacheClearU();
	host_log("ppc.library: \"%s\" is a PowerUP program: started through ppc.library", (ULONG) path);
	return MKBADDR(seg + 1);
}

static BPTR loadSegPatch(__REGD1(STRPTR name), __REGA6(struct Library *dos)) {
	BPTR seg = callLoadSeg(name);
	struct Library *DOSBase = LoaderDOS;
	if (!seg && name) {
		LONG error = IoErr();
		if ((seg = elfStub(name))) SetIoErr(0);
		else SetIoErr(error);
	}
	return seg;
}

static BPTR newLoadSegPatch(__REGD1(STRPTR name), __REGD2(struct TagItem *tags), __REGA6(struct Library *dos)) {
	BPTR seg = callNewLoadSeg(name, tags);
	struct Library *DOSBase = LoaderDOS;
	if (!seg && name) {
		LONG error = IoErr();
		if ((seg = elfStub(name))) SetIoErr(0);
		else SetIoErr(error);
	}
	return seg;
}

static void installLoader(struct Library *base) {
	LoaderDOS = OpenLibrary("dos.library", 36);
	if (!LoaderDOS) return;
	Forbid();
	oldLoadSeg = SetFunction(LoaderDOS, -150, (APTR) loadSegPatch);
	oldNewLoadSeg = SetFunction(LoaderDOS, -768, (APTR) newLoadSegPatch);
	base->lib_OpenCnt++;	/* patched: never expunged */
	Permit();
	host_log("ppc.library: PowerUP programs can be started directly (LoadSeg)");
}

#define PPCELFLOADTAG_ELFNAME (TAG_USER + 0x23300)
#define PPCELFLOADTAG_FILE    (TAG_USER + 0x23305)

/* By name or by an open file; ELFADDRESS and the libraries not yet. */
APTR pup_PPCLoadObjectTagList(__REGA0(struct TagItem *tags)) {
	struct TagItem *state = tags, *tag;
	STRPTR name = NULL;
	BPTR fh = 0;
	while ((tag = NextTagItem(&state))) {
		if (tag->ti_Tag == PPCELFLOADTAG_ELFNAME) name = (STRPTR) tag->ti_Data;
		else if (tag->ti_Tag == PPCELFLOADTAG_FILE) fh = (BPTR) tag->ti_Data;
		else host_log("PPCLoadObjectTagList: tag $%08lx not supported yet", tag->ti_Tag);
	}
	if (fh) return loadObject(fh, name ? name : (STRPTR) "(file)");
	if (name) return loadObject(0, name);
	return NULL;
}

ULONG pup_PPCGetObjectAttrs(__REGA0(APTR object), __REGA1(APTR info), __REGA2(struct TagItem *tags)) {
	return HOST3(PUP_GETOBJECTATTRS, object, info, tags);
}

ULONG pup_PPCRunKernelObject(__REGA0(APTR object), __REGA1(APTR argument)) {
	return HOST2(PUP_RUNKERNELOBJECT, object, argument);
}

ULONG pup_PPCRunKernelObjectFPU(void) {
	return HOST0(PUP_RUNKERNELOBJECTFPU);
}

/* ---- Memory: the emulated Amiga's, which the host's PPC code reaches ---- */

APTR pup_PPCAllocMem(__REGD0(ULONG size), __REGD1(ULONG attributes)) {
	return AllocMem(size, attributes & PPCN_EXEC_MEMF);
}

void pup_PPCFreeMem(__REGA1(APTR memory), __REGD0(ULONG size)) {
	if (memory) FreeMem(memory, size);
}

APTR pup_PPCAllocVec(__REGD0(ULONG size), __REGD1(ULONG attributes)) {
	return AllocVec(size, attributes & PPCN_EXEC_MEMF);
}

void pup_PPCFreeVec(__REGA1(APTR memory)) {
	if (memory) FreeVec(memory);
}

APTR pup_PPCCreatePool(__REGD0(ULONG flags), __REGD1(ULONG puddleSize), __REGD2(ULONG threshSize)) {
	return CreatePool(flags & PPCN_EXEC_MEMF, puddleSize, threshSize);
}

void pup_PPCDeletePool(__REGA0(APTR pool)) {
	if (pool) DeletePool(pool);
}

APTR pup_PPCAllocPooled(__REGA0(APTR pool), __REGD0(ULONG size)) {
	return AllocPooled(pool, size);
}

void pup_PPCFreePooled(__REGA0(APTR pool), __REGA1(APTR memory), __REGD0(ULONG size)) {
	if (memory) FreePooled(pool, memory, size);
}

/* The size is kept in the long before the block. */
APTR pup_PPCAllocVecPooled(__REGA0(APTR pool), __REGD0(ULONG size)) {
	ULONG *block = AllocPooled(pool, size + 4);
	if (!block) return NULL;
	block[0] = size + 4;
	return block + 1;
}

void pup_PPCFreeVecPooled(__REGA0(APTR pool), __REGA1(APTR memory)) {
	ULONG *block = (ULONG *) memory - 1;
	if (memory) FreePooled(pool, block, block[0]);
}

/* ---- Reading and writing PPC memory: the same memory here --------------- */

ULONG pup_PPCReadLong(__REGA0(ULONG *address)) {
	return *address;
}

void pup_PPCWriteLong(__REGA0(ULONG *address), __REGD0(ULONG value)) {
	*address = value;
}

void pup_PPCWriteLongFlush(__REGA0(ULONG *address), __REGD0(ULONG value)) {
	*address = value;
	flushData(address, 4);
}

UWORD pup_PPCReadWord(__REGA0(UWORD *address)) {
	return *address;
}

void pup_PPCWriteWord(__REGA0(UWORD *address), __REGD0(UWORD value)) {
	*address = value;
}

UBYTE pup_PPCReadByte(__REGA0(UBYTE *address)) {
	return *address;
}

void pup_PPCWriteByte(__REGA0(UBYTE *address), __REGD0(UBYTE value)) {
	*address = value;
}

/* ---- Caches ------------------------------------------------------------- */

void pup_PPCCacheClearE(__REGA0(APTR address), __REGD0(ULONG length), __REGD1(ULONG caches)) {
	CacheClearE(address, length, caches);
	HOST3(CACHE, address, length, (caches & CACRF_ClearI) ? PPCN_CACHE_INVALIDATE_INSTR : PPCN_CACHE_FLUSH_DATA);
}

void pup_PPCCacheInvalidE(__REGA0(APTR address), __REGD0(ULONG length), __REGD1(ULONG caches)) {
	CacheClearE(address, length, caches);
	HOST3(CACHE, address, length, (caches & CACRF_ClearI) ? PPCN_CACHE_INVALIDATE_INSTR : PPCN_CACHE_INVALIDATE_DATA);
}

void pup_PPCCacheTrashE(__REGA0(APTR address), __REGD0(ULONG length), __REGD1(ULONG caches)) {
	pup_PPCCacheInvalidE(address, length, caches);
}

/* ---- Information -------------------------------------------------------- */

/* The value of the first information tag it knows, 0 if none. */
ULONG pup_PPCGetAttrs(__REGA0(struct TagItem *tags)) {
	struct TagItem *state = tags, *tag;
	while ((tag = NextTagItem(&state))) {
		switch (tag->ti_Tag) {
		case PPCINFOTAG_CPU:
			return host_call(PPCN_OP_INFO, PPCN_INFO_PUP_CPU, 0, 0, 0, 0);
		case PPCINFOTAG_CPUCOUNT:
			return host_call(PPCN_OP_INFO, PPCN_INFO_CPU_COUNT, 0, 0, 0, 0);
		case PPCINFOTAG_CPUCLOCK:
			return host_call(PPCN_OP_INFO, PPCN_INFO_CPU_CLOCK, 0, 0, 0, 0);
		case PPCINFOTAG_CPUREV:
			return host_call(PPCN_OP_INFO, PPCN_INFO_CPU_REVISION, 0, 0, 0, 0);
		case PPCINFOTAG_CPUBUSCLOCK:
			return host_call(PPCN_OP_INFO, PPCN_INFO_BUS_CLOCK, 0, 0, 0, 0);
		}
	}
	return 0;
}

ULONG pup_PPCSetAttrs(__REGA0(struct TagItem *tags)) {
	return HOST1(PUP_SETATTRS, tags);
}

/* ---- Tasks -------------------------------------------------------------- */

/* A PPC task: a helper process (like powerpc.library's for CreateTaskPPC)
 * RunPPCs the object with PPCTASKTAG_ARG1-8 in r3-r10. The PPCArgs are
 * powerpc.library's AllocVec32, which either library's helper frees. */
#define PPCTASKTAG_NAME      0x80020002
#define PPCTASKTAG_ARG1      0x80020003
#define PPCTASKTAG_STACKSIZE 0x8002000d
#define PPCTASKTAG_PRIORITY  0x8002000e

static void childEntry(void) {
	struct Library *base = OpenLibrary("ppc.library", 0);	/* stays loaded */
	ULONG *args = (ULONG *) HOST0(WOS_CHILDSTART);
	if (args) {
		RunPPC(args);
		HOST1(WOS_CHILDEND, args);
		FreeVec32(args);
	}
	if (base) CloseLibrary(base);
}

APTR pup_PPCCreateTask(__REGA0(APTR object), __REGA1(struct TagItem *tags)) {
	struct Library *DOSBase;
	ULONG *args, entry, state, stack;
	STRPTR name;
	APTR proc = NULL;
	int i;

	entry = HOST1(PUP_RUNOBJECT, object);
	if (!entry || !openPowerPC()) return NULL;
	args = AllocVec32(PP_SIZE + 64, MEMF_PUBLIC | MEMF_PPC | MEMF_CLEAR);
	if (!args) return NULL;
	args[PP_CODE / 4] = entry;
	args[PP_FLAGS / 4] = PPF_LINEAR;
	for (i = 0; i < 8; i++)
		args[PP_REGS / 4 + i] = GetTagData(PPCTASKTAG_ARG1 + i, 0, tags);
	name = (STRPTR) GetTagData(PPCTASKTAG_NAME, (ULONG) "PowerUP task", tags);
	for (i = 0; i < 63 && name[i]; i++) ((char *) args)[PP_SIZE + i] = name[i];
	if (!HOST2(PUP_CREATETASK, args, tags)) {
		FreeVec32(args);
		return NULL;
	}
	stack = GetTagData(PPCTASKTAG_STACKSIZE, 0, tags) / 2;
	if (stack < 16384) stack = 16384;
	DOSBase = OpenLibrary("dos.library", 36);
	if (DOSBase) {
		proc = CreateNewProcTags(NP_Entry, (ULONG) childEntry, NP_Name, (ULONG) args + PP_SIZE,
			NP_Priority, GetTagData(PPCTASKTAG_PRIORITY, 0, tags), NP_StackSize, stack, TAG_DONE);
		CloseLibrary(DOSBase);
	}
	if (!proc) {
		HOST1(WOS_CHILDEND, args);		/* failed: forgotten below */
		HOST1(PUP_CHILDSTATE, args);
		FreeVec32(args);
		return NULL;
	}
	/* until its RunPPC has made the TaskPPC (or failed: the helper frees
	 * the PPCArgs then) */
	DOSBase = OpenLibrary("dos.library", 36);
	for (;;) {
		state = HOST1(PUP_CHILDSTATE, args);
		if (state == 0xffffffff || state) break;
		if (DOSBase) Delay(1);
	}
	if (DOSBase) CloseLibrary(DOSBase);
	return state == 0xffffffff ? NULL : (APTR) state;
}

ULONG pup_PPCDeleteTask(__REGA0(APTR task)) {
	return HOST1(PUP_DELETETASK, task);
}

void pup_PPCSignalTask(__REGA0(APTR task), __REGD0(ULONG signals)) {
	HOST2(PUP_SIGNALTASK, task, signals);
}

APTR pup_PPCFindTask(__REGA0(STRPTR name)) {
	return (APTR) HOST1(PUP_FINDTASK, name);
}

APTR pup_PPCFindTaskObject(__REGA0(APTR task)) {
	return (APTR) HOST1(PUP_FINDTASKOBJECT, task);
}

ULONG pup_PPCGetTaskAttrs(__REGA0(APTR task), __REGA1(struct TagItem *tags)) {
	return HOST2(PUP_GETTASKATTRS, task, tags);
}

ULONG pup_PPCSetTaskAttrs(__REGA0(APTR task), __REGA1(struct TagItem *tags)) {
	return HOST2(PUP_SETTASKATTRS, task, tags);
}

ULONG pup_PPCStartTask(__REGA0(APTR task), __REGA1(struct TagItem *tags)) {
	return HOST2(PUP_STARTTASK, task, tags);
}

ULONG pup_PPCStopTask(__REGA0(APTR task), __REGA1(struct TagItem *tags)) {
	return HOST2(PUP_STOPTASK, task, tags);
}

/* ---- Ports and messages ------------------------------------------------- */

/* A port of this task: signalled with a signal allocated here */
APTR pup_PPCCreatePort(__REGA0(struct TagItem *tags)) {
	BYTE signal = AllocSignal(-1);
	APTR port;
	if (signal < 0) {
		ULONG *error = (ULONG *) GetTagData(0x80024001, 0, tags);	/* PPCPORTTAG_ERROR */
		if (error) *error = 2;	/* PPCPORTERROR_SIGNAL */
		return NULL;
	}
	port = (APTR) HOST3(PUP_CREATEPORT, tags, FindTask(NULL), signal);
	if (!port) FreeSignal(signal);
	return port;
}

ULONG pup_PPCDeletePort(__REGA0(APTR port)) {
	ULONG result = HOST1(PUP_DELETEPORT, port);
	if (!result) return FALSE;
	if (result < 0x10000) FreeSignal(result - 1);
	return TRUE;
}

APTR pup_PPCObtainPort(__REGA0(struct TagItem *tags)) {
	return (APTR) HOST1(PUP_OBTAINPORT, tags);
}

ULONG pup_PPCReleasePort(__REGA0(APTR port)) {
	return HOST1(PUP_RELEASEPORT, port);
}

APTR pup_PPCCreateMessage(__REGA0(APTR port), __REGD0(ULONG length)) {
	return (APTR) HOST2(PUP_CREATEMESSAGE, port, length);
}

void pup_PPCDeleteMessage(__REGA0(APTR msg)) {
	HOST1(PUP_DELETEMESSAGE, msg);
}

ULONG pup_PPCGetMessageAttr(__REGA0(APTR msg), __REGD0(ULONG attribute)) {
	return HOST2(PUP_GETMESSAGEATTR, msg, attribute);
}

APTR pup_PPCGetMessage(__REGA0(APTR port)) {
	return (APTR) HOST1(PUP_GETMESSAGE, port);
}

ULONG pup_PPCReplyMessage(__REGA0(APTR msg)) {
	return HOST1(PUP_REPLYMESSAGE, msg);
}

ULONG pup_PPCSendMessage(__REGA0(APTR port), __REGA1(APTR msg), __REGA2(APTR data), __REGD0(ULONG length), __REGD1(ULONG id)) {
	return HOST5(PUP_SENDMESSAGE, port, msg, data, length, id);
}

APTR pup_PPCWaitPort(__REGA0(APTR port)) {
	ULONG mask = HOST1(PUP_PORTSIGNAL, port);
	APTR msg;
	if (!mask) return NULL;
	while (!(msg = (APTR) HOST1(PUP_WAITPORT, port)))
		Wait(mask);
	return msg;
}

APTR pup_PPCCreatePortList(__REGA0(APTR *ports), __REGD0(ULONG signals)) {
	return (APTR) HOST2(PUP_CREATEPORTLIST, ports, signals);
}

void pup_PPCDeletePortList(__REGA0(APTR list)) {
	HOST1(PUP_DELETEPORTLIST, list);
}

ULONG pup_PPCAddPortList(__REGA0(APTR list), __REGA1(APTR port)) {
	return HOST2(PUP_ADDPORTLIST, list, port);
}

void pup_PPCRemPortList(__REGA0(APTR list), __REGA1(APTR port)) {
	HOST2(PUP_REMPORTLIST, list, port);
}

/* A port of the list with a message, or NULL when one of the extended
 * signals came (PPCPORTLISTTAG_RECEIVEDSIGNALS) */
APTR pup_PPCWaitPortList(__REGA0(APTR list)) {
	ULONG mask = HOST1(PUP_PORTLISTMASK, list), got = 0, port;
	for (;;) {
		port = HOST2(PUP_PORTLISTPOLL, list, got);
		if (port == 0xffffffff) return NULL;
		if (port) return (APTR) port;
		got = Wait(mask);
	}
}

ULONG pup_PPCGetPortListAttr(__REGA0(APTR list), __REGD0(ULONG attribute)) {
	return HOST2(PUP_GETPORTLISTATTR, list, attribute);
}

void pup_PPCSetPortListAttr(__REGA0(APTR list), __REGD0(ULONG attribute), __REGD1(ULONG value)) {
	HOST3(PUP_SETPORTLISTATTR, list, attribute, value);
}

/* ---- PPC libraries ------------------------------------------------------ */

APTR pup_PPCOpenLibrary(__REGA0(STRPTR name), __REGA1(struct TagItem *tags)) {
	return (APTR) HOST2(PUP_OPENLIBRARY, name, tags);
}

void pup_PPCCloseLibrary(__REGA0(APTR library)) {
	HOST1(PUP_CLOSELIBRARY, library);
}

APTR pup_PPCGetLibSymbol(__REGA0(APTR library), __REGA1(STRPTR name)) {
	return (APTR) HOST2(PUP_GETLIBSYMBOL, library, name);
}
