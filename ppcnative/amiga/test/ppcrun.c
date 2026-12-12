/*
 * PPCRun: runs a PowerUP program (a PPC ELF object) from the shell:
 *   PPCRun <file> [arguments]
 * through ppc.library's PPCLoadObject and PPCRunObject. The program gets
 * "<file> [arguments]" as its command line (r3) and this shell's input
 * and output; its return code is PPCRun's. Meanwhile the shell process has
 * the program's name (GetProgramName) and its directory as PROGDIR:, as if
 * it had been started directly: programs find their files, and update
 * themselves, through these (Amelinium overwrote C:PPCRun before).
 *
 * "PPCRun INSTALL" only opens ppc.library, which then patches LoadSeg so
 * that PowerUP programs start like any other (from the shell, Run,
 * Workbench): for S:User-Startup.
 *
 * No C library (this toolchain has no libnix): its own entry, dos output.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <inline/macros.h>

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct Library *PPCLibBase;

#define PPCLoadObject(name) LP1(30, APTR, PPCLoadObject, STRPTR, name, a0, , PPCLibBase)
#define PPCUnLoadObject(object) LP1NR(36, PPCUnLoadObject, APTR, object, a0, , PPCLibBase)
#define PPCRunObject(object, arg) LP2(42, ULONG, PPCRunObject, APTR, object, a0, APTR, arg, a1, , PPCLibBase)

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

static void out(const char *text) {
	PutStr((STRPTR) text);
}

static int run(void) {
	STRPTR args = GetArgStr(), p = args;
	char file[256], *line;
	ULONG length, n = 0, rc = RETURN_FAIL;
	APTR object;

	while (*p == ' ' || *p == '\t') p++;
	if (*p == '"') {
		p++;
		while (*p && *p != '"' && *p != '\n' && n < sizeof file - 1) file[n++] = *p++;
		if (*p == '"') p++;
	} else {
		while (*p && *p != ' ' && *p != '\t' && *p != '\n' && n < sizeof file - 1) file[n++] = *p++;
	}
	file[n] = 0;
	if (n == 7 && (file[0] | 32) == 'i' && (file[1] | 32) == 'n' && (file[2] | 32) == 's' &&
	    (file[3] | 32) == 't' && (file[4] | 32) == 'a' && (file[5] | 32) == 'l' && (file[6] | 32) == 'l') {
		PPCLibBase = OpenLibrary("ppc.library", 46);
		if (!PPCLibBase) {
			out("PPCRun: cannot open ppc.library 46\n");
			return RETURN_FAIL;
		}
		CloseLibrary(PPCLibBase);
		out("PowerUP programs can now be started directly\n");
		return RETURN_OK;
	}
	if (!n) {
		out("Usage: PPCRun <PowerUP program> [arguments]\n       PPCRun INSTALL\n");
		return RETURN_ERROR;
	}
	/* the command line: the file, then the rest without its newline */
	for (length = 0; p[length] && p[length] != '\n'; length++)
		;
	line = AllocVec(n + length + 4, MEMF_PUBLIC);
	if (!line) return RETURN_FAIL;
	CopyMem(file, line, n);
	CopyMem(p, line + n, length);
	line[n + length] = 0;

	PPCLibBase = OpenLibrary("ppc.library", 46);
	if (!PPCLibBase) {
		out("PPCRun: cannot open ppc.library 46\n");
	} else {
		object = PPCLoadObject((STRPTR) file);
		if (!object) {
			out("PPCRun: cannot load \"");
			out(file);
			out("\" (see PPCNativeLog.txt)\n");
		} else {
			struct Process *me = (struct Process *) FindTask(NULL);
			char oldName[256];
			BPTR lock, dir = 0, oldHome = me->pr_HomeDir;
			int named = 0;

			if (me->pr_CLI && GetProgramName((STRPTR) oldName, sizeof oldName))
				named = SetProgramName((STRPTR) file);
			if ((lock = Lock((STRPTR) file, SHARED_LOCK))) {
				dir = ParentDir(lock);
				UnLock(lock);
			}
			if (dir)
				me->pr_HomeDir = dir;
			rc = PPCRunObject(object, line);
			me->pr_HomeDir = oldHome;
			if (dir)
				UnLock(dir);
			if (named)
				SetProgramName((STRPTR) oldName);
			PPCUnLoadObject(object);
		}
		CloseLibrary(PPCLibBase);
	}
	FreeVec(line);
	return rc;
}
