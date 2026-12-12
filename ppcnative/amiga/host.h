/*
 * The 68k libraries' bridge to ppcnative.library on the host, through
 * uaenative.library (MorphUAE with native_code=true).
 */
#ifndef PPCN_HOST_H
#define PPCN_HOST_H

#include <exec/types.h>
#include "ppcnative.h"

/* Opens the host library and checks its protocol and the card: 0 if it is
 * not there (native code off, ppcnative.library missing or of another
 * version) or MorphUAE has no PPC card. */
int host_open(void);
void host_close(void);

/* PPCN_OP_* with up to five arguments (d2-d6 on the host). */
ULONG host_call(ULONG op, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e);

#define HOST0(op)                host_call(PPCN_OP_##op, 0, 0, 0, 0, 0)
#define HOST1(op, a)             host_call(PPCN_OP_##op, (ULONG) (a), 0, 0, 0, 0)
#define HOST2(op, a, b)          host_call(PPCN_OP_##op, (ULONG) (a), (ULONG) (b), 0, 0, 0)
#define HOST3(op, a, b, c)       host_call(PPCN_OP_##op, (ULONG) (a), (ULONG) (b), (ULONG) (c), 0, 0)
#define HOST5(op, a, b, c, d, e) host_call(PPCN_OP_##op, (ULONG) (a), (ULONG) (b), (ULONG) (c), (ULONG) (d), (ULONG) (e))

/* A line in the host's log (RawDoFmt format, arguments as longs). */
void host_log(const char *format, ...);
/* The same with the arguments in memory (RawDoFmt's data stream). */
void host_logv(const char *format, APTR values);

/* Memory attributes to pass on to exec: the ones exec knows, and MEMF_PPC,
 * which MorphUAE gives the card's memory. Other card-specific bits would
 * make exec find no memory. */
#define PPCN_EXEC_MEMF (0x800F0707UL | MEMF_PPC)

#endif
