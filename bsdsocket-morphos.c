 /*
  * MorphUAE - The Amiga Emulator for MorphOS
  *
  * bsdsocket.library emulation - MorphOS host part
  *
  * The machine-independent part (bsdsocket.c) calls the host_*() functions
  * below from extended trap contexts.  Every trap runs in a new MorphOS
  * process, but a MorphOS socket belongs to the task that opened
  * bsdsocket.library and created it.  So all host sockets are owned by a
  * single network process that keeps them non-blocking and drives them with
  * WaitSelect():
  *
  *  - A request that can complete at once (socket(), bind(), a non-blocking
  *    recv() ...) is answered right away; the trap waits for it with a plain
  *    exec Wait() on the host side.
  *  - A request that has to block (connect(), accept(), recv() on a
  *    blocking socket, WaitSelect() ...) stays pending in the network
  *    process.  The emulated task waits with exec.library/Wait() on the
  *    Amiga side, so emulation goes on; when the request completes the
  *    network process signals it through the bsdsocket interrupt.
  *  - Host name lookups can take seconds and cannot be interrupted, so they
  *    run in a second (resolver) process.
  *
  * Amiga and MorphOS share the BSD socket ABI (big endian, same constants,
  * same structure layouts and errno values), so most arguments are passed
  * through unchanged.
  *
  * Copyright 2026 Stefan Blixth
  */

#define FD_SETSIZE 512

#include <stddef.h>

#include "sysconfig.h"
#include "sysdeps.h"

#include <exec/exec.h>
#include <exec/semaphores.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <clib/alib_protos.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <proto/socket.h>
#include <sys/socket.h>
#include <sys/filio.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <netdb.h>
#include <amitcp/socketbasetags.h>

#include "options.h"
#include "memory.h"
#include "custom.h"
#include "newcpu.h"
#include "autoconf.h"
#include "traps.h"
#include "thread.h"
#include "bsdsocket.h"

#ifdef BSDSOCKET

/* BSD errno values (identical on the Amiga and MorphOS stacks) */
#define B_ENOENT	2
#define B_EINTR		4
#define B_EBADF		9
#define B_ENOMEM	12
#define B_EINVAL	22
#define B_EWOULDBLOCK	35
#define B_EINPROGRESS	36
#define B_ENOTSOCK	38

/* h_errno */
#define B_HOST_NOT_FOUND 1
#define B_NO_RECOVERY	 3

#define B_MSG_DONTWAIT	 0x80
#define B_SO_EVENTMASK	 0x2001

#define MAX_XFER	(256 * 1024)	/* largest single send/recv chunk */
#define DB_MAXLIST	16
#define DB_STRBUF	1024

/* CreateNewProc() on MorphOS needs to be told that the code is PPC */
#define myCreateNewProcTags(...) CreateNewProcTags(NP_CodeType, CODETYPE_PPC, __VA_ARGS__)

enum {
    OP_SOCKET = 1, OP_BIND, OP_LISTEN, OP_ACCEPT, OP_CONNECT, OP_SENDTO,
    OP_RECVFROM, OP_SHUTDOWN, OP_SETSOCKOPT, OP_GETSOCKOPT, OP_GETSOCKNAME,
    OP_GETPEERNAME, OP_IOCTL, OP_CLOSE, OP_SELECT, OP_GETSERVBYNAME,
    OP_GETSERVBYPORT, OP_GETPROTOBYNAME, OP_GETPROTOBYNUMBER, OP_GETHOSTNAME,
    OP_PURGE,
    /* resolver process */
    OP_GETHOSTBYNAME, OP_GETHOSTBYADDR
};

/* A copied netdb entry (hostent, servent or protoent) */
struct dbent {
    char *name;
    int   nalias;
    char *alias[DB_MAXLIST];
    LONG  v1, v2;		/* addrtype/length, port, proto */
    char *proto;		/* servent */
    int   naddr;
    UBYTE addr[DB_MAXLIST][16];
    int   strused;
    char  strbuf[DB_STRBUF];
};

struct selent {
    LONG afd;			/* Amiga descriptor (0-based) */
    LONG s;			/* host socket */
    LONG ready;
};

struct bsdreq {
    struct MinNode node;
    struct socketbase *sb;
    int  op;
    int  blocking;		/* may stay pending until it can complete */
    int  amigawait;		/* caller waits with exec Wait() on the Amiga side */
    int  started;
    volatile int done;
    volatile int abort;
    int  orphan;		/* resolver: caller gave up, free on completion */
    struct Task *waiter;
    ULONG waitmask;

    LONG s, arg1, arg2, arg3;
    UBYTE *buf;
    LONG len, xfer;
    UBYTE addr[MAXADDRLEN];
    LONG addrlen;
    int  wantaddr;
    UBYTE opt[256];
    LONG optlen;
    char name[256];
    char name2[64];
    int  hasname2;

    struct selent *sel[3];
    int  nsel[3];
    int  has_timeout;
    struct timeval deadline;

    LONG result, err, herr;
    struct dbent *db;
};

struct Library *SocketBase;		/* network process only */

static struct SignalSemaphore q_lock;	/* queues and req->done/abort/orphan */
static struct SignalSemaphore sig_lock;	/* bsdsocket.c's signal queue */
static struct MinList net_queue, net_pending, dns_queue;
static struct Task *net_task, *dns_task;
static ULONG net_wakemask, dns_wakemask;
static volatile int net_quit, dns_quit;
static int layer_state;			/* 1 = helper processes running */

/* thread start/stop handshake */
static struct Task *hs_parent;
static ULONG hs_mask;
static volatile int hs_status;

/*-------------------------------------------------------------------------*/
/* Small helpers                                                            */
/*-------------------------------------------------------------------------*/

static void copy_from_amiga (void *dst, uaecptr src, LONG len)
{
    UBYTE *d = (UBYTE *)dst;

    if (len <= 0)
	return;
    if (valid_address (src, len)) {
	memcpy (d, get_real_address (src), len);
    } else {
	while (len--)
	    *d++ = get_byte (src++);
    }
}

static void copy_to_amiga (uaecptr dst, const void *src, LONG len)
{
    const UBYTE *s = (const UBYTE *)src;

    if (len <= 0)
	return;
    if (valid_address (dst, len)) {
	memcpy (get_real_address (dst), s, len);
    } else {
	while (len--)
	    put_byte (dst++, *s++);
    }
}

static void strcpy_from_amiga (char *dst, uaecptr src, int max)
{
    int i;

    for (i = 0; i < max - 1; i++) {
	if ((dst[i] = get_byte (src + i)) == 0)
	    return;
    }
    dst[i] = 0;
}

static void tv_now (struct timeval *tv)
{
    GetSysTime (tv);
}

static int tv_before (const struct timeval *a, const struct timeval *b)
{
    return a->tv_sec < b->tv_sec || (a->tv_sec == b->tv_sec && a->tv_usec < b->tv_usec);
}

static void tv_sub (struct timeval *res, const struct timeval *a, const struct timeval *b)
{
    res->tv_sec  = a->tv_sec - b->tv_sec;
    if (a->tv_usec >= b->tv_usec) {
	res->tv_usec = a->tv_usec - b->tv_usec;
    } else {
	res->tv_usec = a->tv_usec + 1000000 - b->tv_usec;
	res->tv_sec--;
    }
}

static void set_nonblocking (LONG s)
{
    LONG one = 1;
    IoctlSocket (s, FIONBIO, (char *)&one);
}

/*-------------------------------------------------------------------------*/
/* Network process                                                          */
/*-------------------------------------------------------------------------*/

/* Is s readable (wr = 0) or writable/failed (wr = 1) right now? */
static int fd_ready (LONG s, int wr)
{
    fd_set a, e;
    struct timeval zero = { 0, 0 };

    FD_ZERO (&a);
    FD_ZERO (&e);
    FD_SET (s, &a);
    FD_SET (s, &e);
    if (wr)
	return WaitSelect (s + 1, NULL, &a, &e, &zero, NULL) != 0;
    return WaitSelect (s + 1, &a, NULL, &e, &zero, NULL) != 0;
}

/* Request is complete: hand it back to its caller. */
static void finish (struct bsdreq *r, LONG result, LONG err)
{
    struct socketbase *sb = r->sb;
    struct Task *waiter;
    ULONG mask;
    int amigawait;

    r->result = result;
    r->err = err;

    ObtainSemaphore (&q_lock);
    if (r->orphan) {
	ReleaseSemaphore (&q_lock);
	if (r->db)
	    FreeVec (r->db);
	FreeVec (r);
	return;
    }
    waiter = r->waiter;
    mask = r->waitmask;
    amigawait = r->amigawait;
    r->done = 1;
    ReleaseSemaphore (&q_lock);

    /* The caller may free r as soon as it sees the signal. */
    if (amigawait)
	addtosigqueue (sb, 0);
    Signal (waiter, mask);
}

static void copy_db (struct dbent *d, const char *s, char **out)
{
    int len = s ? strlen (s) + 1 : 1;

    if (d->strused + len > DB_STRBUF) {
	*out = d->strbuf + DB_STRBUF - 1;	/* "" */
	return;
    }
    *out = d->strbuf + d->strused;
    if (s)
	memcpy (*out, s, len);
    else
	**out = 0;
    d->strused += len;
}

static struct dbent *alloc_db (void)
{
    struct dbent *d = AllocVec (sizeof (struct dbent), MEMF_ANY | MEMF_CLEAR);

    if (d)
	d->strbuf[DB_STRBUF - 1] = 0;
    return d;
}

static void copy_aliases (struct dbent *d, char **aliases)
{
    int i;

    for (i = 0; aliases && aliases[i] && d->nalias < DB_MAXLIST; i++)
	copy_db (d, aliases[i], &d->alias[d->nalias++]);
}

static void db_servent (struct bsdreq *r, struct servent *se)
{
    struct dbent *d;

    if (!se) {
	finish (r, -1, B_ENOENT);
	return;
    }
    if (!(d = alloc_db ())) {
	finish (r, -1, B_ENOMEM);
	return;
    }
    copy_db (d, se->s_name, &d->name);
    copy_aliases (d, se->s_aliases);
    d->v1 = se->s_port;
    copy_db (d, se->s_proto, &d->proto);
    r->db = d;
    finish (r, 0, 0);
}

static void db_protoent (struct bsdreq *r, struct protoent *pe)
{
    struct dbent *d;

    if (!pe) {
	finish (r, -1, B_ENOENT);
	return;
    }
    if (!(d = alloc_db ())) {
	finish (r, -1, B_ENOMEM);
	return;
    }
    copy_db (d, pe->p_name, &d->name);
    copy_aliases (d, pe->p_aliases);
    d->v1 = pe->p_proto;
    r->db = d;
    finish (r, 0, 0);
}

/* Poll a WaitSelect() request once.  Returns 1 if it was finished. */
static int poll_select (struct bsdreq *r)
{
    fd_set set[3];
    struct timeval zero = { 0, 0 }, now;
    LONG maxfd = -1, n;
    int c, i, ready = 0;

    for (c = 0; c < 3; c++) {
	FD_ZERO (&set[c]);
	for (i = 0; i < r->nsel[c]; i++) {
	    FD_SET (r->sel[c][i].s, &set[c]);
	    if (r->sel[c][i].s > maxfd)
		maxfd = r->sel[c][i].s;
	}
    }

    n = WaitSelect (maxfd + 1, r->nsel[0] ? &set[0] : NULL, r->nsel[1] ? &set[1] : NULL,
		    r->nsel[2] ? &set[2] : NULL, &zero, NULL);
    if (n < 0) {
	finish (r, -1, Errno ());
	return 1;
    }
    if (n > 0) {
	for (c = 0; c < 3; c++) {
	    for (i = 0; i < r->nsel[c]; i++) {
		if (FD_ISSET (r->sel[c][i].s, &set[c])) {
		    r->sel[c][i].ready = 1;
		    ready++;
		}
	    }
	}
	finish (r, ready, 0);
	return 1;
    }
    if (r->has_timeout) {
	tv_now (&now);
	if (!tv_before (&now, &r->deadline)) {
	    finish (r, 0, 0);
	    return 1;
	}
    }
    return 0;
}

/* Try to carry out a request.  Returns 1 if it was finished. */
static int try_req (struct bsdreq *r)
{
    LONG rc, e;

    switch (r->op) {
     case OP_SOCKET:
	rc = socket (r->arg1, r->arg2, r->arg3);
	if (rc >= 0)
	    set_nonblocking (rc);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_BIND:
	rc = bind (r->s, (struct sockaddr *)r->addr, r->addrlen);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_LISTEN:
	rc = listen (r->s, r->arg1);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_SHUTDOWN:
	rc = shutdown (r->s, r->arg1);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_SETSOCKOPT:
	rc = setsockopt (r->s, r->arg1, r->arg2, r->opt, r->optlen);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_GETSOCKOPT:
	rc = getsockopt (r->s, r->arg1, r->arg2, r->opt, &r->optlen);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_GETSOCKNAME:
	rc = getsockname (r->s, (struct sockaddr *)r->addr, &r->addrlen);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_GETPEERNAME:
	rc = getpeername (r->s, (struct sockaddr *)r->addr, &r->addrlen);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_IOCTL:
	rc = IoctlSocket (r->s, r->arg1, (char *)r->opt);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_CLOSE:
	rc = CloseSocket (r->s);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_GETHOSTNAME:
	rc = gethostname ((STRPTR)r->name, sizeof r->name);
	finish (r, rc, rc < 0 ? Errno () : 0);
	return 1;

     case OP_GETSERVBYNAME:
	db_servent (r, getservbyname ((const UBYTE *)r->name, r->hasname2 ? (const UBYTE *)r->name2 : NULL));
	return 1;

     case OP_GETSERVBYPORT:
	db_servent (r, getservbyport (r->arg1, r->hasname2 ? (const UBYTE *)r->name2 : NULL));
	return 1;

     case OP_GETPROTOBYNAME:
	db_protoent (r, getprotobyname ((const UBYTE *)r->name));
	return 1;

     case OP_GETPROTOBYNUMBER:
	db_protoent (r, getprotobynumber (r->arg1));
	return 1;

     case OP_ACCEPT:
	r->addrlen = MAXADDRLEN;
	rc = accept (r->s, (struct sockaddr *)r->addr, &r->addrlen);
	if (rc >= 0) {
	    set_nonblocking (rc);
	    finish (r, rc, 0);
	    return 1;
	}
	e = Errno ();
	if (e == B_EWOULDBLOCK && r->blocking)
	    return 0;
	finish (r, -1, e);
	return 1;

     case OP_CONNECT:
	if (!r->started) {
	    r->started = 1;
	    rc = connect (r->s, (struct sockaddr *)r->addr, r->addrlen);
	    if (rc == 0) {
		finish (r, 0, 0);
		return 1;
	    }
	    e = Errno ();
	    if (e == B_EINPROGRESS && r->blocking)
		return 0;
	    finish (r, -1, e);
	    return 1;
	}
	if (!fd_ready (r->s, 1))
	    return 0;
	{
	    LONG soerr = 0, len = sizeof soerr;
	    getsockopt (r->s, SOL_SOCKET, SO_ERROR, &soerr, &len);
	    finish (r, soerr ? -1 : 0, soerr);
	}
	return 1;

     case OP_SENDTO:
	if (r->addrlen)
	    rc = sendto (r->s, r->buf + r->xfer, r->len - r->xfer, r->arg1,
			 (struct sockaddr *)r->addr, r->addrlen);
	else
	    rc = send (r->s, r->buf + r->xfer, r->len - r->xfer, r->arg1);
	if (rc >= 0) {
	    r->xfer += rc;
	    if (r->xfer >= r->len || !r->blocking) {
		finish (r, r->xfer, 0);
		return 1;
	    }
	    return 0;
	}
	e = Errno ();
	if (e == B_EWOULDBLOCK && r->blocking)
	    return 0;
	if (r->xfer > 0)
	    finish (r, r->xfer, 0);
	else
	    finish (r, -1, e);
	return 1;

     case OP_RECVFROM:
	if (r->wantaddr) {
	    r->addrlen = MAXADDRLEN;
	    rc = recvfrom (r->s, r->buf, r->len, r->arg1, (struct sockaddr *)r->addr, &r->addrlen);
	} else {
	    rc = recv (r->s, r->buf, r->len, r->arg1);
	}
	if (rc >= 0) {
	    finish (r, rc, 0);
	    return 1;
	}
	e = Errno ();
	if (e == B_EWOULDBLOCK && r->blocking)
	    return 0;
	finish (r, -1, e);
	return 1;

     case OP_SELECT:
	if (!r->started) {
	    r->started = 1;
	    if (r->has_timeout) {
		struct timeval now;
		tv_now (&now);
		r->deadline.tv_sec  = now.tv_sec + r->arg1 + (now.tv_usec + r->arg2) / 1000000;
		r->deadline.tv_usec = (now.tv_usec + r->arg2) % 1000000;
	    }
	}
	return poll_select (r);

    }

    finish (r, -1, B_EINVAL);
    return 1;
}

/* Drop the requests of a task that is gone (only possible after a reset). */
static void purge_list (struct MinList *list, struct socketbase *sb)
{
    struct bsdreq *r, *next;

    for (r = (struct bsdreq *)list->mlh_Head; (next = (struct bsdreq *)r->node.mln_Succ); r = next) {
	if (r->sb == sb)
	    Remove ((struct Node *)r);
    }
}

static void net_process_pending (void)
{
    struct MinList keep;
    struct bsdreq *r;
    int fin;

    NewList ((struct List *)&keep);
    while ((r = (struct bsdreq *)RemHead ((struct List *)&net_pending))) {
	if (r->op == OP_PURGE) {
	    purge_list (&net_pending, r->sb);
	    purge_list (&keep, r->sb);
	    finish (r, 0, 0);
	    continue;
	}
	if (r->abort) {
	    if (r->op == OP_SENDTO && r->xfer > 0)
		finish (r, r->xfer, 0);
	    else
		finish (r, -1, B_EINTR);
	    fin = 1;
	} else {
	    fin = try_req (r);
	}
	if (!fin)
	    AddTail ((struct List *)&keep, (struct Node *)r);
    }
    while ((r = (struct bsdreq *)RemHead ((struct List *)&keep)))
	AddTail ((struct List *)&net_pending, (struct Node *)r);
}

static void net_main (void)
{
    struct Task *me = FindTask (NULL);
    BYTE wakebit;

    SocketBase = OpenLibrary ("bsdsocket.library", 4);
    wakebit = AllocSignal (-1);
    if (SocketBase && wakebit >= 0) {
	SocketBaseTags (SBTM_SETVAL (SBTC_DTABLESIZE), FD_SETSIZE,
			SBTM_SETVAL (SBTC_BREAKMASK), 0,
			TAG_DONE);
	net_wakemask = 1UL << wakebit;
	net_task = me;
	hs_status = 1;
    } else {
	hs_status = 0;
    }
    Signal (hs_parent, hs_mask);

    while (hs_status && !net_quit) {
	struct bsdreq *r;
	fd_set set[3];
	struct timeval tv, now, *tvp = NULL;
	LONG maxfd = -1;
	ULONG sigs;
	int c, i;

	ObtainSemaphore (&q_lock);
	while ((r = (struct bsdreq *)RemHead ((struct List *)&net_queue)))
	    AddTail ((struct List *)&net_pending, (struct Node *)r);
	ReleaseSemaphore (&q_lock);

	net_process_pending ();

	FD_ZERO (&set[0]);
	FD_ZERO (&set[1]);
	FD_ZERO (&set[2]);
	for (r = (struct bsdreq *)net_pending.mlh_Head; r->node.mln_Succ; r = (struct bsdreq *)r->node.mln_Succ) {
	    switch (r->op) {
	     case OP_ACCEPT:
	     case OP_RECVFROM:
		FD_SET (r->s, &set[0]);
		if (r->s > maxfd) maxfd = r->s;
		break;
	     case OP_CONNECT:
		FD_SET (r->s, &set[2]);
		/* fall through */
	     case OP_SENDTO:
		FD_SET (r->s, &set[1]);
		if (r->s > maxfd) maxfd = r->s;
		break;
	     case OP_SELECT:
		for (c = 0; c < 3; c++) {
		    for (i = 0; i < r->nsel[c]; i++) {
			FD_SET (r->sel[c][i].s, &set[c]);
			if (r->sel[c][i].s > maxfd) maxfd = r->sel[c][i].s;
		    }
		}
		if (r->has_timeout) {
		    struct timeval left;
		    tv_now (&now);
		    if (tv_before (&now, &r->deadline))
			tv_sub (&left, &r->deadline, &now);
		    else
			left.tv_sec = left.tv_usec = 0;
		    if (!tvp || tv_before (&left, &tv)) {
			tv = left;
			tvp = &tv;
		    }
		}
		break;
	    }
	}

	sigs = net_wakemask;
	WaitSelect (maxfd + 1, &set[0], &set[1], &set[2], tvp, &sigs);
    }

    /* Shut down: fail whatever is still waiting. */
    if (hs_status) {
	struct bsdreq *r;

	ObtainSemaphore (&q_lock);
	while ((r = (struct bsdreq *)RemHead ((struct List *)&net_queue)))
	    AddTail ((struct List *)&net_pending, (struct Node *)r);
	ReleaseSemaphore (&q_lock);
	while ((r = (struct bsdreq *)RemHead ((struct List *)&net_pending)))
	    finish (r, -1, B_EINTR);
    }

    if (SocketBase)
	CloseLibrary (SocketBase);	/* closes all sockets */
    SocketBase = NULL;
    if (wakebit >= 0)
	FreeSignal (wakebit);

    /* Stay in Forbid() until the process is gone, so the code cannot be
     * unloaded under it. */
    Forbid ();
    net_task = NULL;
    Signal (hs_parent, hs_mask);
}

/*-------------------------------------------------------------------------*/
/* Resolver process                                                         */
/*-------------------------------------------------------------------------*/

static void dns_lookup (struct Library *SocketBase, struct bsdreq *r)
{
    struct hostent *h;
    struct dbent *d;
    LONG herr = 0;
    int i;

    if (r->op == OP_GETHOSTBYNAME)
	h = gethostbyname ((const UBYTE *)r->name);
    else
	h = gethostbyaddr ((const UBYTE *)r->addr, r->addrlen, r->arg1);

    if (!h) {
	SocketBaseTags (SBTM_GETREF (SBTC_HERRNO), (ULONG)&herr, TAG_DONE);
	r->herr = herr ? herr : B_HOST_NOT_FOUND;
	finish (r, -1, 0);
	return;
    }
    if (!(d = alloc_db ())) {
	r->herr = B_NO_RECOVERY;
	finish (r, -1, 0);
	return;
    }
    copy_db (d, h->h_name, &d->name);
    copy_aliases (d, h->h_aliases);
    d->v1 = h->h_addrtype;
    d->v2 = h->h_length > 16 ? 16 : h->h_length;
    for (i = 0; h->h_addr_list && h->h_addr_list[i] && d->naddr < DB_MAXLIST; i++)
	memcpy (d->addr[d->naddr++], h->h_addr_list[i], d->v2);
    r->db = d;
    r->herr = 0;
    finish (r, 0, 0);
}

static void dns_main (void)
{
    struct Task *me = FindTask (NULL);
    struct Library *base;
    BYTE wakebit;

    base = OpenLibrary ("bsdsocket.library", 4);
    wakebit = AllocSignal (-1);
    if (base && wakebit >= 0) {
	dns_wakemask = 1UL << wakebit;
	dns_task = me;
	hs_status = 1;
    } else {
	hs_status = 0;
    }
    Signal (hs_parent, hs_mask);

    while (hs_status && !dns_quit) {
	struct bsdreq *r;

	ObtainSemaphore (&q_lock);
	r = (struct bsdreq *)RemHead ((struct List *)&dns_queue);
	ReleaseSemaphore (&q_lock);

	if (r) {
	    if (r->abort)
		finish (r, -1, B_EINTR);
	    else
		dns_lookup (base, r);
	} else {
	    Wait (dns_wakemask);
	}
    }

    if (hs_status) {
	struct bsdreq *r;

	ObtainSemaphore (&q_lock);
	while ((r = (struct bsdreq *)RemHead ((struct List *)&dns_queue))) {
	    ReleaseSemaphore (&q_lock);
	    finish (r, -1, B_EINTR);
	    ObtainSemaphore (&q_lock);
	}
	ReleaseSemaphore (&q_lock);
    }

    if (base)
	CloseLibrary (base);
    if (wakebit >= 0)
	FreeSignal (wakebit);

    Forbid ();
    dns_task = NULL;
    Signal (hs_parent, hs_mask);
}

/* Start a helper process and wait until it is ready. */
static int start_process (void (*entry) (void), const char *name)
{
    BYTE bit = AllocSignal (-1);
    struct Process *p;

    if (bit < 0)
	return 0;

    hs_parent = FindTask (NULL);
    hs_mask   = 1UL << bit;
    hs_status = 0;

    p = myCreateNewProcTags (NP_Name,      (ULONG)name,
			     NP_Entry,     (ULONG)entry,
			     NP_StackSize, 65536,
			     NP_Priority,  1,
			     TAG_DONE);
    if (p)
	Wait (hs_mask);
    FreeSignal (bit);
    return p && hs_status;
}

/* Ask a helper process to quit and wait until it is gone. */
static void stop_process (struct Task **task, volatile int *quit, ULONG wakemask)
{
    BYTE bit;

    if (!*task)
	return;
    bit = AllocSignal (-1);
    if (bit < 0)
	return;
    hs_parent = FindTask (NULL);
    hs_mask   = 1UL << bit;
    *quit = 1;
    Signal (*task, wakemask);
    while (*task)
	Wait (hs_mask);
    FreeSignal (bit);
}

int init_socket_layer (void)
{
    if (layer_state > 0)
	return 1;

    InitSemaphore (&q_lock);
    InitSemaphore (&sig_lock);
    NewList ((struct List *)&net_queue);
    NewList ((struct List *)&net_pending);
    NewList ((struct List *)&dns_queue);
    net_quit = dns_quit = 0;

    if (!TimerBase || !start_process (net_main, "MorphUAE bsdsocket")) {
	write_log ("bsdsocket: could not open the host bsdsocket.library\n");
	return 0;
    }
    if (!start_process (dns_main, "MorphUAE resolver")) {
	write_log ("bsdsocket: could not start the resolver\n");
	stop_process (&net_task, &net_quit, net_wakemask);
	return 0;
    }
    write_log ("bsdsocket: using the host TCP/IP stack\n");
    layer_state = 1;
    return 1;
}

void deinit_socket_layer (void)
{
    if (layer_state <= 0)
	return;
    stop_process (&dns_task, &dns_quit, dns_wakemask);
    stop_process (&net_task, &net_quit, net_wakemask);
    layer_state = 0;
}

/*-------------------------------------------------------------------------*/
/* Request submission (trap side)                                           */
/*-------------------------------------------------------------------------*/

static void init_req (struct bsdreq *r, SB, int op)
{
    memset (r, 0, sizeof *r);
    r->sb = sb;
    r->op = op;
    r->result = -1;
}

static void abort_req (struct bsdreq *r, int dns)
{
    ObtainSemaphore (&q_lock);
    r->abort = 1;
    ReleaseSemaphore (&q_lock);
    if (dns) {
	if (dns_task)
	    Signal (dns_task, dns_wakemask);
    } else if (net_task) {
	Signal (net_task, net_wakemask);
    }
}

/* exec.library calls on the Amiga side */
static uae_u32 amiga_wait (TrapContext *ctx, uae_u32 mask)
{
    m68k_dreg (&ctx->regs, 0) = mask;
    return CallLib (ctx, get_long (4), -0x13e);	/* Wait */
}

static void amiga_setsignal (TrapContext *ctx, uae_u32 sigs, uae_u32 mask)
{
    m68k_dreg (&ctx->regs, 0) = sigs;
    m68k_dreg (&ctx->regs, 1) = mask;
    CallLib (ctx, get_long (4), -0x132);	/* SetSignal */
}

/* Wait on the Amiga side until r is done, or the task gets a break signal
 * (returns -1) or one of usermask (returns 1, signals in *gotmask). */
static int amiga_wait_req (TrapContext *ctx, struct bsdreq *r, uae_u32 usermask, uae_u32 *gotmask, int dns)
{
    struct socketbase *sb = r->sb;
    uae_u32 mysig = ((uae_u32)1) << sb->signal;
    uae_u32 sigs;

    while (!r->done) {
	sigs = amiga_wait (ctx, mysig | sb->eintrsigs | usermask);
	if (sigs & usermask & ~mysig) {
	    if (gotmask)
		*gotmask = sigs & usermask;
	    if (r->done)
		break;
	    if (sigs & sb->eintrsigs & ~usermask)	/* keep an unreported break */
		amiga_setsignal (ctx, sigs, sb->eintrsigs & ~usermask);
	    abort_req (r, dns);
	    return 1;
	}
	if (sigs & sb->eintrsigs & ~mysig) {
	    /* Leave the break signal set for the application. */
	    amiga_setsignal (ctx, sigs, sb->eintrsigs);
	    if (r->done)
		break;
	    abort_req (r, dns);
	    return -1;
	}
    }
    return 0;
}

/* Run a request in the network process.  ctx may be NULL (cleanup from the
 * emulator thread); then the request never blocks on the Amiga side. */
static LONG net_call (TrapContext *ctx, struct bsdreq *r, uae_u32 usermask, uae_u32 *gotmask)
{
    struct socketbase *sb = r->sb;
    BYTE bit;
    int brk = 0;

    if (!net_task) {
	r->err = B_EBADF;
	return r->result = -1;
    }
    bit = AllocSignal (-1);
    if (bit < 0) {
	r->err = B_ENOMEM;
	return r->result = -1;
    }
    r->waiter    = FindTask (NULL);
    r->waitmask  = 1UL << bit;
    r->amigawait = ctx != NULL && r->blocking;
    if (r->amigawait)
	sb->curreq = r;

    ObtainSemaphore (&q_lock);
    AddTail ((struct List *)&net_queue, (struct Node *)r);
    ReleaseSemaphore (&q_lock);
    Signal (net_task, net_wakemask);

    if (r->amigawait)
	brk = amiga_wait_req (ctx, r, usermask, gotmask, 0);

    /* The network process always answers, also when aborted. */
    Wait (r->waitmask);
    FreeSignal (bit);

    if (r->amigawait) {
	sb->curreq = NULL;
	cancelsig (ctx, sb);
    }
    if (brk > 0 && r->err == B_EINTR) {
	/* stopped by one of the caller's own signals */
	r->result = 0;
	r->err = 0;
    }
    return r->result;
}

/* Run a lookup in the resolver process.  Returns the finished request
 * (free with free_dnsreq()), or NULL if interrupted. */
static struct bsdreq *dns_call (TrapContext *ctx, struct bsdreq *r)
{
    BYTE bit;
    int brk;

    if (!dns_task)
	return r;			/* r->result is still -1 */
    bit = AllocSignal (-1);
    if (bit < 0)
	return r;
    r->waiter    = FindTask (NULL);
    r->waitmask  = 1UL << bit;
    r->amigawait = 1;

    ObtainSemaphore (&q_lock);
    AddTail ((struct List *)&dns_queue, (struct Node *)r);
    ReleaseSemaphore (&q_lock);
    Signal (dns_task, dns_wakemask);

    brk = amiga_wait_req (ctx, r, 0, NULL, 1);

    if (brk) {
	/* A lookup cannot be cancelled: leave it to the resolver. */
	ObtainSemaphore (&q_lock);
	if (!r->done) {
	    r->orphan = 1;
	    ReleaseSemaphore (&q_lock);
	    FreeSignal (bit);
	    cancelsig (ctx, r->sb);
	    return NULL;
	}
	ReleaseSemaphore (&q_lock);
    }
    Wait (r->waitmask);
    FreeSignal (bit);
    cancelsig (ctx, r->sb);
    return r;
}

static void free_dnsreq (struct bsdreq *r)
{
    if (r->db)
	FreeVec (r->db);
    FreeVec (r);
}

/* bsdsocket.c: interrupt the request the task is blocked in */
void sockabort (SB)
{
    if (sb->curreq)
	abort_req ((struct bsdreq *)sb->curreq, 0);
}

void locksigqueue (void)
{
    ObtainSemaphore (&sig_lock);
}

void unlocksigqueue (void)
{
    ReleaseSemaphore (&sig_lock);
}

/*-------------------------------------------------------------------------*/
/* Per task setup                                                           */
/*-------------------------------------------------------------------------*/

int host_sbinit (TrapContext *context, SB)
{
    sb->curreq = NULL;
    return 1;
}

void host_closesocketquick (int s)
{
    struct bsdreq r;

    init_req (&r, NULL, OP_CLOSE);
    r.s = s;
    net_call (NULL, &r, 0, NULL);
}

void host_sbcleanup (SB)
{
    struct bsdreq r;
    int i;

    if (!sb || layer_state <= 0)
	return;

    /* Forget anything the task left behind (only possible after a reset). */
    init_req (&r, sb, OP_PURGE);
    net_call (NULL, &r, 0, NULL);

    for (i = 1; i <= sb->dtablesize; i++) {
	int s = sb->dtable[i - 1];
	if (s == -1)
	    continue;
	if (!checksd (sb, i))
	    host_closesocketquick (s);
	releasesock (sb, i);
    }
}

void host_sbreset (void)
{
}

/*-------------------------------------------------------------------------*/
/* Socket calls                                                             */
/*-------------------------------------------------------------------------*/

/* Amiga descriptor (0-based) -> host socket, or -1 with errno set */
static LONG sock_of (SB, uae_u32 sd)
{
    LONG s = getsock (sb, sd + 1);

    if (s == -1) {
	if (sd + 1 <= (uae_u32)sb->dtablesize)
	    bsdsocklib_seterrno (sb, B_EBADF);
	return -1;
    }
    return s;
}

static int sock_blocking (SB, uae_u32 sd)
{
    return (sb->ftable[sd] & SF_BLOCKING) != 0;
}

/* Copy a sockaddr from the Amiga; old programs leave sa_len at 0. */
static LONG get_sockaddr (UBYTE *dst, uaecptr src, uae_u32 len)
{
    if (len > MAXADDRLEN)
	len = MAXADDRLEN;
    copy_from_amiga (dst, src, len);
    if (len >= 2 && dst[0] == 0)
	dst[0] = len;
    return len;
}

/* Copy a sockaddr back; lenp points to the Amiga's in/out length. */
static void put_sockaddr (uaecptr dst, uaecptr lenp, const UBYTE *src, LONG len)
{
    LONG max;

    if (!dst || !lenp)
	return;
    max = get_long (lenp);
    if (len < max)
	max = len;
    copy_to_amiga (dst, src, max);
    put_long (lenp, len);
}

static int finish_call (SB, struct bsdreq *r)
{
    if (r->result < 0) {
	bsdsocklib_seterrno (sb, r->err ? r->err : B_EINVAL);
	return -1;
    }
    return 0;
}

int host_socket (SB, int domain, int type, int protocol)
{
    struct bsdreq r;
    int sd;

    init_req (&r, sb, OP_SOCKET);
    r.arg1 = domain;
    r.arg2 = type;
    r.arg3 = protocol;
    net_call (NULL, &r, 0, NULL);
    if (finish_call (sb, &r) < 0)
	return -1;

    sd = getsd (sb, r.result);
    if (sd == -1) {
	host_closesocketquick (r.result);
	return -1;
    }
    sb->ftable[sd - 1] = SF_BLOCKING;
    return sd - 1;
}

uae_u32 host_bind (SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
    struct bsdreq r;

    init_req (&r, sb, OP_BIND);
    if ((r.s = sock_of (sb, sd)) == -1)
	return -1;
    r.addrlen = get_sockaddr (r.addr, name, namelen);
    net_call (NULL, &r, 0, NULL);
    return finish_call (sb, &r);
}

uae_u32 host_listen (SB, uae_u32 sd, uae_u32 backlog)
{
    struct bsdreq r;

    init_req (&r, sb, OP_LISTEN);
    if ((r.s = sock_of (sb, sd)) == -1)
	return -1;
    r.arg1 = backlog;
    net_call (NULL, &r, 0, NULL);
    return finish_call (sb, &r);
}

void host_accept (TrapContext *context, SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
    struct bsdreq r;
    int nsd;

    sb->resultval = -1;
    init_req (&r, sb, OP_ACCEPT);
    if ((r.s = sock_of (sb, sd)) == -1)
	return;
    r.blocking = sock_blocking (sb, sd);
    net_call (context, &r, 0, NULL);
    if (finish_call (sb, &r) < 0)
	return;

    nsd = getsd (sb, r.result);
    if (nsd == -1) {
	host_closesocketquick (r.result);
	return;
    }
    sb->ftable[nsd - 1] = SF_BLOCKING;
    put_sockaddr (name, namelen, r.addr, r.addrlen);
    sb->resultval = nsd - 1;
}

void host_connect (TrapContext *context, SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
    struct bsdreq r;

    init_req (&r, sb, OP_CONNECT);
    if ((r.s = sock_of (sb, sd)) == -1)
	return;
    r.blocking = sock_blocking (sb, sd);
    r.addrlen = get_sockaddr (r.addr, name, namelen);
    net_call (context, &r, 0, NULL);
    if (finish_call (sb, &r) == 0)
	bsdsocklib_seterrno (sb, 0);	/* bsdsocket.c tests sb_errno */
}

void host_sendto (TrapContext *context, SB, uae_u32 sd, uae_u32 msg, uae_u32 len, uae_u32 flags, uae_u32 to, uae_u32 tolen)
{
    struct bsdreq r;

    sb->resultval = -1;
    init_req (&r, sb, OP_SENDTO);
    if ((r.s = sock_of (sb, sd)) == -1)
	return;
    if ((LONG)len < 0) {
	bsdsocklib_seterrno (sb, B_EINVAL);
	return;
    }
    r.blocking = sock_blocking (sb, sd) && !(flags & B_MSG_DONTWAIT);
    r.arg1 = flags;
    r.len = len;
    if (to && tolen)
	r.addrlen = get_sockaddr (r.addr, to, tolen);
    if (len) {
	if (!(r.buf = AllocVec (len, MEMF_ANY))) {
	    bsdsocklib_seterrno (sb, B_ENOMEM);
	    return;
	}
	copy_from_amiga (r.buf, msg, len);
    }
    net_call (context, &r, 0, NULL);
    if (r.buf)
	FreeVec (r.buf);
    if (finish_call (sb, &r) == 0)
	sb->resultval = r.result;
}

void host_recvfrom (TrapContext *context, SB, uae_u32 sd, uae_u32 msg, uae_u32 len, uae_u32 flags, uae_u32 addr, uae_u32 addrlen)
{
    struct bsdreq r;

    sb->resultval = -1;
    init_req (&r, sb, OP_RECVFROM);
    if ((r.s = sock_of (sb, sd)) == -1)
	return;
    if ((LONG)len < 0) {
	bsdsocklib_seterrno (sb, B_EINVAL);
	return;
    }
    if (len > MAX_XFER)
	len = MAX_XFER;
    r.blocking = sock_blocking (sb, sd) && !(flags & B_MSG_DONTWAIT);
    r.arg1 = flags;
    r.len = len;
    r.wantaddr = addr && addrlen;
    if (!(r.buf = AllocVec (len ? len : 1, MEMF_ANY))) {
	bsdsocklib_seterrno (sb, B_ENOMEM);
	return;
    }
    net_call (context, &r, 0, NULL);
    if (finish_call (sb, &r) == 0) {
	copy_to_amiga (msg, r.buf, r.result);
	if (r.wantaddr)
	    put_sockaddr (addr, addrlen, r.addr, r.addrlen);
	sb->resultval = r.result;
    }
    FreeVec (r.buf);
}

uae_u32 host_shutdown (SB, uae_u32 sd, uae_u32 how)
{
    struct bsdreq r;

    init_req (&r, sb, OP_SHUTDOWN);
    if ((r.s = sock_of (sb, sd)) == -1)
	return -1;
    r.arg1 = how;
    net_call (NULL, &r, 0, NULL);
    return finish_call (sb, &r);
}

void host_setsockopt (SB, uae_u32 sd, uae_u32 level, uae_u32 optname, uae_u32 optval, uae_u32 optlen)
{
    struct bsdreq r;
    LONG s;

    sb->resultval = -1;
    if ((s = sock_of (sb, sd)) == -1)
	return;

    if (level == SOL_SOCKET && optname == B_SO_EVENTMASK) {
	/* Asynchronous socket events are not supported; remember the mask
	 * so ReleaseSocket() behaves as with the other UAEs. */
	uae_u32 mask = optval ? get_long (optval) : 0;
	sb->ftable[sd] = (sb->ftable[sd] & ~REP_ALL) | (mask & REP_ALL);
	sb->resultval = 0;
	return;
    }

    init_req (&r, sb, OP_SETSOCKOPT);
    r.s = s;
    r.arg1 = level;
    r.arg2 = optname;
    r.optlen = optlen > sizeof r.opt ? sizeof r.opt : optlen;
    if (optval)
	copy_from_amiga (r.opt, optval, r.optlen);
    net_call (NULL, &r, 0, NULL);
    sb->resultval = finish_call (sb, &r);
}

uae_u32 host_getsockopt (SB, uae_u32 sd, uae_u32 level, uae_u32 optname, uae_u32 optval, uae_u32 optlen)
{
    struct bsdreq r;
    LONG len;

    init_req (&r, sb, OP_GETSOCKOPT);
    if ((r.s = sock_of (sb, sd)) == -1)
	return -1;
    len = optlen ? get_long (optlen) : 0;
    if (len < 0 || len > (LONG)sizeof r.opt)
	len = sizeof r.opt;
    r.arg1 = level;
    r.arg2 = optname;
    r.optlen = len;
    net_call (NULL, &r, 0, NULL);
    if (finish_call (sb, &r) < 0)
	return -1;
    if (optval)
	copy_to_amiga (optval, r.opt, r.optlen < len ? r.optlen : len);
    if (optlen)
	put_long (optlen, r.optlen);
    return 0;
}

static uae_u32 sockpeername (SB, int op, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
    struct bsdreq r;

    init_req (&r, sb, op);
    if ((r.s = sock_of (sb, sd)) == -1)
	return -1;
    r.addrlen = MAXADDRLEN;
    net_call (NULL, &r, 0, NULL);
    if (finish_call (sb, &r) < 0)
	return -1;
    put_sockaddr (name, namelen, r.addr, r.addrlen);
    return 0;
}

uae_u32 host_getsockname (SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
    return sockpeername (sb, OP_GETSOCKNAME, sd, name, namelen);
}

uae_u32 host_getpeername (SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
    return sockpeername (sb, OP_GETPEERNAME, sd, name, namelen);
}

uae_u32 host_IoctlSocket (SB, uae_u32 sd, uae_u32 request, uae_u32 arg)
{
    struct bsdreq r;
    LONG s, len;

    if ((s = sock_of (sb, sd)) == -1)
	return -1;

    if (request == FIONBIO) {
	/* The host socket always stays non-blocking. */
	if (arg && get_long (arg))
	    sb->ftable[sd] &= ~SF_BLOCKING;
	else
	    sb->ftable[sd] |= SF_BLOCKING;
	return 0;
    }
    if (request == FIOASYNC)
	return 0;			/* async notification not supported */

    len = (request >> 16) & 0x1fff;	/* IOCPARM_LEN */
    if (len > (LONG)sizeof r.opt) {
	bsdsocklib_seterrno (sb, B_EINVAL);
	return -1;
    }
    init_req (&r, sb, OP_IOCTL);
    r.s = s;
    r.arg1 = request;
    if ((request & IOC_IN) && arg)
	copy_from_amiga (r.opt, arg, len);
    net_call (NULL, &r, 0, NULL);
    if (finish_call (sb, &r) < 0)
	return -1;
    if ((request & IOC_OUT) && arg)
	copy_to_amiga (arg, r.opt, len);
    return 0;
}

int host_CloseSocket (SB, int sd)
{
    LONG s;

    sd++;
    s = getsock (sb, sd);
    if (s == -1) {
	bsdsocklib_seterrno (sb, B_EBADF);
	return -1;
    }
    /* Still referenced by another descriptor (Dup2Socket)? */
    if (checksd (sb, sd))
	return 0;
    host_closesocketquick (s);
    releasesock (sb, sd);
    return 0;
}

int host_dup2socket (SB, int fd1, int fd2)
{
    LONG s1;
    int i;

    s1 = getsock (sb, fd1 + 1);
    if (s1 == -1) {
	bsdsocklib_seterrno (sb, B_EBADF);
	return -1;
    }
    if (fd2 == -1) {
	for (i = 0; i < sb->dtablesize; i++) {
	    if (sb->dtable[i] == -1) {
		sb->dtable[i] = s1;
		sb->ftable[i] = sb->ftable[fd1];
		return i;
	    }
	}
	bsdsocklib_seterrno (sb, 24);	/* EMFILE */
	return -1;
    }
    if (fd2 < 0 || fd2 >= sb->dtablesize) {
	bsdsocklib_seterrno (sb, B_EBADF);
	return -1;
    }
    if (sb->dtable[fd2] != -1 && fd2 != fd1)
	host_CloseSocket (sb, fd2);
    setsd (sb, fd2 + 1, s1);
    sb->ftable[fd2] = sb->ftable[fd1];
    return fd2;
}

void host_WaitSelect (TrapContext *context, SB, uae_u32 nfds, uae_u32 readfds, uae_u32 writefds,
		      uae_u32 exceptfds, uae_u32 timeout, uae_u32 sigmp)
{
    uaecptr sets[3];
    struct bsdreq r;
    struct selent *ents = NULL;
    uae_u32 usermask, got = 0;
    int c, fd, words;

    sets[0] = readfds;
    sets[1] = writefds;
    sets[2] = exceptfds;
    sb->resultval = -1;
    usermask = sigmp ? get_long (sigmp) : 0;

    if ((LONG)nfds < 0)
	nfds = 0;
    if (nfds > (uae_u32)sb->dtablesize)
	nfds = sb->dtablesize;
    words = (nfds + 31) / 32;

    init_req (&r, sb, OP_SELECT);
    r.blocking = 1;

    if (nfds) {
	if (!(ents = AllocVec (3 * nfds * sizeof (struct selent), MEMF_ANY | MEMF_CLEAR))) {
	    bsdsocklib_seterrno (sb, B_ENOMEM);
	    return;
	}
    }

    for (c = 0; c < 3; c++) {
	r.sel[c] = ents + c * nfds;
	if (!sets[c])
	    continue;
	for (fd = 0; fd < (int)nfds; fd++) {
	    if (get_long (sets[c] + (fd / 32) * 4) & (1UL << (fd % 32))) {
		LONG s = getsock (sb, fd + 1);
		if (s == -1) {
		    bsdsocklib_seterrno (sb, B_EBADF);
		    FreeVec (ents);
		    return;
		}
		r.sel[c][r.nsel[c]].afd = fd;
		r.sel[c][r.nsel[c]].s = s;
		r.nsel[c]++;
	    }
	}
    }

    if (timeout) {
	r.has_timeout = 1;
	r.arg1 = get_long (timeout);
	r.arg2 = get_long (timeout + 4);
	if (r.arg1 < 0) r.arg1 = 0;
	if (r.arg2 < 0) r.arg2 = 0;
    }

    net_call (context, &r, usermask, &got);

    if (r.result >= 0) {
	/* Rewrite the Amiga sets: only the ready descriptors stay set. */
	for (c = 0; c < 3; c++) {
	    int w, i;
	    if (!sets[c])
		continue;
	    for (w = 0; w < words; w++) {
		uae_u32 val = get_long (sets[c] + w * 4);
		uae_u32 range = (w == words - 1 && (nfds % 32)) ? ((1UL << (nfds % 32)) - 1) : 0xffffffff;
		val &= ~range;
		for (i = 0; i < r.nsel[c]; i++) {
		    if (r.sel[c][i].ready && r.sel[c][i].afd / 32 == w)
			val |= 1UL << (r.sel[c][i].afd % 32);
		}
		put_long (sets[c] + w * 4, val);
	    }
	}
	sb->resultval = r.result;
    } else {
	bsdsocklib_seterrno (sb, r.err ? r.err : B_EINVAL);
    }
    if (sigmp)
	put_long (sigmp, got);
    if (ents)
	FreeVec (ents);
}

/*-------------------------------------------------------------------------*/
/* inet and netdb calls                                                     */
/*-------------------------------------------------------------------------*/

uae_u32 host_Inet_NtoA (TrapContext *context, SB, uae_u32 in)
{
    uaecptr scratch = m68k_areg (&context->regs, 6) + offsetof (struct UAEBSDBase, scratchbuf);
    char buf[16];

    sprintf (buf, "%u.%u.%u.%u", (unsigned)(in >> 24) & 0xff, (unsigned)(in >> 16) & 0xff,
	     (unsigned)(in >> 8) & 0xff, (unsigned)in & 0xff);
    strcpyha (scratch, buf);
    return scratch;
}

/* inet_aton() style parsing: a.b.c.d, a.b.c, a.b and a, each part decimal,
 * octal or hex.  Returns INADDR_NONE on error. */
uae_u32 host_inet_addr (uae_u32 cp)
{
    char str[64], *p = str, *end;
    unsigned long parts[4];
    int n = 0;

    strcpy_from_amiga (str, cp, sizeof str);
    for (;;) {
	if (n == 4 || !(*p >= '0' && *p <= '9'))
	    return 0xffffffff;
	parts[n++] = strtoul (p, &end, 0);
	p = end;
	if (*p == '.') {
	    p++;
	    continue;
	}
	if (*p && *p != ' ' && *p != '\t' && *p != '\n')
	    return 0xffffffff;
	break;
    }
    switch (n) {
     case 1:
	return parts[0];
     case 2:
	if (parts[0] > 0xff || parts[1] > 0xffffff) return 0xffffffff;
	return (parts[0] << 24) | parts[1];
     case 3:
	if (parts[0] > 0xff || parts[1] > 0xff || parts[2] > 0xffff) return 0xffffffff;
	return (parts[0] << 24) | (parts[1] << 16) | parts[2];
     default:
	if (parts[0] > 0xff || parts[1] > 0xff || parts[2] > 0xff || parts[3] > 0xff) return 0xffffffff;
	return (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
    }
}

static uaecptr amiga_alloc (TrapContext *ctx, uae_u32 size)
{
    m68k_dreg (&ctx->regs, 0) = size;
    m68k_dreg (&ctx->regs, 1) = 0x10001;	/* MEMF_PUBLIC | MEMF_CLEAR */
    return CallLib (ctx, get_long (4), -0xC6);	/* AllocMem */
}

static void amiga_free (TrapContext *ctx, uaecptr mem, uae_u32 size)
{
    if (!mem)
	return;
    m68k_areg (&ctx->regs, 1) = mem;
    m68k_dreg (&ctx->regs, 0) = size;
    CallLib (ctx, get_long (4), -0xD2);	/* FreeMem */
}

enum { ENT_HOST, ENT_SERV, ENT_PROTO };

/* Build a hostent/servent/protoent in Amiga memory, replacing *ent. */
static int put_dbent (TrapContext *ctx, int kind, const struct dbent *d, uae_u32 *ent, uae_u32 *entsize)
{
    uae_u32 hdr = kind == ENT_HOST ? 20 : kind == ENT_SERV ? 16 : 12;
    uae_u32 size, base, p, aliases, addrs = 0;
    int i;

    size = hdr + (d->nalias + 1) * 4 + strlen (d->name) + 1;
    for (i = 0; i < d->nalias; i++)
	size += strlen (d->alias[i]) + 1;
    if (kind == ENT_HOST)
	size += (d->naddr + 1) * 4 + d->naddr * d->v2;
    if (kind == ENT_SERV)
	size += strlen (d->proto) + 1;
    size = (size + 3) & ~3;

    amiga_free (ctx, *ent, *entsize);
    *ent = 0;
    *entsize = 0;
    if (!(base = amiga_alloc (ctx, size)))
	return 0;

    p = base + hdr;
    aliases = p;
    p += (d->nalias + 1) * 4;
    if (kind == ENT_HOST) {
	addrs = p;
	p += (d->naddr + 1) * 4;
	for (i = 0; i < d->naddr; i++)
	    put_long (addrs + i * 4, addmem (&p, (const char *)d->addr[i], d->v2));
	put_long (addrs + d->naddr * 4, 0);
    }
    for (i = 0; i < d->nalias; i++)
	put_long (aliases + i * 4, addstr (&p, d->alias[i]));
    put_long (aliases + d->nalias * 4, 0);

    put_long (base + 0, addstr (&p, d->name));
    put_long (base + 4, aliases);
    switch (kind) {
     case ENT_HOST:
	put_long (base + 8, d->v1);	/* h_addrtype */
	put_long (base + 12, d->v2);	/* h_length */
	put_long (base + 16, addrs);	/* h_addr_list */
	break;
     case ENT_SERV:
	put_long (base + 8, d->v1);	/* s_port */
	put_long (base + 12, addstr (&p, d->proto));
	break;
     default:
	put_long (base + 8, d->v1);	/* p_proto */
	break;
    }
    *ent = base;
    *entsize = size;
    return 1;
}

void host_gethostbynameaddr (TrapContext *context, SB, uae_u32 name, uae_u32 namelen, long addrtype)
{
    struct bsdreq *r = AllocVec (sizeof (struct bsdreq), MEMF_ANY | MEMF_CLEAR);

    if (!r) {
	bsdsocklib_setherrno (sb, B_NO_RECOVERY);
	return;
    }
    init_req (r, sb, addrtype == -1 ? OP_GETHOSTBYNAME : OP_GETHOSTBYADDR);
    if (addrtype == -1) {
	strcpy_from_amiga (r->name, name, sizeof r->name);
    } else {
	r->addrlen = namelen > sizeof r->addr ? sizeof r->addr : namelen;
	copy_from_amiga (r->addr, name, r->addrlen);
	r->arg1 = addrtype;
    }

    if (!(r = dns_call (context, r))) {
	/* interrupted; the resolver frees the request */
	bsdsocklib_setherrno (sb, B_NO_RECOVERY);
	return;
    }
    if (r->result < 0 || !r->db) {
	bsdsocklib_setherrno (sb, r->herr ? r->herr : B_NO_RECOVERY);
    } else if (!put_dbent (context, ENT_HOST, r->db, &sb->hostent, &sb->hostentsize)) {
	bsdsocklib_setherrno (sb, B_NO_RECOVERY);
    } else {
	bsdsocklib_setherrno (sb, 0);
    }
    free_dnsreq (r);
}

static void db_call (TrapContext *context, SB, struct bsdreq *r, int kind, uae_u32 *ent, uae_u32 *entsize)
{
    net_call (NULL, r, 0, NULL);
    if (r->result < 0 || !r->db) {
	bsdsocklib_seterrno (sb, r->err ? r->err : B_ENOENT);
    } else if (!put_dbent (context, kind, r->db, ent, entsize)) {
	bsdsocklib_seterrno (sb, B_ENOMEM);
    } else {
	bsdsocklib_seterrno (sb, 0);
    }
    if (r->db)
	FreeVec (r->db);
}

void host_getservbynameport (TrapContext *context, SB, uae_u32 name, uae_u32 proto, uae_u32 type)
{
    struct bsdreq r;

    init_req (&r, sb, type ? OP_GETSERVBYPORT : OP_GETSERVBYNAME);
    if (type)
	r.arg1 = name;		/* the port */
    else
	strcpy_from_amiga (r.name, name, sizeof r.name);
    if (proto) {
	strcpy_from_amiga (r.name2, proto, sizeof r.name2);
	r.hasname2 = 1;
    }
    db_call (context, sb, &r, ENT_SERV, &sb->servent, &sb->serventsize);
}

void host_getprotobyname (TrapContext *context, SB, uae_u32 name)
{
    struct bsdreq r;

    init_req (&r, sb, OP_GETPROTOBYNAME);
    strcpy_from_amiga (r.name, name, sizeof r.name);
    db_call (context, sb, &r, ENT_PROTO, &sb->protoent, &sb->protoentsize);
}

void host_getprotobynumber (TrapContext *context, SB, uae_u32 number)
{
    struct bsdreq r;

    init_req (&r, sb, OP_GETPROTOBYNUMBER);
    r.arg1 = number;
    db_call (context, sb, &r, ENT_PROTO, &sb->protoent, &sb->protoentsize);
}

uae_u32 host_gethostname (uae_u32 name, uae_u32 namelen)
{
    struct bsdreq r;

    if (!name || !namelen)
	return -1;
    init_req (&r, NULL, OP_GETHOSTNAME);
    net_call (NULL, &r, 0, NULL);
    if (r.result < 0)
	return -1;
    strncpyha (name, r.name, namelen);
    put_byte (name + namelen - 1, 0);
    return 0;
}

#endif /* BSDSOCKET */
