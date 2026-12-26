/*
 * MorphUAE - PowerPC card (CyberStorm PPC, Blizzard PPC) for ppcnative
 *
 * The PPC code of WarpOS and PowerUP programs runs on the MorphOS host
 * (ppcnative.library, docs/ppc-native.md), so it uses Amiga addresses as host
 * addresses. The card's memory is therefore placed where an Amiga address
 * and a host address are the same: it is allocated on the host and mapped
 * into the Amiga's address space at its own host address. Everything a
 * program keeps there is reachable by its PPC code unchanged.
 *
 * At boot, a resident in the boot ROM area adds that memory to exec's
 * memory list with MEMF_PPC and a priority above the other fast memory, so
 * most allocations land there. A second resident is the
 * CyberstormPPC.IDTag or BlizzardPPC.IDTag that the cards' tools look for,
 * and expansion.c adds the card's phase5 autoconfig entry. No card hardware
 * (registers, flash, SCSI) is emulated.
 *
 * The card needs native code (native_code=true): without it there is no
 * card at all.
 */

#include "sysconfig.h"
#include "sysdeps.h"

#ifdef WITH_PPCBOARD

#include "options.h"
#include "memory.h"
#include "autoconf.h"
#include "ppcboard.h"

#ifdef ADDRESS_SPACE_24BIT
#error "The PPC card's memory is above 16 MB: it needs the 32-bit memory map."
#endif

/* exec */
#define PPC_MEMF_PUBLIC 0x0001
#define PPC_MEMF_FAST   0x0004
#define PPC_MEMF_PPC    0x2000 /* WarpOS: memory the PPC reaches */

/* Above Zorro II/III fast memory (priority 0), so it is used first. */
#define PPCMEM_PRIORITY 50
/* Bank granularity of the Amiga address space. */
#define PPCMEM_ALIGN 0x10000
/* How often to ask the host for memory at an address the Amiga can use. */
#define PPCMEM_TRIES 8

static int card;                      /* PPC_CARD_*, in use now */
static uae_u8 *ppcmem_block;          /* malloc's block */
static uae_u32 ppcmem_start;          /* Amiga address = host address */
static uae_u32 ppcmem_size;
static int failed_card;               /* settings that failed: not retried */
static uae_u32 failed_size;

/* ---- The memory bank ---------------------------------------------------- */

/* With the identity mapping, an Amiga address is the host address. */
#define HOST(addr) ((uae_u8 *) (addr))

static uae_u32 REGPARAM2 ppcmem_lget (uaecptr addr) { return do_get_mem_long ((uae_u32 *) HOST (addr)); }
static uae_u32 REGPARAM2 ppcmem_wget (uaecptr addr) { return do_get_mem_word ((uae_u16 *) HOST (addr)); }
static uae_u32 REGPARAM2 ppcmem_bget (uaecptr addr) { return *HOST (addr); }
static void REGPARAM2 ppcmem_lput (uaecptr addr, uae_u32 l) { do_put_mem_long ((uae_u32 *) HOST (addr), l); }
static void REGPARAM2 ppcmem_wput (uaecptr addr, uae_u32 w) { do_put_mem_word ((uae_u16 *) HOST (addr), w); }
static void REGPARAM2 ppcmem_bput (uaecptr addr, uae_u32 b) { *HOST (addr) = b; }

static int REGPARAM2 ppcmem_check (uaecptr addr, uae_u32 size)
{
    return addr >= ppcmem_start && size <= ppcmem_size && addr - ppcmem_start <= ppcmem_size - size;
}

static uae_u8 * REGPARAM2 ppcmem_xlate (uaecptr addr)
{
    return HOST (addr);
}

/* Not static: memory.c lets the JIT access it directly (plain RAM). */
addrbank ppcmem_bank = {
    ppcmem_lget, ppcmem_wget, ppcmem_bget,
    ppcmem_lput, ppcmem_wput, ppcmem_bput,
    ppcmem_xlate, ppcmem_check, NULL
};

/* ---- Where the memory may be -------------------------------------------- */

static int overlaps (uae_u32 start, uae_u32 end, uae_u32 start2, uae_u32 end2)
{
    return start < end2 && start2 < end;
}

/* Is [start, start + size) free in the Amiga's address space, now and once
 * Kickstart has placed the Zorro III boards? */
static int range_free (uae_u32 start, uae_u32 size)
{
    uae_u32 end = start + size, z3, i;

    if (end < start || start < 0x01000000 || end > 0xFF000000)
	return 0;
    /* A3000 motherboard memory (memory.c). */
    if (currprefs.a3000mem_size && overlaps (start, end, a3000mem_start, a3000mem_start + currprefs.a3000mem_size))
	return 0;
    /* Zorro III: Kickstart places the boards from 0x40000000, which
     * expansion.c moves to 0x10000000, each aligned to its size: they end
     * below 0x10000000 + twice their total size. */
    z3 = currprefs.z3fastmem_size + currprefs.gfxmem_size;
    if (z3 && overlaps (start, end, 0x10000000, 0x10000000 + 2 * z3))
	return 0;
    /* Anything already mapped there, except the card's own memory: a reset
     * from Amiga software (RESET: ColdReboot, HDToolBox, LoadModule) goes
     * customreset () -> expamem_reset () -> ppcboard_reset () without
     * memory_reset (), so the card's banks are still mapped. Counting them as
     * taken moved the card and cleared its memory on every such reset, which
     * lost reset-proof modules there (OS 3.2 LoadModule: "failed", rc 10). */
    for (i = start >> 16; i < (end + 0xffff) >> 16; i++) {
	if (mem_banks[i] != &dummy_bank && mem_banks[i] != &ppcmem_bank)
	    return 0;
    }
    return 1;
}

static void free_mem (void)
{
    if (ppcmem_block)
	free (ppcmem_block);
    ppcmem_block = NULL;
    ppcmem_start = ppcmem_size = 0;
}

/* Memory at a host address that is free in the Amiga's address space. The
 * blocks that are not get kept until the end, so the host does not give
 * them out again. */
static int alloc_mem (uae_u32 size)
{
    uae_u8 *rejected[PPCMEM_TRIES];
    int n = 0, ok = 0;

    while (n < PPCMEM_TRIES) {
	uae_u8 *block = malloc (size + PPCMEM_ALIGN);
	uae_u32 start;
	if (!block) {
	    write_log ("PPC: no host memory for %d MB\n", size >> 20);
	    break;
	}
	start = ((uae_u32) block + PPCMEM_ALIGN - 1) & ~(uae_u32) (PPCMEM_ALIGN - 1);
	if (range_free (start, size)) {
	    ppcmem_block = block;
	    ppcmem_start = start;
	    ppcmem_size = size;
	    ok = 1;
	    break;
	}
	write_log ("PPC: host memory $%08x-$%08x is in use in the Amiga's address space\n", start, start + size - 1);
	rejected[n++] = block;
    }
    while (n > 0)
	free (rejected[--n]);
    if (ok)
	memset (HOST (ppcmem_start), 0, ppcmem_size);
    return ok;
}

/* ---- Boot-time residents in the boot ROM area --------------------------- */

static uaecptr idtag_resident, mem_resident;
static uaecptr idtag_name[3];
static uaecptr mem_size_operand, mem_base_operand;

void ppcboard_install (void)
{
    uaecptr init_null, init_mem, end, mem_name, mem_id;

    idtag_name[PPC_CARD_CYBERSTORM] = ds ("CyberstormPPC.IDTag");
    idtag_name[PPC_CARD_BLIZZARD] = ds ("BlizzardPPC.IDTag");
    mem_name = ds ("ppccard memory");
    mem_id = ds ("MorphUAE PPC card memory 1.0");

    /* The IDTag: as on the cards (and in WinUAE), a resident whose
     * initialization does nothing; tools look for it by name. */
    init_null = here ();
    dw (0x7000);		/* moveq #0,d0 */
    dw (RTS);
    idtag_resident = here ();
    dw (0x4AFC);		/* RT_MATCHWORD (0 when there is no card) */
    dl (idtag_resident);	/* RT_MATCHTAG */
    dl (0);			/* RT_ENDSKIP, below */
    dw (0x0201);		/* RTF_SINGLETASK, RT_VERSION 1 */
    dw (0x0078);		/* NT_UNKNOWN, RT_PRI 120 */
    dl (idtag_name[PPC_CARD_CYBERSTORM]); /* RT_NAME, set at reset */
    dl (idtag_name[PPC_CARD_CYBERSTORM]); /* RT_IDSTRING */
    dl (init_null);		/* RT_INIT */
    end = here ();
    org (idtag_resident + 6);
    dl (end);
    org (end);

    /* Adds the card's memory: AddMemList(size, attributes, priority, base,
     * name). The size and base are set at every reset. */
    init_mem = here ();
    dw (0x48E7); dw (0x2002);	/* movem.l d2/a6,-(sp) */
    dw (0x203C);		/* move.l #size,d0 */
    mem_size_operand = here ();
    dl (0);
    dw (0x671C);		/* beq.s done */
    dw (0x223C);		/* move.l #attributes,d1 */
    dl (PPC_MEMF_PUBLIC | PPC_MEMF_FAST | PPC_MEMF_PPC);
    dw (0x7400 | PPCMEM_PRIORITY); /* moveq #priority,d2 */
    dw (0x207C);		/* movea.l #base,a0 */
    mem_base_operand = here ();
    dl (0);
    dw (0x227C);		/* movea.l #name,a1 */
    dl (mem_name);
    dw (0x2C78); dw (0x0004);	/* movea.l 4.w,a6 */
    dw (0x4EAE); dw (0xFD96);	/* jsr -618(a6) ; AddMemList */
    dw (0x4CDF); dw (0x4004);	/* done: movem.l (sp)+,d2/a6 */
    dw (0x7000);		/* moveq #0,d0 */
    dw (RTS);

    /* After expansion.library (110), before anything allocates much. */
    mem_resident = here ();
    dw (0x4AFC);		/* RT_MATCHWORD (0 when there is no card) */
    dl (mem_resident);		/* RT_MATCHTAG */
    dl (0);			/* RT_ENDSKIP, below */
    dw (0x0101);		/* RTF_COLDSTART, RT_VERSION 1 */
    dw (0x0069);		/* NT_UNKNOWN, RT_PRI 105 */
    dl (mem_name);		/* RT_NAME */
    dl (mem_id);		/* RT_IDSTRING */
    dl (init_mem);		/* RT_INIT */
    end = here ();
    org (mem_resident + 6);
    dl (end);
    org (end);

    write_log ("PPC card residents installed\n");
}

/* Shows or hides the residents for the next boot. */
static void set_residents (void)
{
    uaecptr a = here ();

    org (idtag_resident);
    dw (card ? 0x4AFC : 0);
    if (card) {
	org (idtag_resident + 14);
	dl (idtag_name[card]);
	dl (idtag_name[card]);
    }
    org (mem_resident);
    dw (card ? 0x4AFC : 0);
    org (mem_size_operand);
    dl (card ? ppcmem_size : 0);
    org (mem_base_operand);
    dl (card ? ppcmem_start : 0);
    org (a);
}

/* ---- Reset -------------------------------------------------------------- */

static const char *card_name (int c)
{
    return c == PPC_CARD_CYBERSTORM ? "CyberStorm PPC" : c == PPC_CARD_BLIZZARD ? "Blizzard PPC" : "none";
}

void ppcboard_reset (void)
{
    int want;
    uae_u32 size;

    currprefs.ppc_card = changed_prefs.ppc_card;
    currprefs.ppc_mem_size = changed_prefs.ppc_mem_size;

    want = currprefs.ppc_card;
    if (want < PPC_CARD_NONE || want > PPC_CARD_BLIZZARD)
	want = PPC_CARD_NONE;
    if (want && !currprefs.native_code) {
	write_log ("PPC: %s needs native code (native_code=true): no PPC card\n", card_name (want));
	want = PPC_CARD_NONE;
    }
    if (want && currprefs.address_space_24) {
	write_log ("PPC: %s needs 32-bit addresses (a 68020 or better, not 24-bit): no PPC card\n", card_name (want));
	want = PPC_CARD_NONE;
    }

    /* The cards took up to 128 MB (CyberStorm PPC) or 256 MB (Blizzard PPC). */
    size = currprefs.ppc_mem_size;
    if (!size)
	size = 64 << 20;
    if (size > (want == PPC_CARD_BLIZZARD ? 256u << 20 : 128u << 20))
	size = want == PPC_CARD_BLIZZARD ? 256u << 20 : 128u << 20;
    size &= ~(uae_u32) (PPCMEM_ALIGN - 1);

    if (!want) {
	free_mem ();
    } else if (!ppcmem_block || ppcmem_size != size) {
	free_mem ();
	if (want == failed_card && size == failed_size) {
	    want = PPC_CARD_NONE;	/* already logged */
	} else if (!alloc_mem (size)) {
	    write_log ("PPC: no memory for the %s at an address the Amiga can use: no PPC card\n", card_name (want));
	    failed_card = want;
	    failed_size = size;
	    want = PPC_CARD_NONE;
	}
    } else if (!range_free (ppcmem_start, ppcmem_size)) {
	/* The rest of the memory map changed since it was allocated. */
	free_mem ();
	if (!alloc_mem (size)) {
	    write_log ("PPC: no memory for the %s at an address the Amiga can use: no PPC card\n", card_name (want));
	    want = PPC_CARD_NONE;
	}
    }

    card = want;
    if (card) {
	failed_card = PPC_CARD_NONE;
	ppcmem_bank.baseaddr = HOST (ppcmem_start);
	map_banks (&ppcmem_bank, ppcmem_start >> 16, ppcmem_size >> 16, ppcmem_size);
	write_log ("PPC: %s, %d MB memory at $%08x (Amiga and host)\n", card_name (card), ppcmem_size >> 20, ppcmem_start);
	if (currprefs.cpu_level < 4)
	    write_log ("PPC: the real cards have a 68040 or 68060; this CPU is older\n");
    }
    set_residents ();
}

void ppcboard_cleanup (void)
{
    free_mem ();
    card = PPC_CARD_NONE;
}

int ppcboard_card (void)
{
    return card;
}

uae_u32 ppcboard_mem_start (void)
{
    return card ? ppcmem_start : 0;
}

uae_u32 ppcboard_mem_size (void)
{
    return card ? ppcmem_size : 0;
}

#endif /* WITH_PPCBOARD */
