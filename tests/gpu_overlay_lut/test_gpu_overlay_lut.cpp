/* The overlay lookup tables, checked against the arithmetic they stand in for.
 *
 * research/P3-composition-contract-v6.md §10 makes the tables the mechanism by
 * which GPU overlay composition is exact -- no GLES2 precision guarantee is
 * relied on, because no arithmetic is performed on the GPU. It then says the
 * obvious thing: "a unit test asserts every LUT entry equals the CPU function
 * over its whole domain -- so a generation bug fails before Gate 1 runs."
 *
 * This is that test, and the point of it is that it does NOT call
 * OverlayBlend_ConsoleDarken or OverlayBlend_Alpha. The tables are generated
 * from those; checking one against the other would only prove the compiler is
 * deterministic. The expressions below are written out from the contract's own
 * statement of them (§0: floor(base*3/5) for the console, and
 * floor((dst*(255-a) + src*a)/255) for touch) and from the four (src, alpha)
 * pairs it enumerates in §10. If the engine's blend is ever changed, this test
 * is the thing that has to be changed deliberately.
 */

#include "GPU_OVERLAY_LUT.H"
#include "TOUCH_OVERLAY_DRAW.H"

#include <cstdio>

/* TOUCH_OVERLAY_DRAW.CPP is linked for its blend-op table and draws nothing
   here, but its references to the shared font still have to resolve. */
extern "C" U8 Font8x8[256 * 8] = {0};
extern "C" U32 SizeChar = 8;

static int failures = 0;

static void fail(const char *fmt, int a, int b, int c) {
    std::printf(fmt, a, b, c);
    failures++;
}

/* The contract's own arithmetic, transcribed independently of the engine. */
static int consoleDarken(int base) {
    return (base * 3) / 5;
}

static int alphaBlend(int dst, int src, int alpha) {
    return ((dst * (255 - alpha)) + (src * alpha)) / 255;
}

/* §10's table of the four combinations the touch draw path uses. */
static const int kFillUnpressedSrc = 80;
static const int kFillUnpressedAlpha = 100;
static const int kFillPressedSrc = 200;
static const int kFillPressedAlpha = 180;
static const int kOutlineSrc = 255;
static const int kOutlineAlpha = 60;
static const int kLabelSrc = 255;
static const int kLabelAlpha = 220;

int main() {
    const U8 *lut = GpuOverlayLut_Table();
    char why[256];
    int i;

    /* The structural check §10 requires at init: every reachable combination
       has a table. It runs in the engine too; here it must simply pass. */
    if (!GpuOverlayLut_Validate(why, sizeof(why))) {
        std::printf("FAIL validate: %s\n", why);
        failures++;
    }

    /* The engine's declared operations must be the ones this test assumes.
       Without this, a change to the constants would silently make every
       comparison below a comparison of the old values against themselves. */
    {
        const T_TouchBlendOp *ops = TouchDraw_BlendOps();
        if (ops[TOUCH_OP_FILL_UNPRESSED].r != kFillUnpressedSrc ||
            ops[TOUCH_OP_FILL_UNPRESSED].a != kFillUnpressedAlpha ||
            ops[TOUCH_OP_FILL_PRESSED].r != kFillPressedSrc ||
            ops[TOUCH_OP_FILL_PRESSED].a != kFillPressedAlpha ||
            ops[TOUCH_OP_OUTLINE].r != kOutlineSrc || ops[TOUCH_OP_OUTLINE].a != kOutlineAlpha ||
            ops[TOUCH_OP_LABEL].r != kLabelSrc || ops[TOUCH_OP_LABEL].a != kLabelAlpha) {
            std::printf("FAIL: the touch overlay's blend constants no longer match the ones "
                        "this test checks against; update both deliberately\n");
            failures++;
        }
    }

    for (i = 0; i < GPU_OVERLAY_LUT_WIDTH; i++) {
        const int base = i;
        int bodyU;
        int bodyP;
        int got;
        int want;

        want = consoleDarken(base);
        got = lut[GPU_LUT_ROW_CONSOLE_DARKEN * GPU_OVERLAY_LUT_WIDTH + i];
        if (got != want)
            fail("FAIL console darken[%d]: got %d want %d\n", base, got, want);

        bodyU = alphaBlend(alphaBlend(base, kFillUnpressedSrc, kFillUnpressedAlpha), kOutlineSrc,
                           kOutlineAlpha);
        bodyP = alphaBlend(alphaBlend(base, kFillPressedSrc, kFillPressedAlpha), kOutlineSrc,
                           kOutlineAlpha);

        got = lut[(GPU_LUT_ROW_TOUCH_BODY + 0) * GPU_OVERLAY_LUT_WIDTH + i];
        if (got != bodyU)
            fail("FAIL body unpressed[%d]: got %d want %d\n", base, got, bodyU);
        got = lut[(GPU_LUT_ROW_TOUCH_BODY + 1) * GPU_OVERLAY_LUT_WIDTH + i];
        if (got != bodyP)
            fail("FAIL body pressed[%d]: got %d want %d\n", base, got, bodyP);

        want = alphaBlend(bodyU, kLabelSrc, kLabelAlpha);
        got = lut[(GPU_LUT_ROW_TOUCH_LABEL + 0) * GPU_OVERLAY_LUT_WIDTH + i];
        if (got != want)
            fail("FAIL label unpressed[%d]: got %d want %d\n", base, got, want);
        want = alphaBlend(bodyP, kLabelSrc, kLabelAlpha);
        got = lut[(GPU_LUT_ROW_TOUCH_LABEL + 1) * GPU_OVERLAY_LUT_WIDTH + i];
        if (got != want)
            fail("FAIL label pressed[%d]: got %d want %d\n", base, got, want);

        want = alphaBlend(base, kLabelSrc, kLabelAlpha);
        got = lut[(GPU_LUT_ROW_TOUCH_LABEL_ONLY + 0) * GPU_OVERLAY_LUT_WIDTH + i];
        if (got != want)
            fail("FAIL label-only[%d]: got %d want %d\n", base, got, want);

        /* The pressed twin of label-only exists purely so the compositor can
           add `pressed` to a row index without a special case. It must be the
           same row, or a held button would change a pixel that no press
           reaches. */
        if (lut[(GPU_LUT_ROW_TOUCH_LABEL_ONLY + 1) * GPU_OVERLAY_LUT_WIDTH + i] !=
            lut[(GPU_LUT_ROW_TOUCH_LABEL_ONLY + 0) * GPU_OVERLAY_LUT_WIDTH + i])
            fail("FAIL label-only twin[%d]: %d vs %d\n", base,
                 (int)lut[(GPU_LUT_ROW_TOUCH_LABEL_ONLY + 1) * GPU_OVERLAY_LUT_WIDTH + i],
                 (int)lut[(GPU_LUT_ROW_TOUCH_LABEL_ONLY + 0) * GPU_OVERLAY_LUT_WIDTH + i]);

        if (lut[GPU_LUT_ROW_IDENTITY * GPU_OVERLAY_LUT_WIDTH + i] != (U8)base)
            fail("FAIL identity[%d]: got %d want %d\n", base,
                 (int)lut[GPU_LUT_ROW_IDENTITY * GPU_OVERLAY_LUT_WIDTH + i], base);

        /* GpuOverlayLut_Apply is what the CPU compositor calls per channel; it
           must agree with the table it indexes, including out of range. */
        if (GpuOverlayLut_Apply(GPU_LUT_ROW_CONSOLE_DARKEN, (U8)base) != (U8)consoleDarken(base))
            fail("FAIL Apply console[%d]: got %d want %d\n", base,
                 (int)GpuOverlayLut_Apply(GPU_LUT_ROW_CONSOLE_DARKEN, (U8)base),
                 consoleDarken(base));
        if (GpuOverlayLut_Apply(-1, (U8)base) != (U8)base ||
            GpuOverlayLut_Apply(GPU_OVERLAY_LUT_ROWS, (U8)base) != (U8)base)
            fail("FAIL Apply out-of-range[%d] did not pass the byte through (%d, %d)\n", base,
                 (int)GpuOverlayLut_Apply(-1, (U8)base),
                 (int)GpuOverlayLut_Apply(GPU_OVERLAY_LUT_ROWS, (U8)base));
    }

    /* Every class code the mask can carry must select a row inside the table,
       for both pressed states -- this is the arithmetic the shader performs. */
    {
        const int classes[3] = {TOUCH_CLASS_BODY, TOUCH_CLASS_LABEL, TOUCH_CLASS_LABEL_ONLY};
        int c;
        for (c = 0; c < 3; c++) {
            int p;
            for (p = 0; p < 2; p++) {
                const int row = classes[c] - 1 + p;
                if (row < 0 || row >= GPU_OVERLAY_LUT_ROWS)
                    fail("FAIL class %d pressed %d selects row %d, outside the table\n", classes[c],
                         p, row);
            }
        }
    }

    if (failures != 0) {
        std::printf("test_gpu_overlay_lut: %d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("test_gpu_overlay_lut: ok\n");
    return 0;
}
