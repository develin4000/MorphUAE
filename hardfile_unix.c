/**
  * UAE - The Un*x Amiga Emulator
  *
  * Hardfile emulation for *nix systems
  *
  * Copyright 2003-2006 Richard Drummond
  * Based on hardfile_win32.c
  */

#include "sysconfig.h"
#include "sysdeps.h"

#include "filesys.h"

/* MorphOS: hardfiles go through dos.library with 64-bit seeks (Seek64), so
 * they may be larger than 2 GB. The C library's off_t is only 32-bit here.
 * hfd->handle holds the BPTR file handle; 0 = not open. The hardfile threads
 * (thread.c) are dos Processes, so they can use the handle. */
#include <dos/dos.h>
#include <proto/dos.h>

//#define HDF_DEBUG
#ifdef  HDF_DEBUG
#define DEBUG_LOG write_log ( "%s: ", __func__); write_log
#else
#define DEBUG_LOG(...) do {} while(0)
#endif


static int hdf_seek (struct hardfiledata *hfd, uae_u64 offset)
{
    QUAD ret;

    DEBUG_LOG ("called with offset=0x%llx\n", offset);

    if (hfd->offset != hfd->offset2 || hfd->size != hfd->size2) {
	gui_message ("hd: memory corruption detected in seek");
	abort ();
    }

    if (offset >= hfd->size) {
	gui_message ("hd: tried to seek out of bounds! (0x%llx >= 0x%llx)\n", offset, hfd->size);
	abort ();
    }

    offset += hfd->offset;
    if (offset & (hfd->blocksize - 1)) {
	gui_message ("hd: poscheck failed, offset not aligned to blocksize! (0x%llx & 0x%04.4x = 0x%04.4x)\n", offset, hfd->blocksize, offset & (hfd->blocksize - 1));
	abort ();
    }

    ret = Seek64 ((BPTR) hfd->handle, (QUAD) offset, OFFSET_BEGINNING);

    if (ret == -1) {
	DEBUG_LOG ("seek failed\n");
	return -1;
    }

    DEBUG_LOG ("seek okay\n");
    return 0;
}

static void poscheck (struct hardfiledata *hfd, int len)
{
    QUAD pos;

    if (hfd->offset != hfd->offset2 || hfd->size != hfd->size2) {
	gui_message ("hd: memory corruption detected in poscheck");
	abort ();
    }

    pos = Seek64 ((BPTR) hfd->handle, 0, OFFSET_CURRENT);

    if (pos == -1 ) {
	gui_message ("hd: poscheck failed. seek failure, error %d", errno);
	abort ();
    }
    if (len < 0) {
	gui_message ("hd: poscheck failed, negative length! (%d)", len);
	abort ();
    }

    if ((uae_u64)pos < hfd->offset) {
	gui_message ("hd: poscheck failed, offset out of bounds! (0x%llx < 0x%llx)", pos, hfd->offset);
	abort ();
    }
    if ((uae_u64)pos >= hfd->offset + hfd->size || (uae_u64)pos >= hfd->offset + hfd->size + len) {
	gui_message ("hd: poscheck failed, offset out of bounds! (0x%llx >= 0x%llx, LEN=%d)", pos, hfd->offset + hfd->size, len);
	abort ();
    }
    if (pos & (hfd->blocksize - 1)) {
	gui_message ("hd: poscheck failed, offset not aligned to blocksize! (0x%llx & 0x%04.4x = 0x%04.4x\n", pos, hfd->blocksize, pos & hfd->blocksize);
	abort ();
    }
}

int hdf_open (struct hardfiledata *hfd, const char *name)
{
    BPTR handle;

    DEBUG_LOG ("called with name=%s\n",name);

    /* MODE_OLDFILE opens an existing file for reading and writing. A
     * write-protected file fails here unless read-only was asked, so the
     * caller retries read-only (as open (O_RDWR) did). */
    handle = Open ((STRPTR) name, MODE_OLDFILE);
    if (handle && !hfd->readonly) {
	struct FileInfoBlock *fib = AllocDosObject (DOS_FIB, NULL);
	int protected = 0;

	if (fib) {
	    if (ExamineFH (handle, fib))
		protected = (fib->fib_Protection & FIBF_WRITE) != 0;
	    FreeDosObject (DOS_FIB, fib);
	}
	if (protected) {
	    Close (handle);
	    handle = 0;
	}
    }

    if (handle) {
	int i;
	QUAD end;

	hfd->handle = (int) handle;
	hfd->cache = 0;

	i = strlen (name) - 1;
	while (i >= 0) {
	    if ((i > 0 && (name[i - 1] == '/' || name[i - 1] == '\\')) || i == 0) {
		strcpy (hfd->vendor_id, "UAE");
		strncpy (hfd->product_id, name + i, 15);
		strcpy (hfd->product_rev, "0.2");
		break;
	    }
	    i--;
	}

	/* Seek64 returns the previous position: the second call gives the end. */
	Seek64 (handle, 0, OFFSET_END);
	end = Seek64 (handle, 0, OFFSET_BEGINNING);
	if (end < 0) {
	    write_log ("Hardfile '%s': cannot get its size\n", name);
	    Close (handle);
	    hfd->handle = 0;
	    return 0;
	}
	hfd->size = hfd->size2 = (uae_u64) end;
	hfd->blocksize = 512;

	DEBUG_LOG ("okay\n");
	return 1;
    }

    DEBUG_LOG ("failed\n");
    return 0;
}

extern int hdf_dup (struct hardfiledata *dhfd, const struct hardfiledata *shfd)
{
    DEBUG_LOG ("called\n");

    /* A second handle on the same file (the copied mount list keeps its own). */
    if (shfd->handle) {
	char name[1024];
	BPTR handle = 0;

	if (NameFromFH ((BPTR) shfd->handle, name, sizeof name))
	    handle = Open (name, MODE_OLDFILE);
	dhfd->handle = (int) handle;
    }

    return 0;
}

void hdf_close (struct hardfiledata *hfd)
{
    DEBUG_LOG ("called\n");

    if (hfd->handle)
	Close ((BPTR) hfd->handle);
    hfd->handle = 0;
}

int hdf_read (struct hardfiledata *hfd, void *buffer, uae_u64 offset, int len)
{
    int n;

    DEBUG_LOG ("called with offset=0x%llx len=%d\n", offset, len);

    hfd->cache_valid = 0;
    hdf_seek (hfd, offset);
    poscheck (hfd, len);
    n = Read ((BPTR) hfd->handle, buffer, len);

    DEBUG_LOG ("read %d bytes\n", n);

    return n;
}

int hdf_write (struct hardfiledata *hfd, void *buffer, uae_u64 offset, int len)
{
    int n;

    DEBUG_LOG ("called with offset=0x%llx len=%d\n", offset, len);

    hfd->cache_valid = 0;
    hdf_seek (hfd, offset);
    poscheck (hfd, len);
    n = Write ((BPTR) hfd->handle, buffer, len);

    DEBUG_LOG ("Wrote %d bytes\n", n);

    return n;
}
