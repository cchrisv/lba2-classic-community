#ifndef PRESENT_RECT_H
#define PRESENT_RECT_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Letterbox presentation geometry, as a pure function.
 *
 * research/P3-composition-contract-v6.md §4 offers two choices: keep SDL's
 * logical presentation, or take over BOTH directions and prove the round trip.
 * The GPU present path has no SDL_Renderer -- it swaps its own GL context -- so
 * SDL_RenderCoordinatesFromWindow is unavailable and the second choice is
 * forced. This module is that takeover, kept pure so the proof (§11.5) is a
 * host test rather than a claim.
 *
 * The arithmetic deliberately REPLICATES SDL3's own LETTERBOX math
 * (SDL_render.c, UpdateLogicalPresentation + SDL_RenderCoordinatesFromWindow)
 * line for line, including its float division, its SDL_floorf on the scaled
 * extent, and its un-floored centring offset. The reason is not tidiness: the
 * software path still goes through SDL, so any divergence here would move the
 * picture and the mouse the moment the renderer fell back mid-session. The host
 * test pins the two against each other rather than against my reading of them.
 *
 * Units: everything here is in DRAWABLE PIXELS. SDL reports mouse and touch in
 * window points, which differ on a high-DPI display, so the two mapping calls
 * take the dpi scale (pixels / points) the caller reads from SDL and apply it
 * exactly where SDL does.
 */

typedef struct {
    float x; /* left edge of the picture on screen, in drawable pixels */
    float y;
    float w; /* size of the picture on screen, in drawable pixels */
    float h;
} T_PresentRect;

/* The on-screen destination rect for an fbW x fbH framebuffer presented into an
 * outW x outH drawable, aspect-fit and centred.
 *
 * Degenerate inputs (any dimension 0) yield the full output rect, matching
 * SDL's own guard; the caller cannot divide by zero downstream. */
void PresentRect_Letterbox(U32 fbW, U32 fbH, U32 outW, U32 outH, T_PresentRect *out);

/* Window point -> framebuffer pixel index, clamped into [0, fb-1].
 *
 * The clamp is not cosmetic: the mapping extrapolates linearly, so a point in a
 * letterbox bar legitimately maps outside the framebuffer, and every caller
 * (mouse picking, touch hit-testing) wants a valid index instead. This mirrors
 * WindowToSurfaceCoords, whose clamp exists for the same reason. */
void PresentRect_WindowToSurface(const T_PresentRect *rect, U32 fbW, U32 fbH, float dpiScaleX,
                                 float dpiScaleY, float winX, float winY, S32 *outX, S32 *outY);

/* Framebuffer pixel index -> the window point at the CENTRE of that pixel's
 * on-screen cell.
 *
 * The centre, not the corner, is what makes the round trip exact: the corner of
 * pixel n sits exactly on the boundary with pixel n-1 and lands on either side
 * of it depending on rounding. */
void PresentRect_SurfaceToWindow(const T_PresentRect *rect, U32 fbW, U32 fbH, float dpiScaleX,
                                 float dpiScaleY, S32 surfX, S32 surfY, float *outWinX,
                                 float *outWinY);

/* The picture's corners in GL clip space, for a viewport covering the whole
 * drawable.
 *
 * Deliberately NOT a glViewport rect. glViewport takes integers, so drawing
 * through one would round the picture to whole pixels while the mapping above
 * kept the exact rect -- and then what the player clicks and what the player
 * sees would be described by two different rectangles. Gate 2 (§11.5) is
 * precisely the requirement that they are one rectangle. Placing the quad's
 * vertices at exact clip-space coordinates instead keeps the drawn extent equal
 * to `rect` to the limit of the rasteriser's own pixel-centre rule -- which is
 * the same rule SDL's renderer applies when it draws its texture into the same
 * float rect on the software path.
 *
 * Writes eight floats: x,y for top-left, top-right, bottom-left, bottom-right,
 * in that order. */
void PresentRect_NdcQuad(const T_PresentRect *rect, U32 outW, U32 outH, float *out8);

/* The inverse, for the test that pins the two together: given a clip-space
 * coordinate pair, the drawable-pixel position it lands on. */
void PresentRect_NdcToPixel(float ndcX, float ndcY, U32 outW, U32 outH, float *px, float *py);

#ifdef __cplusplus
}
#endif

#endif /* PRESENT_RECT_H */
