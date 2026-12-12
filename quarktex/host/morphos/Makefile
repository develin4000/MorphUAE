# Builds quarktexng.library, the QuarkTex NG host for MorphUAE on MorphOS,
# with the MorphOS SDK's cross compiler (ppc-morphos-g++). Run from the
# repository root:  make -f host/morphos/Makefile
#
# The library goes into MorphUAE's Libs/ drawer (PROGDIR:Libs/) or LIBS:.

CXX     = ppc-morphos-g++-9
CC      = ppc-morphos-gcc-9
OBJDUMP = ppc-morphos-objdump
NM      = ppc-morphos-nm
STRIP   = ppc-morphos-strip
BUILD  ?= build/morphos

PRODUCT = QuarkTex NG 1.1
DATE    = $(shell date +%d.%m.%Y)

COMMON   = -noixemul -O2 -Wall -Wno-unused -Ihost -Igl -DQT_PRODUCT='"$(PRODUCT)"' -DQT_DATE='"$(DATE)"'
CFLAGS   = $(COMMON)
# No exceptions or RTTI (there is no runtime for them in a library), and no
# global constructors (no startup code runs them; checked below).
CXXFLAGS = $(COMMON) -std=c++11 -fno-exceptions -fno-rtti -fno-threadsafe-statics

# library.o first: its NoExecute must be the first code in the file.
# crtbegin.o and crtend.o mark the lists of global constructors (by their
# names: ldscripts/morphos.x).
OBJ = $(BUILD)/library.o $(BUILD)/crtbegin.o $(BUILD)/runtime.o $(BUILD)/quarktex_morphos.o $(BUILD)/ffp_tinygl.o \
      $(BUILD)/w3d.o $(BUILD)/gldecode.o $(BUILD)/mgl.o $(BUILD)/ogles2.o $(BUILD)/string_inst.o $(BUILD)/crtend.o

HEADERS = host/gldecode.h host/present.h host/uni.h gl/w3dcmd.h gl/oglescmd.h gl/mglcmd.h host/morphos/ffp_tinygl.h \
          host/morphos/tinygl3.auto.h \
          host/morphos/runtime.h host/morphos/texels.h host/morphos/uni_morphos.h

all: $(BUILD)/quarktexng.library

$(BUILD):
	mkdir -p $@

# In source order, so that NoExecute stays the first code.
$(BUILD)/library.o: host/morphos/library.c host/morphos/uni_morphos.h | $(BUILD)
	$(CC) $(CFLAGS) -fno-toplevel-reorder -c -o $@ $<

$(BUILD)/crtbegin.o $(BUILD)/crtend.o: $(BUILD)/%.o: host/morphos/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/%.o: host/morphos/%.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD)/%.o: host/%.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD)/quarktexng.library.debug: $(OBJ)
	$(CXX) -noixemul -nostartfiles -o $@ $(OBJ)

# The bridge from host/ogles2.cpp to TinyGL, generated from that file and
# TinyGL's prototypes (checked in; regenerate when either changes).
TINYGL_PROTOS ?= /gg/os-include/clib/tinygl_protos.h
generate: host/ogles2.cpp host/morphos/tinygl3gen.py
	python3 host/morphos/tinygl3gen.py host/ogles2.cpp $(TINYGL_PROTOS) host/morphos/tinygl3.auto.h

# A library without startup code must not need anything the link left out,
# must start with NoExecute, and must have its constructor list between
# crtbegin.o's and crtend.o's markers.
$(BUILD)/quarktexng.library: $(BUILD)/quarktexng.library.debug
	@if ! $(OBJDUMP) -d $< | grep -m1 '^[0-9a-f]* <' | grep -q '^00000000 <NoExecute>'; then \
		echo "error: $< does not start with NoExecute"; exit 1; fi
	@if ! $(NM) -n $< | awk '$$3 ~ /^__qt_ctors_(begin|end)$$/ { print $$3 }' | tr '\n' ' ' | grep -q '^__qt_ctors_begin __qt_ctors_end $$'; then \
		echo "error: $< has its constructors outside crtbegin.o's and crtend.o's markers"; exit 1; fi
	@if [ -n "$$($(NM) -u $< | grep -v ' __abox__$$')" ]; then \
		echo "error: undefined symbols in $<:"; $(NM) -u $<; exit 1; fi
	$(STRIP) -o $@ $<
	@echo "$@ built"

clean:
	rm -rf $(BUILD)

.PHONY: all clean generate
