# ppcnative: WarpOS and PowerUP for MorphUAE without QEMU (../docs/ppc-native.md).
#
#   make          everything, into build/
#   make amiga    powerpc.library, ppc.library, ppcntest  (build/amiga/)
#   make host     ppcnative.library                       (build/morphos/)
#
# Toolchains: m68k-amigaos-gcc in /opt/amiga/bin, ppc-morphos-gcc in /gg/bin.

export PATH := /opt/amiga/bin:/gg/bin:$(PATH)

all: amiga host

amiga:
	$(MAKE) -f amiga/Makefile

host:
	$(MAKE) -f host/Makefile

clean:
	$(MAKE) -f amiga/Makefile clean
	$(MAKE) -f host/Makefile clean

.PHONY: all amiga host clean
