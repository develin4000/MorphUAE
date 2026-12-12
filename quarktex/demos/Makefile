# The demo programs (demos/README.txt): gears, ring, warp and info, each
# built once per QuarkTex NG 3D library -> build/demos/<demo>_<library>.
# From quarktex/:
#   PATH=/opt/amiga/bin:$PATH make -f demos/Makefile

CC      = m68k-amigaos-gcc
PYTHON ?= python3
OUT    ?= build/demos

OGLES2_SDK ?= sdk/ogles2-1.3.1-sdk/ogles2-sdk-1.3.1
MINIGL_SDK ?= sdk/PiStorm3D/PiStorm3D/SDK

CPU     = -m68020-60 -m68881
CFLAGS  = $(CPU) -O2 -fno-builtin -Wall -Wno-pointer-sign -Wno-unused-function \
          -Werror=implicit-function-declaration -Idemos
# No C library in this toolchain: cubes/minirt.c starts the programs.
LDFLAGS = $(CPU) -nostartfiles -nostdlib
RT      = cubes/minirt.c

DEMOS     = gears ring warp info
LIBRARIES = warp3d agl minigl ogles2

all: $(foreach d,$(DEMOS),$(foreach l,$(LIBRARIES),$(OUT)/$(d)_$(l)))

$(OUT):
	mkdir -p $@

$(OUT)/agl_calls.h: agl.library/agl_lib.fd tests/aglcalls.py | $(OUT)
	$(PYTHON) tests/aglcalls.py $< $@

COMMON = demos/demo.h demos/main.c $(RT)

# Per library: its renderer, include paths and libraries.
R_warp3d = demos/render_warp3d.c
I_warp3d = -Itests/include -IWarp3D.library
L_warp3d =
R_agl    = demos/render_gl.c
I_agl    = -DRENDER_AGL -Igl -I$(OUT)
L_agl    =
R_minigl = demos/render_gl.c
I_minigl = -DRENDER_MINIGL -I$(MINIGL_SDK)/minigl-shared-library/include
L_minigl = -L$(MINIGL_SDK)/lib -lminigl
R_ogles2 = demos/render_ogles2.c
I_ogles2 = -I$(OGLES2_SDK)/include
L_ogles2 = -L$(OGLES2_SDK)/lib -logles2

define program
$(OUT)/$(1)_$(2): demos/$(1).c $$(R_$(2)) $(COMMON) | $(OUT) $(if $(filter agl,$(2)),$(OUT)/agl_calls.h)
	$$(CC) $$(CFLAGS) $$(LDFLAGS) $$(I_$(2)) -o $$@ $(RT) demos/main.c demos/$(1).c $$(R_$(2)) $$(L_$(2))
endef
$(foreach d,$(DEMOS),$(foreach l,$(LIBRARIES),$(eval $(call program,$(d),$(l)))))

clean:
	rm -rf $(OUT)

.PHONY: all clean
