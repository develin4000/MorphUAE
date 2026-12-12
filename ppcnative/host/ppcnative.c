/*
 * ppcnative.library: the host side (docs/ppc-native.md).
 *
 * Step 1: the bridge. The 68k libraries call ppcn_call through
 * uaenative.library (protocol in include/ppcnative.h). What works: the
 * protocol check, the log, the card information and the cache operations.
 * Step 2: the card and its memory come from MorphUAE (uni_query, ppcboard.c);
 * the memory is checked to be at the same address for the Amiga and the
 * host.
 * Step 3: WarpOS RunPPC and Run68K, and the first PPC-side functions
 * (wos.c). What is not implemented logs "not implemented yet" once and
 * fails.
 *
 * ppcn_call runs in MorphUAE's process, called from the emulated 68k:
 * whatever is done there stops the emulated Amiga until it returns. PPC
 * code runs in host processes of its own (wos.c).
 */

#include <exec/types.h>
#include <exec/semaphores.h>
#include <exec/execbase.h>
#include <exec/rawfmt.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <stdarg.h>

#include "ppcnhost.h"

/* Filled in by the emulator (uaenative.c, set_library_globals). */
uni_resolve_function uni_resolve;
uni_version_function uni_version;
/* MorphUAE only (uni_morphos.h): the emulated machine, here the PPC card,
 * and signals to Amiga tasks. */
uni_query_function uni_query;
uni_signal_function uni_signal;
/* MorphUAE: RTG lines written behind the emulator's back (uni_morphos.h) */
void (*uni_memory_written)(uni_ulong address, uni_ulong size);
/* MorphUAE's copy of the CIA page (64 KB for $BF0000, CIA-A port A kept
 * current), for PPC code that reads the CIAs; NULL from an older MorphUAE. */
UBYTE *uni_cia_page;
/* The same for the chip registers (page $DF; the readable ones at $DFF000
 * kept current); NULL from an older MorphUAE. */
UBYTE *uni_custom_page;

struct DosLibrary *DOSBase;

#define LOG_NAME "PROGDIR:PPCNativeLog.txt"

static struct SignalSemaphore logLock;
static BPTR logFile;
static int logStarted;
static LONG logSecond, logLinesInSecond;
static LONG logCheckSecond = -1, logOff;	/* PPCNative/Log = OFF, read once a second */	/* lines written in this second (DateStamp) */
static int logClosed;	/* the last close: lines after it do not keep the file open */
static int initialized;

struct Task *ppcn_log_owner(void) { return logLock.ss_Owner; }

/* ---- The card ----------------------------------------------------------- */

/* What a typical card of each kind had. The revision is the PVR's low half;
 * the PVR's high half is the CPU: 9 for the 604e, 7 for the 603e+. */
static const struct card cards[] = {
	{"CyberStorm PPC", PPCN_CARD_CYBERSTORM_PPC, CPUF_604E, CPU_604e, 233000000, 0x0202, 66666666, 0x00090202},
	{"Blizzard PPC", PPCN_CARD_BLIZZARD_PPC, CPUF_603E, CPU_603p, 240000000, 0x0401, 66666666, 0x00070401},
};

/* The card MorphUAE emulates (its PPC card setting), NULL without one. */
const struct card *card;

/* The card's memory: its Amiga address is its host address (ppcboard.c). */
ULONG memStart, memSize;

/* ---- Log ---------------------------------------------------------------- */

void logLine(const char *format, ...) {
	char text[512];
	va_list args;

	va_start(args, format);
	VNewRawDoFmt((CONST_STRPTR) format, RAWFMTFUNC_STRING, (STRPTR) text, args);
	va_end(args);

	ObtainSemaphore(&logLock);
	/* PPCNative/Log = OFF (MorphOS shell: SetEnv PPCNative/Log OFF) mutes
	 * the log; looked at again at most once a second, so it can be
	 * switched while programs run. */
	if (DOSBase) {
		struct DateStamp ds;
		LONG second;
		DateStamp(&ds);
		second = ds.ds_Days * 86400 + ds.ds_Minute * 60 + ds.ds_Tick / 50;
		if (second != logCheckSecond) {
			char value[8];
			logCheckSecond = second;
			logOff = GetVar((CONST_STRPTR) "PPCNative/Log", (STRPTR) value, sizeof value, 0) > 0
				&& (value[0] == 'O' || value[0] == 'o') && (value[1] == 'F' || value[1] == 'f');
		}
		if (logOff) {
			if (logFile) {
				Close(logFile);
				logFile = 0;
			}
			ReleaseSemaphore(&logLock);
			return;
		}
	}
	/* New when the library is loaded; after that (Amiga resets) appended,
	 * so what led to a reset stays in it. */
	if (!logFile && DOSBase) {
		if (logStarted && (logFile = Open((CONST_STRPTR) LOG_NAME, MODE_READWRITE)))
			Seek(logFile, 0, OFFSET_END);
		else
			logFile = Open((CONST_STRPTR) LOG_NAME, MODE_NEWFILE);
		logStarted = logFile != 0;
	}
	if (logFile) {
		FPuts(logFile, (CONST_STRPTR) text);
		FPutC(logFile, '\n');
		Flush(logFile);
		{
			/* A file system brings an open file's length on the disk
			 * up to date only on Close: after a freeze the log ends
			 * where it was last closed. So it is closed after each
			 * line, except in bursts (more than 20 lines in the same
			 * second: then every 200th, and the next second's first). */
			struct DateStamp ds;
			LONG second;
			DateStamp(&ds);
			second = ds.ds_Minute * 60 + ds.ds_Tick / 50;
			if (second != logSecond) {
				logSecond = second;
				logLinesInSecond = 0;
			}
			if (++logLinesInSecond <= 20 || logLinesInSecond % 200 == 0) {
				Close(logFile);
				logFile = 0;
			}
		}
		if (logFile && logClosed) {
			/* a task still ending after the last close: the file is
			 * not left open (MorphUAE may be quitting) */
			Close(logFile);
			logFile = 0;
		}
	}
	ReleaseSemaphore(&logLock);
}

/* ---- Amiga memory ------------------------------------------------------- */

/* A string from Amiga memory, cut to size - 1 characters; byte by byte, as
 * it may cross from one memory bank into another. */
void amigaString(char *buffer, ULONG address, int size) {
	int i;
	for (i = 0; i < size - 1; i++) {
		const char *p = uni_resolve ? uni_resolve(address + i) : NULL;
		if (!p || !*p)
			break;
		buffer[i] = *p;
	}
	buffer[i] = 0;
}

ULONG amigaLong(ULONG address) {
	const ULONG *p = uni_resolve ? uni_resolve(address) : NULL;
	return p ? *p : 0;
}

void amigaSetLong(ULONG address, ULONG value) {
	ULONG *p = uni_resolve ? uni_resolve(address) : NULL;
	if (p)
		*p = value;
}

/* Long by long: a block may cross from one memory bank into another. Both
 * ends are long aligned in what the libraries pass. */
void amigaRead(void *to, ULONG address, ULONG length) {
	ULONG i, *t = to;
	for (i = 0; i < length; i += 4)
		*t++ = amigaLong(address + i);
}

void amigaWrite(ULONG address, const void *from, ULONG length) {
	ULONG i;
	const ULONG *f = from;
	for (i = 0; i < length; i += 4)
		amigaSetLong(address + i, *f++);
}

/* Native code may run from the card's memory (engine A): make what was
 * written there as data visible to the instruction cache. Native calls only:
 * CacheClearU is 68k-only on MorphOS (called from PPC code it broke the
 * calling task's 68k register file: a later Wait() got an empty mask), and
 * CacheClearE flushes only emulated 68k code. */
void ppcn_flush_card(void) {
	if (memSize)
		CacheFlushDataInstArea((APTR) memStart, memSize);
}

int inCard(ULONG address, ULONG length) {
	return memSize && address >= memStart && length <= memSize && address - memStart <= memSize - length;
}

/* ---- Operations --------------------------------------------------------- */

#define PPCN_OP_NAME(name) #name,
static const char *const opNames[PPCN_OP_COUNT] = { PPCN_OPS(PPCN_OP_NAME) };
#undef PPCN_OP_NAME

static UBYTE reported[PPCN_OP_COUNT];

static ULONG notImplemented(ULONG op) {
	if (!reported[op]) {
		reported[op] = 1;
		logLine("%s: not implemented yet", opNames[op]);
	}
	return 0;
}

/* The 68k side's PowerUP port, message and task calls, for following a
 * program's protocol between its 68k and PPC parts. Polls only when they
 * found something; the first 60. */
static int logged68k;

static ULONG log68k(ULONG op, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e, ULONG result) {
	if (op == PPCN_OP_PUP_PORTSIGNAL || op == PPCN_OP_PUP_PORTLISTMASK ||
	    ((op == PPCN_OP_PUP_WAITPORT || op == PPCN_OP_PUP_PORTLISTPOLL) && !result))
		return result;
	if (logged68k < 60) {
		logged68k++;
		logLine("68k: %s($%08lx, $%08lx, $%08lx, $%08lx, $%08lx) -> $%08lx%s", opNames[op] + 4, a, b, c, d, e, result,
			logged68k == 60 ? " (no more 68k calls logged)" : "");
	}
	return result;
}

ULONG ppcn_info(ULONG what) {
	if (!card)
		return 0;
	switch (what) {
	case PPCN_INFO_MEM_START:    return memStart;
	case PPCN_INFO_MEM_SIZE:     return memSize;
	case PPCN_INFO_CARD:         return card->id;
	case PPCN_INFO_WOS_CPU:      return card->wosCpu;
	case PPCN_INFO_PUP_CPU:      return card->pupCpu;
	case PPCN_INFO_CPU_CLOCK:    return card->clock;
	case PPCN_INFO_CPU_REVISION: return card->revision;
	case PPCN_INFO_BUS_CLOCK:    return card->busClock;
	case PPCN_INFO_CPU_COUNT:    return 1;
	}
	return 0;
}

/* Amiga memory the PPC side changed or will run: on the host it is ordinary
 * memory, so the host's own caches are the ones to keep right. */
static void cache(uni_ulong address, ULONG length, ULONG operation) {
	APTR p = uni_resolve ? uni_resolve(address) : NULL;
	if (!p || !length)
		return;
	if (operation == PPCN_CACHE_INVALIDATE_INSTR)
		CacheFlushDataInstArea(p, length);
	else
		CacheFlushDataArea(p, length);
}


LONG ppcn_call(struct uni *uni) {
	ULONG op = (ULONG) uni->d1;
	char text[256];

	switch (op) {
	case PPCN_OP_PROTOCOL:
		return PPCN_PROTOCOL_VERSION;
	case PPCN_OP_LOG:
		amigaString(text, uni->d2, sizeof text);
		logLine("68k: %s", text);
		return 0;
	case PPCN_OP_INFO:
		return ppcn_info(uni->d2);
	case PPCN_OP_CACHE:
		cache(uni->d2, uni->d3, uni->d4);
		return 0;
	case PPCN_OP_WOS_GETPPCSTATE:
		return wos_state();
	case PPCN_OP_WOS_RUNPPC:
		return wos_runPPC(uni->d2, uni->d3, uni->d4, uni->d5, uni->d6);
	case PPCN_OP_WOS_POLL:
		return wos_poll(uni->d2);
	case PPCN_OP_WOS_RESULT:
		return wos_result(uni->d2);
	case PPCN_OP_WOS_DONE68K:
		wos_done68k(uni->d2);
		return 0;
	case PPCN_OP_WOS_PPCFUNC:
		return wos_ppcFunction(uni->d2);
	case PPCN_OP_PUP_CREATEPORT: case PPCN_OP_PUP_DELETEPORT: case PPCN_OP_PUP_OBTAINPORT:
	case PPCN_OP_PUP_RELEASEPORT: case PPCN_OP_PUP_CREATEMESSAGE: case PPCN_OP_PUP_DELETEMESSAGE:
	case PPCN_OP_PUP_GETMESSAGEATTR: case PPCN_OP_PUP_GETMESSAGE: case PPCN_OP_PUP_REPLYMESSAGE:
	case PPCN_OP_PUP_SENDMESSAGE: case PPCN_OP_PUP_WAITPORT: case PPCN_OP_PUP_PORTSIGNAL:
	case PPCN_OP_PUP_CREATEPORTLIST: case PPCN_OP_PUP_DELETEPORTLIST: case PPCN_OP_PUP_ADDPORTLIST:
	case PPCN_OP_PUP_REMPORTLIST: case PPCN_OP_PUP_PORTLISTMASK: case PPCN_OP_PUP_PORTLISTPOLL:
	case PPCN_OP_PUP_GETPORTLISTATTR: case PPCN_OP_PUP_SETPORTLISTATTR: case PPCN_OP_PUP_CREATETASK:
	case PPCN_OP_PUP_CHILDSTATE: case PPCN_OP_PUP_SIGNALTASK: case PPCN_OP_PUP_FINDTASK:
	case PPCN_OP_PUP_GETTASKATTRS:
		return log68k(op, uni->d2, uni->d3, uni->d4, uni->d5, uni->d6,
			pup_op(op, uni->d2, uni->d3, uni->d4, uni->d5, uni->d6));
	case PPCN_OP_PUP_LOADOBJECT:
		return pup_loadObject(uni->d2, uni->d3, uni->d4);
	case PPCN_OP_PUP_UNLOADOBJECT:
		return pup_unloadObject(uni->d2);
	case PPCN_OP_PUP_RUNOBJECT:
		return pup_objectEntry(uni->d2);
	case PPCN_OP_WOS_SETCHILD:
		wos_setChild(uni->d2, uni->d3);
		return 0;
	case PPCN_OP_WOS_SETFLIP:
		wos_setFlip(uni->d2);
		return 0;
	case PPCN_OP_WOS_CHILDSTART:
		return wos_childStart();
	case PPCN_OP_WOS_CHILDEND:
		wos_childEnd(uni->d2);
		return 0;
	case PPCN_OP_WOS_SIGNAL:
		wos_signalFrom68K(uni->d2, uni->d3);
		return 0;
	case PPCN_OP_WOS_PUTXMSG:
		wos_putXMsg(uni->d2, uni->d3);
		return 0;
	}
	if (op < PPCN_OP_COUNT)
		return notImplemented(op);
	logLine("unknown operation %lu", op);
	return 0;
}

/* ---- Library ------------------------------------------------------------ */

/* uaenative calls it once per open of the library by the Amiga side. */
int ppcn_uni_init(void) {
	ULONG which;
	const UBYTE *first, *last;

	if (!initialized) {
		InitSemaphore(&logLock);
		DOSBase = (struct DosLibrary *) OpenLibrary((CONST_STRPTR) "dos.library", 36);
		wos_init();
		initialized = 1;
	}
	logClosed = 0;
	logged68k = 0;
	/* The card, as MorphUAE has set it up at this boot. */
	card = NULL;
	memStart = memSize = 0;
	which = uni_query ? uni_query(UNI_QUERY_PPC_CARD) : 0;
	if (which == PPCN_CARD_CYBERSTORM_PPC)
		card = &cards[0];
	else if (which == PPCN_CARD_BLIZZARD_PPC)
		card = &cards[1];
	if (!card) {
		logLine("ppcnative.library: no PPC card in MorphUAE (%s)",
			uni_query ? "PPC card setting is None, or it could not be set up" : "MorphUAE too old: no uni_query");
		return 0;
	}

	/* PPC code uses Amiga addresses as they are: the card's memory must be
	 * at the same address for both. */
	memStart = uni_query(UNI_QUERY_PPC_MEM_START);
	memSize = uni_query(UNI_QUERY_PPC_MEM_SIZE);
	first = uni_resolve && memSize ? uni_resolve(memStart) : NULL;
	last = uni_resolve && memSize ? uni_resolve(memStart + memSize - 1) : NULL;
	if (!memSize || first != (const UBYTE *) memStart || last != (const UBYTE *) (memStart + memSize - 1)) {
		logLine("ppcnative.library: the %s's memory ($%08lx, %ld MB) is not at the same address for the Amiga and the host: no PPC card",
			card->name, memStart, memSize >> 20);
		card = NULL;
		memStart = memSize = 0;
		return 0;
	}
	logLine("ppcnative.library (protocol %ld, built " __DATE__ " " __TIME__ "): %s, %ld MB memory at $%08lx-$%08lx (Amiga = host), emulator interface %ld",
		(LONG) PPCN_PROTOCOL_VERSION, card->name, memSize >> 20, memStart, memStart + memSize - 1, uni_version ? (LONG) uni_version() : 0L);
	return 0;
}

static int sameName(const char *a, const char *b) {
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

void *ppcn_uni_symbol(const char *name) {
	if (sameName(name, "uni_init"))
		return (void *) ppcn_uni_init;
	if (sameName(name, "ppcn_call"))
		return (void *) ppcn_call;
	if (sameName(name, "uni_resolve"))
		return (void *) &uni_resolve;
	if (sameName(name, "uni_version"))
		return (void *) &uni_version;
	if (sameName(name, "uni_query"))
		return (void *) &uni_query;
	if (sameName(name, "uni_signal"))
		return (void *) &uni_signal;
	if (sameName(name, "uni_memory_written"))
		return (void *) &uni_memory_written;
	if (sameName(name, "uni_cia_page"))
		return (void *) &uni_cia_page;
	if (sameName(name, "uni_custom_page"))
		return (void *) &uni_custom_page;
	return NULL;
}

/* The last close (Amiga side gone, reset or quit). */
void ppcn_library_close(void) {
	if (!initialized)
		return;
	wos_close();
	/* MorphUAE's functions go away with it: nothing may call them now
	 * (a PPC task still running, the expunge). The next open sets them. */
	uni_signal = NULL;
	uni_resolve = NULL;
	ObtainSemaphore(&logLock);
	logClosed = 1;
	if (logFile) {
		Close(logFile);
		logFile = 0;
	}
	ReleaseSemaphore(&logLock);
}

/* Not while PPC tasks or the monitor exist: they run this library's code.
 * Then it stays in memory until MorphOS restarts. */
int ppcn_library_busy(void) {
	return wos_busy();
}

void ppcn_library_expunge(void) {
	ppcn_library_close();
	if (DOSBase) {
		CloseLibrary((struct Library *) DOSBase);
		DOSBase = NULL;
	}
	initialized = 0;
}
