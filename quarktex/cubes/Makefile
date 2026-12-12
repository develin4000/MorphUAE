# The spinning-cube test programs, one per QuarkTex NG 3D library
# (cubes/README.txt). From quarktex/:
#   PATH=/opt/amiga/bin:$PATH make -f cubes/Makefile
# The programs go to build/cubes/.

CC      = m68k-amigaos-gcc
PYTHON ?= python3
OUT    ?= build/cubes

OGLES2_SDK ?= sdk/ogles2-1.3.1-sdk/ogles2-sdk-1.3.1
MINIGL_SDK ?= sdk/PiStorm3D/PiStorm3D/SDK

CPU     = -m68020-60 -m68881
CFLAGS  = $(CPU) -O2 -fno-builtin -Wall -Wno-pointer-sign -Wno-unused-function -Werror=implicit-function-declaration -Icubes
# No C library in this toolchain: cubes/minirt.c starts the programs.
LDFLAGS = $(CPU) -nostartfiles -nostdlib
RT      = cubes/minirt.c
LIBS    =

PROGRAMS = $(OUT)/cube_warp3d $(OUT)/cube_agl $(OUT)/cube_minigl $(OUT)/cube_ogles2

all: $(PROGRAMS)

$(OUT):
	mkdir -p $@

$(OUT)/agl_calls.h: agl.library/agl_lib.fd tests/aglcalls.py | $(OUT)
	$(PYTHON) tests/aglcalls.py $< $@

$(OUT)/cube_warp3d: cubes/cube_warp3d.c cubes/cube_common.h $(RT) | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -Itests/include -IWarp3D.library -o $@ $(RT) $< $(LIBS)

$(OUT)/cube_agl: cubes/cube_agl.c cubes/cube_common.h $(RT) $(OUT)/agl_calls.h | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -Igl -I$(OUT) -o $@ $(RT) $< $(LIBS)

$(OUT)/cube_minigl: cubes/cube_minigl.c cubes/cube_common.h $(RT) | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -I$(MINIGL_SDK)/minigl-shared-library/include -o $@ $(RT) $< -L$(MINIGL_SDK)/lib -lminigl $(LIBS)

$(OUT)/cube_ogles2: cubes/cube_ogles2.c cubes/cube_common.h $(RT) | $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -I$(OGLES2_SDK)/include -o $@ $(RT) $< -L$(OGLES2_SDK)/lib -logles2 $(LIBS)

clean:
	rm -rf $(OUT)

.PHONY: all clean
