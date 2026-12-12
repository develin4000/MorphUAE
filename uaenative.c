/*
 * UAE - The Un*x Amiga Emulator
 *
 * UAE Native Interface (UNI) - uaenative.library
 *
 * Copyright 2013-2014 Frode Solheim. Amiga-side library sample code
 * provided by Toni Wilen. (WinUAE/FS-UAE uaenative.cpp)
 *
 * MorphOS port for MorphUAE: the same uaenative.library for the Amiga side
 * (version 1, the same LVOs and error codes), so Amiga programs written for
 * WinUAE's native code interface run unchanged. Differences:
 *
 * - A native library is a MorphOS library, <name>.library, looked for in
 *   PROGDIR:Libs/ and then LIBS: (uaenative-morphos.c, uni_morphos.h),
 *   instead of a DLL or shared object.
 * - The asynchronous calls run synchronously: they return the function's
 *   result as the synchronous ones do, just later than the Amiga program
 *   may expect. (Nothing that MorphUAE runs needs them so far.)
 * - The emulated time is not advanced by the time spent in the native
 *   function.
 * - Three additions (uni_morphos.h): a library that exports the variable
 *   uni_memory_written gets a function to call after it wrote into Amiga
 *   memory itself, so the RTG display shows what it wrote; one that exports
 *   uni_query gets a function that answers questions about the machine
 *   (the PPC card, for ppcnative.library); one that exports uni_signal gets
 *   a function with which any of its threads can signal an Amiga task;
 *   one that exports uni_rtg_overlay gets a function that shows a host
 *   BitMap over the RTG screen (QuarkTex NG's 3D pictures, no read back).
 */

#include "sysconfig.h"
#include "sysdeps.h"

#ifdef WITH_UAENATIVE

#include "options.h"
#include "memory.h"
#include "custom.h"
#include "newcpu.h"
#include "traps.h"
#include "autoconf.h"
#include "uaenative.h"
#include "cia.h"
#include "uni_common.h"
#include "picasso96.h"
#include "ppcboard.h"
#include "thread.h"
#include "native2amiga.h"

#define UNI_FLAG_ASYNCHRONOUS 1
#define UNI_FLAG_COMPAT 2
#define UNI_FLAG_NAMED_FUNCTION 4

/* The function prototype of the callable native functions. */
typedef uae_s32 (UNICALL *uae_uni_native_function) (struct uni *uni);
/* The native library's uni_init function. */
typedef int (UNICALL *uni_init_function) (void);

/* Handles: 0x80000000 + index into this table, which holds the libraries
 * (function == NULL) and the functions looked up in them. Anything without
 * bit 31 is an error code. */
#define UNI_MAX_HANDLES 1024

struct uni_handle {
    void *library;   /* uni_os_open's result, NULL: free entry */
    void *function;  /* NULL: the entry is the library itself */
};

static struct uni_handle handles[UNI_MAX_HANDLES];

static uae_u32 register_handle (void *library, void *function)
{
    int i;
    for (i = 0; i < UNI_MAX_HANDLES; i++) {
	if (!handles[i].library) {
	    handles[i].library = library;
	    handles[i].function = function;
	    return (uae_u32) 0x80000000 + (uae_u32) i;
	}
    }
    write_log ("uni: out of handles\n");
    return 0;
}

static struct uni_handle *get_handle (uae_u32 handle)
{
    uae_u32 index = handle - (uae_u32) 0x80000000;
    if (!(handle & 0x80000000) || index >= UNI_MAX_HANDLES || !handles[index].library)
	return NULL;
    return &handles[index];
}

/* The library of a library handle, NULL for anything else. */
static void *get_library (uae_u32 handle)
{
    struct uni_handle *h = get_handle (handle);
    return h && !h->function ? h->library : NULL;
}

/* A NUL-terminated string from Amiga memory, cut to size - 1 characters. */
static void get_string (char *buffer, uaecptr address, int size)
{
    int i;
    for (i = 0; i < size - 1; i++) {
	if (!valid_address (address + i, 1))
	    break;
	buffer[i] = get_byte (address + i);
	if (!buffer[i])
	    return;
    }
    buffer[i] = 0;
}

/* Functions the emulator gives a native library through its exported
 * variables uni_version, uni_resolve and uni_uae_version. */

static int UNICALL uni_version (void)
{
    return UNI_VERSION;
}

static void * UNICALL uni_resolve (uni_ulong ptr)
{
    if (!valid_address (ptr, 1))
	return NULL;
    return get_real_address (ptr);
}

static const char * UNICALL uni_uae_version (void)
{
    return PACKAGE_STRING;
}

typedef void (UNICALL *uni_memory_written_function) (uni_ulong address, uni_ulong size);

static void UNICALL uni_memory_written (uni_ulong address, uni_ulong size)
{
#ifdef PICASSO96
    picasso_invalidate_memory (address, size);
#endif
}

static uni_ulong UNICALL uni_query (uni_ulong what)
{
    switch (what) {
#ifdef WITH_PPCBOARD
    case UNI_QUERY_PPC_CARD:
	return ppcboard_card ();
    case UNI_QUERY_PPC_MEM_START:
	return ppcboard_mem_start ();
    case UNI_QUERY_PPC_MEM_SIZE:
	return ppcboard_mem_size ();
#endif
    }
    return 0;
}

/* Lock-free (uae_SignalAsync), delivered by the boot ROM's interrupt
 * server, so any host thread may call it, as often as it likes. */
static void UNICALL uni_signal (uni_ulong task, uni_ulong mask)
{
    uae_SignalAsync (task, mask);
}

/* The CIA page ($BF0000-$BFFFFF) for native code that reads the CIAs
 * directly (PPC demos check the mouse button at $BFE001): a copy, $FF
 * except CIA-A port A, refreshed every frame. Writes to it go nowhere.
 * The emulator's memory, so it outlives any library that was given it. */
static uae_u8 cia_page[65536];
static int cia_page_given;

/* The same for the chip registers ($DFF000): native PPC code on a real
 * PPC card reads them over the Amiga bus (POTGOR for the right mouse button,
 * VHPOSR to wait for a line, ...). The readable ones are copied every frame,
 * the beam position every line. Writes land in the copy and do nothing. */
static uae_u8 custom_page[65536];
static int custom_page_given;
static const unsigned short custom_readable[] = {
    0x002, 0x004, 0x006, 0x00A, 0x00C, 0x010, 0x012, 0x014, 0x016, 0x01C, 0x01E, 0x07C
};

static void custom_page_put (int reg)
{
    do_put_mem_word ((uae_u16 *) (custom_page + 0xf000 + reg), custom_peek (reg));
}

void uaenative_vsync (void)
{
    unsigned int i;
    if (cia_page_given)
	cia_page[0xe001] = cia_peek_pra ();
    if (custom_page_given)
	for (i = 0; i < sizeof custom_readable / sizeof custom_readable[0]; i++)
	    custom_page_put (custom_readable[i]);
}

void uaenative_hsync (void)
{
    if (custom_page_given) {
	custom_page_put (0x004);
	custom_page_put (0x006);
    }
}

#if defined(__MORPHOS__) && defined(PICASSO96)
/* morphos-win.c: shows a host BitMap over the RTG screen (uni_morphos.h). */
struct UniRtgOverlay;
extern unsigned long MorphUAE_RtgOverlay (struct UniRtgOverlay *overlay);
#endif

static void set_library_globals (void *library)
{
    void *address;

    address = uni_os_symbol (library, "uni_cia_page");
    if (address) {
	if (!cia_page_given) {
	    memset (cia_page, 0xff, sizeof cia_page);
	    cia_page_given = 1;
	    uaenative_vsync ();
	}
	*((uae_u8 **) address) = cia_page;
    }

    address = uni_os_symbol (library, "uni_custom_page");
    if (address) {
	if (!custom_page_given) {
	    memset (custom_page, 0, sizeof custom_page);
	    custom_page_given = 1;
	    uaenative_vsync ();
	}
	*((uae_u8 **) address) = custom_page;
    }

    address = uni_os_symbol (library, "uni_version");
    if (address) *((uni_version_function *) address) = &uni_version;

    address = uni_os_symbol (library, "uni_resolve");
    if (address) *((uni_resolve_function *) address) = &uni_resolve;

    address = uni_os_symbol (library, "uni_uae_version");
    if (address) *((uni_uae_version_function *) address) = &uni_uae_version;

    address = uni_os_symbol (library, "uni_memory_written");
    if (address) *((uni_memory_written_function *) address) = &uni_memory_written;

    address = uni_os_symbol (library, "uni_query");
    if (address) *((uni_query_function *) address) = &uni_query;

    address = uni_os_symbol (library, "uni_signal");
    if (address) *((uni_signal_function *) address) = &uni_signal;

#if defined(__MORPHOS__) && defined(PICASSO96)
    address = uni_os_symbol (library, "uni_rtg_overlay");
    if (address)
	*((unsigned long (**) (struct UniRtgOverlay *)) address) = &MorphUAE_RtgOverlay;
#endif
}

static uae_u32 open_library (const char *name, uae_u32 min_version)
{
    const char *c;
    void *library, *function;
    uae_u32 handle;

    /* Only a plain name: no device, directory or parent. */
    if (!*name)
	return UNI_ERROR_ILLEGAL_LIBRARY_NAME;
    for (c = name; *c; c++) {
	if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-'))
	    return UNI_ERROR_ILLEGAL_LIBRARY_NAME;
    }

    write_log ("uni: open native library '%s'\n", name);
    library = uni_os_open (name);
    if (!library)
	return UNI_ERROR_LIBRARY_NOT_FOUND;

    /* As in WinUAE, min_version is not checked: a UNI library has no
     * version of its own to compare with. */
    set_library_globals (library);

    function = uni_os_symbol (library, "uni_init");
    if (function) {
	int error = ((uni_init_function) function) ();
	if (error) {
	    uni_os_close (library);
	    return error;
	}
    }

    handle = register_handle (library, NULL);
    if (!handle) {
	uni_os_close (library);
	return UNI_ERROR_COULD_NOT_OPEN_LIBRARY;
    }
    write_log ("uni: opened library %08x\n", handle);
    return handle;
}

static uae_u32 uaenative_open_library (TrapContext *context, int flags)
{
    char name[256];
    uaecptr address;
    uae_u32 min_version, result;

    if (!currprefs.native_code)
	return UNI_ERROR_NOT_ENABLED;

    if (flags & UNI_FLAG_COMPAT) {
	address = m68k_areg (&context->regs, 0);
	min_version = 0;
    } else {
	address = m68k_areg (&context->regs, 1);
	min_version = m68k_dreg (&context->regs, 0);
    }
    get_string (name, address, sizeof name);

    result = open_library (name, min_version);
    if ((flags & UNI_FLAG_COMPAT) && !(result & 0x80000000))
	return 0;
    return result;
}

static uae_u32 get_function_handle (uae_u32 handle, const char *name)
{
    void *library = get_library (handle);
    void *function;
    uae_u32 result;

    if (!library) {
	write_log ("uni: get_function - invalid library (%08x)\n", handle);
	return UNI_ERROR_INVALID_LIBRARY;
    }
    function = uni_os_symbol (library, name);
    if (!function) {
	write_log ("uni: get_function - function (%s) not found in library %08x\n", name, handle);
	return UNI_ERROR_FUNCTION_NOT_FOUND;
    }
    result = register_handle (library, function);
    return result ? result : UNI_ERROR_FUNCTION_NOT_FOUND;
}

static uae_u32 uaenative_get_function (TrapContext *context, int flags)
{
    char name[256];
    uaecptr address;
    uae_u32 library, result;

    if (!currprefs.native_code)
	return UNI_ERROR_NOT_ENABLED;

    if (flags & UNI_FLAG_COMPAT) {
	address = m68k_areg (&context->regs, 0);
	library = m68k_dreg (&context->regs, 1);
    } else {
	library = m68k_areg (&context->regs, 0);
	address = m68k_areg (&context->regs, 1);
    }
    get_string (name, address, sizeof name);

    result = get_function_handle (library, name);
    if ((flags & UNI_FLAG_COMPAT) && !(result & 0x80000000))
	return 0;
    return result;
}

static uae_u32 uaenative_call_function (TrapContext *context, int flags)
{
    struct uni uni;
    uae_uni_native_function native_function;
    uae_u32 function = m68k_areg (&context->regs, 0);

    if (!currprefs.native_code)
	return UNI_ERROR_NOT_ENABLED;

    if (flags & UNI_FLAG_NAMED_FUNCTION) {
	/* d0 is the library, a0 the function's name. */
	char name[256];
	uae_u32 library_handle = m68k_dreg (&context->regs, 0);
	void *library = get_library (library_handle);
	if (!library) {
	    write_log ("uni: call_function - invalid library (%08x)\n", library_handle);
	    return UNI_ERROR_INVALID_LIBRARY;
	}
	get_string (name, function, sizeof name);
	native_function = (uae_uni_native_function) uni_os_symbol (library, name);
	if (!native_function) {
	    write_log ("uni: call_function - function (%s) not found\n", name);
	    return UNI_ERROR_FUNCTION_NOT_FOUND;
	}
    } else {
	struct uni_handle *h = get_handle (function);
	native_function = h ? (uae_uni_native_function) h->function : NULL;
	if (!native_function)
	    return UNI_ERROR_INVALID_FUNCTION;
    }

    uni.d1 = m68k_dreg (&context->regs, 1);
    uni.d2 = m68k_dreg (&context->regs, 2);
    uni.d3 = m68k_dreg (&context->regs, 3);
    uni.d4 = m68k_dreg (&context->regs, 4);
    uni.d5 = m68k_dreg (&context->regs, 5);
    uni.d6 = m68k_dreg (&context->regs, 6);
    uni.d7 = m68k_dreg (&context->regs, 7);
    uni.a1 = m68k_areg (&context->regs, 1);
    uni.a2 = m68k_areg (&context->regs, 2);
    uni.a3 = m68k_areg (&context->regs, 3);
    uni.a4 = m68k_areg (&context->regs, 4);
    uni.a5 = m68k_areg (&context->regs, 5);
    uni.a7 = m68k_areg (&context->regs, 7);

    return (uae_u32) native_function (&uni);
}

static uae_u32 uaenative_close_library (TrapContext *context, int flags)
{
    uae_u32 handle;
    void *library;
    int i;

    if (!currprefs.native_code)
	return UNI_ERROR_NOT_ENABLED;

    handle = (flags & UNI_FLAG_COMPAT) ? m68k_dreg (&context->regs, 1) : m68k_areg (&context->regs, 1);
    library = get_library (handle);
    if (!library)
	return UNI_ERROR_INVALID_LIBRARY;

    /* Every open has its own handle, but on MorphOS several opens of one
     * library give the same base (ppc.library and powerpc.library both
     * open ppcnative.library): only this open's handle goes, and the
     * function handles only with the last one. As in WinUAE, a buggy
     * program that keeps a function handle after closing could later call
     * whatever reuses the entry. */
    handles[handle & ~0x80000000].library = NULL;
    for (i = 0; i < UNI_MAX_HANDLES; i++)
	if (handles[i].library == library && !handles[i].function)
	    break;
    if (i == UNI_MAX_HANDLES) {
	for (i = 0; i < UNI_MAX_HANDLES; i++) {
	    if (handles[i].library == library) {
		handles[i].library = NULL;
		handles[i].function = NULL;
	    }
	}
    }
    uni_os_close (library);
    return 0;
}

void uaenative_reset (void)
{
    int i;
    /* One close for every open left (one base may have several), so the
     * library sees its last close (at a reset and when MorphUAE quits). */
    for (i = 0; i < UNI_MAX_HANDLES; i++) {
	void *library = handles[i].library;
	if (library && !handles[i].function) {
	    handles[i].library = NULL;
	    write_log ("uni: closing native library %08x left open\n", 0x80000000 + i);
	    uni_os_close (library);
	}
    }
    for (i = 0; i < UNI_MAX_HANDLES; i++) {
	handles[i].library = NULL;
	handles[i].function = NULL;
    }
}

/* ------------------------------------------------------------------------ */
/* The library: one trap per entry, built by uaenative_install. */

static uae_u32 REGPARAM2 lib_init (TrapContext *context)
{
    /* Without native code there is no library (an Amiga program then sees
     * the same as on an emulator without uaenative.library). */
    if (!currprefs.native_code)
	return 0;
    write_log ("uaenative.library created\n");
    return m68k_dreg (&context->regs, 0);
}

static uae_u32 REGPARAM2 lib_open (TrapContext *context)
{
    uaecptr base = m68k_areg (&context->regs, 6);
    put_word (base + 32, get_word (base + 32) + 1);
    return base;
}

static uae_u32 REGPARAM2 lib_close (TrapContext *context)
{
    uaecptr base = m68k_areg (&context->regs, 6);
    put_word (base + 32, get_word (base + 32) - 1);
    return 0;
}

static uae_u32 REGPARAM2 lib_null (TrapContext *context)
{
    return 0;
}

static uae_u32 REGPARAM2 lib_open_library (TrapContext *context)
{
    return uaenative_open_library (context, 0);
}

static uae_u32 REGPARAM2 lib_close_library (TrapContext *context)
{
    return uaenative_close_library (context, 0);
}

static uae_u32 REGPARAM2 lib_get_function (TrapContext *context)
{
    return uaenative_get_function (context, 0);
}

static uae_u32 REGPARAM2 lib_call_function (TrapContext *context)
{
    return uaenative_call_function (context, 0);
}

static uae_u32 REGPARAM2 lib_call_function_async (TrapContext *context)
{
    return uaenative_call_function (context, UNI_FLAG_ASYNCHRONOUS);
}

static uae_u32 REGPARAM2 lib_call_function_by_name (TrapContext *context)
{
    return uaenative_call_function (context, UNI_FLAG_NAMED_FUNCTION);
}

static uae_u32 REGPARAM2 lib_call_function_by_name_async (TrapContext *context)
{
    return uaenative_call_function (context, UNI_FLAG_ASYNCHRONOUS | UNI_FLAG_NAMED_FUNCTION);
}

/* lib_init first, then the function table in LVO order: Open, Close,
 * Expunge, Null, and the six UNI functions from -30. */
static TrapHandler traps[] = {
    lib_init,
    lib_open, lib_close, lib_null, lib_null,
    lib_open_library, lib_close_library, lib_get_function, lib_call_function,
    lib_call_function_async, lib_call_function_by_name, lib_call_function_by_name_async
};
static const char *trap_names[] = {
    "uni_init",
    "uni_open", "uni_close", "uni_expunge", "uni_null",
    "uni_open_library", "uni_close_library", "uni_get_function", "uni_call_function",
    "uni_call_function_async", "uni_call_function_by_name", "uni_call_function_by_name_async"
};
#define TRAP_COUNT ((int) (sizeof traps / sizeof traps[0]))

void uaenative_install (void)
{
    uaecptr name, id, begin, end, init, functable, datatable;
    uaecptr address[TRAP_COUNT];
    int i;

    /* Always built: whether the library is created is decided at boot by
     * lib_init, so the option can be changed with just a reset. */
    name = ds ("uaenative.library");
    id = ds ("UAE Native Interface 1.0 (MorphUAE)");

    for (i = 0; i < TRAP_COUNT; i++) {
	address[i] = here ();
	calltrap (deftrap2 (traps[i], 0, trap_names[i]));
	dw (RTS);
    }

    functable = here ();
    for (i = 1; i < TRAP_COUNT; i++)
	dl (address[i]);
    dl (0xFFFFFFFF);

    datatable = here ();
    dw (0xE000);		/* INITBYTE */
    dw (0x0008);		/* LN_TYPE */
    dw (0x0900);		/* NT_LIBRARY */
    dw (0xE000);		/* INITBYTE */
    dw (0x0009);		/* LN_PRI */
    dw (0xCE00);		/* -50 */
    dw (0xC000);		/* INITLONG */
    dw (0x000A);		/* LN_NAME */
    dl (name);
    dw (0xE000);		/* INITBYTE */
    dw (0x000E);		/* LIB_FLAGS */
    dw (0x0600);		/* LIBF_SUMUSED | LIBF_CHANGED */
    dw (0xD000);		/* INITWORD */
    dw (0x0014);		/* LIB_VERSION */
    dw (1);
    dw (0xD000);		/* INITWORD */
    dw (0x0016);		/* LIB_REVISION */
    dw (0);
    dw (0xC000);		/* INITLONG */
    dw (0x0018);		/* LIB_IDSTRING */
    dl (id);
    dl (0x00000000);		/* end of table */

    init = here ();
    dl (34);			/* sizeof (struct Library) */
    dl (functable);
    dl (datatable);
    dl (address[0]);

    /* The resident; Kickstart finds it when it scans the boot ROM area. */
    begin = here ();
    dw (0x4AFC);		/* RT_MATCHWORD */
    dl (begin);			/* RT_MATCHTAG */
    dl (0);			/* RT_ENDSKIP, below */
    dw (0x8001);		/* RTF_AUTOINIT, RT_VERSION 1 */
    dw (0x0905);		/* NT_LIBRARY, RT_PRI 5 */
    dl (name);			/* RT_NAME */
    dl (id);			/* RT_IDSTRING */
    dl (init);			/* RT_INIT */
    end = here ();
    org (begin + 6);
    dl (end);
    org (end);

    write_log ("uaenative.library installed\n");
}

#endif /* WITH_UAENATIVE */
