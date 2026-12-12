/* jit.c for the unicorn test (jittest.py): memory through callbacks. */
#include <stdlib.h>
#include "../../host/jit.h"

typedef uint32_t (*readFn)(uint32_t);
typedef void (*writeFn)(uint32_t, uint32_t);
typedef void (*flushFn)(uint32_t, uint32_t);
typedef void (*logFn)(const char *, uint32_t, uint32_t);

static readFn rd;
static writeFn wr;
static flushFn fl;
static logFn lg;

uint32_t jit_read(jaddr a) { return rd(a); }
void jit_write(jaddr a, uint32_t v) { wr(a, v); }
void jit_cache_flush(jaddr a, uint32_t n) { if (fl) fl(a, n); }
void jit_log(const char *t, jaddr a, jaddr b) { if (lg) lg(t, a, b); }

void jt_callbacks(readFn r, writeFn w, flushFn f, logFn l) { rd = r; wr = w; fl = f; lg = l; }

struct jit *jt_new(jaddr cache, jaddr size, jaddr table, jaddr slow, jaddr self, jaddr emul, jaddr abortFn) {
	struct jit *j = calloc(1, sizeof *j);
	j->cacheBase = cache; j->cacheSize = size; j->table = table;
	j->slowFunction = slow; j->self = self; j->emulHandle = emul; j->abortFunction = abortFn;
	return j;
}
void jt_native(struct jit *j, jaddr a) { j->natives[j->nativeCount++] = a; }
void jt_abortsp(struct jit *j, jaddr at) { j->abortSPAt = at; }
void jt_r2slot(struct jit *j, jaddr at) { j->r2Slot = at; }
jaddr jt_thunk(struct jit *j) { return j->returnThunk; }
unsigned jt_blocks(struct jit *j) { return j->blocks; }
int jt_depth(struct jit *j) { return j->returnDepth; }
jaddr jt_codestart(struct jit *j) { return j->codeStart; }
void jt_far(struct jit *j, jaddr n) { j->codeStart += n; j->used = j->codeStart; }
