#ifndef MORPHOS_TINYGL_H
#define MORPHOS_TINYGL_H

#include <exec/types.h>
#include <libraries/mui.h>

struct Screen;
struct Window;
struct Library;

/* TinyGL presentation backend.  The emulated frame is uploaded as a texture
 * and drawn as one textured quad into an offscreen 3D bitmap, which is then
 * blitted into the MUI window.  Scaling, aspect-correct letterboxing and
 * (optional) linear filtering are done by TinyGL.
 *
 * There is one Render MCC instance in MorphUAE, so the backend keeps a single
 * private context.  morphos-win.c falls back to the CGXVideo overlay and then
 * to the plain surface path if anything here fails.
 */
extern struct Library *TinyGLBase;

BOOL MorphTinyGL_Init(void);          /* opens tinygl.library; FALSE if missing */
void MorphTinyGL_Shutdown(void);      /* destroys context, closes the library   */
void MorphTinyGL_Destroy(void);       /* destroys context/bitmap/texture only   */

BOOL MorphTinyGL_IsAvailable(void);
BOOL MorphTinyGL_IsAttached(void);    /* a GL context currently exists          */
BOOL MorphTinyGL_IsFailed(void);
void MorphTinyGL_SetFailed(BOOL failed);

/* Draw one emulated frame.  Creates (or recreates after a window/size change)
 * the context on demand.  Returns FALSE on failure so the caller can fall back.
 */
BOOL MorphTinyGL_Present(Object *obj, struct Window *window,
                         struct Screen *screen, BOOL fullscreen,
                         BOOL live_resize,
                         const UBYTE *buffer, int pixel_format,
                         int width, int height, int pitch, int pixbytes,
                         BOOL vsync);

/* Pictures drawn over the frame (MorphUAE's 3D pictures, uni_rtg_overlay):
 * wanted() says whether there are any.  draw() is called twice, the frame
 * being at left, top, width x height of the render area: with rp NULL
 * while GL draws (MorphTinyGL_PictureCopy/Rect draw a bitmap's part with
 * GL, scaled on the GPU), then with rp on the render bitmap once the GPU
 * has finished, for blits. */
void MorphTinyGL_SetCompose(BOOL (*wanted)(void),
                            void (*draw)(struct RastPort *rp, LONG left, LONG top,
                                         LONG width, LONG height));
/* Copies width x height at x, y (from the top) of bitmap into the picture
 * texture (glCopyTexSubImage2D from it as an external read buffer: in video
 * memory).  FALSE if TinyGL could not. */
BOOL MorphTinyGL_PictureCopy(struct BitMap *bitmap, LONG x, LONG y, LONG width, LONG height);
/* Draws the part s0, t0 - s1, t1 (0..1, from the picture's top left) of the
 * copied picture at x0, y0 - x1, y1 of the render area (pixels). */
void MorphTinyGL_PictureRect(float s0, float t0, float s1, float t1,
                             float x0, float y0, float x1, float y1);

#endif /* MORPHOS_TINYGL_H */
