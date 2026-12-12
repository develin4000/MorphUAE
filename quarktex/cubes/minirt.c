/*
 * A minimal start-up for the cube programs: the m68k cross compiler here
 * (/opt/amiga/bin) has no C library, so they are linked with -nostdlib and
 * get from this file only what they use: the entry point, the library
 * bases, Workbench start-up, and memset/memcpy/strcmp (which the compiler
 * and the SDKs' import libraries call). Linked first: its code starts the
 * program.
 */
#include <exec/types.h>
#include <exec/execbase.h>
#include <dos/dosextens.h>
#include <workbench/startup.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct IntuitionBase *IntuitionBase;

int main(void);

/* The first code: the entry point. */
__asm__(
	"	.text\n"
	"	.globl	_start\n"
	"_start:\n"
	"	jmp	_entry\n"
);

int entry(void) {
	struct Process *me;
	struct WBStartup *wbMessage = NULL;
	int result = RETURN_FAIL;

	SysBase = *(struct ExecBase **) 4;
	me = (struct Process *) FindTask(NULL);
	if (!me->pr_CLI) {
		/* Started from Workbench: its message must be taken now and
		 * given back at the end. */
		WaitPort(&me->pr_MsgPort);
		wbMessage = (struct WBStartup *) GetMsg(&me->pr_MsgPort);
	}
	DOSBase = (struct DosLibrary *) OpenLibrary((CONST_STRPTR) "dos.library", 37);
	IntuitionBase = (struct IntuitionBase *) OpenLibrary((CONST_STRPTR) "intuition.library", 37);
	if (DOSBase && IntuitionBase)
		result = main();
	if (IntuitionBase)
		CloseLibrary((struct Library *) IntuitionBase);
	if (DOSBase)
		CloseLibrary((struct Library *) DOSBase);
	if (wbMessage) {
		Forbid();
		ReplyMsg((struct Message *) wbMessage);
	}
	return result;
}

void *memset(void *d, int c, unsigned long n) {
	unsigned char *p = d;
	while (n--)
		*p++ = (unsigned char) c;
	return d;
}

void *memcpy(void *d, const void *s, unsigned long n) {
	unsigned char *p = d;
	const unsigned char *q = s;
	while (n--)
		*p++ = *q++;
	return d;
}

int strcmp(const char *a, const char *b) {
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return (unsigned char) *a - (unsigned char) *b;
}
