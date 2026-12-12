# Builds ppcnative.library, the host side of powerpc.library and ppc.library
# for MorphUAE, with the MorphOS SDK's cross compiler (/gg/bin). Run from
# ppcnative/:  make -f host/Makefile
# The library goes into MorphUAE's Libs/ drawer (PROGDIR:Libs/) or LIBS:.

CC      = ppc-morphos-gcc-9
OBJDUMP = ppc-morphos-objdump
NM      = ppc-morphos-nm
STRIP   = ppc-morphos-strip
BUILD  ?= build/morphos
DATE    = $(shell date +%d.%m.%Y)

# uni_common.h and uni_morphos.h are MorphUAE's own (../include).
CFLAGS = -noixemul -O2 -Wall -Wno-unused -Werror=implicit-function-declaration \
         -Iinclude -I../include -DPPCN_DATE='"$(DATE)"'

# library.o first: its NoExecute must be the first code in the file.
OBJ = $(BUILD)/library.o $(BUILD)/ppcnative.o $(BUILD)/wos.o $(BUILD)/jit.o $(BUILD)/wosentry.o
HEADERS = include/ppcnative.h host/ppcnhost.h host/jit.h host/pupfuncs.h host/pup.c ../include/uni_common.h ../include/uni_morphos.h

all: $(BUILD)/ppcnative.library

$(BUILD)/%.o: host/%.c $(HEADERS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -fno-toplevel-reorder -c -o $@ $<

# ppcnative.c holds the build stamp of the log's first line (__DATE__
# __TIME__): rebuilt whenever any part of the library changes.
$(BUILD)/ppcnative.o: host/wos.c host/jit.c host/library.c host/wosentry.S host/Makefile

$(BUILD)/wosentry.o: host/wosentry.S host/pupfuncs.h
	@mkdir -p $(BUILD)
	$(CC) -noixemul -Wa,-mregnames -c -o $@ $<

$(BUILD)/ppcnative.library.debug: $(OBJ)
	$(CC) -noixemul -nostartfiles -o $@ $(OBJ)

# A library without startup code must start with NoExecute and must not need
# anything the link left out.
$(BUILD)/ppcnative.library: $(BUILD)/ppcnative.library.debug
	@if ! $(OBJDUMP) -d $< | grep -m1 '^[0-9a-f]* <' | grep -q '^00000000 <NoExecute>'; then \
		echo "error: $< does not start with NoExecute"; exit 1; fi
	@if [ -n "$$($(NM) -u $< | grep -v ' __abox__$$')" ]; then \
		echo "error: undefined symbols in $<:"; $(NM) -u $<; exit 1; fi
	$(STRIP) -o $@ $<
	@echo "$@ built"

clean:
	rm -f $(BUILD)/*.o $(BUILD)/ppcnative.library $(BUILD)/ppcnative.library.debug

.PHONY: all clean
