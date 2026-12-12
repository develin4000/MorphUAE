#!/bin/sh
# Builds the 68k libraries (Warp3D, agl, minigl, ogles2) with the local
# m68k-amigaos-gcc in /opt/amiga/bin, without Docker (build.sh uses an
# image). The SDKs come from sdk/ (fetched 2026-12-08): Picasso96's
# development files (Aminet dev/misc/P96Develop.lha 3.6.1), the ogles2 SDK
# 1.3.1 and PiStorm3D 30.0's MiniGL SDK. This toolchain has no libgcc; the
# libraries link without it (LIBS=).
#   ./build-local.sh            -> build/amiga-local/*.library
# Copy what you want to use to build/amiga/ (keep a backup there).
set -e
cd "$(dirname "$0")"
export PATH=/opt/amiga/bin:$PATH
OUT=build/amiga-local
P96=sdk/P96Develop/Picasso96Develop/Include
OG=sdk/ogles2-1.3.1-sdk/ogles2-sdk-1.3.1
MG=sdk/PiStorm3D/PiStorm3D/SDK/minigl-shared-library/include
mkdir -p $OUT/minigl $OUT/ogles2
python3 minigl.library/mglgen.py $MG gl $OUT/minigl minigl.library/*.c
python3 ogles2.library/oglesgen.py $OG/include $OUT/ogles2 ogles2.library/*.c
make -f amiga/Makefile BUILD=$OUT LIBS= CC="m68k-amigaos-gcc -isystem $P96" \
	OGLES2_SDK=$OG MINIGL_SDK=$MG \
	$OUT/Warp3D.library $OUT/agl.library $OUT/minigl.library $OUT/ogles2.library
ls -l $OUT/*.library
