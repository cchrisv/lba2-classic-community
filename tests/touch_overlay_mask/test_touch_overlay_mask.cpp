/* The touch overlay's pixel classification, against the rasteriser it replaces.
 *
 * research/P3-composition-contract-v6.md §10 requires the GPU overlay composite
 * to be exact by construction and, because touch geometry is computed from
 * normalised coordinates through truncating casts with inclusive endpoints and
 * clamped corner radii, it requires the touch cases to be exercised at every one
 * of the §8 matrix's twelve modes -- "a GPU mask generator can agree at 640x480
 * and differ by an edge pixel at 1288x724". It offers an alternative: exhaustive
 * unit tests of the mask generation against the CPU mask rules over the full
 * legal dimension range.
 *
 * This test does both, split by what is affordable:
 *
 *   EQUIVALENCE, over the twelve modes plus the extremes of the legal range.
 *       Three renderings are compared, byte for byte, over identical noisy
 *       backgrounds, for three pressed patterns:
 *
 *         FROZEN   a verbatim transcription of the pre-change rasteriser, taken
 *                  from engine commit 9e519ab9's SOURCES/TOUCH_INPUT.CPP --
 *                  its own button table, its own geometry, its own blend
 *                  arithmetic, sharing nothing with the engine. This is what
 *                  makes "the refactor changed no pixel" a measurement.
 *         DIRECT   the engine's TouchDraw_RenderDirect (the same rasteriser
 *                  after the move, and the runtime fallback).
 *         MASK     TouchDraw_BuildMask + TouchDraw_ApplyMask, the description
 *                  the GPU shader will consume.
 *
 *       FROZEN vs DIRECT catches a geometry or layout change; DIRECT vs MASK
 *       catches a classification or blend-chain error. Comparing only the last
 *       two would prove nothing about the first, since they share their
 *       geometry helpers.
 *
 *       Do not "tidy" the frozen copy to call into the engine. Its whole value
 *       is that it is the old code.
 *
 *   OVERLAP CENSUS, exhaustive over the whole legal range (widths 320..1920 in
 *       steps of 8, heights 200..1080). The mask can only represent a pixel
 *       covered by ONE button, so where the layout covers a pixel twice the
 *       presenter must fall back. Checked geometrically -- bounding boxes,
 *       which contain the rounded rects and the glyph runs -- so it costs
 *       rectangle arithmetic rather than 177,081 full-screen mask builds.
 *
 *       The census is NOT "no mode overlaps": five do, and this test pins
 *       exactly which. See kOverlapHeights below.
 *
 * THE FONT IS SYNTHETIC, deliberately. The real Font8x8 has empty glyphs and
 * sparse rows; a pattern with every bit position set somewhere exercises more
 * of the label path, including glyphs that reach the edges of their cell. What
 * matters here is that both paths read the same font, not which font it is.
 */

#include "TOUCH_OVERLAY_DRAW.H"

#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" U8 Font8x8[256 * 8];
extern "C" U32 SizeChar = 8;
U8 Font8x8[256 * 8];

static int failures = 0;

static void buildFont(void) {
    /* Deterministic, dense, and different for every character and row, so a
       glyph pixel landing in the wrong place cannot coincide with the right
       answer. Bit 7 and bit 0 are set on some rows of every character, which
       is what puts glyph pixels on the left and right edges of the cell. */
    for (int c = 0; c < 256; c++)
        for (int r = 0; r < 8; r++)
            Font8x8[c * 8 + r] = (U8)((c * 31 + r * 17 + (r == 3 ? 0x81 : 0)) & 0xFF);
}

/* --- the five heights where the shipped layout covers a pixel twice ---------
 *
 * Found by this test, not by inspection. The D-pad's UP button ends at
 * floor(0.698 * height) and LEFT/RIGHT begin at floor(0.702 * height); the gap
 * is 0.004 * height, which is under one pixel for any height below 250, and at
 * these five values the two land on the SAME row. Their x ranges always
 * intersect, so one row of about a dozen pixels belongs to two buttons.
 *
 * This is a pre-existing property of the shipped software renderer, not
 * something the GPU path introduced: today those pixels are simply blended
 * four times instead of two, which is a slightly darker seam nobody has
 * noticed. It matters here only because a single-owner mask cannot describe
 * it, so TouchDraw_BuildMask reports the mode and the presenter composites the
 * touch overlay on the CPU for it -- correct, and the runtime degradation §10
 * permits.
 *
 * No production mode is affected: every height below 250 is far under any real
 * display, none of the §8 matrix's twelve modes is in the set, and above 249
 * the gap exceeds a pixel and the case cannot arise. Whether to nudge the
 * layout so it cannot arise at all is a UI decision, deliberately left to the
 * owner rather than taken inside a rendering change.
 *
 * If this list ever needs editing, the layout moved; look at why. */
static const int kOverlapHeights[] = {205, 215, 225, 235, 245};
static const int kOverlapHeightCount = (int)(sizeof(kOverlapHeights) / sizeof(kOverlapHeights[0]));

static int heightOverlapsByDesign(int h) {
    int i;
    for (i = 0; i < kOverlapHeightCount; i++)
        if (kOverlapHeights[i] == h)
            return 1;
    return 0;
}

/* ---- frozen oracle, transcribed from 9e519ab9 ----------------------------
 * SOURCES/TOUCH_INPUT.CPP, the button table and the three drawing helpers,
 * unchanged apart from the names (the scancode field is dropped: it plays no
 * part in what gets drawn). */

struct FrozenButton {
    const char *label;
    float cx;
    float cy;
    float rx;
    float ry;
};

static const FrozenButton kFrozenButtons[14] = {
    {"ESC", 0.065f, 0.045f, 0.055f, 0.038f},  {"HIDE", 0.48f, 0.045f, 0.055f, 0.038f},
    {"MEN", 0.85f, 0.045f, 0.055f, 0.038f},   {"CAM", 0.96f, 0.045f, 0.045f, 0.038f},
    {"U", 0.10f, 0.65f, 0.055f, 0.048f},      {"D", 0.10f, 0.85f, 0.055f, 0.048f},
    {"L", 0.04f, 0.75f, 0.040f, 0.048f},      {"R", 0.16f, 0.75f, 0.040f, 0.048f},
    {"MD", 0.68f, 0.84f, 0.055f, 0.045f},     {"ACT", 0.81f, 0.84f, 0.065f, 0.050f},
    {"USE", 0.94f, 0.84f, 0.055f, 0.045f},    {"THR", 0.68f, 0.95f, 0.055f, 0.045f},
    {"INV", 0.81f, 0.95f, 0.055f, 0.045f},    {"W", 0.94f, 0.95f, 0.055f, 0.045f},
};

static void frozenBlendPixel(U32 *pixel, U8 r, U8 g, U8 b, U8 a) {
    U32 src = *pixel;
    U8 sr = (U8)(src >> 16);
    U8 sg = (U8)(src >> 8);
    U8 sb = (U8)(src);
    U8 ia = (U8)(255 - a);
    *pixel = ((U32)0xFF << 24) | ((U32)((sr * ia + r * a) / 255) << 16) |
             ((U32)((sg * ia + g * a) / 255) << 8) | ((U32)((sb * ia + b * a) / 255));
}

static void frozenDrawStringARGB(U32 *fb, S32 pitchInPixels, S32 x, S32 y, const char *str, U8 r,
                                 U8 g, U8 b, U8 a, U32 fbW, U32 fbH) {
    U8 character;
    while ((character = (U8)*str++) != 0) {
        U8 *glyph = &Font8x8[character * SizeChar];
        for (U32 row = 0; row < SizeChar; row++) {
            U8 line = glyph[row];
            U32 mask = 0x80;
            for (U32 col = 0; col < SizeChar; col++) {
                if (line & mask) {
                    S32 px = x + (S32)col;
                    S32 py = y + (S32)row;
                    if (px >= 0 && py >= 0 && (U32)px < fbW && (U32)py < fbH)
                        frozenBlendPixel(&fb[py * pitchInPixels + px], r, g, b, a);
                }
                mask >>= 1;
            }
        }
        x += (S32)SizeChar;
    }
}

static void frozenDrawFilledRoundRect(U32 *fb, S32 pitchInPixels, S32 x0, S32 y0, S32 x1, S32 y1,
                                      U8 r, U8 g, U8 b, U8 a, S32 radius) {
    if (x0 > x1) {
        S32 t = x0;
        x0 = x1;
        x1 = t;
    }
    if (y0 > y1) {
        S32 t = y0;
        y0 = y1;
        y1 = t;
    }
    if (radius < 0)
        radius = 0;
    if (radius > (x1 - x0) / 2)
        radius = (x1 - x0) / 2;
    if (radius > (y1 - y0) / 2)
        radius = (y1 - y0) / 2;

    S32 rsq = radius * radius;
    S32 xlim = pitchInPixels - 1;
    for (S32 y = y0; y <= y1 && y >= 0; y++) {
        U32 *row = fb + y * pitchInPixels;
        for (S32 x = x0; x <= x1 && x >= 0 && x <= xlim; x++) {
            S32 inside = 1;
            if (x < x0 + radius && y < y0 + radius) {
                S32 dx = (x0 + radius - 1) - x;
                S32 dy = (y0 + radius - 1) - y;
                if (dx * dx + dy * dy > rsq)
                    inside = 0;
            } else if (x > x1 - radius && y < y0 + radius) {
                S32 dx = x - (x1 - radius + 1);
                S32 dy = (y0 + radius - 1) - y;
                if (dx * dx + dy * dy > rsq)
                    inside = 0;
            } else if (x < x0 + radius && y > y1 - radius) {
                S32 dx = (x0 + radius - 1) - x;
                S32 dy = y - (y1 - radius + 1);
                if (dx * dx + dy * dy > rsq)
                    inside = 0;
            } else if (x > x1 - radius && y > y1 - radius) {
                S32 dx = x - (x1 - radius + 1);
                S32 dy = y - (y1 - radius + 1);
                if (dx * dx + dy * dy > rsq)
                    inside = 0;
            }
            if (inside)
                frozenBlendPixel(&row[x], r, g, b, a);
        }
    }
}

static void frozenRender(U32 *frameBuffer, U32 pitch, U32 width, U32 height, const U8 *pressed) {
    S32 pitchPixels = (S32)(pitch / sizeof(U32));

    for (S32 i = 0; i < 14; i++) {
        const FrozenButton *btn = &kFrozenButtons[i];
        S32 x0 = (S32)((btn->cx - btn->rx) * (float)width);
        S32 y0 = (S32)((btn->cy - btn->ry) * (float)height);
        S32 x1 = (S32)((btn->cx + btn->rx) * (float)width);
        S32 y1 = (S32)((btn->cy + btn->ry) * (float)height);

        if (x0 < 0)
            x0 = 0;
        if (y0 < 0)
            y0 = 0;
        if (x1 >= (S32)width)
            x1 = (S32)width - 1;
        if (y1 >= (S32)height)
            y1 = (S32)height - 1;
        if (x0 > x1 || y0 > y1)
            continue;

        U8 alpha = pressed[i] ? 180 : 100;
        U8 r = pressed[i] ? 200 : 80;
        U8 g = pressed[i] ? 200 : 80;
        U8 b8 = pressed[i] ? 200 : 80;
        S32 radius = 6;

        frozenDrawFilledRoundRect(frameBuffer, pitchPixels, x0, y0, x1, y1, r, g, b8, alpha,
                                  radius);
        frozenDrawFilledRoundRect(frameBuffer, pitchPixels, x0, y0, x1, y1, 255, 255, 255, 60,
                                  radius);

        if (btn->label && btn->label[0]) {
            S32 textW = (S32)(strlen(btn->label) * SizeChar);
            S32 textH = (S32)SizeChar;
            S32 tx = ((x0 + x1) / 2) - (textW / 2);
            S32 ty = ((y0 + y1) / 2) - (textH / 2);
            frozenDrawStringARGB(frameBuffer, pitchPixels, tx, ty, btn->label, 255, 255, 255, 220,
                                 width, height);
        }
    }
}

struct Mode {
    int w;
    int h;
    const char *why;
};

/* §8's twelve, verbatim, plus the corners of the legal range that the twelve
   already include and a couple of odd sizes either side of them. */
static const Mode kModes[] = {
    {640, 480, "curated 4:3"},
    {848, 480, "curated 16:9-ish"},
    {960, 540, "curated 16:9"},
    {1280, 720, "curated 16:9"},
    {1920, 1080, "curated max width"},
    {320, 200, "min width, min height"},
    {1920, 200, "max width, min height"},
    {320, 1080, "min width, max height"},
    {1280, 800, "16:10"},
    {1920, 816, "2.35:1"},
    {1288, 724, "width %8 not %16"},
    {1176, 664, "odd/derived"},
    {328, 208, "just off the minimum"},
    {1912, 1072, "just off the maximum"},
    {512, 1080, "tall and narrow"},
};
static const int kModeCount = (int)(sizeof(kModes) / sizeof(kModes[0]));

/* A background that varies in all three channels and across both axes, so
   every table row is indexed by many different bytes. */
static void fillBackground(U32 *fb, int w, int h) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            fb[y * w + x] = 0xFF000000u | ((U32)((x * 7 + y * 3) & 0xFF) << 16) |
                            ((U32)((x * 3 + y * 11) & 0xFF) << 8) | (U32)((x + y * 5) & 0xFF);
}

static size_t countDiff(const U32 *a, const U32 *b, size_t pixels, size_t *firstAt) {
    size_t i;
    size_t differing = 0;
    for (i = 0; i < pixels; i++) {
        if (a[i] != b[i]) {
            if (differing == 0)
                *firstAt = i;
            differing++;
        }
    }
    return differing;
}

static void compare(const U32 *a, const U32 *b, size_t pixels, int w, const char *lhs,
                    const char *rhs, int fbW, int fbH, const char *what) {
    size_t firstAt = 0;
    const size_t differing = countDiff(a, b, pixels, &firstAt);
    if (differing == 0)
        return;
    std::printf("FAIL %dx%d %s: %s vs %s -- %zu pixel(s) differ; first at (%d,%d) %08X vs %08X\n",
                fbW, fbH, what, lhs, rhs, differing, (int)(firstAt % (size_t)w),
                (int)(firstAt / (size_t)w), a[firstAt], b[firstAt]);
    failures++;
}

static void checkEquivalence(int w, int h, const U8 *pressed, const char *what) {
    const size_t pixels = (size_t)w * (size_t)h;
    U32 *frozen = (U32 *)malloc(pixels * sizeof(U32));
    U32 *direct = (U32 *)malloc(pixels * sizeof(U32));
    U32 *viaMask = (U32 *)malloc(pixels * sizeof(U32));
    U32 *pristine = (U32 *)malloc(pixels * sizeof(U32));
    U8 *mask = (U8 *)malloc(TOUCH_MASK_BYTES(w, h));
    int maskUsable;

    if (frozen == NULL || direct == NULL || viaMask == NULL || pristine == NULL || mask == NULL) {
        std::printf("FAIL %dx%d %s: out of memory\n", w, h, what);
        failures++;
        free(frozen);
        free(direct);
        free(viaMask);
        free(pristine);
        free(mask);
        return;
    }

    fillBackground(pristine, w, h);
    memcpy(frozen, pristine, pixels * sizeof(U32));
    memcpy(direct, pristine, pixels * sizeof(U32));
    memcpy(viaMask, pristine, pixels * sizeof(U32));

    /* FROZEN vs DIRECT holds at EVERY legal size, including the five where the
       buttons overlap: the overlap is a property of the layout, which both
       rasterise the same way. */
    frozenRender(frozen, (U32)(w * 4), (U32)w, (U32)h, pressed);
    TouchDraw_RenderDirect(direct, (U32)(w * 4), (U32)w, (U32)h, pressed);
    compare(frozen, direct, pixels, w, "frozen 9e519ab9", "TouchDraw_RenderDirect", w, h, what);

    /* A comparison of two buffers neither path touched would also pass. */
    if (memcmp(pristine, frozen, pixels * sizeof(U32)) == 0) {
        std::printf("FAIL %dx%d %s: the overlay drew nothing at all\n", w, h, what);
        failures++;
    }

    maskUsable = TouchDraw_BuildMask(mask, (U32)w, (U32)h) ? 1 : 0;
    {
        const int expected = heightOverlapsByDesign(h) ? 0 : 1;
        if (maskUsable != expected) {
            std::printf("FAIL %dx%d %s: BuildMask returned %d, expected %d\n", w, h, what,
                        maskUsable, expected);
            failures++;
        }
    }

    if (maskUsable) {
        TouchDraw_ApplyMask(viaMask, (U32)(w * 4), (U32)w, (U32)h, mask, pressed);
        compare(direct, viaMask, pixels, w, "TouchDraw_RenderDirect", "mask + LUT", w, h, what);
    }
    /* When the mask is unusable there is nothing to compare, and comparing
       would assert exactness where it is known not to hold. The presenter
       draws directly at those modes. */

    free(frozen);
    free(direct);
    free(viaMask);
    free(pristine);
    free(mask);
}

/* --- exhaustive non-overlap ------------------------------------------------
 * A pixel may be classified by at most one button. Bodies live inside their
 * button rect; labels live inside the glyph run's box. Requiring all of those
 * boxes to be pairwise disjoint is stronger than requiring the drawn pixels to
 * be, which is the right direction for a guarantee. */
struct Box {
    int x0;
    int y0;
    int x1;
    int y1;
    int valid;
};

static int overlaps(const Box *a, const Box *b) {
    if (!a->valid || !b->valid)
        return 0;
    return !(a->x1 < b->x0 || b->x1 < a->x0 || a->y1 < b->y0 || b->y1 < a->y0);
}

static int checkNoOverlapAt(int w, int h) {
    Box body[TOUCH_OVERLAY_BUTTON_COUNT];
    Box label[TOUCH_OVERLAY_BUTTON_COUNT];
    const T_TouchButton *buttons = TouchDraw_Buttons();
    int i;
    int j;

    for (i = 0; i < TOUCH_OVERLAY_BUTTON_COUNT; i++) {
        S32 x0;
        S32 y0;
        S32 x1;
        S32 y1;
        body[i].valid = 0;
        label[i].valid = 0;
        if (!TouchDraw_ButtonRect((U32)i, (U32)w, (U32)h, &x0, &y0, &x1, &y1))
            continue;
        body[i].x0 = x0;
        body[i].y0 = y0;
        body[i].x1 = x1;
        body[i].y1 = y1;
        body[i].valid = 1;

        if (buttons[i].label != NULL && buttons[i].label[0] != '\0') {
            const int textW = (int)(strlen(buttons[i].label) * SizeChar);
            const int tx = ((x0 + x1) / 2) - (textW / 2);
            const int ty = ((y0 + y1) / 2) - ((int)SizeChar / 2);
            label[i].x0 = tx;
            label[i].y0 = ty;
            label[i].x1 = tx + textW - 1;
            label[i].y1 = ty + (int)SizeChar - 1;
            label[i].valid = 1;
        }
    }

    for (i = 0; i < TOUCH_OVERLAY_BUTTON_COUNT; i++) {
        for (j = i + 1; j < TOUCH_OVERLAY_BUTTON_COUNT; j++) {
            if (overlaps(&body[i], &body[j]) || overlaps(&label[i], &label[j]) ||
                overlaps(&label[i], &body[j]) || overlaps(&label[j], &body[i]))
                return 0;
        }
    }
    return 1;
}

int main() {
    static const U8 kNone[TOUCH_OVERLAY_BUTTON_COUNT] = {0};
    static const U8 kAll[TOUCH_OVERLAY_BUTTON_COUNT] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    /* Alternating, so a compositor that read the wrong button's pressed flag
       would land on the wrong table row for half the buttons. */
    static const U8 kMixed[TOUCH_OVERLAY_BUTTON_COUNT] = {1, 0, 1, 0, 1, 0, 1,
                                                          0, 1, 0, 1, 0, 1, 0};
    int m;
    int w;
    int h;
    int overlapModes = 0;
    int firstBadW = 0;
    int firstBadH = 0;

    buildFont();

    for (m = 0; m < kModeCount; m++) {
        checkEquivalence(kModes[m].w, kModes[m].h, kNone, "none pressed");
        checkEquivalence(kModes[m].w, kModes[m].h, kAll, "all pressed");
        checkEquivalence(kModes[m].w, kModes[m].h, kMixed, "alternating");
    }

    /* The census. Every legal mode must agree with kOverlapHeights -- an
       unexpected overlap silently costs GPU composition at that resolution,
       and an unexpectedly clean mode means the layout moved. */
    for (w = 320; w <= 1920; w += 8) {
        for (h = 200; h <= 1080; h++) {
            const int clean = checkNoOverlapAt(w, h);
            const int expectedClean = heightOverlapsByDesign(h) ? 0 : 1;
            if (clean != expectedClean) {
                if (overlapModes == 0) {
                    firstBadW = w;
                    firstBadH = h;
                }
                overlapModes++;
            }
        }
    }
    if (overlapModes != 0) {
        std::printf("FAIL overlap census: %d legal mode(s) disagree with kOverlapHeights; "
                    "first %dx%d\n",
                    overlapModes, firstBadW, firstBadH);
        failures++;
    }

    /* And the geometric census must agree with what BuildMask actually finds,
       or the cheap exhaustive scan is measuring the wrong thing. Sampled,
       because a full-range BuildMask sweep is 177,081 full-screen builds. */
    for (h = 200; h <= 260; h++) {
        U8 *mask = (U8 *)malloc(TOUCH_MASK_BYTES(640, h));
        if (mask == NULL)
            continue;
        {
            const int usable = TouchDraw_BuildMask(mask, 640, (U32)h) ? 1 : 0;
            const int expected = heightOverlapsByDesign(h) ? 0 : 1;
            if (usable != expected) {
                std::printf("FAIL census-vs-build at 640x%d: BuildMask %d, census expected %d\n", h,
                            usable, expected);
                failures++;
            }
        }
        free(mask);
    }

    if (failures != 0) {
        std::printf("test_touch_overlay_mask: %d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("test_touch_overlay_mask: ok (%d modes equivalent; overlap census exhaustive "
                "over the legal range, %d known heights)\n",
                kModeCount, kOverlapHeightCount);
    return 0;
}
