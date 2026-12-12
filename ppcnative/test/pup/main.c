#include "shim.h"
#include <sys/mman.h>
#include "loader.inc"

static void *low(size_t n, unsigned long at) {
	void *p = mmap((void *) at, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	if (p == MAP_FAILED || (uintptr_t) p != at) { perror("mmap"); exit(1); }
	return p;
}

int main(int argc, char **argv) {
	FILE *fp = fopen(argv[1], "rb");
	long len;
	UBYTE *file, *image;
	ULONG size, object;
	struct pupObject *o;
	fseek(fp, 0, SEEK_END); len = ftell(fp); fseek(fp, 0, SEEK_SET);
	file = low(len + 4096, 0x10000000);
	if (fread(file, 1, len, fp) != (size_t) len) return 1;
	size = pupLink((ULONG) (uintptr_t) file, len, 0);
	printf("size %u\n", size);
	if (!size) return 1;
	image = low(size + 65536, 0x20000000);
	object = pupLink((ULONG) (uintptr_t) file, len, (ULONG) (uintptr_t) image + 4);	/* unaligned on purpose */
	printf("object %08x\n", object);
	if (!object) return 1;
	o = (struct pupObject *) (uintptr_t) object;
	printf("entry %08x size %u block %08x exports %u\n", o->entry, o->size, o->block, o->exportCount);
	fp = fopen(argv[2], "wb");
	fwrite((void *) (uintptr_t) object, 1, o->size, fp);
	fclose(fp);
	return 0;
}
