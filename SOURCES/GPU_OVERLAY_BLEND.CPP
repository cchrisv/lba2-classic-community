#include "GPU_OVERLAY_BLEND.H"

#ifdef __cplusplus
extern "C" {
#endif

U8 OverlayBlend_ConsoleDarken(U8 base) {
    /* U8 promotes to int before the multiply, so 255*3 = 765 cannot overflow;
       the divide then truncates, which is the floor the contract names. */
    return (U8)(((S32)base * 3) / 5);
}

U8 OverlayBlend_Alpha(U8 dst, U8 src, U8 alpha) {
    const S32 inv = 255 - (S32)alpha;
    /* Worst case 255*255 + 255*255 = 130050 -- comfortably inside int, which is
       why the original could get away with plain arithmetic and why the GPU
       cannot: 130050 exceeds what a GLES2 fragment shader's guaranteed float
       precision can hold exactly. Hence the table. */
    return (U8)((((S32)dst * inv) + ((S32)src * (S32)alpha)) / 255);
}

/* The four (src, alpha) combinations the touch overlay's draw path uses. Both
   operands of each are compile-time constants, which is exactly why the blend
   collapses to a function of the destination byte and therefore to a table.

   Achromatic today; GpuOverlayLut_Validate refuses to run with a per-channel
   source rather than silently indexing a 1-D table with the wrong axis. */
static const T_OverlayBlendOp kTouchOps[OVERLAY_OP_TOUCH_COUNT] = {
    {80, 80, 80, 100},    /* fill, unpressed */
    {200, 200, 200, 180}, /* fill, pressed */
    {255, 255, 255, 60},  /* second filled rounded rect */
    {255, 255, 255, 220}, /* label text */
};

const T_OverlayBlendOp *OverlayBlend_TouchOps(void) {
    return kTouchOps;
}

#ifdef __cplusplus
}
#endif
