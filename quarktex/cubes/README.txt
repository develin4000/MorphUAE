Spinning cubes: one test program per QuarkTex NG 3D library
=============================================================

The same cube (colours blending from corner to corner, depth buffer, back
faces dropped) drawn through each library MorphUAE supports:

  cube_warp3d   Warp3D.library 4 (Warp3D V4; the program projects the
                corners itself and draws Gouraud triangles)
  cube_agl      agl.library (StormMESA's OpenGL 1.1)
  cube_minigl   minigl.library 30 (MiniGL, built with the PiStorm3D SDK)
  cube_ogles2   ogles2.library 1.3 (OpenGL ES 2.0, with shaders)

ogles3.library has no cube: it cannot run on MorphOS (TinyGL has no
OpenGL 3).

To run (emulated Amiga):

1. MorphOS side: quarktexng.library (quarktex/build/morphos/) in MorphUAE's
   Libs/ drawer, "Native code (uaenative)" on, RTG on. Reset.
2. Amiga side: the library to test in LIBS: (quarktex/build/amiga/):
   Warp3D.library, agl.library, minigl.library, ogles2.library.
3. A 15-, 16- or 32-bit RTG Workbench screen.
4. Start a program from the Shell (it prints the frame rate every 5 s) or
   from Workbench. Quit with the close gadget, Esc or Ctrl-C.

If a library is missing or refuses, the program says so in the Shell, and
QuarkTexNGLog.txt (next to MorphUAE, or in T:) says why on the host side.
cube_ogles2 needs a Radeon that TinyGL runs GLSL shaders on (R500 or newer).

Building (from quarktex/):

  PATH=/opt/amiga/bin:$PATH make -f cubes/Makefile

-> build/cubes/. The m68k compiler here has no C library, so the programs
are linked with -nostdlib and start through cubes/minirt.c (entry point,
library bases, Workbench start-up, memset/memcpy/strcmp); cube_common.h
prints through dos VPrintf (numbers as %ld/%lu) and has its own sine and
cosine.

The two SDKs are in quarktex/sdk/ (fetched 2026-12-08, third-party, not
part of the QuarkTex repository):
- ogles2-1.3.1-sdk: github.com/ladislawv/ogles2 release v1.3.1 (MIT; the
  SHA256 matched the release's SHA256SUMS).
- PiStorm3D: Aminet util/libs/PiStorm3D.lha (version 30.0); its SDK's
  dispatch table matches QuarkTex's minigl.library (205 entries, same
  order). PiStorm3D/demos/cube and gears are ready-made MiniGL programs
  that can be tried too.
