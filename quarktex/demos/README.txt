Demos: PiStorm3D's demos, one per QuarkTex NG 3D library
==========================================================

PiStorm3D 30.0 comes with five MiniGL demos (cube, gears, ring, warp,
library_test) as programs only: their sources are not published (the
repository its readme names holds only the readme). So these are this
project's own versions, each built for all four libraries MorphUAE
supports. The cube is in ../cubes/.

  gears   three interlocking gears turning, lit, with a chrome-like
          reflection (sphere map), as the classic gears and PiStorm3D's
          "gears -envmap"
  ring    two linked rings tumbling: smooth lighting with a highlight, a
          striped texture repeated around them (PiStorm3D's "ring" source
          is not available; this is a guess from its name)
  warp    flying through stars: glowing streaks and a pulsing flare, all
          additive blending, as the classic MiniGL "warp"
  info    as library_test: prints what the library reports (version,
          vendor, renderer, extensions), then shows one frame of each kind
          of drawing the demos use for 3 seconds: a colour triangle, a
          textured square, two overlapping additive squares (yellow where
          red and green overlap)

Programs (build/demos/), <demo>_<library>:

  gears_warp3d  gears_agl  gears_minigl  gears_ogles2
  ring_warp3d   ring_agl   ring_minigl   ring_ogles2
  warp_warp3d   warp_agl   warp_minigl   warp_ogles2
  info_warp3d   info_agl   info_minigl   info_ogles2

The textures are made by the programs; no data files are needed. Quit
with the close gadget, Esc or Ctrl-C; from the Shell they print the frame
rate every 5 seconds. Setup on MorphUAE as for the cubes
(../cubes/README.txt): quarktexng.library in MorphUAE's Libs/, "Native
code (uaenative)" and RTG on, the library to test in the Amiga's LIBS:, a
15-, 16- or 32-bit RTG screen.

How it is built:

- demo.h: the drawing interface (coloured, optionally textured triangles;
  a matrix; texture, additive blending, back-face culling) and helpers.
- gears.c, ring.c, warp.c, info.c: the demos, written once. They light
  the corners themselves, so all four libraries show the same picture.
- render_warp3d.c: transforms and projects on the CPU (Warp3D takes window
  coordinates), texels for texture coordinates, w = 1/depth for
  perspective, W3D_FlushFrame.
- render_gl.c: agl (-DRENDER_AGL) and MiniGL (-DRENDER_MINIGL), the same
  OpenGL 1.x drawing (matrix in GL_PROJECTION, glBegin(GL_TRIANGLES)).
- render_ogles2.c: one shader pair, a streamed vertex buffer.
- main.c: the loop. ../cubes/minirt.c: start-up (no C library here).

  PATH=/opt/amiga/bin:$PATH make -f demos/Makefile     (from quarktex/)

hostcheck/: the demos built natively against a software renderer with the
backends' rules, to see a frame without an Amiga (run.sh writes
hostcheck/out/*.ppm). hostcheck/preview/ has the pictures as they should
look (frame 60 of gears and ring, 200 of warp, info); compare with what
the libraries draw. (Its rasterizer has no fill rule, so the diagonal of
warp's flare square can show as a thin dark line there; not in the demo.)
