/*
 * puptest: checks ppc.library's ports, messages, port lists, PPCCreateTask
 * from 68k code and start messages, and (in the PPC task) semaphores and
 * timers. Needs puptest_ppc.elf next to it (PROGDIR:). Ctrl-C stops it.
 *
 * No C library (this toolchain has no libnix): its own entry, dos output.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <inline/macros.h>
#include <stdarg.h>

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct Library *PPCLibBase;

#define PPCLoadObject(name) LP1(30, APTR, PPCLoadObject, STRPTR, name, a0, , PPCLibBase)
#define PPCUnLoadObject(object) LP1NR(36, PPCUnLoadObject, APTR, object, a0, , PPCLibBase)
#define PPCCreateTask(object, tags) LP2(84, APTR, PPCCreateTask, APTR, object, a0, ULONG *, tags, a1, , PPCLibBase)
#define PPCCreatePort(tags) LP1(270, APTR, PPCCreatePort, ULONG *, tags, a0, , PPCLibBase)
#define PPCDeletePort(port) LP1(276, ULONG, PPCDeletePort, APTR, port, a0, , PPCLibBase)
#define PPCCreateMessage(port, len) LP2(294, APTR, PPCCreateMessage, APTR, port, a0, ULONG, len, d0, , PPCLibBase)
#define PPCDeleteMessage(msg) LP1NR(300, PPCDeleteMessage, APTR, msg, a0, , PPCLibBase)
#define PPCGetMessageAttr(msg, attr) LP2(306, ULONG, PPCGetMessageAttr, APTR, msg, a0, ULONG, attr, d0, , PPCLibBase)
#define PPCGetMessage(port) LP1(312, APTR, PPCGetMessage, APTR, port, a0, , PPCLibBase)
#define PPCReplyMessage(msg) LP1(324, ULONG, PPCReplyMessage, APTR, msg, a0, , PPCLibBase)
#define PPCSendMessage(port, msg, data, len, id) LP5(330, ULONG, PPCSendMessage, APTR, port, a0, APTR, msg, a1, APTR, data, a2, ULONG, len, d0, ULONG, id, d1, , PPCLibBase)
#define PPCCreatePortList(ports, sigs) LP2(366, APTR, PPCCreatePortList, APTR *, ports, a0, ULONG, sigs, d0, , PPCLibBase)
#define PPCDeletePortList(list) LP1NR(372, PPCDeletePortList, APTR, list, a0, , PPCLibBase)
#define PPCWaitPortList(list) LP1(390, APTR, PPCWaitPortList, APTR, list, a0, , PPCLibBase)

#define PPCTASKTAG_NAME		0x80020002
#define PPCTASKTAG_ARG1		0x80020003
#define PPCTASKTAG_ARG2		0x80020004
#define PPCTASKTAG_STARTUP_MSG	0x80020015
#define PPCTASKTAG_STARTUP_MSGDATA 0x80020016
#define PPCMSGTAG_DATA		0x80025000
#define PPCMSGTAG_MSGID		0x80025002
#define PPCMSGTAG_MSGTYPE	0x80025003
#define NT_MESSAGE 5
#define NT_REPLYMSG 7

static int run(void);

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

static void out(const char *format, ...) {
	va_list args;
	va_start(args, format);
	VPrintf((STRPTR) format, (APTR) args);
	va_end(args);
	Flush(Output());
}

static int failures;

static void check(int ok, const char *what) {
	out("%s %s\n", (ULONG) (ok ? "ok  " : "FAIL"), (ULONG) what);
	if (!ok) failures++;
}

static int run(void) {
	APTR object, port, list, task, msg, start, got, ports[2], ppcPort = NULL;
	ULONG *results, tags[12], gotFirst = 0, gotReply = 0, ended = 0, aborted = 0;

	PPCLibBase = OpenLibrary("ppc.library", 46);
	if (!PPCLibBase) {
		out("puptest: no ppc.library 46\n");
		return RETURN_FAIL;
	}
	results = AllocVec(16 * 4, MEMF_PUBLIC | MEMF_CLEAR);
	object = PPCLoadObject((STRPTR) "PROGDIR:puptest_ppc.elf");
	check(object != NULL, "PPCLoadObject PROGDIR:puptest_ppc.elf");
	if (!object || !results) goto out;

	port = PPCCreatePort(NULL);
	check(port != NULL, "PPCCreatePort (68k)");
	msg = PPCCreateMessage(port, 0);
	start = PPCCreateMessage(port, 0);
	ports[0] = port;
	ports[1] = NULL;
	list = PPCCreatePortList(ports, SIGBREAKF_CTRL_C);
	check(msg && start && list, "PPCCreateMessage, PPCCreatePortList (68k)");
	if (!port || !msg || !start || !list) goto out;

	tags[0] = PPCTASKTAG_NAME; tags[1] = (ULONG) "puptest PPC";
	tags[2] = PPCTASKTAG_ARG1; tags[3] = (ULONG) port;
	tags[4] = PPCTASKTAG_ARG2; tags[5] = (ULONG) results;
	tags[6] = PPCTASKTAG_STARTUP_MSG; tags[7] = (ULONG) start;
	tags[8] = PPCTASKTAG_STARTUP_MSGDATA; tags[9] = (ULONG) results;
	tags[10] = 0;
	task = PPCCreateTask(object, tags);
	check(task != NULL, "PPCCreateTask from 68k code, with a start message");
	if (!task) goto out;

	/* the PPC task's message (its port in the data), ours back, the start
	 * message replied when it ends */
	while (!ended && !aborted) {
		if (!PPCWaitPortList(list)) {
			aborted = 1;
			break;
		}
		while ((got = PPCGetMessage(port))) {
			ULONG type = PPCGetMessageAttr(got, PPCMSGTAG_MSGTYPE);
			if (got == start && type == NT_REPLYMSG) {
				ended = 1;
			} else if (got == msg && type == NT_REPLYMSG) {
				gotReply = 1;
			} else if (type == NT_MESSAGE && PPCGetMessageAttr(got, PPCMSGTAG_MSGID) == 1) {
				gotFirst = 1;
				ppcPort = (APTR) PPCGetMessageAttr(got, PPCMSGTAG_DATA);
				PPCReplyMessage(got);
				PPCSendMessage(ppcPort, msg, (APTR) 1234, 0, 2);
			}
		}
	}
	check(!aborted, "no Ctrl-C (PPCWaitPortList with an extended signal, 68k)");
	check(gotFirst, "a message from the PPC task (PPCWaitPortList, PPCGetMessage, 68k)");
	check(gotReply, "the PPC task replied ours (PPCReplyMessage)");
	check(ended, "the start message came back when the task ended");
	check(results[0], "PPC: PPCGetTaskAttr STARTUP_MSG, STARTUP_MSGDATA");
	check(results[1], "PPC: PPCGetTaskAttr(PPCTASKTAG_MSGPORT)");
	check(results[2], "PPC: got the 68k task's message (PPCWaitPort)");
	check(results[3], "PPC: its message came back replied");
	check(results[4], "PPC: PPCCreateSemaphore (named)");
	check(results[5], "PPC: PPCObtainSemaphore, PPCAttemptSemaphore nested");
	check(results[6], "PPC: PPCObtainSemaphoreByName, PPCAttemptSemaphoreByName");
	check(results[7], "PPC: CPU timer: TICKSPERSEC, DIFFTICKS");
	out("     (the CPU timer measured %ld us)\n", results[14]);
	check(results[8], "PPC: CPU timer: DIFFMICRO");
	check(results[9], "PPC: 50 Hz timer job signals the task");
	check(results[10], "PPC: PPCWaitPortList returns NULL for an extended signal");
	check(results[11], "PPC: PPCWaitPortList returns the port with a message");
	check(results[15], "PPC: the task got to its end");
	if (ended) {
		PPCDeletePortList(list);
		PPCDeleteMessage(msg);
		PPCDeleteMessage(start);
		check(PPCDeletePort(port), "PPCDeletePort (68k)");
	}
out:
	if (object) PPCUnLoadObject(object);
	if (results && !aborted) FreeVec(results);
	out(failures ? "%ld FAILED\n" : "all passed\n", failures);
	CloseLibrary(PPCLibBase);
	return failures ? RETURN_WARN : RETURN_OK;
}
