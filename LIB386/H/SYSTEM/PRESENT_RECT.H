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

/* The GL viewport for drawing the picture: the same rect, rounded to integers
 * and with the origin flipped to GL's bottom-left. Kept next to the mapping so
 * the two cannot drift apart silently -- they are allowed to differ by at most
 * the rounding, which §11.5's Gate 2 measures. */
void PresentRect_GlViewport(const T_PresentRect *rect, U32 outH, S32 *vx, S32 *vy, S32 *vw,
                            S32 *vh);

#ifdef __cplusplus
}
#endif

#endif /* PRESENT_RECT_H */
