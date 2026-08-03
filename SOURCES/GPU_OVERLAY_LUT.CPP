#include "GPU_OVERLAY_LUT.H"

#include "GPU_OVERLAY_BLEND.H"
/* Header only -- for the TOUCH_CLASS_* codes the validation below cross-checks
   against this file's row assignments. Nothing here calls into the touch
   module, so it adds no link dependency; that is why the blend registry had to
   move to GPU_OVERLAY_BLEND in the first place. */
#include "TOUCH_OVERLAY_DRAW.H"

#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

static U8 s_lut[GPU_OVERLAY_LUT_WIDTH * GPU_OVERLAY_LUT_ROWS];
static S32 s_built = 0;
static S32 s_usable = 0;

/* One touch operation applied to a destination byte. The source is achromatic
   for every operation in the table (asserted by GpuOverlayLut_Validate), so one
   channel stands for all three. */
static U8 ApplyTouchOp(U8 dst, const T_OverlayBlendOp *op) {
    return OverlayBlend_Alpha(dst, op->r, op->a);
}

static void Build(void) {
    const T_OverlayBlendOp *ops = OverlayBlend_TouchOps();
    S32 i;

    for (i = 0; i < GPU_OVERLAY_LUT_WIDTH; i++) {
        const U8 base = (U8)i;
        U8 bodyU;
        U8 bodyP;

        /* Console: the panel's translucent background. */
        s_lut[GPU_LUT_ROW_CONSOLE_DARKEN * GPU_OVERLAY_LUT_WIDTH + i] =
            OverlayBlend_ConsoleDarken(base);

        /* Touch body: fill, then the second filled rounded rect. The order is
           the draw path's order; composing them here is what makes the GPU's
           single lookup equal to the CPU's two blends. */
        bodyU = ApplyTouchOp(ApplyTouchOp(base, &ops[OVERLAY_OP_TOUCH_FILL_UNPRESSED]),
                             &ops[OVERLAY_OP_TOUCH_OUTLINE]);
        bodyP =
            ApplyTouchOp(ApplyTouchOp(base, &ops[OVERLAY_OP_TOUCH_FILL_PRESSED]), &ops[OVERLAY_OP_TOUCH_OUTLINE]);

        s_lut[(GPU_LUT_ROW_TOUCH_BODY + 0) * GPU_OVERLAY_LUT_WIDTH + i] = bodyU;
        s_lut[(GPU_LUT_ROW_TOUCH_BODY + 1) * GPU_OVERLAY_LUT_WIDTH + i] = bodyP;

        /* Label over a body: the body chain, then the glyph. */
        s_lut[(GPU_LUT_ROW_TOUCH_LABEL + 0) * GPU_OVERLAY_LUT_WIDTH + i] =
            ApplyTouchOp(bodyU, &ops[OVERLAY_OP_TOUCH_LABEL]);
        s_lut[(GPU_LUT_ROW_TOUCH_LABEL + 1) * GPU_OVERLAY_LUT_WIDTH + i] =
            ApplyTouchOp(bodyP, &ops[OVERLAY_OP_TOUCH_LABEL]);

        /* Label over bare background: the glyph alone. Pressed state cannot
           reach it, so the twin rows are identical by construction. */
        s_lut[(GPU_LUT_ROW_TOUCH_LABEL_ONLY + 0) * GPU_OVERLAY_LUT_WIDTH + i] =
            ApplyTouchOp(base, &ops[OVERLAY_OP_TOUCH_LABEL]);
        s_lut[(GPU_LUT_ROW_TOUCH_LABEL_ONLY + 1) * GPU_OVERLAY_LUT_WIDTH + i] =
            ApplyTouchOp(base, &ops[OVERLAY_OP_TOUCH_LABEL]);

        s_lut[GPU_LUT_ROW_IDENTITY * GPU_OVERLAY_LUT_WIDTH + i] = base;
    }

    s_built = 1;
}

const U8 *GpuOverlayLut_Table(void) {
    if (!s_built)
        Build();
    return s_lut;
}

U8 GpuOverlayLut_Apply(S32 row, U8 base) {
    if (row < 0 || row >= GPU_OVERLAY_LUT_ROWS)
        return base;
    if (!s_built)
        Build();
    return s_lut[row * GPU_OVERLAY_LUT_WIDTH + (S32)base];
}

S32 GpuOverlayLut_Init(char *why, U32 whyLen) {
    s_usable = GpuOverlayLut_Validate(why, whyLen);
    if (s_usable)
        (void)GpuOverlayLut_Table(); /* build now, not on the first frame */
    return s_usable;
}

S32 GpuOverlayLut_IsUsable(void) {
    return s_usable;
}

S32 GpuOverlayLut_Validate(char *why, U32 whyLen) {
    const T_OverlayBlendOp *ops = OverlayBlend_TouchOps();
    S32 i;

    if (why != NULL && whyLen > 0)
        why[0] = '\0';

    /* The chains above name all four operations by index; a fifth would be
       drawn by the CPU and missing from every table. */
    if (OVERLAY_OP_TOUCH_COUNT != 4) {
        if (why != NULL && whyLen > 0)
            snprintf(why, whyLen, "touch overlay declares %d blend operations, the chains cover 4",
                     (int)OVERLAY_OP_TOUCH_COUNT);
        return 0;
    }

    /* A one-dimensional table is indexed by the destination byte alone, which
       is only sound while the source colour is the same in every channel. A
       per-channel source would need the 2-D (dst, src) table §10 describes as
       the generalisation. */
    for (i = 0; i < OVERLAY_OP_TOUCH_COUNT; i++) {
        if (ops[i].r != ops[i].g || ops[i].g != ops[i].b) {
            if (why != NULL && whyLen > 0)
                snprintf(why, whyLen,
                         "touch blend op %d has a per-channel source (%u,%u,%u); a 1-D table "
                         "cannot represent it",
                         (int)i, (unsigned)ops[i].r, (unsigned)ops[i].g, (unsigned)ops[i].b);
            return 0;
        }
    }

    /* The mask's class codes are LUT row + 1 and the pressed variant is the
       next row up, so every class must leave both rows inside the table. */
    if (TOUCH_CLASS_BODY - 1 + 1 >= GPU_OVERLAY_LUT_ROWS ||
        TOUCH_CLASS_LABEL - 1 + 1 >= GPU_OVERLAY_LUT_ROWS ||
        TOUCH_CLASS_LABEL_ONLY - 1 + 1 >= GPU_OVERLAY_LUT_ROWS) {
        if (why != NULL && whyLen > 0)
            snprintf(why, whyLen, "a mask class addresses a row outside the %d-row table",
                     (int)GPU_OVERLAY_LUT_ROWS);
        return 0;
    }

    /* And the class codes must land on the rows this file actually filled. */
    if ((TOUCH_CLASS_BODY - 1) != GPU_LUT_ROW_TOUCH_BODY ||
        (TOUCH_CLASS_LABEL - 1) != GPU_LUT_ROW_TOUCH_LABEL ||
        (TOUCH_CLASS_LABEL_ONLY - 1) != GPU_LUT_ROW_TOUCH_LABEL_ONLY) {
        if (why != NULL && whyLen > 0)
            snprintf(why, whyLen, "mask class codes and LUT row assignments disagree");
        return 0;
    }

    return 1;
}

#ifdef __cplusplus
}
#endif
