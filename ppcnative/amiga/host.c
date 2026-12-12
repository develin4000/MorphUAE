/*
 * Bridge to ppcnative.library, reached through uaenative.library:
 *   -30 open_library  (a1 = name, d0 = minimum version) -> handle
 *   -36 close_library (a1 = handle)
 *   -42 get_function  (a0 = library, a1 = name)         -> handle
 *   -48 call_function (a0 = function, d1-d7/a1-a5 = arguments) -> d0
 * Valid handles have bit 31 set.
 */
#include <exec/types.h>
#include <proto/exec.h>
#include <inline/macros.h>
#include <stdarg.h>

#include "host.h"

static struct Library *ppcn_UniBase;
static ULONG ppcn_host, ppcn_call;

#define uni_open_library(name, min_version) \
	LP2(30, ULONG, uni_open_library, const char *, name, a1, ULONG, min_version, d0, , ppcn_UniBase)
#define uni_close_library(library) \
	LP1NR(36, uni_close_library, ULONG, library, a1, , ppcn_UniBase)
#define uni_get_function(library, name) \
	LP2(42, ULONG, uni_get_function, ULONG, library, a0, const char *, name, a1, , ppcn_UniBase)

#define UNI_VALID(handle) (((handle) & 0x80000000) != 0)

/* call_function with d1-d7/a1-a5 from regs[0..11]. */
ULONG ppcn_uni_call(struct Library *base, ULONG func, const ULONG regs[12]);

__asm__(
	"	.text\n"
	"	.even\n"
	"	.globl	_ppcn_uni_call\n"
	"_ppcn_uni_call:\n"
	"	movem.l	d2-d7/a2-a6,-(sp)\n"
	"	move.l	56(sp),a0\n"
	"	movem.l	(a0),d1-d7/a1-a5\n"
	"	move.l	48(sp),a6\n"
	"	move.l	52(sp),a0\n"
	"	jsr	-48(a6)\n"
	"	movem.l	(sp)+,d2-d7/a2-a6\n"
	"	rts\n"
);

ULONG host_call(ULONG op, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e) {
	ULONG regs[12] = {op, a, b, c, d, e};
	return ppcn_call ? ppcn_uni_call(ppcn_UniBase, ppcn_call, regs) : 0;
}

int host_open(void) {
	ULONG call;
	if (ppcn_call) return 1;
	ppcn_UniBase = OpenLibrary("uaenative.library", 1);
	if (!ppcn_UniBase) return 0;
	ppcn_host = uni_open_library(PPCN_HOST_NAME, 0);
	if (UNI_VALID(ppcn_host)) {
		call = uni_get_function(ppcn_host, "ppcn_call");
		if (UNI_VALID(call)) {
			ULONG regs[12] = {PPCN_OP_PROTOCOL}, version;
			version = ppcn_uni_call(ppcn_UniBase, call, regs);
			if (version == PPCN_PROTOCOL_VERSION) {
				ppcn_call = call;
				if (host_call(PPCN_OP_INFO, PPCN_INFO_CARD, 0, 0, 0, 0))
					return 1;
				/* No card: the host has logged why. */
			} else {
				/* PPCN_OP_LOG is the same in every version. */
				static const char text[] = LIB_NAME " " LIB_VERSION_STRING
					": ppcnative.library speaks another protocol; an older one still in memory? (Avail FLUSH on MorphOS)";
				ULONG logRegs[12] = {PPCN_OP_LOG, (ULONG) text};
				ppcn_uni_call(ppcn_UniBase, call, logRegs);
			}
		}
	}
	host_close();
	return 0;
}

void host_close(void) {
	ppcn_call = 0;
	if (ppcn_UniBase) {
		if (UNI_VALID(ppcn_host)) uni_close_library(ppcn_host);
		CloseLibrary(ppcn_UniBase);
	}
	ppcn_host = 0;
	ppcn_UniBase = NULL;
}

/* RawDoFmt's output routine: a3 = the write position, cut at the end. */
struct logBuffer {
	char *pos, *end;
};

static void putChar(__REGD0(UBYTE c), struct logBuffer *b __asm("a3")) {
	if (b->pos < b->end) *b->pos++ = c;
	else b->end[0] = 0;
}

void host_logv(const char *format, APTR values) {
	char text[256];
	struct logBuffer b = {text, text + sizeof text - 1};
	RawDoFmt((STRPTR) format, values, (void (*)()) putChar, &b);
	text[sizeof text - 1] = 0;
	HOST1(LOG, text);
}

void host_log(const char *format, ...) {
	va_list args;
	va_start(args, format);
	host_logv(format, (APTR) args);
	va_end(args);
}
