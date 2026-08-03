#include <SYSTEM/PRESENT_RECT.H>

#include <math.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* See PRESENT_RECT.H for why this replicates SDL rather than deriving its own
   geometry. Cross-referenced against SDL3 SDL_render.c:2600-2677 (the
   LETTERBOX arm of UpdateLogicalPresentation) and :2849-2878
   (SDL_RenderCoordinatesFromWindow). */

void PresentRect_Letterbox(U32 fbW, U32 fbH, U32 outW, U32 outH, T_PresentRect *out) {
    if (out == NULL)
        return;

    out->x = 0.0f;
    out->y = 0.0f;
    out->w = (float)outW;
    out->h = (float)outH;

    /* SDL's own guard: a zero logical size presents full-window rather than
       dividing by it. A zero OUTPUT is not SDL's case -- it cannot happen for a
       real window -- but the aspect ratio below would be a 0/0 NaN and every
       comparison against it would then be false, quietly selecting the
       pillarbox arm. Left as the full rect instead. */
    if (fbW == 0 || fbH == 0 || outW == 0 || outH == 0)
        return;

    {
        const float logicalW = (float)fbW;
        const float logicalH = (float)fbH;
        const float outputW = (float)outW;
        const float outputH = (float)outH;
        const float wantAspect = logicalW / logicalH;
        const float realAspect = outputW / outputH;

        if (fabsf(wantAspect - realAspect) < 0.0001f) {
            /* Close enough to fill: SDL takes this branch before either bar
               arm, so a 1279x720 window at 1280x720 gets no one-pixel bar. */
            return;
        }

        if (wantAspect > realAspect) {
            /* Wider than the window: bars top and bottom. */
            const float scale = outputW / logicalW;
            out->x = 0.0f;
            out->w = outputW;
            out->h = floorf(logicalH * scale);
            out->y = (outputH - out->h) / 2.0f;
        } else {
            /* Narrower than the window: bars left and right. */
            const float scale = outputH / logicalH;
            out->y = 0.0f;
            out->h = outputH;
            out->w = floorf(logicalW * scale);
            out->x = (outputW - out->w) / 2.0f;
        }
    }
}

void PresentRect_WindowToSurface(const T_PresentRect *rect, U32 fbW, U32 fbH, float dpiScaleX,
                                 float dpiScaleY, float winX, float winY, S32 *outX, S32 *outY) {
    float px;
    float py;
    S32 sx;
    S32 sy;

    if (outX == NULL || outY == NULL)
        return;

    if (rect == NULL || rect->w <= 0.0f || rect->h <= 0.0f || fbW == 0 || fbH == 0) {
        /* Nothing sensible to map through; hand back the input, which is what
           WindowToSurfaceCoords does before the renderer exists. */
        *outX = (S32)winX;
        *outY = (S32)winY;
        return;
    }

    /* Window points -> drawable pixels -> picture-relative -> framebuffer. */
    px = winX * dpiScaleX;
    py = winY * dpiScaleY;
    px = ((px - rect->x) * (float)fbW) / rect->w;
    py = ((py - rect->y) * (float)fbH) / rect->h;

    /* Truncation, matching the (S32) cast the SDL-backed path applies to
       SDL_RenderCoordinatesFromWindow's float result. It differs from floor for
       negatives -- -0.4 truncates to 0, floors to -1 -- but every negative is
       about to be clamped to 0 anyway, so the two agree after the clamp. */
    sx = (S32)px;
    sy = (S32)py;

    if (sx < 0)
        sx = 0;
    else if (sx >= (S32)fbW)
        sx = (S32)fbW - 1;
    if (sy < 0)
        sy = 0;
    else if (sy >= (S32)fbH)
        sy = (S32)fbH - 1;

    *outX = sx;
    *outY = sy;
}

void PresentRect_SurfaceToWindow(const T_PresentRect *rect, U32 fbW, U32 fbH, float dpiScaleX,
                                 float dpiScaleY, S32 surfX, S32 surfY, float *outWinX,
                                 float *outWinY) {
    if (outWinX == NULL || outWinY == NULL)
        return;

    if (rect == NULL || fbW == 0 || fbH == 0 || dpiScaleX <= 0.0f || dpiScaleY <= 0.0f) {
        *outWinX = (float)surfX;
        *outWinY = (float)surfY;
        return;
    }

    *outWinX = (rect->x + (((float)surfX + 0.5f) * rect->w) / (float)fbW) / dpiScaleX;
    *outWinY = (rect->y + (((float)surfY + 0.5f) * rect->h) / (float)fbH) / dpiScaleY;
}

void PresentRect_GlViewport(const T_PresentRect *rect, U32 outH, S32 *vx, S32 *vy, S32 *vw,
                            S32 *vh) {
    S32 x;
    S32 y;
    S32 w;
    S32 h;

    if (rect == NULL || vx == NULL || vy == NULL || vw == NULL || vh == NULL)
        return;

    x = (S32)floorf(rect->x + 0.5f);
    y = (S32)floorf(rect->y + 0.5f);
    w = (S32)floorf(rect->w + 0.5f);
    h = (S32)floorf(rect->h + 0.5f);

    if (w < 1)
        w = 1;
    if (h < 1)
        h = 1;

    *vx = x;
    /* GL's origin is bottom-left; the rect is measured from the top. */
    *vy = (S32)outH - (y + h);
    *vw = w;
    *vh = h;
}

#ifdef __cplusplus
}
#endif
