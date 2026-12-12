/*
 * ppcnative.library: PowerUP (ppc.library) on the host. Included at the end
 * of wos.c: PowerUP tasks are WarpOS mirrors (a 68k task in powerpc.library's
 * RunPPC, engine B, Run68K), and many functions are the WarpOS ones.
 *
 * - The ELF loader: PowerUP programs are relocatable ELF objects. The 68k
 *   side reads the file into card memory and asks twice: the size of the
 *   image, then the link into the image it allocated (card memory: Amiga
 *   address = host address).
 * - The PPC-side functions: an object imports them by name (PPCCallOS,
 *   PPCAllocVec...). Each import gets a trampoline in the image:
 *     lis r11,name@h; ori r11,r11,name@l; lis r12,stub@h; ori r12,r12,stub@l
 *     mtctr r12; bctr
 *   so the call reaches the host stub (wosentry.S, ppcn_pup_stubs_start +
 *   8 * index) with r11 = the import's name, and engine B sees a jump to a
 *   host function. SysV ABI: arguments in r3-r10, then at 8(r1).
 */
#include "pupfuncs.h"
#include <exec/system.h>

extern const char ppcn_pup_stubs_start[];

/* ppcn_pup_common's frame (wosentry.S) */
struct pupCall {
	ULONG index;
	ULONG r[8];	/* r3-r10 */
	ULONG r11;	/* the import's name (its trampoline) */
	ULONG sp;	/* the caller's r1: stack arguments from 8 on */
	ULONG pad;
	double f1, f2, fOut;
};

/* Ports, messages, port lists (see "Ports" below) */
#define PORT_MAGIC	0x50505254	/* "PPRT" */
#define MSG_MAGIC	0x50504d53	/* "PPMS" */
#define LIST_MAGIC	0x50504c53	/* "PPLS" */
#define NT_MESSAGE_	5
#define NT_REPLYMSG_	7
#define NT_FREEMSG_	6

struct pupMsg;
struct pupPort {
	ULONG magic;
	struct pupPort *next;		/* public ports */
	char name[64];
	int public, users;
	ULONG taskPPC, task68k;		/* the owner: one of them */
	LONG signal;
	struct pupMsg *head, *tail;
};

struct pupMsg {
	ULONG magic;
	struct pupMsg *next;
	struct pupPort *replyPort, *at;
	ULONG data, length, id, type;
};

#define PORTLIST_MAX 32
struct pupPortList {
	ULONG magic;
	struct pupPort *ports[PORTLIST_MAX];
	ULONG extended, received;
};

static struct pupPort *publicPorts;

#define PPCPORTTAG_NAME		0x80024000
#define PPCPORTTAG_ERROR	0x80024001
#define PPCMSGTAG_DATA		0x80025000
#define PPCMSGTAG_DATALENGTH	0x80025001
#define PPCMSGTAG_MSGID		0x80025002
#define PPCMSGTAG_MSGTYPE	0x80025003
#define PPCPORTLISTTAG_EXTENDEDSIGNALS	0x80026000
#define PPCPORTLISTTAG_RECEIVEDSIGNALS	0x80026001

ULONG pup_queueTask(ULONG args, ULONG tags);
ULONG pup_childState(ULONG args);
ULONG pup_findTask(ULONG name);
ULONG pup_taskAttrs(ULONG task, ULONG tags);

typedef unsigned long long (*pupFunction)(struct mirror *m, struct pupCall *c);

/* A ULONG result goes into r3 (r3:r4 is the 64-bit result) */
#define R(x) ((unsigned long long) (ULONG) (x) << 32)
#define A(i) (c->r[i])

static const char *pupName(int index);
static int pupIndex(const char *name);

/* ---- The ELF loader ----------------------------------------------------- */

/* The object: at the start of its image (card memory). */
#define PUP_MAGIC 0x50555030	/* "PUP0" */
struct pupObject {
	ULONG magic;
	ULONG entry;
	ULONG block;		/* the 68k side's AllocVec of the image */
	ULONG size;
	ULONG exports;		/* (value, name) pairs of its global symbols */
	ULONG exportCount;
	ULONG textStart, textSize;
	ULONG pad[8];
};

#define TRAMPOLINE 32
static unsigned codeGeneration;	/* objects loaded or unloaded: engine B translates again */

/* Big endian memory (test/pup builds the loader on a little endian
 * machine with its own versions of these). */
#ifndef PUP_TEST
static ULONG get32(const UBYTE *p) {
	return *(const ULONG *) p;
}

static ULONG get16(const UBYTE *p) {
	return *(const UWORD *) p;
}

#define RD32(a) (*(ULONG *) (a))
#define WR32(a, v) (*(ULONG *) (a) = (v))
#define WR16(a, v) (*(UWORD *) (a) = (v))
#endif

static ULONG alignUp(ULONG value, ULONG align) {
	return (value + align - 1) & ~(align - 1);
}

static struct pupObject *pupObjectAt(ULONG object) {
	struct pupObject *o = (struct pupObject *) object;
	if (!object || (object & 3) || !inCard(object, sizeof *o) || o->magic != PUP_MAGIC)
		return NULL;
	return o;
}

/* image 0: the size the image needs (alignment included), 0 if the file
 * is not an ELF object this loader can link. Otherwise: link into image,
 * which has that size (cleared); the object, 0 on failure. */
static ULONG pupLink(ULONG file, ULONG length, ULONG image) {
	const UBYTE *f = (const UBYTE *) file, *sh, *s;
	ULONG shoff, shnum, shstr, i, k, pos, maxAlign = 32, base = 0, sdaBase = 0, entry = 0, textAt = 0, textLength = 0;
	ULONG symtab = 0, nsyms = 0, strtab = 0, imports = 0, exportCount = 0, namesAt, exportsAt, textSize = 0;
	ULONG *where = NULL, *value = NULL, result = 0;
	const char *why = NULL;
	struct pupObject *o;

#define SH(n) (f + shoff + 40 * (n))
#define NAME(sec) ((const char *) f + get32(SH(shstr) + 16) + get32(SH(sec)))
	if (!inCard(file, length) || length < 52 || get32(f) != 0x7f454c46 || f[4] != 1 || f[5] != 2) {
		logLine("PPCLoadObject: not a 32-bit big endian ELF file");
		return 0;
	}
	if (get16(f + 16) != 1 || get16(f + 18) != 20) {
		logLine("PPCLoadObject: not a relocatable PowerPC ELF object (type %ld, machine %ld)", get16(f + 16), get16(f + 18));
		return 0;
	}
	shoff = get32(f + 32);
	shnum = get16(f + 48);
	shstr = get16(f + 50);
	if (get16(f + 46) != 40 || shoff > length || shnum * 40 > length - shoff || shstr >= shnum) {
		logLine("PPCLoadObject: bad section headers");
		return 0;
	}
	for (i = 0; i < shnum; i++) {
		sh = SH(i);
		if (get32(sh + 4) != 8 && (get32(sh + 16) > length || get32(sh + 20) > length - get32(sh + 16))) {
			logLine("PPCLoadObject: section %ld is outside the file", i);
			return 0;
		}
		if (get32(sh + 4) == 2) {	/* SHT_SYMTAB */
			if (symtab) {
				logLine("PPCLoadObject: more than one symbol table");
				return 0;
			}
			symtab = i;
			nsyms = get32(sh + 20) / 16;
			strtab = get32(sh + 24);
		}
	}
	if (!symtab || strtab >= shnum) {
		logLine("PPCLoadObject: no symbol table");
		return 0;
	}
	where = AllocVec(shnum * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
	value = AllocVec(nsyms * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
	if (!where || !value) {
		why = "no host memory";
		goto out;
	}

	/* The layout: header, trampolines, sections, commons, exports, names */
	s = f + get32(SH(symtab) + 16);
	for (k = 1; k < nsyms; k++) {
		const UBYTE *sym = s + 16 * k;
		ULONG bind = sym[12] >> 4;
		if (get16(sym + 14) == 0 && get32(sym))
			imports++;
		else if ((bind == 1 || bind == 2) && get16(sym + 14) != 0)
			exportCount++;
	}
	pos = sizeof(struct pupObject) + imports * TRAMPOLINE;
	for (i = 0; i < shnum; i++) {
		sh = SH(i);
		if ((get32(sh + 8) & 2) && get32(sh + 20)) {	/* SHF_ALLOC */
			ULONG align = get32(sh + 32);
			if (align < 4)
				align = 4;
			while (align & (align - 1))
				align += align & -align;
			if (align > 4096) {
				why = "a section needs more than 4 KB alignment";
				goto out;
			}
			if (align > maxAlign)
				maxAlign = align;
			pos = alignUp(pos, align);
			where[i] = pos;
			pos += get32(sh + 20);
		}
	}
	for (k = 1; k < nsyms; k++) {
		const UBYTE *sym = s + 16 * k;
		if (get16(sym + 14) == 0xfff2) {	/* SHN_COMMON: value = alignment */
			ULONG align = get32(sym + 4) < 4 ? 4 : get32(sym + 4);
			if (align > 4096 || (align & (align - 1))) {
				why = "a common symbol with a bad alignment";
				goto out;
			}
			pos = alignUp(pos, align);
			value[k] = pos;		/* an offset until base is known */
			pos += get32(sym + 8);
		}
	}
	pos = alignUp(pos, 4);
	exportsAt = pos;
	pos += 8 * exportCount;
	namesAt = pos;
	for (k = 1; k < nsyms; k++) {
		const UBYTE *sym = s + 16 * k;
		ULONG bind = sym[12] >> 4, shndx = get16(sym + 14);
		if ((shndx == 0 && get32(sym)) || ((bind == 1 || bind == 2) && shndx != 0))
			pos += strlen((const char *) f + get32(SH(strtab) + 16) + get32(sym)) + 1;
	}
	if (!image) {
		result = alignUp(pos, 4) + maxAlign;
		goto out;
	}

	/* The link */
	base = alignUp(image, maxAlign);
	o = (struct pupObject *) base;
	o->magic = PUP_MAGIC;
	o->size = pos;
	o->block = image;
	o->exports = base + exportsAt;
	o->exportCount = exportCount;
	for (i = 0; i < shnum; i++) {
		sh = SH(i);
		if (!where[i])
			continue;
		where[i] += base;
		if (get32(sh + 4) != 8)		/* SHT_NOBITS: cleared */
			memcpy((APTR) where[i], f + get32(sh + 16), get32(sh + 20));
		if (!textAt && (get32(sh + 8) & 4) && !strcmp(NAME(i), ".text")) {
			textAt = where[i];
			textLength = get32(sh + 20);
			if (!entry) {
				entry = where[i];
				textSize = get32(sh + 20);
			}
		}
		if (!strcmp(NAME(i), ".sdata"))
			sdaBase = where[i] + 0x8000;
	}
	{
		ULONG tramp = base + sizeof(struct pupObject), names = base + namesAt, exports = base + exportsAt;
		const char *strings = (const char *) f + get32(SH(strtab) + 16);
		for (k = 1; k < nsyms; k++) {
			const UBYTE *sym = s + 16 * k;
			ULONG bind = sym[12] >> 4, shndx = get16(sym + 14), v = get32(sym + 4);
			const char *name = strings + get32(sym);
			if (shndx == 0) {
				ULONG stub;
				int index;
				if (!get32(sym))
					continue;
				index = pupIndex(name);
				if (index <= 0)
					logLine("PPCLoadObject: \"%s\" is not a PowerUP function: calls to it are logged", (ULONG) name);
				stub = (ULONG) ppcn_pup_stubs_start + 8 * (index > 0 ? index : 0);
				strcpy((char *) names, name);
				WR32(tramp, 0x3d600000 | (names >> 16));	/* lis r11,name@h */
				WR32(tramp + 4, 0x616b0000 | (names & 0xffff));	/* ori r11,r11,name@l */
				WR32(tramp + 8, 0x3d800000 | (stub >> 16));	/* lis r12,stub@h */
				WR32(tramp + 12, 0x618c0000 | (stub & 0xffff));	/* ori r12,r12,stub@l */
				WR32(tramp + 16, 0x7d8903a6);			/* mtctr r12 */
				WR32(tramp + 20, 0x4e800420);			/* bctr */
				WR32(tramp + 24, 0x60000000);
				WR32(tramp + 28, 0x60000000);
				value[k] = tramp;
				tramp += TRAMPOLINE;
				names += strlen(name) + 1;
				continue;
			}
			if (shndx == 0xfff1)			/* SHN_ABS */
				value[k] = v;
			else if (shndx == 0xfff2)		/* SHN_COMMON */
				value[k] += base;
			else if (shndx < shnum && where[shndx])
				value[k] = where[shndx] + v;
			else
				value[k] = 0;			/* not loaded (debugging) */
			if (bind == 1 || bind == 2) {
				WR32(exports, value[k]);
				WR32(exports + 4, names);
				exports += 8;
				strcpy((char *) names, name);
				names += strlen(name) + 1;
				if (!strcmp(name, "_SDA_BASE_") || !strcmp(name, "_LinkerDB"))
					sdaBase = value[k];
				if (!strcmp(name, "_start") || !strcmp(name, "__start")) {
					entry = value[k];
					textSize = 0;
				}
			}
		}
	}

	/* Relocations (SHT_RELA) */
	for (i = 0; i < shnum; i++) {
		ULONG target, count, r;
		sh = SH(i);
		if (get32(sh + 4) == 9) {
			why = "SHT_REL relocations (without addends) are not supported";
			goto out;
		}
		if (get32(sh + 4) != 4)
			continue;
		target = get32(sh + 28);
		if (target >= shnum || !where[target])
			continue;	/* for a section that is not loaded */
		if (get32(sh + 24) != symtab) {
			why = "relocations for another symbol table";
			goto out;
		}
		count = get32(sh + 20) / 12;
		for (r = 0; r < count; r++) {
			const UBYTE *rel = f + get32(sh + 16) + 12 * r;
			ULONG offset = get32(rel), info = get32(rel + 4), sym = info >> 8, type = info & 0xff;
			ULONG P = where[target] + offset, S, V, w;
			LONG addend = (LONG) get32(rel + 8), d;
			if (offset > get32(SH(target) + 20) - 2 || sym >= nsyms) {
				why = "a relocation outside its section";
				goto out;
			}
			S = value[sym];
			V = S + addend;
			switch (type) {
			case 0:		/* R_PPC_NONE */
				break;
			case 1:		/* R_PPC_ADDR32 */
				WR32(P, V);
				break;
			case 2:		/* R_PPC_ADDR24 */
				w = RD32(P);
				WR32(P, (w & ~0x03fffffcUL) | (V & 0x03fffffc));
				break;
			case 3:		/* R_PPC_ADDR16 */
			case 4:		/* R_PPC_ADDR16_LO */
				WR16(P, V);
				break;
			case 5:		/* R_PPC_ADDR16_HI */
				WR16(P, V >> 16);
				break;
			case 6:		/* R_PPC_ADDR16_HA */
				WR16(P, (V + 0x8000) >> 16);
				break;
			case 7: case 8: case 9:	/* R_PPC_ADDR14* */
				w = RD32(P);
				WR32(P, (w & ~0xfffcUL) | (V & 0xfffc));
				break;
			case 10:	/* R_PPC_REL24 */
				d = (LONG) (V - P);
				if (d < -0x2000000 || d > 0x1fffffc) {
					why = "a branch (REL24) out of range";
					goto out;
				}
				w = RD32(P);
				WR32(P, (w & ~0x03fffffcUL) | (d & 0x03fffffc));
				break;
			case 11: case 12: case 13:	/* R_PPC_REL14* */
				d = (LONG) (V - P);
				if (d < -0x8000 || d > 0x7ffc) {
					why = "a branch (REL14) out of range";
					goto out;
				}
				w = RD32(P);
				WR32(P, (w & ~0xfffcUL) | (d & 0xfffc));
				break;
			case 26:	/* R_PPC_REL32 */
				WR32(P, V - P);
				break;
			case 32:	/* R_PPC_SDAREL16 */
				if (!sdaBase) {
					why = "small data relocations without .sdata or _SDA_BASE_";
					goto out;
				}
				WR16(P, V - sdaBase);
				break;
			default:
				logLine("PPCLoadObject: relocation type %ld is not supported", type);
				why = "an unsupported relocation";
				goto out;
			}
		}
	}
	/* SAS/C (sc.lib's startup): .text starts with the word $00004001
	 * (not an instruction), then _main, which keeps r4 for main() when r3
	 * is 0 and goes on to _start: that is the entry, not _start. */
	if (textAt && textLength >= 8 && (RD32(textAt) >> 26) == 0 && (RD32(textAt + 4) >> 26) != 0) {
		entry = textAt + 4;
		textSize = textLength - 4;
		logLine("PPCLoadObject: .text starts with $%08lx (SAS/C): entry .text + 4", RD32(textAt));
	}
	if (!entry) {
		why = "no .text section";
		goto out;
	}
	o->entry = entry;
	o->textStart = entry;
	o->textSize = textSize;
	codeGeneration++;
	if (!engineB)
		ppcn_flush_card();
	result = base;
	logLine("PPCLoadObject: object $%08lx-$%08lx, entry $%08lx, %ld imports, %ld exports",
		base, base + pos - 1, entry, imports, exportCount);
out:
	if (why)
		logLine("PPCLoadObject: %s", (ULONG) why);
	FreeVec(where);
	FreeVec(value);
	return result;
#undef SH
#undef NAME
}

ULONG pup_loadObject(ULONG file, ULONG length, ULONG image) {
	return pupLink(file, length, image);
}

/* The 68k side frees the image (AllocVec) with the block returned. */
ULONG pup_unloadObject(ULONG object) {
	struct pupObject *o = pupObjectAt(object);
	if (!o)
		return 0;
	o->magic = 0;
	codeGeneration++;
	return o->block;
}

ULONG pup_objectEntry(ULONG object) {
	struct pupObject *o = pupObjectAt(object);
	if (!o) {
		logLine("PPCRunObject: $%08lx is not an object of PPCLoadObject", object);
		return 0;
	}
	return o->entry;
}

/* ---- Helpers ------------------------------------------------------------ */

/* dos.library, from exec's library list (ExecBase->LibList at 378). */
static ULONG dosBase;

static ULONG findLibrary(const char *name) {
	ULONG node, succ;
	for (node = L(L(4) + 378); node && (succ = L(node)); node = succ)
		if (nameIs(node, name))
			return node;
	return 0;
}

static ULONG dos(struct mirror *m, LONG lvo, ULONG d1, ULONG d2, ULONG d3) {
	ULONG pp[PP_SIZE / 4];
	if (!dosBase)
		dosBase = findLibrary("dos.library");
	if (!dosBase)
		return 0;
	memset(pp, 0, sizeof pp);
	pp[PP_CODE / 4] = dosBase;
	pp[PP_OFFSET / 4] = (ULONG) lvo;
	pp[PP_REGS / 4 + 1] = d1;
	pp[PP_REGS / 4 + 2] = d2;
	pp[PP_REGS / 4 + 3] = d3;
	pp[PP_REGS / 4 + 14] = dosBase;
	if (run68K(m, (ULONG) pp) != PPERR_SUCCESS)
		return 0;
	return pp[PP_REGS / 4];
}

static void setAmigaByte(ULONG address, ULONG value) {
	UBYTE *p = uni_resolve(address);
	if (p)
		*p = value;
}

static ULONG amigaStrlen(ULONG s) {
	ULONG n = 0;
	if (inCard(s, 1)) {
		ULONG max = memStart + memSize - s;
		const char *p = (const char *) s;
		while (n < max && p[n])
			n++;
		return n;
	}
	while (amigaByte(s + n))
		n++;
	return n;
}

static void amigaCopy(ULONG to, ULONG from, ULONG n) {
	ULONG i;
	if (inCard(to, n) && inCard(from, n)) {
		memmove((APTR) to, (APTR) from, n);
		return;
	}
	if (to > from && to < from + n)
		for (i = n; i-- > 0; )
			setAmigaByte(to + i, amigaByte(from + i));
	else
		for (i = 0; i < n; i++)
			setAmigaByte(to + i, amigaByte(from + i));
}

/* printf's arguments: r3-r10 after the fixed ones, then the stack; or a
 * vbcc va_list {int gpr, fpr; char *regbase, *membase}. */
struct pupArgs {
	int gpr;
	ULONG regs[8];
	ULONG regbase;		/* va_list: r3-r10 saved there */
	ULONG mem;
};

static ULONG nextArg(struct pupArgs *a) {
	if (a->gpr < 8) {
		a->gpr++;
		return a->regbase ? L(a->regbase + 4 * (a->gpr - 1)) : a->regs[a->gpr - 1];
	}
	a->mem += 4;
	return L(a->mem - 4);
}

static void argsFromCall(struct pupArgs *a, struct pupCall *c, int fixed) {
	memcpy(a->regs, c->r, sizeof a->regs);
	a->gpr = fixed;
	a->regbase = 0;
	a->mem = c->sp + 8;
}

static void argsFromVaList(struct pupArgs *a, ULONG vl) {
	a->gpr = L(vl);
	a->regbase = L(vl + 8);
	a->mem = L(vl + 12);
}

/* C's printf formats (all arguments 32 bits; no floating point):
 * flags - 0 + space, width and precision (or *), h l ll, and
 * d i u x X o c s p %. Returns the length; out gets size - 1 at most. */
static int pupFormat(char *out, int size, ULONG fmt, struct pupArgs *a) {
	int n = 0;
	char ch;
#define PUT(x) do { if (n < size - 1) out[n] = (x); n++; } while (0)
	while ((ch = amigaByte(fmt++))) {
		int left = 0, zero = 0, plus = 0, space = 0, width = 0, prec = -1, longlong = 0, len, i;
		char digits[24], *d;
		ULONG v;
		unsigned long long u;
		const char *prefix = "";
		if (ch != '%') {
			PUT(ch);
			continue;
		}
		for (;;) {
			ch = amigaByte(fmt++);
			if (ch == '-') left = 1;
			else if (ch == '0') zero = 1;
			else if (ch == '+') plus = 1;
			else if (ch == ' ') space = 1;
			else if (ch == '#') ;
			else break;
		}
		if (ch == '*') {
			width = (LONG) nextArg(a);
			if (width < 0) {
				left = 1;
				width = -width;
			}
			ch = amigaByte(fmt++);
		} else {
			while (ch >= '0' && ch <= '9') {
				width = width * 10 + ch - '0';
				ch = amigaByte(fmt++);
			}
		}
		if (ch == '.') {
			prec = 0;
			ch = amigaByte(fmt++);
			if (ch == '*') {
				prec = (LONG) nextArg(a);
				ch = amigaByte(fmt++);
			} else {
				while (ch >= '0' && ch <= '9') {
					prec = prec * 10 + ch - '0';
					ch = amigaByte(fmt++);
				}
			}
		}
		while (ch == 'l' || ch == 'h' || ch == 'L' || ch == 'z') {
			if (ch == 'l' && amigaByte(fmt) == 'l') {
				longlong = 1;
				fmt++;
			}
			ch = amigaByte(fmt++);
		}
		if (!ch)
			break;
		d = digits + sizeof digits;
		*--d = 0;
		switch (ch) {
		case '%':
			PUT('%');
			continue;
		case 'c':
			digits[0] = nextArg(a);
			digits[1] = 0;
			d = digits;
			len = 1;
			goto pad;
		case 's': {
			ULONG s = nextArg(a);
			len = s ? amigaStrlen(s) : 6;
			if (prec >= 0 && len > prec)
				len = prec;
			if (!left)
				for (i = len; i < width; i++)
					PUT(' ');
			for (i = 0; i < len; i++)
				PUT(s ? amigaByte(s + i) : "(null)"[i]);
			if (left)
				for (i = len; i < width; i++)
					PUT(' ');
			continue;
		}
		case 'd': case 'i':
			if (longlong) {
				ULONG hi = nextArg(a);
				long long sv = (long long) (((unsigned long long) hi << 32) | nextArg(a));
				u = sv < 0 ? -(unsigned long long) sv : (unsigned long long) sv;
				prefix = sv < 0 ? "-" : plus ? "+" : space ? " " : "";
			} else {
				LONG sv = (LONG) nextArg(a);
				u = sv < 0 ? -(long long) sv : sv;
				prefix = sv < 0 ? "-" : plus ? "+" : space ? " " : "";
			}
			do { *--d = '0' + u % 10; u /= 10; } while (u);
			break;
		case 'u': case 'x': case 'X': case 'o': case 'p': {
			int radix = ch == 'u' ? 10 : ch == 'o' ? 8 : 16;
			const char *hex = ch == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
			if (longlong) {
				ULONG hi = nextArg(a);
				u = ((unsigned long long) hi << 32) | nextArg(a);
			} else {
				u = nextArg(a);
			}
			if (ch == 'p')
				prefix = "0x";
			do { *--d = hex[u % radix]; u /= radix; } while (u);
			break;
		}
		default:
			PUT('%');
			PUT(ch);
			continue;
		}
		len = digits + sizeof digits - 1 - d;
		if (prec >= 0) {
			zero = 0;
			while (len < prec && d > digits) {
				*--d = '0';
				len++;
			}
		}
	pad:
		{
			int total = len + strlen(prefix);
			if (!left && !zero)
				for (i = total; i < width; i++)
					PUT(' ');
			for (i = 0; prefix[i]; i++)
				PUT(prefix[i]);
			if (!left && zero)
				for (i = total; i < width; i++)
					PUT('0');
			for (i = 0; i < len; i++)
				PUT(d[i]);
			if (left)
				for (i = total; i < width; i++)
					PUT(' ');
		}
	}
	if (size > 0)
		out[n < size ? n : size - 1] = 0;
	return n;
#undef PUT
}

/* Output through dos.library Write: the text is on this stack (card memory). */
static int printTo(struct mirror *m, ULONG fh, ULONG fmt, struct pupArgs *a) {
	char text[1024];
	int n = pupFormat(text, sizeof text, fmt, a);
	if (n > (int) sizeof text - 1)
		n = sizeof text - 1;
	if (!fh)
		fh = dos(m, -60, 0, 0, 0);	/* Output() */
	if (fh && n > 0)
		dos(m, -48, fh, (ULONG) text, n);	/* Write() */
	return n;
}

static int printToBuffer(ULONG buffer, ULONG fmt, struct pupArgs *a) {
	char text[2048];
	int n = pupFormat(text, sizeof text, fmt, a), copy = n < (int) sizeof text - 1 ? n : (int) sizeof text - 1;
	amigaCopy(buffer, (ULONG) text, copy);
	setAmigaByte(buffer + copy, 0);
	return n;
}

static int printToLog(ULONG fmt, struct pupArgs *a) {
	char text[512];
	int n = pupFormat(text, sizeof text, fmt, a);
	logLine("PPC: %s", (ULONG) text);
	return n;
}

/* ---- The functions ------------------------------------------------------ */

static unsigned long long pUnknown(struct mirror *m, struct pupCall *c) {
	static ULONG reported[32];
	int i;
	for (i = 0; i < 32 && reported[i]; i++)
		if (reported[i] == c->r11)
			return 0;
	if (i < 32)
		reported[i] = c->r11;
	{
		char name[64];
		amigaString(name, c->r11, sizeof name);
		logLine("%s: %s called: not a PowerUP function ppcnative knows (returns 0)", (ULONG) m->name, (ULONG) name);
	}
	return 0;
}

/* Memory: card memory (AllocVecPPC), 32-byte aligned */
static unsigned long long pAllocMem(struct mirror *m, struct pupCall *c) {
	return R(fAllocVecPPC(m, A(0), A(1), 32, 0, 0));
}

static unsigned long long pFreeMem(struct mirror *m, struct pupCall *c) {
	fFreeVecPPC(m, A(0), 0, 0, 0, 0);
	return 0;
}

static unsigned long long pCreatePool(struct mirror *m, struct pupCall *c) {
	return R(fCreatePoolPPC(m, A(0), A(1), A(2), 0, 0));
}

static unsigned long long pDeletePool(struct mirror *m, struct pupCall *c) {
	return R(fDeletePoolPPC(m, A(0), 0, 0, 0, 0));
}

static unsigned long long pAllocPooled(struct mirror *m, struct pupCall *c) {
	return R(fAllocPooledPPC(m, A(0), A(1), 0, 0, 0));
}

static unsigned long long pFreePooled(struct mirror *m, struct pupCall *c) {
	return R(fFreePooledPPC(m, A(0), A(1), A(2), 0, 0));
}

/* The pools keep each block's size: FreeVecPooled is FreePooled. */
static unsigned long long pFreeVecPooled(struct mirror *m, struct pupCall *c) {
	return R(fFreePooledPPC(m, A(0), A(1), 0, 0, 0));
}

/* 68k calls: struct Caos {offset/function, 6 cache fields, d0-d7, a0-a6} */
static unsigned long long callCaos(struct mirror *m, struct pupCall *c, int function) {
	ULONG caos = A(0), pp[PP_SIZE / 4];
	int i;
	static int asyncReported;
	memset(pp, 0, sizeof pp);
	for (i = 0; i < 15; i++)
		pp[PP_REGS / 4 + i] = L(caos + 28 + 4 * i);
	if (function) {
		pp[PP_CODE / 4] = L(caos);
	} else {
		pp[PP_CODE / 4] = pp[PP_REGS / 4 + 14];	/* a6 */
		pp[PP_OFFSET / 4] = L(caos);
		if (!pp[PP_CODE / 4] || !pp[PP_OFFSET / 4]) {
			logLine("%s: PPCCallOS without a library base or offset", (ULONG) m->name);
			return 0;
		}
	}
	if ((L(caos + 4) & 0x10000) && !asyncReported) {
		asyncReported = 1;
		logLine("%s: PPCCallOS/PPCCallM68k with IF_ASYNC: done synchronously", (ULONG) m->name);
	}
	if (run68K(m, (ULONG) pp) != PPERR_SUCCESS)
		return 0;
	return R(pp[PP_REGS / 4]);
}

static unsigned long long pCallOS(struct mirror *m, struct pupCall *c) {
	return callCaos(m, c, 0);
}

static unsigned long long pCallM68k(struct mirror *m, struct pupCall *c) {
	return callCaos(m, c, 1);
}

/* dos.library */
static unsigned long long pOpen(struct mirror *m, struct pupCall *c) {
	return R(dos(m, -30, A(0), A(1), 0));
}

static unsigned long long pClose(struct mirror *m, struct pupCall *c) {
	return R(dos(m, -36, A(0), 0, 0));
}

static unsigned long long pRead(struct mirror *m, struct pupCall *c) {
	return R(dos(m, -42, A(0), A(1), A(2)));
}

static unsigned long long pWrite(struct mirror *m, struct pupCall *c) {
	return R(dos(m, -48, A(0), A(1), A(2)));
}

static unsigned long long pSeek(struct mirror *m, struct pupCall *c) {
	return R(dos(m, -66, A(0), A(1), A(2)));
}

static unsigned long long pInput(struct mirror *m, struct pupCall *c) {
	return R(dos(m, -54, 0, 0, 0));
}

static unsigned long long pOutput(struct mirror *m, struct pupCall *c) {
	return R(dos(m, -60, 0, 0, 0));
}

/* Printing */
static unsigned long long pPrintf(struct mirror *m, struct pupCall *c) {
	struct pupArgs a;
	argsFromCall(&a, c, 1);
	return R(printTo(m, 0, A(0), &a));
}

static unsigned long long pFprintf(struct mirror *m, struct pupCall *c) {
	struct pupArgs a;
	argsFromCall(&a, c, 2);
	return R(printTo(m, A(0), A(1), &a));
}

static unsigned long long pSprintf(struct mirror *m, struct pupCall *c) {
	struct pupArgs a;
	argsFromCall(&a, c, 2);
	return R(printToBuffer(A(0), A(1), &a));
}

static unsigned long long pKprintf(struct mirror *m, struct pupCall *c) {
	struct pupArgs a;
	argsFromCall(&a, c, 1);
	return R(printToLog(A(0), &a));
}

static unsigned long long pVprintf(struct mirror *m, struct pupCall *c) {
	struct pupArgs a;
	argsFromVaList(&a, A(1));
	return R(printTo(m, 0, A(0), &a));
}

static unsigned long long pVfprintf(struct mirror *m, struct pupCall *c) {
	struct pupArgs a;
	argsFromVaList(&a, A(2));
	return R(printTo(m, A(0), A(1), &a));
}

static unsigned long long pVsprintf(struct mirror *m, struct pupCall *c) {
	struct pupArgs a;
	argsFromVaList(&a, A(2));
	return R(printToBuffer(A(0), A(1), &a));
}

static unsigned long long pVkprintf(struct mirror *m, struct pupCall *c) {
	struct pupArgs a;
	argsFromVaList(&a, A(1));
	return R(printToLog(A(0), &a));
}

/* Signals: the WarpOS ones (the TaskPPC's exec fields; Ctrl-C..F from
 * the 68k task) */
static unsigned long long pAllocSignal(struct mirror *m, struct pupCall *c) {
	return R(fAllocSignalPPC(m, A(0), 0, 0, 0, 0));
}

static unsigned long long pFreeSignal(struct mirror *m, struct pupCall *c) {
	return R(fFreeSignalPPC(m, A(0), 0, 0, 0, 0));
}

static unsigned long long pSetSignal(struct mirror *m, struct pupCall *c) {
	return R(fSetSignalPPC(m, A(0), A(1), 0, 0, 0));
}

static unsigned long long pSignal(struct mirror *m, struct pupCall *c) {
	return R(fSignalPPC(m, A(0), A(1), 0, 0, 0));
}

static unsigned long long pWait(struct mirror *m, struct pupCall *c) {
	return R(fWaitPPC(m, A(0), 0, 0, 0, 0));
}

/* Tasks */
#define PPCTASKTAG_ELFOBJECT	0x80020001
#define PPCTASKTAG_NAME		0x80020002
#define PPCTASKTAG_ARG1		0x80020003
#define PPCTASKTAG_STACKSIZE	0x8002000d
#define PPCTASKTAG_PRIORITY	0x8002000e
#define PPCTASKTAG_INPUTHANDLE	0x8002000f
#define PPCTASKTAG_OUTPUTHANDLE	0x80020010
#define PPCTASKTAG_ERRORHANDLE	0x80020011
#define PPCTASKTAG_STARTUP_MSG	0x80020015
#define PPCTASKTAG_STARTUP_MSGDATA	0x80020016
#define PPCTASKTAG_STARTUP_MSGLENGTH	0x80020017
#define PPCTASKTAG_STARTUP_MSGID	0x80020018
#define PPCTASKINFOTAG(n)	(0x80021000 + (n))
#define PPCTASKTAG_MSGPORT	0x80020014
static ULONG taskPort(struct mirror *t);
static ULONG messageAttr(ULONG msg, ULONG attr);
static struct pupMsg *msgAt(ULONG msg);

static unsigned long long pFindTask(struct mirror *m, struct pupCall *c) {
	return R(fFindTaskPPC(m, A(0), 0, 0, 0, 0));
}

static ULONG taskAttr(struct mirror *m, ULONG tag) {
	static ULONG reported[16];
	int i;
	switch (tag) {
	case PPCTASKTAG_NAME:
	case PPCTASKINFOTAG(1):
		return L(m->taskPPC + 10);
	case PPCTASKTAG_STACKSIZE:
	case PPCTASKINFOTAG(4):
		return m->stackHigh - m->stackLow;
	case PPCTASKTAG_PRIORITY:
	case PPCTASKINFOTAG(2):
		return 0;
	case PPCTASKINFOTAG(6):		/* TASK */
		return m->taskPPC;
	case PPCTASKINFOTAG(9):		/* SIGALLOC */
		return L(m->taskPPC + 18);
	case PPCTASKINFOTAG(10):	/* SIGWAIT */
		return L(m->taskPPC + 22);
	case PPCTASKINFOTAG(11):	/* SIGRECVD */
		return L(m->taskPPC + 26);
	case PPCTASKTAG_INPUTHANDLE:
	case PPCTASKINFOTAG(13):
		return dos(m, -54, 0, 0, 0);
	case PPCTASKTAG_OUTPUTHANDLE:
	case PPCTASKTAG_ERRORHANDLE:
	case PPCTASKINFOTAG(14):
	case PPCTASKINFOTAG(15):
		return dos(m, -60, 0, 0, 0);
	case PPCTASKTAG_STARTUP_MSG:	/* 0 when started by PPCRunObject */
	case PPCTASKINFOTAG(0x14):
		return m->startMsg;
	case PPCTASKTAG_STARTUP_MSGDATA:
	case PPCTASKINFOTAG(0x15):
		return messageAttr(m->startMsg, PPCMSGTAG_DATA);
	case PPCTASKTAG_STARTUP_MSGLENGTH:
	case PPCTASKINFOTAG(0x16):
		return messageAttr(m->startMsg, PPCMSGTAG_DATALENGTH);
	case PPCTASKTAG_STARTUP_MSGID:
	case PPCTASKINFOTAG(0x17):
		return messageAttr(m->startMsg, PPCMSGTAG_MSGID);
	case PPCTASKTAG_MSGPORT:
	case PPCTASKINFOTAG(0x13):
		return taskPort(m);
	}
	for (i = 0; i < 16 && reported[i]; i++)
		if (reported[i] == tag)
			return 0;
	if (i < 16)
		reported[i] = tag;
	logLine("%s: PPCGetTaskAttr($%08lx): not supported yet (0)", (ULONG) m->name, tag);
	return 0;
}

static unsigned long long pGetTaskAttr(struct mirror *m, struct pupCall *c) {
	return R(taskAttr(m, A(0)));
}

static unsigned long long pSetTaskAttr(struct mirror *m, struct pupCall *c) {
	if (A(0) != PPCTASKTAG_PRIORITY && A(0) != PPCTASKINFOTAG(2))
		logLine("%s: PPCSetTaskAttr($%08lx, $%08lx): ignored", (ULONG) m->name, A(0), A(1));
	return 0;
}

/* PPCCreateTask(object, tags): like CreateTaskPPC, a 68k helper process. */
/* From PPC code (AmigaAMP's engine): (object, code, tags); object 0 is the
 * caller's own, the task runs "code". With an object and no code, as from
 * 68k code: its entry. */
static unsigned long long pCreateTask(struct mirror *m, struct pupCall *c) {
	struct pupObject *o = A(0) ? pupObjectAt(A(0)) : NULL;
	ULONG entry = A(1), tags = A(2), regs[8], item, name, tag, state;
	char text[48];
	int i;
	if (o && !(A(1) >= o->textStart && A(1) < o->textStart + o->textSize)) {
		/* (object, tags), as from 68k code */
		entry = o->entry;
		tags = A(1);
	}
	if (!entry) {
		logLine("%s: PPCCreateTask($%08lx, $%08lx, $%08lx): no object and no code", (ULONG) m->name, A(0), A(1), A(2));
		return 0;
	}
	state = tags;
	for (i = 0; i < 8; i++) {
		item = findTag(PPCTASKTAG_ARG1 + i, tags);
		regs[i] = item ? L(item + 4) : 0;
	}
	while ((item = nextTag(&state))) {
		tag = L(item);
		if ((tag >= PPCTASKTAG_INPUTHANDLE && tag <= PPCTASKTAG_ERRORHANDLE) ||
		    (tag >= PPCTASKTAG_STARTUP_MSG && tag <= 0x8002001b && tag != PPCTASKTAG_STARTUP_MSG &&
		     tag != PPCTASKTAG_STARTUP_MSGDATA && tag != PPCTASKTAG_STARTUP_MSGLENGTH &&
		     tag != PPCTASKTAG_STARTUP_MSGID))
			logLine("%s: PPCCreateTask: tag $%08lx is not supported yet", (ULONG) m->name, tag);
	}
	item = findTag(PPCTASKTAG_NAME, tags);
	name = item ? L(item + 4) : 0;
	if (name)
		amigaString(text, name, sizeof text);
	else
		strcpy(text, "PowerUP task");
	item = findTag(PPCTASKTAG_PRIORITY, tags);
	{
		ULONG pri = item ? L(item + 4) : 0, stack;
		item = findTag(PPCTASKTAG_STACKSIZE, tags);
		stack = item ? L(item + 4) : 0;
		ULONG msg = 0;
		if ((item = findTag(PPCTASKTAG_STARTUP_MSG, tags)) && (msg = L(item + 4)) && msgAt(msg)) {
			struct pupMsg *g = msgAt(msg);
			if ((item = findTag(PPCTASKTAG_STARTUP_MSGDATA, tags))) g->data = L(item + 4);
			if ((item = findTag(PPCTASKTAG_STARTUP_MSGLENGTH, tags))) g->length = L(item + 4);
			if ((item = findTag(PPCTASKTAG_STARTUP_MSGID, tags))) g->id = L(item + 4);
			g->type = NT_MESSAGE_;
		}
		return R(startTask(m, entry, 0, regs, text, pri, stack, "PPCCreateTask", msg));
	}
}

static unsigned long long pFinishTask(struct mirror *m, struct pupCall *c) {
	if (m->active)
		ppcn_enter_exit(m->active->hostSP);
	return 0;
}

static unsigned long long pGetAttr(struct mirror *m, struct pupCall *c) {
	switch (A(0)) {
	case PPCINFOTAG_CPU:		return R(ppcn_info(PPCN_INFO_PUP_CPU));
	case PPCINFOTAG_CPUCOUNT:	return R(ppcn_info(PPCN_INFO_CPU_COUNT));
	case PPCINFOTAG_CPUCLOCK:	return R(ppcn_info(PPCN_INFO_CPU_CLOCK));
	case PPCINFOTAG_CPUREV:		return R(ppcn_info(PPCN_INFO_CPU_REVISION));
	case PPCINFOTAG_CPUBUSCLOCK:	return R(ppcn_info(PPCN_INFO_BUS_CLOCK));
	}
	logLine("%s: PPCGetAttr($%08lx): not supported yet (0)", (ULONG) m->name, A(0));
	return 0;
}

/* Lists and tags: the WarpOS ones */
static unsigned long long pInsert(struct mirror *m, struct pupCall *c) { return R(insertNode(A(0), A(1), A(2))); }
static unsigned long long pAddHead(struct mirror *m, struct pupCall *c) { return R(addHead(A(0), A(1))); }
static unsigned long long pAddTail(struct mirror *m, struct pupCall *c) { return R(addTail(A(0), A(1))); }
static unsigned long long pRemove(struct mirror *m, struct pupCall *c) { return R(removeNode(A(0))); }
static unsigned long long pRemHead(struct mirror *m, struct pupCall *c) { return R(remHead(A(0))); }
static unsigned long long pRemTail(struct mirror *m, struct pupCall *c) { return R(remTail(A(0))); }
static unsigned long long pEnqueue(struct mirror *m, struct pupCall *c) { return R(enqueue(A(0), A(1))); }
static unsigned long long pFindName(struct mirror *m, struct pupCall *c) { return R(findName(A(0), A(1))); }
static unsigned long long pNewList(struct mirror *m, struct pupCall *c) { return R(newList(A(0))); }
static unsigned long long pFindTagItem(struct mirror *m, struct pupCall *c) { return R(findTag(A(0), A(1))); }
static unsigned long long pGetTagData(struct mirror *m, struct pupCall *c) {
	return R(fGetTagDataPPC(m, A(0), A(1), A(2), 0, 0));
}
static unsigned long long pNextTagItem(struct mirror *m, struct pupCall *c) {
	return R(fNextTagItemPPC(m, A(0), 0, 0, 0, 0));
}

/* The same memory for both CPUs, and engine B reads code as data: the
 * caches need nothing. */
static unsigned long long pNothing(struct mirror *m, struct pupCall *c) {
	return 0;
}

static unsigned long long pReadByte(struct mirror *m, struct pupCall *c) { return R(amigaByte(A(0))); }
static unsigned long long pReadWord(struct mirror *m, struct pupCall *c) {
	return R(amigaByte(A(0)) << 8 | amigaByte(A(0) + 1));
}
static unsigned long long pReadLong(struct mirror *m, struct pupCall *c) { return R(L(A(0))); }
static unsigned long long pWriteByte(struct mirror *m, struct pupCall *c) {
	setAmigaByte(A(0), A(1));
	return 0;
}
static unsigned long long pWriteWord(struct mirror *m, struct pupCall *c) {
	setAmigaByte(A(0), A(1) >> 8);
	setAmigaByte(A(0) + 1, A(1));
	return 0;
}
static unsigned long long pWriteLong(struct mirror *m, struct pupCall *c) {
	S(A(0), A(1));
	return 0;
}

static unsigned long long pVersion(struct mirror *m, struct pupCall *c) { return R(46); }
static unsigned long long pRevision(struct mirror *m, struct pupCall *c) { return R(30); }

/* C library functions ppc.library exports */
static unsigned long long pMemcpy(struct mirror *m, struct pupCall *c) {
	amigaCopy(A(0), A(1), A(2));
	return R(A(0));
}

static unsigned long long pStrlen(struct mirror *m, struct pupCall *c) {
	return R(amigaStrlen(A(0)));
}

static unsigned long long pStrcpy(struct mirror *m, struct pupCall *c) {
	amigaCopy(A(0), A(1), amigaStrlen(A(1)) + 1);
	return R(A(0));
}

static unsigned long long pStrcmp(struct mirror *m, struct pupCall *c) {
	ULONG a = A(0), b = A(1);
	UBYTE ca, cb;
	do {
		ca = amigaByte(a++);
		cb = amigaByte(b++);
	} while (ca && ca == cb);
	return R((LONG) ca - (LONG) cb);
}

/* 64-bit arithmetic: long long arguments in r3:r4, r5:r6, the result in
 * r3:r4 (SysV); a shift count after the first one in r5. */
#define LL(i) ((long long) (((unsigned long long) A(i) << 32) | A((i) + 1)))
#define ULL(i) (((unsigned long long) A(i) << 32) | A((i) + 1))

static unsigned long long pAdd64(struct mirror *m, struct pupCall *c) { return ULL(0) + ULL(2); }
static unsigned long long pSub64(struct mirror *m, struct pupCall *c) { return ULL(0) - ULL(2); }
static unsigned long long pNeg64(struct mirror *m, struct pupCall *c) { return -ULL(0); }
static unsigned long long pAnd64(struct mirror *m, struct pupCall *c) { return ULL(0) & ULL(2); }
static unsigned long long pOr64(struct mirror *m, struct pupCall *c) { return ULL(0) | ULL(2); }
static unsigned long long pXor64(struct mirror *m, struct pupCall *c) { return ULL(0) ^ ULL(2); }
static unsigned long long pMul64(struct mirror *m, struct pupCall *c) { return ULL(0) * ULL(2); }
static unsigned long long pDivs64(struct mirror *m, struct pupCall *c) {
	return LL(2) ? (unsigned long long) (LL(0) / LL(2)) : 0;
}
static unsigned long long pDivu64(struct mirror *m, struct pupCall *c) { return ULL(2) ? ULL(0) / ULL(2) : 0; }
static unsigned long long pMods64(struct mirror *m, struct pupCall *c) {
	return LL(2) ? (unsigned long long) (LL(0) % LL(2)) : 0;
}
static unsigned long long pModu64(struct mirror *m, struct pupCall *c) { return ULL(2) ? ULL(0) % ULL(2) : 0; }
static unsigned long long pLsl64(struct mirror *m, struct pupCall *c) { return A(2) >= 64 ? 0 : ULL(0) << A(2); }
static unsigned long long pLsr64(struct mirror *m, struct pupCall *c) { return A(2) >= 64 ? 0 : ULL(0) >> A(2); }
static unsigned long long pAsr64(struct mirror *m, struct pupCall *c) {
	return (unsigned long long) (LL(0) >> (A(2) >= 64 ? 63 : A(2)));
}
static unsigned long long pCmp64(struct mirror *m, struct pupCall *c) {	/* __cmpdi2: 0, 1, 2 */
	return R(LL(0) < LL(2) ? 0 : LL(0) > LL(2) ? 2 : 1);
}
static unsigned long long pUcmp64(struct mirror *m, struct pupCall *c) {
	return R(ULL(0) < ULL(2) ? 0 : ULL(0) > ULL(2) ? 2 : 1);
}
/* floating point: f1 in, f1 out (fOut) */
static unsigned long long pFixdfdi(struct mirror *m, struct pupCall *c) { return (unsigned long long) (long long) c->f1; }
static unsigned long long pFixunsdfdi(struct mirror *m, struct pupCall *c) {
	return c->f1 <= 0 ? 0 : (unsigned long long) c->f1;
}
static unsigned long long pFloatdidf(struct mirror *m, struct pupCall *c) {
	c->fOut = (double) LL(0);
	return 0;
}
static unsigned long long pFloatdisf(struct mirror *m, struct pupCall *c) {
	c->fOut = (float) LL(0);
	return 0;
}
static unsigned long long pFloatunsdidf(struct mirror *m, struct pupCall *c) {
	c->fOut = (double) ULL(0);
	return 0;
}
static unsigned long long pCopysign(struct mirror *m, struct pupCall *c) {
	c->fOut = __builtin_copysign(c->f1, c->f2);
	return 0;
}

/* ---- Ports, messages, port lists ------------------------------------- */

/* Host memory, opaque to the programs. A port belongs to the task that
 * created it (a PPC task, or a 68k task through the 68k ppc.library) and
 * signals it when a message arrives; 68k tasks wait in the 68k library
 * (PUP_PORTSIGNAL, PUP_PORTLISTPOLL). All under wos.c's lock. */
static struct pupPort *portAt(ULONG port) {
	struct pupPort *p = (struct pupPort *) port;
	return p && !((ULONG) p & 3) && TypeOfMem(p) && p->magic == PORT_MAGIC ? p : NULL;
}

static struct pupMsg *msgAt(ULONG msg) {
	struct pupMsg *g = (struct pupMsg *) msg;
	return g && !((ULONG) g & 3) && TypeOfMem(g) && g->magic == MSG_MAGIC ? g : NULL;
}

static struct pupPortList *listAt(ULONG list) {
	struct pupPortList *l = (struct pupPortList *) list;
	return l && !((ULONG) l & 3) && TypeOfMem(l) && l->magic == LIST_MAGIC ? l : NULL;
}

static ULONG portMask(struct pupPort *p) {
	return p->signal >= 0 ? 1UL << p->signal : 0;
}

/* Under lock */
static void portSignal(struct pupPort *p) {
	if (p->taskPPC)
		signalTaskPPC(p->taskPPC, portMask(p));
	else if (p->task68k && uni_signal)
		uni_signal(p->task68k, portMask(p));
}

static void putError(ULONG tags, ULONG tag, ULONG error) {
	ULONG item = findTag(tag, tags);
	if (item && L(item + 4))
		S(L(item + 4), error);
}

/* owner: taskPPC or task68k, with its signal for the port */
static ULONG createPort(ULONG tags, ULONG taskPPC, ULONG task68k, LONG signal) {
	struct pupPort *p, *q;
	ULONG item = findTag(PPCPORTTAG_NAME, tags), error = 0;

	p = AllocVec(sizeof *p, MEMF_PUBLIC | MEMF_CLEAR);
	if (!p) {
		putError(tags, PPCPORTTAG_ERROR, 1);	/* PPCPORTERROR_MEMORY */
		return 0;
	}
	p->magic = PORT_MAGIC;
	p->taskPPC = taskPPC;
	p->task68k = task68k;
	p->signal = signal;
	if (item && L(item + 4)) {
		amigaString(p->name, L(item + 4), sizeof p->name);
		ObtainSemaphore(&lock);
		for (q = publicPorts; q; q = q->next)
			if (!strcmp(q->name, p->name))
				error = 3;			/* PPCPORTERROR_PORTEXISTS */
		if (!error) {
			p->public = 1;
			p->next = publicPorts;
			publicPorts = p;
		}
		ReleaseSemaphore(&lock);
	}
	putError(tags, PPCPORTTAG_ERROR, error);
	if (error) {
		p->magic = 0;
		FreeVec(p);
		return 0;
	}
	return (ULONG) p;
}

/* The port's signal number + 1 for the 68k side to free (0: none, or
 * the port could not be deleted: messages are waiting or it is obtained) */
static ULONG deletePort(struct mirror *m, ULONG port, int *ok) {
	struct pupPort *p = portAt(port), **link;
	ULONG result = 0;
	*ok = 0;
	if (!p)
		return 0;
	ObtainSemaphore(&lock);
	if (p->head || p->users) {
		ReleaseSemaphore(&lock);
		return 0;
	}
	for (link = &publicPorts; *link; link = &(*link)->next)
		if (*link == p) {
			*link = p->next;
			break;
		}
	p->magic = 0;
	ReleaseSemaphore(&lock);
	if (p->task68k && p->signal >= 0)
		result = p->signal + 1;
	else if (p->taskPPC && p->signal >= 0 && m && m->taskPPC == p->taskPPC)
		fFreeSignalPPC(m, p->signal, 0, 0, 0, 0);
	FreeVec(p);
	*ok = 1;
	return result;
}

static ULONG obtainPort(ULONG tags) {
	ULONG item = findTag(PPCPORTTAG_NAME, tags);
	struct pupPort *q;
	char name[64];
	if (!item || !L(item + 4)) {
		putError(tags, PPCPORTTAG_ERROR, 4);
		return 0;
	}
	amigaString(name, L(item + 4), sizeof name);
	ObtainSemaphore(&lock);
	for (q = publicPorts; q; q = q->next)
		if (!strcmp(q->name, name)) {
			q->users++;
			break;
		}
	ReleaseSemaphore(&lock);
	putError(tags, PPCPORTTAG_ERROR, q ? 0 : 4);	/* PPCPORTERROR_NOTFOUND */
	return (ULONG) q;
}

static ULONG releasePort(ULONG port) {
	struct pupPort *p = portAt(port);
	if (!p)
		return 0;
	ObtainSemaphore(&lock);
	if (p->users > 0)
		p->users--;
	ReleaseSemaphore(&lock);
	return 1;
}

static ULONG createMessage(ULONG replyPort, ULONG length) {
	struct pupMsg *g = AllocVec(sizeof *g, MEMF_PUBLIC | MEMF_CLEAR);
	if (!g)
		return 0;
	g->magic = MSG_MAGIC;
	g->replyPort = portAt(replyPort);
	g->type = NT_FREEMSG_;
	return (ULONG) g;
}

/* Takes a message off the port it is still queued at: programs reuse a
 * reply after PPCWaitPort without PPCGetMessage (AmigaAMP's engine), as
 * Exec allows. Under lock. */
static void unlinkMsg(struct pupMsg *g) {
	struct pupPort *p = g->at;
	struct pupMsg **link, *prev = NULL;
	if (!p)
		return;
	for (link = &p->head; *link; prev = *link, link = &(*link)->next)
		if (*link == g) {
			*link = g->next;
			if (p->tail == g)
				p->tail = prev;
			break;
		}
	g->next = NULL;
	g->at = NULL;
}

static void deleteMessage(ULONG msg) {
	struct pupMsg *g = msgAt(msg);
	if (!g)
		return;
	ObtainSemaphore(&lock);
	unlinkMsg(g);
	g->magic = 0;
	ReleaseSemaphore(&lock);
	FreeVec(g);
}

static ULONG messageAttr(ULONG msg, ULONG attr) {
	struct pupMsg *g = msgAt(msg);
	if (!g)
		return 0;
	switch (attr) {
	case PPCMSGTAG_DATA:		return g->data;
	case PPCMSGTAG_DATALENGTH:	return g->length;
	case PPCMSGTAG_MSGID:		return g->id;
	case PPCMSGTAG_MSGTYPE:		return g->type;
	}
	return 0;
}

/* Under lock */
static void enqueueMsg(struct pupPort *p, struct pupMsg *g) {
	g->next = NULL;
	g->at = p;
	if (p->tail)
		p->tail->next = g;
	else
		p->head = g;
	p->tail = g;
	portSignal(p);
}

static ULONG sendMessage(ULONG port, ULONG msg, ULONG data, ULONG length, ULONG id) {
	struct pupPort *p = portAt(port);
	struct pupMsg *g = msgAt(msg);
	if (!p || !g)
		return 0;
	ObtainSemaphore(&lock);
	unlinkMsg(g);
	g->data = data;
	g->length = length;
	g->id = id;
	g->type = NT_MESSAGE_;
	enqueueMsg(p, g);
	ReleaseSemaphore(&lock);
	return 1;
}

static ULONG getMessage(ULONG port) {
	struct pupPort *p = portAt(port);
	struct pupMsg *g;
	if (!p)
		return 0;
	ObtainSemaphore(&lock);
	g = p->head;
	if (g) {
		p->head = g->next;
		if (!p->head)
			p->tail = NULL;
		g->next = NULL;
		g->at = NULL;
	}
	ReleaseSemaphore(&lock);
	return (ULONG) g;
}

static ULONG replyMessage(ULONG msg) {
	struct pupMsg *g = msgAt(msg);
	if (!g)
		return 0;
	ObtainSemaphore(&lock);
	unlinkMsg(g);
	if (g->replyPort && portAt((ULONG) g->replyPort)) {
		g->type = NT_REPLYMSG_;
		enqueueMsg(g->replyPort, g);
	} else {
		g->type = NT_FREEMSG_;
	}
	ReleaseSemaphore(&lock);
	return 1;
}

/* The first message, left at the port; 0 if none */
static ULONG firstMessage(ULONG port) {
	struct pupPort *p = portAt(port);
	return p ? (ULONG) p->head : 0;
}

static ULONG createPortList(ULONG ports, ULONG signals) {
	struct pupPortList *l = AllocVec(sizeof *l, MEMF_PUBLIC | MEMF_CLEAR);
	int i = 0;
	ULONG port;
	if (!l)
		return 0;
	l->magic = LIST_MAGIC;
	l->extended = signals;
	if (ports)
		while (i < PORTLIST_MAX && (port = L(ports + 4 * i))) {
			l->ports[i] = portAt(port);
			i++;
		}
	return (ULONG) l;
}

static void deletePortList(ULONG list) {
	struct pupPortList *l = listAt(list);
	if (l) {
		l->magic = 0;
		FreeVec(l);
	}
}

static ULONG addPortList(ULONG list, ULONG port) {
	struct pupPortList *l = listAt(list);
	struct pupPort *p = portAt(port);
	int i;
	if (!l || !p)
		return 0;
	for (i = 0; i < PORTLIST_MAX; i++)
		if (!l->ports[i]) {
			l->ports[i] = p;
			return 1;
		}
	return 0;
}

static void remPortList(ULONG list, ULONG port) {
	struct pupPortList *l = listAt(list);
	int i;
	if (l)
		for (i = 0; i < PORTLIST_MAX; i++)
			if (l->ports[i] == (struct pupPort *) port)
				l->ports[i] = NULL;
}

static ULONG portListMask(ULONG list) {
	struct pupPortList *l = listAt(list);
	ULONG mask;
	int i;
	if (!l)
		return 0;
	mask = l->extended;
	for (i = 0; i < PORTLIST_MAX; i++)
		if (l->ports[i] && portAt((ULONG) l->ports[i]))
			mask |= portMask(l->ports[i]);
	return mask;
}

/* got: the signals a wait returned (0 before the first). A port with a
 * message; 0xffffffff when extended signals came (then RECEIVEDSIGNALS);
 * 0: wait again. */
static ULONG portListPoll(ULONG list, ULONG got) {
	struct pupPortList *l = listAt(list);
	int i;
	if (!l)
		return 0xffffffff;
	for (i = 0; i < PORTLIST_MAX; i++)
		if (l->ports[i] && portAt((ULONG) l->ports[i]) && l->ports[i]->head)
			return (ULONG) l->ports[i];
	if (got & l->extended) {
		l->received = got & l->extended;
		return 0xffffffff;
	}
	return 0;
}

static ULONG portListAttr(ULONG list, ULONG attr) {
	struct pupPortList *l = listAt(list);
	if (!l)
		return 0;
	if (attr == PPCPORTLISTTAG_EXTENDEDSIGNALS)
		return l->extended;
	if (attr == PPCPORTLISTTAG_RECEIVEDSIGNALS)
		return l->received;
	return 0;
}

static void setPortListAttr(ULONG list, ULONG attr, ULONG value) {
	struct pupPortList *l = listAt(list);
	if (!l)
		return;
	if (attr == PPCPORTLISTTAG_EXTENDEDSIGNALS)
		l->extended = value;
	else if (attr == PPCPORTLISTTAG_RECEIVEDSIGNALS)
		l->received = value;
}

/* The 68k side's operations */
ULONG pup_op(ULONG op, ULONG a, ULONG b, ULONG c, ULONG d, ULONG e) {
	int ok;
	ULONG result;
	switch (op) {
	case PPCN_OP_PUP_CREATEPORT:	return createPort(a, 0, b, (LONG) c);
	case PPCN_OP_PUP_DELETEPORT:
		result = deletePort(NULL, a, &ok);
		return ok ? (result ? result : 0x10000) : 0;	/* 0x10000: deleted, no signal */
	case PPCN_OP_PUP_OBTAINPORT:	return obtainPort(a);
	case PPCN_OP_PUP_RELEASEPORT:	return releasePort(a);
	case PPCN_OP_PUP_CREATEMESSAGE:	return createMessage(a, b);
	case PPCN_OP_PUP_DELETEMESSAGE:	deleteMessage(a); return 0;
	case PPCN_OP_PUP_GETMESSAGEATTR: return messageAttr(a, b);
	case PPCN_OP_PUP_GETMESSAGE:	return getMessage(a);
	case PPCN_OP_PUP_REPLYMESSAGE:	return replyMessage(a);
	case PPCN_OP_PUP_SENDMESSAGE:	return sendMessage(a, b, c, d, e);
	case PPCN_OP_PUP_WAITPORT:	return firstMessage(a);
	case PPCN_OP_PUP_PORTSIGNAL: {
		struct pupPort *p = portAt(a);
		return p ? portMask(p) : 0;
	}
	case PPCN_OP_PUP_CREATEPORTLIST: return createPortList(a, b);
	case PPCN_OP_PUP_DELETEPORTLIST: deletePortList(a); return 0;
	case PPCN_OP_PUP_ADDPORTLIST:	return addPortList(a, b);
	case PPCN_OP_PUP_REMPORTLIST:	remPortList(a, b); return 0;
	case PPCN_OP_PUP_PORTLISTMASK:	return portListMask(a);
	case PPCN_OP_PUP_PORTLISTPOLL:
		ObtainSemaphore(&lock);
		result = portListPoll(a, b);
		ReleaseSemaphore(&lock);
		return result;
	case PPCN_OP_PUP_GETPORTLISTATTR: return portListAttr(a, b);
	case PPCN_OP_PUP_SETPORTLISTATTR: setPortListAttr(a, b, c); return 0;
	case PPCN_OP_PUP_CREATETASK:	return pup_queueTask(a, b);
	case PPCN_OP_PUP_CHILDSTATE:	return pup_childState(a);
	case PPCN_OP_PUP_SIGNALTASK:
		ObtainSemaphore(&lock);
		if (mirrorOfTaskPPC(a))
			signalTaskPPC(a, b);
		ReleaseSemaphore(&lock);
		return 0;
	case PPCN_OP_PUP_FINDTASK:	return pup_findTask(a);
	case PPCN_OP_PUP_GETTASKATTRS:	return pup_taskAttrs(a, b);
	}
	return 0;
}

/* The PPC side */
static unsigned long long pCreatePort(struct mirror *m, struct pupCall *c) {
	LONG signal = (LONG) fAllocSignalPPC(m, (ULONG) -1, 0, 0, 0, 0);
	ULONG port;
	if (signal < 0) {
		putError(A(0), PPCPORTTAG_ERROR, 2);	/* PPCPORTERROR_SIGNAL */
		return 0;
	}
	port = createPort(A(0), m->taskPPC, 0, signal);
	if (!port)
		fFreeSignalPPC(m, signal, 0, 0, 0, 0);
	return R(port);
}

static unsigned long long pDeletePort(struct mirror *m, struct pupCall *c) {
	int ok;
	deletePort(m, A(0), &ok);
	return R(ok);
}

static unsigned long long pObtainPort(struct mirror *m, struct pupCall *c) { return R(obtainPort(A(0))); }
static unsigned long long pReleasePort(struct mirror *m, struct pupCall *c) { return R(releasePort(A(0))); }
static unsigned long long pCreateMessage(struct mirror *m, struct pupCall *c) { return R(createMessage(A(0), A(1))); }
static unsigned long long pDeleteMessage(struct mirror *m, struct pupCall *c) { deleteMessage(A(0)); return 0; }
static unsigned long long pGetMessageAttr(struct mirror *m, struct pupCall *c) { return R(messageAttr(A(0), A(1))); }
static unsigned long long pGetMessage(struct mirror *m, struct pupCall *c) { return R(getMessage(A(0))); }
static unsigned long long pReplyMessage(struct mirror *m, struct pupCall *c) { return R(replyMessage(A(0))); }
static unsigned long long pSendMessage(struct mirror *m, struct pupCall *c) {
	return R(sendMessage(A(0), A(1), A(2), A(3), A(4)));
}

static unsigned long long pWaitPort(struct mirror *m, struct pupCall *c) {
	struct pupPort *p = portAt(A(0));
	ULONG msg;
	if (!p)
		return 0;
	if (p->taskPPC != m->taskPPC)
		logLine("%s: PPCWaitPort($%08lx): the port belongs to another task", (ULONG) m->name, A(0));
	while (!(msg = firstMessage(A(0))))
		fWaitPPC(m, portMask(p), 0, 0, 0, 0);
	return R(msg);
}

static unsigned long long pCreatePortList(struct mirror *m, struct pupCall *c) { return R(createPortList(A(0), A(1))); }
static unsigned long long pDeletePortList(struct mirror *m, struct pupCall *c) { deletePortList(A(0)); return 0; }
static unsigned long long pAddPortList(struct mirror *m, struct pupCall *c) { return R(addPortList(A(0), A(1))); }
static unsigned long long pRemPortList(struct mirror *m, struct pupCall *c) { remPortList(A(0), A(1)); return 0; }
static unsigned long long pGetPortListAttr(struct mirror *m, struct pupCall *c) { return R(portListAttr(A(0), A(1))); }
static unsigned long long pSetPortListAttr(struct mirror *m, struct pupCall *c) {
	setPortListAttr(A(0), A(1), A(2));
	return 0;
}

static unsigned long long pWaitPortList(struct mirror *m, struct pupCall *c) {
	ULONG got = 0, port, mask = portListMask(A(0));
	for (;;) {
		ObtainSemaphore(&lock);
		port = portListPoll(A(0), got);
		ReleaseSemaphore(&lock);
		if (port == 0xffffffff)
			return 0;
		if (port)
			return R(port);
		got = fWaitPPC(m, mask, 0, 0, 0, 0);
	}
}

/* ---- Semaphores ----------------------------------------------------------- */

/* The WarpOS ones (SignalSemaphorePPC in card memory, exclusive; shared
 * ones are exclusive too), public when named. */
#define PPCSEMAPHORETAG_NAME	0x80025000
#define PPCSEMAPHORETAG_ERROR	0x80025001

static unsigned long long pCreateSemaphore(struct mirror *m, struct pupCall *c) {
	ULONG tags = A(0), item = findTag(PPCSEMAPHORETAG_NAME, tags), sem;
	sem = fAllocVecPPC(m, SSPPC_SIZE + 64, MEMF_PUBLIC | MEMF_CLEAR, 32, 0, 0);
	if (!sem) {
		putError(tags, PPCSEMAPHORETAG_ERROR, 1);
		return 0;
	}
	fInitSemaphorePPC(m, sem, 0, 0, 0, 0);
	if (item && L(item + 4)) {
		char name[64];
		amigaString(name, L(item + 4), sizeof name);
		strcpy((char *) sem + SSPPC_SIZE, name);
		S(sem + 10, sem + SSPPC_SIZE);
		ObtainSemaphore(&lock);
		if (!addPublic(pubSems, sem, 1)) {
			ReleaseSemaphore(&lock);
			putError(tags, PPCSEMAPHORETAG_ERROR, 2);	/* ALREDYEXISTS */
			fFreeVecPPC(m, sem, 0, 0, 0, 0);
			return 0;
		}
		ReleaseSemaphore(&lock);
	}
	putError(tags, PPCSEMAPHORETAG_ERROR, 0);
	return R(sem);
}

static unsigned long long pDeleteSemaphore(struct mirror *m, struct pupCall *c) {
	if (!A(0))
		return 0;
	ObtainSemaphore(&lock);
	remPublic(pubSems, A(0));
	ReleaseSemaphore(&lock);
	fFreeVecPPC(m, A(0), 0, 0, 0, 0);
	return R(1);
}

static unsigned long long pObtainSemaphore(struct mirror *m, struct pupCall *c) {
	fObtainSemaphorePPC(m, A(0), 0, 0, 0, 0);
	return 0;
}

static unsigned long long pAttemptSemaphore(struct mirror *m, struct pupCall *c) {
	return R(fAttemptSemaphorePPC(m, A(0), 0, 0, 0, 0) == ATTEMPT_SUCCESS);
}

static unsigned long long pReleaseSemaphore(struct mirror *m, struct pupCall *c) {
	fReleaseSemaphorePPC(m, A(0), 0, 0, 0, 0);
	return 0;
}

static ULONG semByName(ULONG name) {
	ULONG sem;
	ObtainSemaphore(&lock);
	sem = findPublic(pubSems, name);
	ReleaseSemaphore(&lock);
	return sem;
}

static unsigned long long pObtainSemaphoreByName(struct mirror *m, struct pupCall *c) {
	ULONG sem = semByName(A(0));
	if (sem)
		fObtainSemaphorePPC(m, sem, 0, 0, 0, 0);
	return R(sem);
}

/* (name, ULONG *result): the semaphore if obtained */
static unsigned long long pAttemptSemaphoreByName(struct mirror *m, struct pupCall *c) {
	ULONG sem = semByName(A(0)), error = 3;		/* NOTFOUND */
	if (sem)
		error = fAttemptSemaphorePPC(m, sem, 0, 0, 0, 0) == ATTEMPT_SUCCESS ? 0 : 4;	/* OBTAINED */
	if (A(1))
		S(A(1), error);
	return R(error ? 0 : sem);
}

/* ---- Timer objects -------------------------------------------------------- */

/* PPCTIMERTAG_CPU: start/stop with the time base. PPCTIMERTAG_50HZ: a job
 * that signals its task after so many 50 Hz ticks (the ticker process
 * below). PPCGetTimerObject writes 64-bit values (unsigned long long). */
#define PPCTIMERTAG_ERROR	0x80024000
#define PPCTIMERTAG_CPU		0x80024001
#define PPCTIMERTAG_50HZ	0x80024002
#define PPCTIMERTAG_SIGNALMASK	0x80024003
#define PPCTIMERTAG_AUTOREMOVE	0x80024004
#define PPCTIMERTAG_START	0x80024011
#define PPCTIMERTAG_STOP	0x80024012
#define PPCTIMERTAG_TICKSPERSEC	0x80024013
#define PPCTIMERTAG_CURRENTTICKS 0x80024014
#define PPCTIMERTAG_DIFFTICKS	0x80024015
#define PPCTIMERTAG_DIFFMICRO	0x80024016
#define PPCTIMERTAG_DIFFSECS	0x80024017
#define PPCTIMERTAG_DIFFMINS	0x80024018
#define PPCTIMERTAG_DIFFHOURS	0x80024019
#define PPCTIMERTAG_DIFFDAYS	0x8002401a
#define TIMER_MAGIC 0x5050544d	/* "PPTM" */

struct pupTimer {
	ULONG magic;
	struct pupTimer *next;		/* 50 Hz jobs, while started */
	unsigned long long start, stop;
	ULONG ticks, left, mask, taskPPC;
	int job, autoRemove, running;
};

static struct pupTimer *timerJobs;	/* under lock */
static struct Process *volatile ticker;
static volatile int tickerQuit;

static struct pupTimer *timerAt(ULONG timer) {
	struct pupTimer *t = (struct pupTimer *) timer;
	return t && !((ULONG) t & 3) && TypeOfMem(t) && t->magic == TIMER_MAGIC ? t : NULL;
}

static unsigned long long tbFrequency(void) {
	static ULONG freq;
	if (!freq && !NewGetSystemAttrs(&freq, sizeof freq, SYSTEMINFOTYPE_TBCLOCKFREQUENCY, TAG_DONE))
		freq = 0;
	return freq ? freq : 33333333;
}

/* Every 20 ms: count the started jobs down, signal their tasks. Ends when
 * no job is left (or the library closes). */
/* PPC code writes the RTG screen (Amiga address = its memory) behind the
 * emulator's back, which redraws only lines the 68k wrote (and all of it
 * once a second with the JIT). Reporting it written costs the emulator a
 * conversion of the whole screen, so: every tick in which a PPC task
 * computed for 2 ms or more (its time minus its waits for Run68K, and not
 * waiting now) or ran and has locked a cybergraphics bitmap (rtgDirect,
 * LockBitMapTagList, run68K), else every 10th tick if one ran at all (its engine B
 * slow-path count changed). Programs that mostly call the 68k side (a
 * GUI) draw through it, which the emulator sees. 1 if any task is in
 * RunPPC. Under the lock. */
static int rtgLogged;

static int rtgCheck(void) {
	static ULONG slowTicks, sinceRefresh;
	struct mirror *m;
	unsigned long long now = timeBase(), freq = tbFrequency();
	int inPPC = 0, ran = 0, busy = 0, called = 0;
	for (m = mirrors; m; m = m->next) {
		unsigned long long waited, in68K;
		ULONG count;
		if (!m->active || !m->proc)
			continue;
		inPPC = 1;
		count = m->jit ? m->jit->slowCount[0] + m->jit->slowCount[1] + m->jit->slowCount[2] + m->jit->slowCount[3] : 0;
		in68K = m->tbIn68K;
		waited = m->tbWait68K + (in68K && now > in68K ? now - in68K : 0);
		if (m->rtgTb && m->proc->pr_Task.tc_State != TS_WAIT) {
			long long ppc = (long long) (now - m->rtgTb) - (long long) (waited - m->rtgWait);
			if (ppc * 500 >= (long long) freq)	/* 2 ms */
				busy = 1;
		}
		if (count != m->rtgCount)
			called = 1;
		if (count != m->rtgCount || m->proc->pr_Task.tc_State != TS_WAIT) {
			ran = 1;
			if (m->rtgDirect)
				busy = 1;
		}
		m->rtgCount = count;
		m->rtgTb = now;
		m->rtgWait = waited;
	}
	/* Busy: on a tick in which it called the host (a frame's end: it asks
	 * for the time, flips, waits), else every 3rd tick. Converting a
	 * 640x480x32 screen 50 times a second for a demo that draws 27 frames
	 * took the emulator time its sound missed (PowerUp's first scene). */
	if (!busy && ran)
		ran = ++slowTicks % 10 == 0;
	else if (busy)
		ran = called || ++sinceRefresh >= 3;
	else
		ran = 0;
	if (ran)
		sinceRefresh = 0;
	if (ran && !rtgLogged) {
		rtgLogged = 1;
		logLine(uni_memory_written ? "RTG refresh: on while PPC code runs (50 Hz computing, else 5 Hz)"
			: "RTG refresh: MorphUAE too old (no uni_memory_written): PPC drawing on an RTG screen shows late");
	}
	if (ran && uni_memory_written)
		uni_memory_written(0, 0xffffffffUL);	/* clipped to the screen */
	return inPPC;
}

static void tickerMain(void) {
	struct pupTimer *t, **link;
	int idle = 0;
	while (!tickerQuit && idle < 50) {
		Delay(1);
		ObtainSemaphore(&lock);
		idle = rtgCheck() || timerJobs ? 0 : idle + 1;
		for (link = &timerJobs; (t = *link); ) {
			if (--t->left == 0) {
				if (mirrorOfTaskPPC(t->taskPPC))
					signalTaskPPC(t->taskPPC, t->mask);
				if (t->autoRemove) {
					t->running = 0;
					*link = t->next;
					continue;
				}
				t->left = t->ticks ? t->ticks : 1;
			}
			link = &t->next;
		}
		if (idle >= 50 || tickerQuit)
			ticker = NULL;
		ReleaseSemaphore(&lock);
	}
}

static void stopJob(struct pupTimer *t) {
	struct pupTimer **link;
	for (link = &timerJobs; *link; link = &(*link)->next)
		if (*link == t) {
			*link = t->next;
			break;
		}
	t->running = 0;
}

/* The ticker: 50 Hz timer jobs, RTG refresh. Under the lock or not. */
static void startTicker(void) {
	if (ticker || tickerQuit)
		return;
	Forbid();
	if (!ticker)
		ticker = CreateNewProcTags(NP_Entry, (ULONG) tickerMain, NP_CodeType, CODETYPE_PPC,
			NP_Name, (ULONG) "ppcnative ticker", NP_Priority, 1, TAG_DONE);
	Permit();
}

/* wos_close: the ticker must be gone before the library is */
static void pupClose(void) {
	int tries;
	tickerQuit = 1;
	for (tries = 0; ticker && tries < 50; tries++)
		Delay(1);
	if (!ticker)
		tickerQuit = 0;	/* the library may be opened again */
	/* An Amiga reset (or quit): what was found in the old Amiga's memory
	 * is gone; dos.library is elsewhere after a reset */
	ObtainSemaphore(&lock);
	dosBase = 0;
	publicPorts = NULL;
	timerJobs = NULL;
	memset(pubSems, 0, sizeof pubSems);
	memset(pubPorts, 0, sizeof pubPorts);
	ReleaseSemaphore(&lock);
}

static unsigned long long pCreateTimerObject(struct mirror *m, struct pupCall *c) {
	ULONG tags = A(0), item;
	struct pupTimer *t = AllocVec(sizeof *t, MEMF_PUBLIC | MEMF_CLEAR);
	if (!t) {
		putError(tags, PPCTIMERTAG_ERROR, 1);
		return 0;
	}
	t->magic = TIMER_MAGIC;
	t->taskPPC = m->taskPPC;
	if ((item = findTag(PPCTIMERTAG_50HZ, tags))) {
		t->job = 1;
		t->ticks = L(item + 4) ? L(item + 4) : 1;
		item = findTag(PPCTIMERTAG_SIGNALMASK, tags);
		t->mask = item ? L(item + 4) : 0;
		item = findTag(PPCTIMERTAG_AUTOREMOVE, tags);
		t->autoRemove = item && L(item + 4);
	}
	putError(tags, PPCTIMERTAG_ERROR, 0);
	return R(t);
}

static unsigned long long pDeleteTimerObject(struct mirror *m, struct pupCall *c) {
	struct pupTimer *t = timerAt(A(0));
	if (!t)
		return 0;
	ObtainSemaphore(&lock);
	if (t->running)
		stopJob(t);
	t->magic = 0;
	ReleaseSemaphore(&lock);
	FreeVec(t);
	return 0;
}

/* (timer, tag, ULONG *value) */
static unsigned long long pSetTimerObject(struct mirror *m, struct pupCall *c) {
	struct pupTimer *t = timerAt(A(0));
	if (!t)
		return 0;
	if (A(1) == PPCTIMERTAG_START) {
		t->start = timeBase();
		if (t->job) {
			ObtainSemaphore(&lock);
			if (!t->running) {
				t->left = t->ticks;
				t->running = 1;
				t->next = timerJobs;
				timerJobs = t;
			}
			startTicker();
			ReleaseSemaphore(&lock);
		}
	} else if (A(1) == PPCTIMERTAG_STOP) {
		t->stop = timeBase();
		if (t->job) {
			ObtainSemaphore(&lock);
			if (t->running)
				stopJob(t);
			ReleaseSemaphore(&lock);
		}
	} else {
		logLine("%s: PPCSetTimerObject: tag $%08lx not supported", (ULONG) m->name, A(1));
	}
	return 0;
}

static unsigned long long pGetTimerObject(struct mirror *m, struct pupCall *c) {
	struct pupTimer *t = timerAt(A(0));
	unsigned long long v = 0, freq = tbFrequency(), diff;
	if (!t || !A(2))
		return 0;
	diff = t->stop >= t->start ? t->stop - t->start : 0;
	switch (A(1)) {
	case PPCTIMERTAG_TICKSPERSEC:	v = freq; break;
	case PPCTIMERTAG_CURRENTTICKS:	v = timeBase(); break;
	case PPCTIMERTAG_DIFFTICKS:	v = diff; break;
	case PPCTIMERTAG_DIFFMICRO:	v = diff / (freq / 1000000 ? freq / 1000000 : 1); break;
	case PPCTIMERTAG_DIFFSECS:	v = diff / freq; break;
	case PPCTIMERTAG_DIFFMINS:	v = diff / freq / 60; break;
	case PPCTIMERTAG_DIFFHOURS:	v = diff / freq / 3600; break;
	case PPCTIMERTAG_DIFFDAYS:	v = diff / freq / 86400; break;
	default:
		logLine("%s: PPCGetTimerObject: tag $%08lx not supported", (ULONG) m->name, A(1));
		return 0;
	}
	S(A(2), v >> 32);
	S(A(2) + 4, (ULONG) v);
	return 0;
}

/* ---- PPC tasks for the 68k side ------------------------------------------- */

/* PPCCreateTask from 68k code: the 68k ppc.library builds the PPCArgs
 * (powerpc.library's AllocVec32) and starts its own helper process, which
 * RunPPCs them like CreateTaskPPC's; meanwhile it polls PUP_CHILDSTATE.
 * Start messages: the task's PPCGetTaskAttr(STARTUP_MSG...) gives them;
 * the message is replied when the task ends (wos_childEnd). */
ULONG pup_queueTask(ULONG args, ULONG tags) {
	struct childStart *cs, **p;
	ULONG item;
	if (!inCard(args, PP_SIZE))
		return 0;
	cs = AllocVec(sizeof *cs, MEMF_PUBLIC | MEMF_CLEAR);
	if (!cs)
		return 0;
	cs->args = args;
	if ((item = findTag(PPCTASKTAG_STARTUP_MSG, tags)) && msgAt(L(item + 4))) {
		struct pupMsg *g = msgAt(L(item + 4));
		cs->startMsg = (ULONG) g;
		if ((item = findTag(PPCTASKTAG_STARTUP_MSGDATA, tags))) g->data = L(item + 4);
		if ((item = findTag(PPCTASKTAG_STARTUP_MSGLENGTH, tags))) g->length = L(item + 4);
		if ((item = findTag(PPCTASKTAG_STARTUP_MSGID, tags))) g->id = L(item + 4);
		g->type = NT_MESSAGE_;
	}
	ObtainSemaphore(&lock);
	for (p = &childStarts; *p; p = &(*p)->next)
		;
	*p = cs;
	ReleaseSemaphore(&lock);
	return 1;
}

/* the TaskPPC, 0 while starting, 0xffffffff if it failed (then forgotten) */
ULONG pup_childState(ULONG args) {
	struct childStart **p, *cs;
	ULONG result = 0xffffffff;
	ObtainSemaphore(&lock);
	for (p = &childStarts; (cs = *p); p = &cs->next)
		if (cs->args == args) {
			if (cs->taskPPC) {
				result = cs->taskPPC;
			} else if (cs->failed) {
				*p = cs->next;
				FreeVec(cs);
			} else {
				result = 0;
			}
			break;
		}
	ReleaseSemaphore(&lock);
	return result;
}

ULONG pup_findTask(ULONG name) {
	struct mirror *t;
	ULONG found = 0;
	ObtainSemaphore(&lock);
	for (t = mirrors; t; t = t->next)
		if (!t->quit && !t->dead && t->taskPPC && name && sameAmigaName(L(t->taskPPC + 10), name)) {
			found = t->taskPPC;
			break;
		}
	ReleaseSemaphore(&lock);
	return found;
}

/* The task's message port (PPCTASKTAG_MSGPORT): made when first asked for */
static ULONG taskPort(struct mirror *t) {
	if (!t->pupPort) {
		LONG signal = (LONG) fAllocSignalPPC(t, (ULONG) -1, 0, 0, 0, 0);
		if (signal >= 0)
			t->pupPort = createPort(0, t->taskPPC, 0, signal);
	}
	return t->pupPort;
}

/* PPCGetTaskAttrs(task, tags): the first tag's value */
ULONG pup_taskAttrs(ULONG task, ULONG tags) {
	struct mirror *t;
	ULONG item, state = tags, tag;
	ObtainSemaphore(&lock);
	t = mirrorOfTaskPPC(task);
	ReleaseSemaphore(&lock);
	if (!t)
		return 0;
	while ((item = nextTag(&state))) {
		tag = L(item);
		switch (tag) {
		case PPCTASKTAG_NAME: case PPCTASKINFOTAG(1):	return L(t->taskPPC + 10);
		case PPCTASKTAG_STACKSIZE: case PPCTASKINFOTAG(4): return t->stackHigh - t->stackLow;
		case PPCTASKINFOTAG(6):				return t->taskPPC;
		case PPCTASKINFOTAG(9):				return L(t->taskPPC + 18);
		case PPCTASKINFOTAG(10):			return L(t->taskPPC + 22);
		case PPCTASKINFOTAG(11):			return L(t->taskPPC + 26);
		case PPCTASKTAG_MSGPORT: case PPCTASKINFOTAG(0x13): return taskPort(t);
		}
	}
	return 0;
}

/* ---- The table ---------------------------------------------------------- */

struct pupFunc {
	const char *name;
	pupFunction function;	/* NULL: logged as not implemented */
};

/* Index 0: imports that are not here (logged by name). The names are
 * libpowerup.so 46.19's exports (vbcc's PowerUP target). */
static const struct pupFunc pupFuncs[] = {
	{ "(unknown)", pUnknown },
	{ "PPCCallOS", pCallOS }, { "PPCCallM68k", pCallM68k },
	{ "PPCAllocMem", pAllocMem }, { "PPCFreeMem", pFreeMem },
	{ "PPCAllocVec", pAllocMem }, { "PPCFreeVec", pFreeMem },
	{ "PPCCreatePool", pCreatePool }, { "PPCDeletePool", pDeletePool },
	{ "PPCAllocPooled", pAllocPooled }, { "PPCFreePooled", pFreePooled },
	{ "PPCAllocVecPooled", pAllocPooled }, { "PPCFreeVecPooled", pFreeVecPooled },
	{ "PPCOpen", pOpen }, { "PPCClose", pClose }, { "PPCRead", pRead }, { "PPCWrite", pWrite },
	{ "PPCSeek", pSeek }, { "PPCInput", pInput }, { "PPCOutput", pOutput },
	{ "PPCprintf", pPrintf }, { "PPCfprintf", pFprintf }, { "PPCsprintf", pSprintf },
	{ "PPCkprintf", pKprintf }, { "PPCvprintf", pVprintf }, { "PPCvfprintf", pVfprintf },
	{ "PPCvsprintf", pVsprintf }, { "PPCvkprintf", pVkprintf }, { "PPCRawDoFmt", NULL },
	{ "PPCAllocSignal", pAllocSignal }, { "PPCFreeSignal", pFreeSignal },
	{ "PPCSetSignal", pSetSignal }, { "PPCSignal", pSignal }, { "PPCWait", pWait },
	{ "PPCFindTask", pFindTask }, { "PPCGetTaskAttr", pGetTaskAttr }, { "PPCSetTaskAttr", pSetTaskAttr },
	{ "PPCCreateTask", pCreateTask }, { "PPCFinishTask", pFinishTask }, { "PPCGetAttr", pGetAttr },
	{ "PPCInsert", pInsert }, { "PPCInsertSync", pInsert }, { "PPCAddHead", pAddHead },
	{ "PPCAddHeadSync", pAddHead }, { "PPCAddTail", pAddTail }, { "PPCAddTailSync", pAddTail },
	{ "PPCRemove", pRemove }, { "PPCRemoveSync", pRemove }, { "PPCRemHead", pRemHead },
	{ "PPCRemHeadSync", pRemHead }, { "PPCRemTail", pRemTail }, { "PPCRemTailSync", pRemTail },
	{ "PPCEnqueue", pEnqueue }, { "PPCEnqueueSync", pEnqueue }, { "PPCFindName", pFindName },
	{ "PPCFindNameSync", pFindName }, { "PPCNewList", pNewList },
	{ "PPCFindTagItem", pFindTagItem }, { "PPCGetTagData", pGetTagData }, { "PPCNextTagItem", pNextTagItem },
	{ "PPCCacheFlush", pNothing }, { "PPCCacheFlushAll", pNothing }, { "PPCCacheInvalid", pNothing },
	{ "PPCLockBus", pNothing }, { "PPCUnLockBus", pNothing },
	{ "PPCReadByte", pReadByte }, { "PPCReadWord", pReadWord }, { "PPCReadLong", pReadLong },
	{ "PPCWriteByte", pWriteByte }, { "PPCWriteWord", pWriteWord }, { "PPCWriteLong", pWriteLong },
	{ "PPCVersion", pVersion }, { "PPCRevision", pRevision },
	{ "memcpy", pMemcpy }, { "strlen", pStrlen }, { "strcpy", pStrcpy }, { "strcmp", pStrcmp },
	{ "PPCAdd64", pAdd64 }, { "PPCSub64", pSub64 }, { "PPCNeg64", pNeg64 }, { "PPCAnd64", pAnd64 },
	{ "PPCOr64", pOr64 }, { "PPCXor64", pXor64 }, { "PPCMuls64", pMul64 }, { "PPCMulu64", pMul64 },
	{ "PPCDivs64", pDivs64 }, { "PPCDivu64", pDivu64 }, { "PPCMods64", pMods64 }, { "PPCModu64", pModu64 },
	{ "PPCAsl64", pLsl64 }, { "PPCLsr64", pLsr64 }, { "PPCAsr64", pAsr64 },
	{ "__adddi3", pAdd64 }, { "__subdi3", pSub64 }, { "__negdi2", pNeg64 }, { "__anddi3", pAnd64 },
	{ "__iordi3", pOr64 }, { "__xordi3", pXor64 }, { "__muldi3", pMul64 }, { "__divdi3", pDivs64 },
	{ "__udivdi3", pDivu64 }, { "__moddi3", pMods64 }, { "__umoddi3", pModu64 },
	{ "__ashldi3", pLsl64 }, { "__lshldi3", pLsl64 }, { "__lshrdi3", pLsr64 }, { "__ashrdi3", pAsr64 },
	{ "__cmpdi2", pCmp64 }, { "__ucmpdi2", pUcmp64 },
	{ "__fixdfdi", pFixdfdi }, { "__fixsfdi", pFixdfdi }, { "__fixunsdfdi", pFixunsdfdi },
	{ "__fixunssfdi", pFixunsdfdi }, { "__floatdidf", pFloatdidf }, { "__floatdisf", pFloatdisf },
	{ "__floatunsdidf", pFloatunsdidf }, { "copysign", pCopysign },
	/* known, not done yet */
	{ "PPCAdd64p", NULL }, { "PPCSub64p", NULL }, { "PPCNeg64p", NULL }, { "PPCAnd64p", NULL },
	{ "PPCOr64p", NULL }, { "PPCXor64p", NULL }, { "PPCMuls64p", NULL }, { "PPCMulu64p", NULL },
	{ "PPCDivs64p", NULL }, { "PPCDivu64p", NULL }, { "PPCMods64p", NULL }, { "PPCAsl64p", NULL },
	{ "PPCAsr64p", NULL }, { "PPCLsl64p", NULL }, { "PPCLsr64p", NULL }, { "PPCCmp64p", NULL },
	{ "PPCDivRem64", NULL }, { "PPCDivRem64p", NULL }, { "__lmulq", NULL }, { "__qdivrem", NULL },
	{ "PPCAttemptSemaphore", pAttemptSemaphore }, { "PPCAttemptSemaphoreByName", pAttemptSemaphoreByName },
	{ "PPCAttemptSemaphoreShared", pAttemptSemaphore }, { "PPCCreateSemaphore", pCreateSemaphore }, { "PPCDeleteSemaphore", pDeleteSemaphore },
	{ "PPCObtainSemaphore", pObtainSemaphore }, { "PPCObtainSemaphoreByName", pObtainSemaphoreByName },
	{ "PPCObtainSemaphoreShared", pObtainSemaphore }, { "PPCReleaseSemaphore", pReleaseSemaphore },
	{ "PPCCreatePort", pCreatePort }, { "PPCDeletePort", pDeletePort }, { "PPCObtainPort", pObtainPort },
	{ "PPCReleasePort", pReleasePort }, { "PPCCreateMessage", pCreateMessage }, { "PPCDeleteMessage", pDeleteMessage },
	{ "PPCGetMessage", pGetMessage }, { "PPCGetMessageAttr", pGetMessageAttr }, { "PPCReplyMessage", pReplyMessage },
	{ "PPCSendMessage", pSendMessage }, { "PPCWaitPort", pWaitPort }, { "PPCCreatePortList", pCreatePortList },
	{ "PPCDeletePortList", pDeletePortList }, { "PPCAddPortList", pAddPortList }, { "PPCRemPortList", pRemPortList },
	{ "PPCWaitPortList", pWaitPortList }, { "PPCGetPortListAttr", pGetPortListAttr }, { "PPCSetPortListAttr", pSetPortListAttr },
	{ "PPCCreateTimerObject", pCreateTimerObject }, { "PPCDeleteTimerObject", pDeleteTimerObject }, { "PPCGetTimerObject", pGetTimerObject },
	{ "PPCSetTimerObject", pSetTimerObject }, { "PPCHandleTimerJobs", pNothing },
	{ "PPCLoadObject", NULL }, { "PPCLoadObjectTagList", NULL }, { "PPCUnLoadObject", NULL },
	{ "PPCGetObjectAttrs", NULL }, { "PPCOpenLibrary", NULL }, { "PPCCloseLibrary", NULL },
	{ "PPCGetLibSymbol", NULL }, { "PPCDoMethodA", NULL }, { "PPCDoSuperMethodA", NULL },
	{ "PPCCoerceMethodA", NULL },
};

#define PUP_COUNT ((int) (sizeof pupFuncs / sizeof pupFuncs[0]))
typedef char pupTableFits[PUP_COUNT <= PPCN_PUP_FUNCS ? 1 : -1];

static UBYTE pupReported[PPCN_PUP_FUNCS];

static const char *pupName(int index) {
	return index >= 0 && index < PUP_COUNT ? pupFuncs[index].name : "(private)";
}

static int pupIndex(const char *name) {
	int i;
	for (i = 1; i < PUP_COUNT; i++)
		if (!strcmp(pupFuncs[i].name, name))
			return i;
	return 0;
}

unsigned long long ppcn_pup_dispatch(struct pupCall *c) {
	struct mirror *m = current();
	ULONG index = c->index;
	unsigned long long result;
	int traced = 0;

	if (!m || index >= PUP_COUNT)
		return 0;
	m->where = 0x4000 + index;
	statCheck(m);
	record(m, REC_FUNC, 0x8000 + index, c->r[0], c->r[1], c->r[2]);
	if (!pupFuncs[index].function) {
		if (!pupReported[index]) {
			pupReported[index] = 1;
			logLine("PowerUP %s called by PPC code: not implemented yet (returns 0)", (ULONG) pupFuncs[index].name);
		}
		return 0;
	}
	if (index != 0 && m->traced < TRACE_CALLS) {
		m->traced++;
		traced = 1;
		logLine("%s: %s($%08lx, $%08lx, $%08lx)", (ULONG) m->name, (ULONG) pupFuncs[index].name,
			c->r[0], c->r[1], c->r[2]);
	}
	result = pupFuncs[index].function(m, c);
	m->where = 0x5000 + index;
	if (traced)
		logLine("%s:   -> $%08lx", (ULONG) m->name, (ULONG) (result >> 32));
	return result;
}
