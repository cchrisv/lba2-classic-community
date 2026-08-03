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
 *       TouchDraw_RenderDirect (the original per-button rasteriser, kept
 *       verbatim) and TouchDraw_BuildMask + TouchDraw_ApplyMask are run over
 *       identical framebuffers and required to produce identical bytes. Every
 *       pixel, three pressed patterns, over a noisy background so a blend that
 *       collapsed to a constant could not pass.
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

static void checkEquivalence(int w, int h, const U8 *pressed, const char *what) {
    const size_t pixels = (size_t)w * (size_t)h;
    U32 *direct = (U32 *)malloc(pixels * sizeof(U32));
    U32 *viaMask = (U32 *)malloc(pixels * sizeof(U32));
    U8 *mask = (U8 *)malloc(TOUCH_MASK_BYTES(w, h));

    if (direct == NULL || viaMask == NULL || mask == NULL) {
        std::printf("FAIL %dx%d %s: out of memory\n", w, h, what);
        failures++;
        free(direct);
        free(viaMask);
        free(mask);
        return;
    }

    fillBackground(direct, w, h);
    memcpy(viaMask, direct, pixels * sizeof(U32));

    {
        const S32 usable = TouchDraw_BuildMask(mask, (U32)w, (U32)h);
        const int expected = heightOverlapsByDesign(h) ? 0 : 1;
        if ((usable ? 1 : 0) != expected) {
            std::printf("FAIL %dx%d %s: BuildMask returned %d, expected %d\n", w, h, what,
                        (int)usable, expected);
            failures++;
        }
        if (!usable) {
            /* The presenter draws directly at these modes, so there is nothing
               to compare -- and comparing would assert the mask is exact where
               it is known not to be. */
            free(direct);
            free(viaMask);
            free(mask);
            return;
        }
    }

    TouchDraw_RenderDirect(direct, (U32)(w * 4), (U32)w, (U32)h, pressed);
    TouchDraw_ApplyMask(viaMask, (U32)(w * 4), (U32)w, (U32)h, mask, pressed);

    if (memcmp(direct, viaMask, pixels * sizeof(U32)) != 0) {
        size_t i;
        size_t differing = 0;
        size_t firstAt = 0;
        for (i = 0; i < pixels; i++) {
            if (direct[i] != viaMask[i]) {
                if (differing == 0)
                    firstAt = i;
                differing++;
            }
        }
        std::printf("FAIL %dx%d %s: %zu pixel(s) differ; first at (%d,%d) direct %08X mask %08X\n",
                    w, h, what, differing, (int)(firstAt % (size_t)w), (int)(firstAt / (size_t)w),
                    direct[firstAt], viaMask[firstAt]);
        failures++;
    }

    /* A run that changed nothing would pass a memcmp of two untouched buffers,
       so require the overlay to have actually drawn something. */
    {
        U32 *pristine = (U32 *)malloc(pixels * sizeof(U32));
        if (pristine != NULL) {
            fillBackground(pristine, w, h);
            if (memcmp(pristine, direct, pixels * sizeof(U32)) == 0) {
                std::printf("FAIL %dx%d %s: the overlay drew nothing at all\n", w, h, what);
                failures++;
            }
            free(pristine);
        }
    }

    free(direct);
    free(viaMask);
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
