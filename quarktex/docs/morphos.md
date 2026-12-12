# QuarkTex NG on MorphOS: MorphUAE and TinyGL

Status: Warp3D, agl.library (StormMESA), minigl.library and ogles2.library
(OpenGL ES 2.0) written and built, not yet run on MorphOS (2026-12-02).
ogles3.library (OpenGL ES 3.0/3.1) cannot run on TinyGL, which has no
OpenGL 3: its contexts are refused.

## The idea

On Windows, QuarkTex NG's 68k libraries reach the host through WinUAE's
`uaenative.library` and draw with the PC's OpenGL. On MorphOS the same 68k
libraries reach the host through MorphUAE's `uaenative.library` and draw
with TinyGL, MorphOS's OpenGL. Warp3D.library and ogles2.library can be
NG 1.1's; agl.library and minigl.library must be ones built from this
branch (see "Byte order" below). All of them work with the Windows host as
before.

```
Warp3D.library, agl.library, minigl.library, ogles2.library (68k)
        │  command buffer, uaenative.library call_function
        ▼
MorphUAE: uaenative.c / uaenative-morphos.c
        │  OpenLibrary("quarktexng.library"), then direct calls
        ▼
quarktexng.library (native PowerPC, host/morphos/)
        quarktex_morphos.cpp   qt_* functions, contexts, presenting
        host/gldecode.cpp      the command buffer (shared with Windows)
        host/w3d.cpp           Warp3D commands (shared with Windows)
        ffp_tinygl.cpp         w3d.cpp's OpenGL 1.1 calls on TinyGL
        (agl's and minigl's OpenGL calls go from gldecode.cpp to TinyGL directly)
        host/mgl.cpp           minigl's vertex arrays and multitexture
        host/ogles2.cpp        OpenGL ES 2.0 commands (shared with Windows),
                               on TinyGL's OpenGL 2.1 (tinygl3.auto.h)
        │
        ▼
tinygl.library
```

## MorphUAE: uaenative.library

MorphUAE had no UAE Native Interface. It now has WinUAE's `uaenative.library`
(version 1, the same LVOs, handles and error codes), built into the boot ROM
area like its bsdsocket.library and created at boot when native code is
allowed:

- GUI: General, Misc, "Host 3D (native code)"; config file `native_code=true`.
  Off by default, as in WinUAE: a native library runs unprotected. Takes
  effect after a reset.
- A native library is a MorphOS library `<name>.library`, looked for in
  `PROGDIR:Libs/` and then `LIBS:`. Its base is a `struct UniMorphOSBase`
  (`host/morphos/uni_morphos.h`, the same header as MorphUAE's
  `include/uni_morphos.h`), whose `uni_symbol` gives the addresses that
  `dlsym` gives on Windows and Linux.
- The asynchronous calls run synchronously, and the time spent in a native
  function is not added to the emulated time. QuarkTex uses neither.
- One addition: a library that exports `uni_memory_written` gets a function
  to call after it wrote into Amiga memory itself. MorphUAE redraws only the
  RTG lines the emulated CPU wrote (and everything once a second with the
  JIT); QuarkTex's frames would not show otherwise.

## quarktexng.library

A native MorphOS library without startup code (`host/morphos/library.c`).
Its C++ gets memory from one pool and has no exceptions or RTTI
(`runtime.cpp`). Global constructors run at the first `uni_init` and
destructors when the library is expunged: `crtbegin.c` and `crtend.c` mark
the list, as gcc's own startup files would. `std::string` is instantiated
in the library itself (`string_inst.cpp`), as libstdc++'s copy would pull in
its exception runtime and libnix's stdio. The Makefile refuses a build with
undefined symbols, with constructors outside the markers, or one that does
not start with `NoExecute`.

Contexts are offscreen only, as NG's on RTG screens on Windows (phase 8):
TinyGL draws into a 3D bitmap of the context's own (the way MorphUAE's own
TinyGL display does), and at each swap the bitmap is read back
(`ReadPixelArray`, ARGB) and written into the Amiga bitmap the 68k side
names, with NG's `host/present.h`. MorphUAE then shows it as any other RTG
graphics, in a window or fullscreen. The frame is written at the swap (no
asynchronous read back as on Windows).

`ffp_tinygl.cpp` has the interface of NG's `host/ffp.h`, which emulates
OpenGL 1.1 on a 3.3 core context on Windows. TinyGL is a fixed-function
OpenGL, so the calls go to it directly, except:

- Textures are converted to RGBA8 on the CPU (`texels.h`) before upload: one
  format every TinyGL driver takes.
- Mipmap filters become the plain filters of the same kind (Warp3D textures
  have no mipmaps here).
- The Warp3D chroma test is not drawn (logged once); `W3D_Query` still says
  it is supported.
- Writing depth and stencil values draws points, as on Windows.

## agl.library

agl.library is OpenGL 1.1 for StormMESA programs; its calls go to the host
one for one. On Windows they go to the driver's compatibility context, here
to TinyGL: `host/gldecode.cpp` is compiled with TinyGL's `glXxx` macros,
which draw on `__tglContext`, the context of the current command buffer.
TinyGL's headers have all 336 functions of `gl/glFuncs.txt`; how much each
one does depends on TinyGL and the graphics card.

An agl context gets QuarkTex 0.53's model view matrix at its start, as on
Windows; when its window changes size it gets a picture of the new size and
the program sets its own viewport.

### Byte order

agl.library was written for a little-endian host: around every call whose
data the host reads or writes in Amiga memory it turned the data's bytes
around (`SWAP16/32/64`), and it kept the host's pixel store swap bytes
settings the inverse of the program's. Both are wrong on a big-endian host,
which reads Amiga memory as it is.

- The host may have `qt_host_big_endian`; the MorphOS host has it and says
  1, WinUAE's DLLs do not have it. `gl/gl.c` sets `qt_host_swaps` from it
  when it opens the host.
- With `qt_host_swaps` 0 the `SWAP` macros do nothing (`gl/gl.h`), and agl
  passes the swap bytes settings unchanged (`Miscellaneous.c`,
  `Rasterfunctions.c`, `StormMESA.c`).
- Such a library adds `QT_CONTEXT_HOST_ORDER` to its contexts' flags. The
  MorphOS host refuses agl contexts without it: NG 1.1's agl.library would
  turn every array around and draw garbage, so it gets no context and logs
  why instead.

## minigl.library

minigl.library (MiniGL 29/30, the PiStorm3D interface) passes most of its
calls on as OpenGL calls, as agl does, and sends its vertex arrays, the
multitexture calls and two blend calls as commands of its own
(`host/mgl.cpp`). Both run on TinyGL unchanged but for the includes:
`mgl.cpp` reads Amiga memory byte by byte, and TinyGL has the five
functions past OpenGL 1.1 it needs (`glActiveTexture`,
`glClientActiveTexture`, `glMultiTexCoord2f`, `glBlendEquation`,
`glBlendFuncSeparate`). A MiniGL context (`QT_CONTEXT_PLAIN`) starts with
OpenGL's own matrices, as on Windows.

The 68k library had agl's two little-endian habits in its own helpers
(`glfuncs.c`): copies of the floats, ints and doubles the host reads or
writes turned around, and the swap bytes settings inverted. With
`qt_host_swaps` 0 the copies are plain and the settings stay; the MorphOS
host refuses a minigl.library without `QT_CONTEXT_HOST_ORDER`, as it does
an old agl.library.

Building it needs MiniGL's SDK (not part of QuarkTex: Hyperion MiniGL Open
Source License): `SDK/minigl-shared-library/include` of PiStorm3D 30.0
(Aminet util/libs/PiStorm3D) as `MINIGL_SDK`, after
`minigl.library/mglgen.py`.

## ogles2.library (OpenGL ES 2.0)

NG's `host/ogles2.cpp` draws OpenGL ES 2.0 and 3.x on an OpenGL 3.3/4.3
core context on Windows. OpenGL ES 2.0 is OpenGL 2.0 with framebuffer
objects near enough, which TinyGL has (OpenGL 2.1 with GLSL 1.20, shaders
on the Radeons TinyGL drives them on), so the same file runs here:

- `QT_GL3(name)` goes to `host/morphos/tinygl3.auto.h`, generated by
  `tinygl3gen.py` from the file's own unit test stand-ins and TinyGL's
  prototypes: 107 functions forward to TinyGL, 65 (OpenGL 3 and later:
  samplers, transform feedback, uniform buffers, instancing, compute, ...)
  do nothing. Only ogles3 reaches those; `gl3::has43()` is false.
- Shaders: GLSL ES 1.00 becomes GLSL 1.20 (`glsl120Source`), not GLSL 3.30
  core. That is ES 1.00 near enough as it is; precision statements and
  qualifiers, which 1.20 lacks, are blanked, as are `#version` and
  `GL_OES_*` `#extension` lines, every line staying where it was.
  `QUARKTEX_GLSL_VERSION` (an environment variable) gives another
  `#version`, for instance 110, or none if empty.
- `GL_ALPHA`, `GL_LUMINANCE` and `GL_LUMINANCE_ALPHA` textures stay as they
  are (OpenGL 2.1 has them; core profiles need `GL_RED` and a swizzle).
- The converted copies of buffers are written with `glBufferSubData` (no
  `glCopyBufferSubData` before OpenGL 3.1).
- Framebuffer 0 is TinyGL's own drawable of the context's bitmap.
- No byte order changes on the 68k side: the host converts everything
  ogles2 sends, and on MorphOS that conversion is mostly none. Two places
  swapped by hand and do not any more on a big-endian host (`genBuffers`,
  `swapUnits`).

ogles3.library sets `QT_CONTEXT_ES3` (new, ignored on Windows) on its
contexts, and the MorphOS host refuses them with a line in the log.

Building the 68k libraries needs the PiStorm SDKs' headers (not part of
QuarkTex): `ogles2-1.3.1-sdk` and `ogles3-1.0-sdk` from
github.com/ladislawv/ogles2 and /ogles3 releases. Their `include/` goes to
`ogles2.library/oglesgen.py` and to `amiga/Makefile` as `OGLES2_SDK` and
`OGLES3_SDK` (see `build.sh`).

## Changes to the shared code

Windows builds the same as before; the host unit test passes unchanged and
has new checks.

- Byte order: the host was taken to be little-endian. `qt_swap32`
  (`gldecode.h`), the texel byte swap (`w3d.cpp`) and the pixel loads and
  stores of `present.h` now follow the host's byte order.
- `present::write` also takes top-down ARGB pictures (MorphOS's
  `ReadPixelArray`).
- `w3d.cpp` has no global `std::vector` and no `std::string` any more (no
  startup code and no libstdc++ beyond its headers in the MorphOS library).
- `uni.h`, `w3d.cpp`, `gldecode.cpp`, `mgl.cpp` and `ogles2.cpp` include
  TinyGL instead of the Windows headers on MorphOS.

## Building

The 68k libraries as before (`amiga/Makefile`). The host library with the
MorphOS SDK (`ppc-morphos-g++` 9):

```sh
./build.sh morphos          # or: make -f host/morphos/Makefile
```

gives `build/morphos/quarktexng.library`. The unit test (`./build.sh
unittest`, or `g++ -std=c++11 -Igl -o build/unittest tests/host/test.cpp`
on any host) checks the shared code, `present.h` with ARGB pictures,
`texels.h` and the GLSL 1.20 translation. After a change to `ogles2.cpp`'s
stand-ins, `make -f host/morphos/Makefile generate` makes the TinyGL bridge
again.

## Installing

1. MorphUAE with uaenative.library (this change).
2. `quarktexng.library` into MorphUAE's drawer under `Libs/`, or into `LIBS:`.
3. In the emulated Amiga: Picasso96 with uaegfx, and in `LIBS:`
   `Warp3D.library` and `ogles2.library` (NG's `Libs/` or `build/amiga/`),
   and `agl.library` and `minigl.library` from `build/amiga/` (this branch;
   NG 1.1's are refused, see "Byte order").
4. MorphUAE: Custom, a 68020 or better with FPU, RTG memory, and "Host 3D
   (native code)" on; reset.
5. Run the Warp3D, StormMESA, MiniGL or OpenGL ES 2 program on a 15-, 16-
   or 32-bit RTG screen.
   `QuarkTexNGLog.txt` (next to MorphUAE, else in `T:`) logs what failed.

## Known limits

- Not run yet: everything above is built and unit-tested on Linux, but has
  not met MorphOS, TinyGL or a real MorphUAE.
- The big-endian paths are checked by reading only: no big-endian machine
  ran the unit test, and agl.library with `qt_host_swaps` 0 has only been
  compiled.
- ogles3.library's contexts are refused (logged).
- minigl on TinyGL: as for agl, what TinyGL does not implement does
  nothing. MiniGL games are where MorphUAE's 64-bit FPU (below) matters
  most.
- ogles2 needs a card TinyGL runs GLSL shaders on; on others the shaders do
  not compile, and their info logs (which programs usually print) say why.
  Whether TinyGL takes every shader GLSL ES 1.00 allows as GLSL 1.20 is not
  known; `QUARKTEX_GLSL_VERSION` is there for trying. Shared contexts
  (`OGLES2_CCT_SHARE_WITH`) are refused.
- agl on TinyGL: what TinyGL does not implement of OpenGL 1.1 (for
  instance parts of evaluators, feedback, selection or the accumulation
  buffer, depending on the driver) does nothing. Single-buffered StormMESA
  programs that draw into GL_FRONT have not been tried on a bitmap context.
- Planar and 8-bit screens: no context (on Windows they get a host window
  over the emulator's).
- MorphUAE's FPU computes with 64-bit doubles: the libraries log NG's
  warning, and games that need the 68k's 80 bits (JK2, RTCW) compute wrong
  values, as in WinUAE without "Host (80-bit)".
- A context that grows past its first size gets a new 3D bitmap; whether
  TinyGL keeps its textures then is not known (logged).
- One MorphUAE at a time: the library's state is shared by everything that
  opens it.
