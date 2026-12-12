/*
 * ppcnative: WarpOS (powerpc.library) and PowerUP (ppc.library) for
 * MorphUAE, with the PPC code run by the MorphOS host (docs/ppc-native.md).
 *
 * The protocol between the 68k libraries (ppcnative/amiga) and the host
 * library ppcnative.library (ppcnative/host). Included by both; plain C.
 *
 * The 68k side calls one host function, ppcn_call, through uaenative.library:
 *   d1 = operation (PPCN_OP_*), d2-d6 = arguments, result in d0.
 * Pointers are Amiga addresses; the host resolves them.
 */
#ifndef PPCNATIVE_H
#define PPCNATIVE_H

/* Raised whenever an operation's meaning changes; both sides must match. */
#define PPCN_PROTOCOL_VERSION 3

/* The host library's name for uaenative's open_library (ppcnative.library). */
#define PPCN_HOST_NAME "ppcnative"

/*
 * Operations, in a fixed order: append only. X(name) per operation.
 * WOS_* are powerpc.library's 68k functions, PUP_* ppc.library's.
 */
#define PPCN_OPS(X) \
	X(PROTOCOL)              /* -> PPCN_PROTOCOL_VERSION */ \
	X(LOG)                   /* d2 = string */ \
	X(INFO)                  /* d2 = PPCN_INFO_* -> value */ \
	X(CACHE)                 /* d2 = address, d3 = length, d4 = PPCN_CACHE_* */ \
	X(WOS_RUNPPC)            /* d2 = struct PPCArgs, d3 = task, d4 = signal mask, d5 = PPC stack, d6 = its size -> PPERR_*: started */ \
	X(WOS_WAITFORPPC)        /* (unused: the 68k side waits, WOS_POLL) */ \
	X(WOS_PUTXMSG)           /* d2 = MsgPortPPC, d3 = message */ \
	X(WOS_CREATEPPCTASK)     /* d2 = tags -> TaskPPC */ \
	X(WOS_CAUSEPPCINTERRUPT) \
	X(WOS_GETPPCSTATE)       /* -> PPCSTATEF_* */ \
	X(PUP_LOADOBJECT)        /* d2 = ELF file (card memory), d3 = its length, d4 = image (card memory, cleared) or 0 -> object, or with d4 = 0 the image size */ \
	X(PUP_LOADOBJECTTAGLIST) /* d2 = tags -> object */ \
	X(PUP_UNLOADOBJECT)      /* d2 = object -> the image's AllocVec to free, 0 if not an object */ \
	X(PUP_RUNOBJECT)         /* d2 = object -> its entry, 0 if not an object (the 68k side RunPPCs it) */ \
	X(PUP_RUNKERNELOBJECT)   /* d2 = object, d3 = argument */ \
	X(PUP_RUNKERNELOBJECTFPU) \
	X(PUP_GETOBJECTATTRS)    /* d2 = object, d3 = info, d4 = tags */ \
	X(PUP_CREATETASK)        /* d2 = PPCArgs (AllocVec32, the 68k side's helper runs them), d3 = tags -> 1 queued */ \
	X(PUP_DELETETASK)        /* d2 = task */ \
	X(PUP_SIGNALTASK)        /* d2 = task, d3 = signals */ \
	X(PUP_FINDTASK)          /* d2 = name */ \
	X(PUP_FINDTASKOBJECT)    /* d2 = task */ \
	X(PUP_GETTASKATTRS)      /* d2 = task, d3 = tags */ \
	X(PUP_SETTASKATTRS)      /* d2 = task, d3 = tags */ \
	X(PUP_STARTTASK)         /* d2 = task, d3 = tags */ \
	X(PUP_STOPTASK)          /* d2 = task, d3 = tags */ \
	X(PUP_SETATTRS)          /* d2 = tags */ \
	X(PUP_CREATEPORT)        /* d2 = tags, d3 = owner task, d4 = its signal number -> port */ \
	X(PUP_DELETEPORT)        /* d2 = port -> 0 not deleted, else signal + 1 to free (0x10000: none) */ \
	X(PUP_OBTAINPORT)        /* d2 = tags */ \
	X(PUP_RELEASEPORT)       /* d2 = port */ \
	X(PUP_CREATEMESSAGE)     /* d2 = port, d3 = length */ \
	X(PUP_DELETEMESSAGE)     /* d2 = message */ \
	X(PUP_GETMESSAGEATTR)    /* d2 = message, d3 = attribute */ \
	X(PUP_GETMESSAGE)        /* d2 = port */ \
	X(PUP_REPLYMESSAGE)      /* d2 = message */ \
	X(PUP_SENDMESSAGE)       /* d2 = port, d3 = message, d4 = data, d5 = length, d6 = id */ \
	X(PUP_WAITPORT)          /* d2 = port -> its first message, 0 if none (the 68k side waits) */ \
	X(PUP_CREATEPORTLIST)    /* d2 = ports, d3 = signals */ \
	X(PUP_DELETEPORTLIST)    /* d2 = list */ \
	X(PUP_ADDPORTLIST)       /* d2 = list, d3 = port */ \
	X(PUP_REMPORTLIST)       /* d2 = list, d3 = port */ \
	X(PUP_WAITPORTLIST)      /* d2 = list */ \
	X(PUP_GETPORTLISTATTR)   /* d2 = list, d3 = attribute */ \
	X(PUP_SETPORTLISTATTR)   /* d2 = list, d3 = attribute, d4 = value */ \
	X(PUP_OPENLIBRARY)       /* d2 = name, d3 = tags */ \
	X(PUP_CLOSELIBRARY)      /* d2 = library */ \
	X(PUP_GETLIBSYMBOL)      /* d2 = library, d3 = name */ \
	X(WOS_POLL)              /* d2 = task -> PPCN_POLL_* or the PPCArgs of a Run68K to do */ \
	X(WOS_RESULT)            /* d2 = task -> PPERR_* of the finished RunPPC */ \
	X(WOS_DONE68K)           /* d2 = task: the Run68K handed out is done */ \
	X(WOS_PPCFUNC)           /* d2 = index -> address of the PPC-side function (LVO -300 - 6 * index) */ \
	X(WOS_SIGNAL)            /* d2 = task, d3 = Ctrl-C..F it got while waiting for its PPC code */ \
	X(WOS_SETCHILD)          /* d2 = createChild(a0 = name, pri, stack size) -> process, d3 = the helper's entry */ \
	X(WOS_CHILDSTART)        /* -> the PPCArgs a new helper process runs (CreateTaskPPC), 0 if none */ \
	X(WOS_CHILDEND)          /* d2 = those PPCArgs: the helper's RunPPC returned */ \
	X(PUP_PORTSIGNAL)        /* d2 = port -> its signal mask (the 68k owner waits for it) */ \
	X(PUP_PORTLISTMASK)      /* d2 = port list -> the signals to wait for */ \
	X(PUP_PORTLISTPOLL)      /* d2 = port list, d3 = signals got -> port with a message, 0 wait, -1 return NULL */ \
	X(PUP_CHILDSTATE)        /* d2 = PPCArgs of PUP_CREATETASK -> TaskPPC, 0 starting, -1 failed */ \
	X(WOS_SETFLIP)           /* d2 = ppcn_flip: unlock, display flip, lock again in one Run68K (PPCN_FLIP_*) */

#define PPCN_OP_ENUM(name) PPCN_OP_##name,
enum { PPCN_OPS(PPCN_OP_ENUM) PPCN_OP_COUNT };
#undef PPCN_OP_ENUM

/* WOS_POLL: nothing yet (wait for the signal again), or the RunPPC is
 * finished (WOS_RESULT gives its status). Anything else is the address of
 * the PPCArgs of a Run68K for the waiting 68k task to do. */
#define PPCN_POLL_WAIT     0
#define PPCN_POLL_FINISHED 1

/* ppcn_flip (WOS_SETFLIP), called by Run68K with PP_OFFSET 0 and the flip's
 * registers in PP_REGS; its block is in PP_FREGS (longs): the flip's
 * function (library base + LVO), the number of bitmaps (at most 2), then
 * for each: the handle to unlock (0: not locked), the bitmap, its address
 * locked again (out; the new handle goes into the handle field, 0 if the
 * lock failed), cybergraphics.library's base. */
#define PPCN_FLIP_FUNC   0
#define PPCN_FLIP_COUNT  1
#define PPCN_FLIP_LOCKS  2	/* 4 longs each */
#define PPCN_FLIP_MAX    2

/* powerpc.library's PPC-side functions: LVO -300 to -888. */
#define PPCN_WOS_PPCFUNCS 99
#define PPCN_WOS_PPCLVO(index) (-300 - 6 * (index))

/* PPCN_OP_INFO's selectors. */
#define PPCN_INFO_CARD          0 /* PPCN_CARD_*, 0: no card (libraries refuse to load) */
#define PPCN_INFO_WOS_CPU       1 /* WarpOS GetCPU() flags (CPUF_*) */
#define PPCN_INFO_PUP_CPU       2 /* PowerUP CPU_* number */
#define PPCN_INFO_CPU_CLOCK     3 /* Hz */
#define PPCN_INFO_CPU_REVISION  4
#define PPCN_INFO_BUS_CLOCK     5 /* Hz */
#define PPCN_INFO_CPU_COUNT     6
#define PPCN_INFO_MEM_START     7 /* the card's memory: Amiga = host address */
#define PPCN_INFO_MEM_SIZE      8

/* The emulated card: MorphUAE's PPC card setting (ppcboard.h PPC_CARD_*,
 * the same numbers). No card hardware is emulated (docs/ppc-native.md). */
#define PPCN_CARD_CYBERSTORM_PPC 1 /* phase5 CyberStorm PPC: 604e, 68060 */
#define PPCN_CARD_BLIZZARD_PPC   2 /* phase5 Blizzard PPC: 603e, 68040/060 */

/* PPCN_OP_CACHE's operations, on the PPC side (the host's caches). */
#define PPCN_CACHE_FLUSH_DATA       1 /* write back */
#define PPCN_CACHE_INVALIDATE_DATA  2
#define PPCN_CACHE_INVALIDATE_INSTR 3

/*
 * WarpOS values (powerpc/powerpc.h of the WarpOS SDK; as SonnetAmiga's
 * common/ppcdefines.i, MIT, gives them).
 */
#define PPERR_SUCCESS  0
#define PPERR_ASYNCERR 1
#define PPERR_MISCERR  3
#define PPERR_WAITERR  4

#define PPF_ASYNC  1
#define PPF_LINEAR 2
#define PPF_THROW  4

/* struct PPCArgs: offsets (144 bytes) */
#define PP_CODE      0
#define PP_OFFSET    4
#define PP_FLAGS     8
#define PP_STACK     12  /* stack arguments: RunPPC from +0, Run68K from +24 */
#define PP_STACKSIZE 16
#define PP_REGS      20  /* d0-d7, a0-a6: 15 longs */
#define PP_FREGS     80  /* fp0-fp7: 8 doubles */
#define PP_SIZE      144

#define CPUF_603  0x00000010
#define CPUF_603E 0x00000100
#define CPUF_604  0x00001000
#define CPUF_604E 0x00010000
#define CPUF_620  0x00100000
#define CPUF_G3   0x00200000
#define CPUF_G4   0x00400000

/* GetInfo() tags */
#define GETINFO_Dummy      0x80102000UL
#define GETINFO_CPU        (GETINFO_Dummy + 0)
#define GETINFO_PVR        (GETINFO_Dummy + 1)
#define GETINFO_ICACHE     (GETINFO_Dummy + 2)
#define GETINFO_DCACHE     (GETINFO_Dummy + 3)
#define GETINFO_PAGETABLE  (GETINFO_Dummy + 4)
#define GETINFO_TABLESIZE  (GETINFO_Dummy + 5)
#define GETINFO_BUSCLOCK   (GETINFO_Dummy + 6)
#define GETINFO_CPUCLOCK   (GETINFO_Dummy + 7)
#define GETINFO_CPULOAD    (GETINFO_Dummy + 8)
#define GETINFO_SYSTEMLOAD (GETINFO_Dummy + 9)
#define GETINFO_L2CACHE    (GETINFO_Dummy + 10)
#define GETINFO_L2STATE    (GETINFO_Dummy + 11)
#define GETINFO_L2SIZE     (GETINFO_Dummy + 12)
#define CACHEF_ON_UNLOCKED 1

/* struct TaskPPC (part of it) */
#define NT_PPCTASK 100
#define TASKPPC_SIZE 2048  /* what SonnetAmiga allocates for one */

#define PPCSTATEF_POWERSAVE  1
#define PPCSTATEF_APPACTIVE  2
#define PPCSTATEF_APPRUNNING 4

/* SetCache68K() */
#define CACHE_DCACHEOFF    1
#define CACHE_DCACHEON     2
#define CACHE_DCACHELOCK   3
#define CACHE_DCACHEUNLOCK 4
#define CACHE_DCACHEFLUSH  5
#define CACHE_ICACHEOFF    6
#define CACHE_ICACHEON     7
#define CACHE_ICACHELOCK   8
#define CACHE_ICACHEUNLOCK 9
#define CACHE_ICACHEINV    10
#define CACHE_DCACHEINV    11

/* Memory attribute: the PPC card's memory. MorphUAE adds that memory to
 * exec with it, so AllocVec32(MEMF_PPC) and the like get card memory. */
#define MEMF_PPC 0x00002000

/*
 * PowerUP values (ppclib/ppc.h, MorphOS SDK).
 */
#define PPCINFOTAG_Dummy       (0x80000000UL + 0x1f000)
#define PPCINFOTAG_CPU         (PPCINFOTAG_Dummy + 0x1)
#define PPCINFOTAG_CPUCOUNT    (PPCINFOTAG_Dummy + 0x2)
#define PPCINFOTAG_CPUCLOCK    (PPCINFOTAG_Dummy + 0x3)
#define PPCINFOTAG_CPUREV      (PPCINFOTAG_Dummy + 0x4)
#define PPCINFOTAG_CPUPLL      (PPCINFOTAG_Dummy + 0x8)
#define PPCINFOTAG_CPUBUSCLOCK (PPCINFOTAG_Dummy + 0x9)

#define CPU_603  3
#define CPU_604  4
#define CPU_603e 6
#define CPU_603p 7
#define CPU_604e 9

#endif /* PPCNATIVE_H */
