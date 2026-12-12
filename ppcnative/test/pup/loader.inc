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
