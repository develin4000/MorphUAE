/*
* UAE - The Un*x Amiga Emulator
*
* UAE Native Interface (UNI)
*
* Copyright 2013-2014 Frode Solheim
*
* MorphUAE: the public part of WinUAE's include/uni_common.h, what a native
* UNI library sees. The emulator's own per-call data is kept in uaenative.c.
*/

#ifndef UAE_UNI_COMMON_H
#define UAE_UNI_COMMON_H

#define UNI_VERSION 1

#define UNICALL

#define UNI_ERROR_NOT_ENABLED            0x70000001
#define UNI_ERROR_INVALID_LIBRARY        0x70000002
#define UNI_ERROR_INVALID_FUNCTION       0x70000002
#define UNI_ERROR_FUNCTION_NOT_FOUND     0x70000003
#define UNI_ERROR_LIBRARY_NOT_FOUND      0x70000004
#define UNI_ERROR_INVALID_FLAGS          0x70000005
#define UNI_ERROR_COULD_NOT_OPEN_LIBRARY 0x70000006
#define UNI_ERROR_ILLEGAL_LIBRARY_NAME   0x70000007
#define UNI_ERROR_LIBRARY_TOO_OLD        0x70000008
#define UNI_ERROR_INIT_FAILED            0x70000009
#define UNI_ERROR_INTERFACE_TOO_OLD      0x7000000a

#include <stdint.h>

typedef int32_t  uni_long;
typedef uint32_t uni_ulong;

typedef int (UNICALL *uni_version_function)(void);
typedef void * (UNICALL *uni_resolve_function)(uni_ulong ptr);
typedef const char * (UNICALL *uni_uae_version_function)(void);

/* MorphUAE: the optional variable uni_query (uni_morphos.h) and its
 * questions. */
typedef uni_ulong (UNICALL *uni_query_function)(uni_ulong what);

#define UNI_QUERY_PPC_CARD      1 /* 0 none, 1 CyberStorm PPC, 2 Blizzard PPC */
#define UNI_QUERY_PPC_MEM_START 2 /* the card's memory: Amiga = host address */
#define UNI_QUERY_PPC_MEM_SIZE  3

/* MorphUAE: the optional variable uni_signal. Signals an emulated Amiga
 * task (exec Signal()); callable from any host task or thread. */
typedef void (UNICALL *uni_signal_function)(uni_ulong task, uni_ulong mask);

struct uni {
    uni_long d1;
    uni_long d2;
    uni_long d3;
    uni_long d4;
    uni_long d5;
    uni_long d6;
    uni_long d7;
    uni_long a1;
    uni_long a2;
    uni_long a3;
    uni_long a4;
    uni_long a5;
    uni_long a7;
};

#endif /* UAE_UNI_COMMON_H */
