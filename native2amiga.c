 /*
  * UAE - The Un*x Amiga Emulator
  *
  * Call Amiga Exec functions outside the main UAE thread.
  *
  * Copyright 1999 Patrick Ohly
  *
  * Uses the EXTER interrupt that is setup in filesys.c
  * and needs thread support.
  */

#include "sysconfig.h"
#include "sysdeps.h"

#include "thread.h"
#include "options.h"
#include "memory.h"
#include "custom.h"
#include "newcpu.h"
#include "autoconf.h"
#include "traps.h"
#include "native2amiga.h"

smp_comm_pipe native2amiga_pending;
static uae_sem_t n2asem;

static void async_signals_reset (void);

/*
 * to be called when setting up the hardware
 */

void native2amiga_install (void)
{
    init_comm_pipe (&native2amiga_pending, 10, 2);
    uae_sem_init (&n2asem, 0, 1);
}

/*
 * to be called when the Amiga boots, i.e. by filesys_diagentry()
 */
void native2amiga_startup (void)
{
    async_signals_reset ();
}

void uae_Cause (uaecptr interrupt)
{
    uae_sem_wait (&n2asem);
    write_comm_pipe_int (&native2amiga_pending, 3, 0);
    write_comm_pipe_u32 (&native2amiga_pending, interrupt, 1);
    do_uae_int_requested ();
    uae_sem_post (&n2asem);
}

void uae_ReplyMsg (uaecptr msg)
{
    uae_sem_wait (&n2asem);
    write_comm_pipe_int (&native2amiga_pending, 2, 0);
    write_comm_pipe_u32 (&native2amiga_pending, msg, 1);
    do_uae_int_requested ();
    uae_sem_post (&n2asem);
}

void uae_PutMsg (uaecptr port, uaecptr msg)
{
    uae_sem_wait (&n2asem);
    write_comm_pipe_int (&native2amiga_pending, 1, 0);
    write_comm_pipe_u32 (&native2amiga_pending, port, 0);
    write_comm_pipe_u32 (&native2amiga_pending, msg, 1);
    do_uae_int_requested ();
    uae_sem_post (&n2asem);
}

/*
 * Signals from host processes that are not MorphUAE's own (uaenative
 * libraries, e.g. ppcnative.library's PPC tasks): lock-free, never blocks.
 * Each Amiga task gets a slot; the signal bits are OR-ed into it and the
 * EXTER interrupt (filesys.c) takes them out. uae_Signal's pipe and
 * semaphores are made for MorphUAE's threads and hung under such use.
 */
#define ASYNC_SIGNAL_SLOTS 32
static volatile uae_u32 async_task[ASYNC_SIGNAL_SLOTS];
static volatile uae_u32 async_mask[ASYNC_SIGNAL_SLOTS];

void uae_SignalAsync (uaecptr task, uae_u32 mask)
{
    int i;

    if (!task || !mask)
	return;
    for (i = 0; i < ASYNC_SIGNAL_SLOTS; i++) {
	if (async_task[i] == task
	    || (async_task[i] == 0 && __sync_bool_compare_and_swap (&async_task[i], 0, task)))
	    break;
	if (async_task[i] == task)
	    break;
    }
    if (i == ASYNC_SIGNAL_SLOTS) {
	write_log ("uae_SignalAsync: no free slot, signal for task %08x lost\n", task);
	return;
    }
    __sync_fetch_and_or (&async_mask[i], mask);
    do_uae_int_requested ();
}

/* For the EXTER interrupt: the next pending asynchronous signal. */
int uae_SignalAsyncNext (uae_u32 *task, uae_u32 *mask)
{
    int i;

    for (i = 0; i < ASYNC_SIGNAL_SLOTS; i++) {
	if (async_mask[i]) {
	    uae_u32 m = __sync_lock_test_and_set (&async_mask[i], 0);
	    if (m) {
		*task = async_task[i];
		*mask = m;
		return 1;
	    }
	}
    }
    return 0;
}

static void async_signals_reset (void)
{
    int i;
    for (i = 0; i < ASYNC_SIGNAL_SLOTS; i++) {
	async_mask[i] = 0;
	async_task[i] = 0;
    }
}

void uae_Signal (uaecptr task, uae_u32 mask)
{
    uae_sem_wait (&n2asem);
    write_comm_pipe_int (&native2amiga_pending, 0, 0);
    write_comm_pipe_u32 (&native2amiga_pending, task, 0);
    write_comm_pipe_int (&native2amiga_pending, mask, 1);
    do_uae_int_requested ();
    uae_sem_post (&n2asem);
}

void uae_NotificationHack (uaecptr port, uaecptr nr)
{
    uae_sem_wait (&n2asem);
    write_comm_pipe_int (&native2amiga_pending, 4, 0);
    write_comm_pipe_int (&native2amiga_pending, port, 0);
    write_comm_pipe_int (&native2amiga_pending, nr, 1);
    do_uae_int_requested ();
    uae_sem_post (&n2asem);
}

void uae_NewList (uaecptr list)
{
    put_long (list, list + 4);
    put_long (list + 4, 0);
    put_long (list + 8, list);
}

uaecptr uae_AllocMem (TrapContext *context, uae_u32 size, uae_u32 flags)
{
    m68k_dreg (&context->regs, 0) = size;
    m68k_dreg (&context->regs, 1) = flags;
    return CallLib (context, get_long (4), -198); /* AllocMem */
}

void uae_FreeMem (TrapContext *context, uaecptr memory, uae_u32 size)
{
    m68k_dreg (&context->regs, 0) = size;
    m68k_areg (&context->regs, 1) = memory;
    CallLib (context, get_long (4), -0xD2); /* FreeMem */
}
