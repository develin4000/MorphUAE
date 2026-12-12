/*
 * ppcnative.library internals shared by ppcnative.c (the bridge, the card)
 * and wos.c (WarpOS: running PPC code).
 */
#ifndef PPCNHOST_H
#define PPCNHOST_H

#include <exec/types.h>
#include "uni_common.h"
#include "ppcnative.h"

/* Filled in by the emulator (uaenative.c, set_library_globals). */
extern uni_resolve_function uni_resolve;
extern uni_signal_function uni_signal;

/* The card MorphUAE emulates, NULL without one. */
struct card {
	const char *name;
	ULONG id, wosCpu, pupCpu, clock, revision, busClock, pvr;
};
extern const struct card *card;

/* The card's memory: Amiga address = host address. */
extern ULONG memStart, memSize;

/* PROGDIR:PPCNativeLog.txt; RawDoFmt format with %ld etc. Any task. */
void logLine(const char *format, ...);

/* Amiga memory through uni_resolve (any bank, not only the card's). */
ULONG amigaLong(ULONG address);
void amigaSetLong(ULONG address, ULONG value);
void amigaString(char *buffer, ULONG address, int size);
void amigaRead(void *to, ULONG address, ULONG length);
void amigaWrite(ULONG address, const void *from, ULONG length);

/* True if [address, address + length) is in the card's memory, where PPC
 * code can use the address as it is. */
int inCard(ULONG address, ULONG length);
void ppcn_flush_card(void);

/* wos.c: the operations the 68k powerpc.library asks for. */
ULONG wos_runPPC(ULONG args, ULONG task, ULONG mask, ULONG stack, ULONG stackSize);
ULONG wos_poll(ULONG task);
ULONG wos_result(ULONG task);
void wos_done68k(ULONG task);
void wos_signalFrom68K(ULONG task, ULONG signals);
void wos_putXMsg(ULONG port, ULONG msg);
void wos_setChild(ULONG create, ULONG entry);
void wos_setFlip(ULONG flip);
ULONG wos_childStart(void);
void wos_childEnd(ULONG args);
ULONG wos_ppcFunction(ULONG index);
ULONG wos_state(void);
void wos_init(void);
ULONG ppcn_info(ULONG what);
/* pup.c (included by wos.c): PowerUP objects */
ULONG pup_loadObject(ULONG file, ULONG length, ULONG image);
ULONG pup_unloadObject(ULONG object);
ULONG pup_objectEntry(ULONG object);
ULONG pup_op(ULONG op, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e);
void wos_close(void);
int wos_busy(void);
struct Task *ppcn_log_owner(void);

#endif
