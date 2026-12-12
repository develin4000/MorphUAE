# Builds powerpc.library (WarpOS) and ppc.library (PowerUP) for the emulated
# Amiga with m68k-amigaos-gcc (bebbo, /opt/amiga/bin). Run from ppcnative/:
#   make -f amiga/Makefile
# The libraries go into the emulated Amiga's LIBS:.

CC     = m68k-amigaos-gcc
BUILD ?= build/amiga
DATE   = $(shell date +%d.%m.%Y)

# The cards have a 68040 or 68060.
CPU     = -m68020-60
CFLAGS  = $(CPU) -O2 -fomit-frame-pointer -fno-toplevel-reorder \
          -Wall -Wno-unused -Wno-pointer-sign -Werror=implicit-function-declaration \
          -Iamiga -Iinclude -include amiga/compat.h
LDFLAGS = $(CPU) -nostartfiles -nostdlib
# No libgcc: this toolchain has none for -nostdlib, and nothing needs it so far.
LIBS    =

# powerpc.library: version 17 is the last WarpOS (5.1) one programs ask for.
POWERPC_VERSION  = 17
POWERPC_REVISION = 0
# ppc.library: PowerUP 46.
PPC_VERSION  = 46
PPC_REVISION = 0

libdefs = -DLIB_NAME='"$(1).library"' -DLIB_VERSION=$(2) -DLIB_REVISION=$(3) \
          -DLIB_VERSION_STRING='"$(2).$(3)"' \
          -DLIB_IDSTRING='"$(1).library $(2).$(3) ($(DATE)) MorphUAE ppcnative"'

POWERPC_DEFS = $(call libdefs,powerpc,$(POWERPC_VERSION),$(POWERPC_REVISION)) -Iamiga/powerpc
PPC_DEFS     = $(call libdefs,ppc,$(PPC_VERSION),$(PPC_REVISION)) -Iamiga/ppc

HEADERS = amiga/compat.h amiga/host.h include/ppcnative.h

all: $(BUILD)/powerpc.library $(BUILD)/ppc.library $(BUILD)/ppcntest $(BUILD)/wostest $(BUILD)/PPCRun $(BUILD)/puptest $(BUILD)/puptest_ppc.elf $(BUILD)/rtgtest $(BUILD)/BMTest

# libheader.o first: its "moveq #-1,d0; rts" must be the first code.
$(BUILD)/powerpc/%.o: amiga/%.c $(HEADERS) amiga/powerpc/functable.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(POWERPC_DEFS) -c -o $@ $<
$(BUILD)/powerpc/lib.o: amiga/powerpc/lib.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(POWERPC_DEFS) -c -o $@ $<
$(BUILD)/powerpc.library: $(BUILD)/powerpc/libheader.o $(BUILD)/powerpc/lib.o $(BUILD)/powerpc/host.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/ppc/%.o: amiga/%.c $(HEADERS) amiga/ppc/functable.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(PPC_DEFS) -c -o $@ $<
$(BUILD)/ppc/lib.o: amiga/ppc/lib.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(PPC_DEFS) -c -o $@ $<
$(BUILD)/ppc.library: $(BUILD)/ppc/libheader.o $(BUILD)/ppc/lib.o $(BUILD)/ppc/host.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

# wostest: its PPC code is built with the MorphOS cross compiler (/gg/bin)
# into a plain binary without relocations, included in its code hunk.
PPC_CC      = ppc-morphos-gcc-9
PPC_OBJCOPY = ppc-morphos-objcopy
PPC_READELF = ppc-morphos-readelf
PPC_CFLAGS  = -noixemul -O2 -mcpu=powerpc -fno-pic -ffreestanding -fno-builtin \
              -fno-tree-loop-distribute-patterns -fno-toplevel-reorder \
              -fno-asynchronous-unwind-tables -Wall

$(BUILD)/wostest_ppc.bin: amiga/test/wostest_ppc.c
	@mkdir -p $(BUILD)
	$(PPC_CC) $(PPC_CFLAGS) -c -o $(BUILD)/wostest_ppc.o $<
	@if $(PPC_READELF) -r $(BUILD)/wostest_ppc.o | grep -q "Relocation section '.rela.text"; then \
		echo "error: $< needs relocations (globals, constants?)"; exit 1; fi
	$(PPC_OBJCOPY) -O binary -j .text $(BUILD)/wostest_ppc.o $@

$(BUILD)/wostest: amiga/test/wostest.c $(BUILD)/wostest_ppc.bin include/ppcnative.h
	$(CC) $(CPU) -O2 -fomit-frame-pointer -fno-toplevel-reorder -Wall -Wno-pointer-sign -Wno-format \
	      -Iinclude -DWOSTEST_PPC_BIN='"$(BUILD)/wostest_ppc.bin"' -nostartfiles -nostdlib -o $@ $<

# The test program: no C library, its own entry point first.
$(BUILD)/ppcntest: amiga/test/ppcntest.c include/ppcnative.h
	@mkdir -p $(BUILD)
	$(CC) $(CPU) -O2 -fomit-frame-pointer -fno-toplevel-reorder -Wall -Wno-pointer-sign -Wno-format \
	      -Iinclude -nostartfiles -nostdlib -o $@ $<

# puptest: its PPC task is an ELF object (puptest_ppc.elf, next to it)
$(BUILD)/puptest_ppc.elf: amiga/test/puptest_ppc.c
	@mkdir -p $(BUILD)
	$(PPC_CC) $(PPC_CFLAGS) -G 0 -msdata=none -fno-reorder-functions -c -o $@ $<

$(BUILD)/puptest: amiga/test/puptest.c include/ppcnative.h
	@mkdir -p $(BUILD)
	$(CC) $(CPU) -O2 -fomit-frame-pointer -fno-toplevel-reorder -Wall -Wno-pointer-sign -Wno-format \
	      -Iinclude -nostartfiles -nostdlib -o $@ $<

# rtgtest: a PowerUP program on its own (start it like any program)
$(BUILD)/rtgtest: amiga/test/rtgtest.c
	@mkdir -p $(BUILD)
	$(PPC_CC) $(PPC_CFLAGS) -G 0 -msdata=none -fno-reorder-functions -fno-builtin -c -o $@ $<

# PPCRun: runs PowerUP programs from the shell
$(BUILD)/PPCRun: amiga/test/ppcrun.c
	@mkdir -p $(BUILD)
	$(CC) $(CPU) -O2 -fomit-frame-pointer -fno-toplevel-reorder -Wall -Wno-pointer-sign -Wno-format \
	      -Iinclude -nostartfiles -nostdlib -o $@ $<

# BMTest: which AllocBitMap calls the graphics system accepts (68k only)
$(BUILD)/BMTest: amiga/test/bmtest.c
	@mkdir -p $(BUILD)
	$(CC) $(CPU) -O2 -fomit-frame-pointer -fno-toplevel-reorder -Wall -Wno-pointer-sign -Wno-format \
	      -Iinclude -nostartfiles -nostdlib -o $@ $<

clean:
	rm -f $(BUILD)/PPCRun $(BUILD)/puptest $(BUILD)/puptest_ppc.elf $(BUILD)/rtgtest $(BUILD)/powerpc/*.o $(BUILD)/ppc/*.o $(BUILD)/powerpc.library $(BUILD)/ppc.library $(BUILD)/ppcntest \
	      $(BUILD)/wostest $(BUILD)/wostest_ppc.o $(BUILD)/wostest_ppc.bin

.PHONY: all clean
