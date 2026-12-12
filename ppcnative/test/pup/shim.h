/* test/pup: pup.c's ELF loader on a little endian Linux machine. Amiga
 * addresses are 32 bits: the buffers are mapped below 4 GB. */
#define PUP_TEST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
typedef uint32_t ULONG;
typedef int32_t LONG;
typedef uint16_t UWORD;
typedef uint8_t UBYTE;
typedef void *APTR;
#define MEMF_ANY 0
#define MEMF_CLEAR 0x10000
#define AllocVec(n, f) calloc(1, (n))
#define FreeVec(p) free(p)
static int engineB = 1;
static void ppcn_flush_card(void) {}
static int inCard(ULONG a, ULONG l) { return 1; }
static void logLine(const char *fmt, ...) {
	char f[256], *o = f; const char *p;
	va_list ap;
	for (p = fmt; *p; p++) {	/* RawDoFmt's %ld/%lx -> printf */
		*o++ = *p;
		if (*p == '%') { while (p[1] == '-' || (p[1] >= '0' && p[1] <= '9')) *o++ = *++p; if (p[1] == 'l') p++; }
	}
	*o = 0;
	va_start(ap, fmt); vprintf(f, ap); va_end(ap); printf("\n");
}
static ULONG get32(const UBYTE *p) { return (ULONG) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static ULONG get16(const UBYTE *p) { return p[0] << 8 | p[1]; }
#define RD32(a) get32((const UBYTE *) (uintptr_t) (a))
#define WR32(a, v) do { UBYTE *q_ = (UBYTE *) (uintptr_t) (a); ULONG v_ = (v); q_[0] = v_ >> 24; q_[1] = v_ >> 16; q_[2] = v_ >> 8; q_[3] = v_; } while (0)
#define WR16(a, v) do { UBYTE *q_ = (UBYTE *) (uintptr_t) (a); ULONG v_ = (v); q_[0] = v_ >> 8; q_[1] = v_; } while (0)
/* the stubs: pretend they are at 0x00f00000 */
static const char *ppcn_pup_stubs_start = (const char *) 0x00f00000;
static const char *names[] = { "(unknown)", "PPCCallOS", "PPCGetTaskAttr", "PPCOpen", "PPCClose", "PPCRead",
	"PPCWrite", "PPCSeek", "PPCSetSignal", "PPCAllocVec", "PPCFreeVec", "PPCCreatePool", "PPCDeletePool",
	"PPCAllocPooled", "PPCFreePooled", "PPCCacheFlush" };
static int pupIndex(const char *name) {
	int i;
	for (i = 1; i < (int) (sizeof names / sizeof names[0]); i++)
		if (!strcmp(names[i], name))
			return i;
	return 0;
}
static unsigned codeGeneration;
struct mirror;
