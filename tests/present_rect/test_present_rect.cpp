/* Host conformance test for the windowed-present path (LIB386/SYSTEM/WINDOW.CPP).
 *
 * The engine hands SDL the framebuffer size as the logical presentation size
 * (LETTERBOX) and lets SDL own both the on-screen present rect and the
 * window->framebuffer coordinate mapping (SDL_RenderCoordinatesFromWindow).
 * WindowToSurfaceCoords then clamps SDL's result to a valid [0, res-1] index.
 *
 * This test pins that behaviour against a headless software renderer so an SDL
 * upgrade that changes the letterbox math, or a regression in our clamp, is
 * caught in CI. The expected values were captured from SDL's actual output and
 * cross-checked against the previous hand-rolled geometry: interior points map
 * identically; the documented differences are SDL's half-pixel centring on
 * odd-gap windows and unclamped extrapolation in the bars (which the clamp
 * below absorbs).
 *
 * ---------------------------------------------------------------------------
 * P3 extension (research/P3-composition-contract-v6.md §4, §11.5 "Gate 2").
 *
 * The GPU present path swaps its own GL context and so has no SDL_Renderer to
 * ask. §4 permits that only if the candidate takes over BOTH directions and
 * proves `WindowToSurfaceCoords(present_rect(p)) == p`. The original test could
 * not serve as that proof: it checks a handful of hard-coded window points
 * against SDL, which says nothing about a round trip and nothing about the §8
 * mode matrix.
 *
 * Three groups are added below, all over the §8 matrix's twelve named modes:
 *
 *   agreement   LIB386/SYSTEM/PRESENT_RECT.CPP's rect and window->surface
 *               mapping must equal SDL's, so falling back to the software
 *               presenter mid-session cannot move the picture or the mouse.
 *   round trip  every framebuffer pixel, mapped to its on-screen centre and
 *               back, must return itself. Exhaustive per axis (the mapping is
 *               separable), and fully 2-D on a sample of modes.
 *   dpi         the same, with a 2x drawable-to-point scale, since SDL reports
 *               input in points and the GL viewport lives in pixels.
 */

#include <SDL3/SDL.h>

#include <SYSTEM/PRESENT_RECT.H>

#include <cstdio>

static int failures = 0;

/* Mirror of WINDOW.CPP WindowToSurfaceCoords' clamp, layered on SDL's mapping. */
static void mapToSurface(SDL_Renderer *r, int surfW, int surfH, int wx, int wy, int *sx, int *sy) {
    float lx = 0.0f;
    float ly = 0.0f;
    SDL_RenderCoordinatesFromWindow(r, (float)wx, (float)wy, &lx, &ly);
    int x = (int)lx;
    int y = (int)ly;
    if (x < 0) {
        x = 0;
    } else if (x >= surfW) {
        x = surfW - 1;
    }
    if (y < 0) {
        y = 0;
    } else if (y >= surfH) {
        y = surfH - 1;
    }
    *sx = x;
    *sy = y;
}

/* Build a software renderer whose output is winW x winH and whose logical
 * (framebuffer) size is surfW x surfH, matching the engine's setup. */
static SDL_Renderer *makeRenderer(int winW, int winH, int surfW, int surfH, SDL_Surface **outSurf) {
    SDL_Surface *surf = SDL_CreateSurface(winW, winH, SDL_PIXELFORMAT_ARGB8888);
    SDL_Renderer *r = SDL_CreateSoftwareRenderer(surf);
    SDL_SetRenderLogicalPresentation(r, surfW, surfH, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    *outSurf = surf;
    return r;
}

/* Present rect: centered, aspect-fit. Tolerance 1.0 absorbs SDL's half-pixel
 * centring on odd letterbox gaps. */
static void checkRect(const char *name, int winW, int winH, int surfW, int surfH, float ex, float ey,
                      float ew, float eh) {
    SDL_Surface *surf = NULL;
    SDL_Renderer *r = makeRenderer(winW, winH, surfW, surfH, &surf);
    SDL_FRect got;
    SDL_GetRenderLogicalPresentationRect(r, &got);
    if ((SDL_fabsf(got.x - ex) > 1.0f) || (SDL_fabsf(got.y - ey) > 1.0f) ||
        (SDL_fabsf(got.w - ew) > 1.0f) || (SDL_fabsf(got.h - eh) > 1.0f)) {
        std::printf("FAIL %s: rect {%.2f,%.2f,%.2f,%.2f}, want ~{%.0f,%.0f,%.0f,%.0f}\n", name, got.x,
                    got.y, got.w, got.h, ex, ey, ew, eh);
        failures++;
    }
    SDL_DestroyRenderer(r);
    SDL_DestroySurface(surf);
}

static void checkPoint(const char *name, int winW, int winH, int surfW, int surfH, int wx, int wy,
                       int esx, int esy) {
    SDL_Surface *surf = NULL;
    SDL_Renderer *r = makeRenderer(winW, winH, surfW, surfH, &surf);
    int sx = -999;
    int sy = -999;
    mapToSurface(r, surfW, surfH, wx, wy, &sx, &sy);
    if ((sx != esx) || (sy != esy)) {
        std::printf("FAIL %s: point (%d,%d) -> (%d,%d), want (%d,%d)\n", name, wx, wy, sx, sy, esx,
                    esy);
        failures++;
    }
    SDL_DestroyRenderer(r);
    SDL_DestroySurface(surf);
}

/* --- P3 §8 matrix ------------------------------------------------------------
 * The twelve modes are literal, not derived: the contract fixes them so the
 * acceptance number (132 directed switches) is reproducible across machines.
 * Bounds confirmed at RES_SWITCH.CPP:64-69 / RES_CATALOG.H:27 -- width 320-1920
 * divisible by 8, height 200-1080. */
struct Mode {
    int w;
    int h;
    const char *why;
};

static const Mode kModes[] = {
    {640, 480, "curated 4:3"},        {848, 480, "curated 16:9-ish"},
    {960, 540, "curated 16:9"},       {1280, 720, "curated 16:9"},
    {1920, 1080, "curated max width"},{320, 200, "min width, min height"},
    {1920, 200, "max width, min height"},
    {320, 1080, "min width, max height"},
    {1280, 800, "16:10"},             {1920, 816, "2.35:1"},
    {1288, 724, "width %8 not %16"},  {1176, 664, "odd/derived"},
};
static const int kModeCount = (int)(sizeof(kModes) / sizeof(kModes[0]));

/* Window sizes the matrix is presented into. Chosen to force every arm of the
 * letterbox math: exact fit, both bar directions, an odd gap (half-pixel
 * centring), and a window smaller than the framebuffer (downscale, where more
 * than one framebuffer pixel shares a window pixel). */
static const Mode kWindows[] = {
    {1280, 720, "16:9"},   {1024, 768, "4:3"},   {1366, 768, "odd gap"},
    {800, 600, "small 4:3"}, {2560, 1080, "ultrawide"}, {640, 480, "VGA"},
};
static const int kWindowCount = (int)(sizeof(kWindows) / sizeof(kWindows[0]));

/* The rect our own module computes must be bit-identical to SDL's, not merely
 * close: a half-pixel disagreement is a half-pixel jump in the picture at the
 * moment the presenter falls back. */
static void checkRectAgreesWithSdl(int winW, int winH, int fbW, int fbH) {
    SDL_Surface *surf = NULL;
    SDL_Renderer *r = makeRenderer(winW, winH, fbW, fbH, &surf);
    SDL_FRect sdlRect;
    T_PresentRect ours;
    SDL_GetRenderLogicalPresentationRect(r, &sdlRect);
    PresentRect_Letterbox((U32)fbW, (U32)fbH, (U32)winW, (U32)winH, &ours);
    if (sdlRect.x != ours.x || sdlRect.y != ours.y || sdlRect.w != ours.w || sdlRect.h != ours.h) {
        std::printf("FAIL rect-agreement %dx%d in %dx%d: ours {%.4f,%.4f,%.4f,%.4f} "
                    "SDL {%.4f,%.4f,%.4f,%.4f}\n",
                    fbW, fbH, winW, winH, ours.x, ours.y, ours.w, ours.h, sdlRect.x, sdlRect.y,
                    sdlRect.w, sdlRect.h);
        failures++;
    }
    SDL_DestroyRenderer(r);
    SDL_DestroySurface(surf);
}

/* And the window->surface mapping must agree too, over a grid that deliberately
 * includes the bars (where SDL extrapolates and both sides clamp). */
static void checkMappingAgreesWithSdl(int winW, int winH, int fbW, int fbH) {
    SDL_Surface *surf = NULL;
    SDL_Renderer *r = makeRenderer(winW, winH, fbW, fbH, &surf);
    T_PresentRect rect;
    int bad = 0;
    PresentRect_Letterbox((U32)fbW, (U32)fbH, (U32)winW, (U32)winH, &rect);

    for (int wy = -8; wy <= winH + 8 && bad == 0; wy += 7) {
        for (int wx = -8; wx <= winW + 8 && bad == 0; wx += 7) {
            int esx = -999;
            int esy = -999;
            S32 osx = -999;
            S32 osy = -999;
            mapToSurface(r, fbW, fbH, wx, wy, &esx, &esy);
            PresentRect_WindowToSurface(&rect, (U32)fbW, (U32)fbH, 1.0f, 1.0f, (float)wx, (float)wy,
                                        &osx, &osy);
            if (osx != esx || osy != esy) {
                std::printf("FAIL map-agreement %dx%d in %dx%d at (%d,%d): ours (%d,%d) "
                            "SDL (%d,%d)\n",
                            fbW, fbH, winW, winH, wx, wy, (int)osx, (int)osy, esx, esy);
                failures++;
                bad = 1; /* one report per configuration is enough to act on */
            }
        }
    }
    SDL_DestroyRenderer(r);
    SDL_DestroySurface(surf);
}

/* §4's actual requirement. The mapping is separable, so exhausting each axis
 * exhausts the plane: x depends only on rect.x/rect.w/fbW, y only on the
 * others. `full2d` additionally walks the plane for the smaller modes, which
 * costs little and would catch a future non-separable change. */
static int roundTripOne(const T_PresentRect *rect, int fbW, int fbH, float dpi, int sx, int sy,
                        int winW, int winH, int *reported) {
    float wx = 0.0f;
    float wy = 0.0f;
    S32 bx = -999;
    S32 by = -999;
    PresentRect_SurfaceToWindow(rect, (U32)fbW, (U32)fbH, dpi, dpi, sx, sy, &wx, &wy);
    PresentRect_WindowToSurface(rect, (U32)fbW, (U32)fbH, dpi, dpi, wx, wy, &bx, &by);
    if (bx == sx && by == sy)
        return 1;
    if (!*reported) {
        std::printf("FAIL round-trip %dx%d in %dx%d dpi %.1f: (%d,%d) -> (%.4f,%.4f) -> "
                    "(%d,%d)\n",
                    fbW, fbH, winW, winH, dpi, sx, sy, wx, wy, (int)bx, (int)by);
        failures++;
        *reported = 1; /* one report per configuration; the rest would be noise */
    }
    return 0;
}

static void checkRoundTrip(int winW, int winH, int fbW, int fbH, float dpi, int full2d) {
    T_PresentRect rect;
    int reported = 0;
    int sx;
    int sy;
    PresentRect_Letterbox((U32)fbW, (U32)fbH, (U32)((float)winW * dpi), (U32)((float)winH * dpi),
                          &rect);

    /* Separable, so exhausting each axis exhausts the plane. */
    for (sx = 0; sx < fbW; sx++)
        roundTripOne(&rect, fbW, fbH, dpi, sx, 0, winW, winH, &reported);
    for (sy = 0; sy < fbH; sy++)
        roundTripOne(&rect, fbW, fbH, dpi, 0, sy, winW, winH, &reported);

    if (full2d) {
        for (sy = 0; sy < fbH; sy++)
            for (sx = 0; sx < fbW; sx++)
                roundTripOne(&rect, fbW, fbH, dpi, sx, sy, winW, winH, &reported);
    }
}

/* Gate 2's actual subject: what is DRAWN and what is MAPPED must be the same
 * rectangle. The quad's clip-space corners are converted back to drawable
 * pixels and required to reproduce `rect` -- not approximately, but to within
 * the float round-trip -- so there is no second, rounded rectangle anywhere in
 * the presenter for the mapping to disagree with. */
static void checkDrawnEqualsMapped(int winW, int winH, int fbW, int fbH) {
    T_PresentRect rect;
    float quad[8];
    float x0;
    float y0;
    float x1;
    float y1;
    PresentRect_Letterbox((U32)fbW, (U32)fbH, (U32)winW, (U32)winH, &rect);
    PresentRect_NdcQuad(&rect, (U32)winW, (U32)winH, quad);
    PresentRect_NdcToPixel(quad[0], quad[1], (U32)winW, (U32)winH, &x0, &y0);
    PresentRect_NdcToPixel(quad[6], quad[7], (U32)winW, (U32)winH, &x1, &y1);

    /* 1/512 px: far below anything visible, far above float noise at 2560. */
    if (SDL_fabsf(x0 - rect.x) > 0.002f || SDL_fabsf(y0 - rect.y) > 0.002f ||
        SDL_fabsf(x1 - (rect.x + rect.w)) > 0.002f ||
        SDL_fabsf(y1 - (rect.y + rect.h)) > 0.002f) {
        std::printf("FAIL drawn-vs-mapped %dx%d in %dx%d: quad covers "
                    "[%.4f,%.4f..%.4f,%.4f], rect is [%.4f,%.4f..%.4f,%.4f]\n",
                    fbW, fbH, winW, winH, x0, y0, x1, y1, rect.x, rect.y, rect.x + rect.w,
                    rect.y + rect.h);
        failures++;
    }

    /* The quad must also be the right way up and non-degenerate: a sign error
       in the Y flip would still round-trip. */
    if (!(quad[0] < quad[2]) || !(quad[1] > quad[5])) {
        std::printf("FAIL quad orientation %dx%d in %dx%d: x %.4f..%.4f y %.4f..%.4f\n", fbW, fbH,
                    winW, winH, quad[0], quad[2], quad[1], quad[5]);
        failures++;
    }
}

/* And the texel a screen pixel DISPLAYS must be the texel a click there MAPS
 * to, within the offset SDL's own convention already carries:
 * SDL_RenderCoordinatesFromWindow maps the point p, while the pixel drawn at
 * column p is sampled at its centre p+0.5. Half a screen pixel, converted to
 * texels, is fbW/rect.w / 2 -- negligible when the picture is magnified, and
 * more than a texel when it is shrunk. Plus one for the truncation on each
 * side.
 *
 * The software path carries the identical offset, so this bounds the
 * divergence rather than removing it. What it does catch is the failure that
 * matters: a mapping computed against a DIFFERENT rectangle from the one drawn
 * drifts linearly across the window and blows through this bound long before
 * the far edge. */
static void checkDisplayedMatchesMapped(int winW, int winH, int fbW, int fbH) {
    T_PresentRect rect;
    int px;
    int reported = 0;
    PresentRect_Letterbox((U32)fbW, (U32)fbH, (U32)winW, (U32)winH, &rect);
    if (rect.w <= 0.0f)
        return;

    for (px = 0; px < winW; px++) {
        const float centre = (float)px + 0.5f;
        int displayed;
        S32 mapped = 0;
        S32 unusedY = 0;
        if (centre < rect.x || centre >= rect.x + rect.w)
            continue; /* letterbox bar: nothing is displayed there */
        displayed = (int)(((centre - rect.x) * (float)fbW) / rect.w);
        if (displayed >= fbW)
            displayed = fbW - 1;
        PresentRect_WindowToSurface(&rect, (U32)fbW, (U32)fbH, 1.0f, 1.0f, (float)px, 0.0f, &mapped,
                                    &unusedY);
        {
            const float texelsPerScreenPixel = (float)fbW / rect.w;
            const int bound = 1 + (int)(texelsPerScreenPixel * 0.5f + 0.5f);
            const int delta = displayed - (int)mapped;
            if (delta <= bound && delta >= -bound)
                continue;
        }
        {
            if (!reported) {
                std::printf("FAIL displayed-vs-mapped %dx%d in %dx%d at column %d: displays "
                            "texel %d, maps to %d\n",
                            fbW, fbH, winW, winH, px, displayed, (int)mapped);
                failures++;
                reported = 1;
            }
        }
    }
}

int main() {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::printf("test_present_rect: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    /* --- present rect: centered, aspect-fit ----------------------------- */
    checkRect("1:1", 640, 480, 640, 480, 0, 0, 640, 480);
    checkRect("pillarbox 4:3-in-16:9", 1280, 720, 640, 480, 160, 0, 960, 720);
    checkRect("letterbox 16:9-in-4:3", 1024, 768, 1280, 720, 0, 96, 1024, 576);
    checkRect("integer 2x", 640, 480, 320, 240, 0, 0, 640, 480);
    checkRect("odd panel 1366x768", 1366, 768, 640, 480, 171, 0, 1024, 768);

    /* --- coordinate mapping: interior is exact -------------------------- */
    checkPoint("1:1 centre", 640, 480, 640, 480, 320, 240, 320, 240);
    checkPoint("pillarbox centre", 1280, 720, 640, 480, 640, 360, 320, 240);
    checkPoint("letterbox centre", 1024, 768, 1280, 720, 512, 384, 640, 360);
    checkPoint("integer 2x centre", 640, 480, 320, 240, 320, 240, 160, 120);

    /* --- bars and corners clamp to a valid index ------------------------ */
    checkPoint("pillarbox left bar", 1280, 720, 640, 480, 0, 0, 0, 0);
    checkPoint("pillarbox far corner", 1280, 720, 640, 480, 1279, 719, 639, 479);
    checkPoint("letterbox far corner", 1024, 768, 1280, 720, 1023, 767, 1278, 719);
    checkPoint("negative coords clamp", 1280, 720, 640, 480, -50, -50, 0, 0);

    /* --- P3 §4 / Gate 2: the takeover, over the §8 matrix ---------------- */
    for (int m = 0; m < kModeCount; m++) {
        for (int w = 0; w < kWindowCount; w++) {
            checkRectAgreesWithSdl(kWindows[w].w, kWindows[w].h, kModes[m].w, kModes[m].h);
            checkMappingAgreesWithSdl(kWindows[w].w, kWindows[w].h, kModes[m].w, kModes[m].h);
            checkDrawnEqualsMapped(kWindows[w].w, kWindows[w].h, kModes[m].w, kModes[m].h);
            checkDisplayedMatchesMapped(kWindows[w].w, kWindows[w].h, kModes[m].w, kModes[m].h);
            /* dpi 1.0 is the ordinary display; 2.0 is a Retina/hidpi window,
               where SDL reports input in points and the GL viewport is in
               pixels -- the case a points-vs-pixels mix-up would break. */
            checkRoundTrip(kWindows[w].w, kWindows[w].h, kModes[m].w, kModes[m].h, 1.0f, 0);
            checkRoundTrip(kWindows[w].w, kWindows[w].h, kModes[m].w, kModes[m].h, 2.0f, 0);
        }
    }
    /* Full-plane sweep on the smallest and a mid-size mode: cheap, and it would
       catch a future change that made the mapping non-separable. */
    checkRoundTrip(1280, 720, 320, 200, 1.0f, 1);
    checkRoundTrip(1024, 768, 640, 480, 1.0f, 1);
    checkRoundTrip(800, 600, 848, 480, 1.0f, 1);

    SDL_Quit();
    if (failures != 0) {
        std::printf("test_present_rect: %d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("test_present_rect: ok\n");
    return 0;
}
