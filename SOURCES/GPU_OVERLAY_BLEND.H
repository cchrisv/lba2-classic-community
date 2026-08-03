#ifndef GPU_OVERLAY_BLEND_H
#define GPU_OVERLAY_BLEND_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* The two arithmetic expressions every framebuffer overlay in this engine
 * blends with, in one place.
 *
 * They were previously written inline in the two compositors -- the console's
 * darken at CONSOLE.CPP and the touch overlay's alpha blend in BlendPixel --
 * and the GPU path needs the identical answer for its lookup tables
 * (research/P3-composition-contract-v6.md §10: "LUTs are generated from the
 * same C expressions the CPU uses").
 *
 * "The same expressions" is the whole point, and copying them would not be
 * that. Both compositors now call these, so the CPU result and the table the
 * GPU indexes cannot drift apart: there is one expression, used twice.
 *
 * Integer only, deliberately. Every operand is a byte and every division is an
 * integer division that truncates; that is what the shipped software renderer
 * does today and what the GPU has to match byte for byte.
 */

/* Console translucent background: floor(base * 3 / 5), per channel.
 * CONSOLE.CPP's `idx == 0` case -- the game image showing through the panel. */
U8 OverlayBlend_ConsoleDarken(U8 base);

/* Source-over with an 8-bit alpha, the form the touch overlay uses:
 * floor((dst * (255 - a) + src * a) / 255).
 *
 * Note this is NOT the same as the console's darken with a = 102: the console
 * multiplies by 3/5 exactly, this divides by 255. Keeping them separate keeps
 * both truthful. */
U8 OverlayBlend_Alpha(U8 dst, U8 src, U8 alpha);

/* --- The registry of alpha blends the overlays perform ---------------------
 *
 * §10 requires an init-time check that "every (alpha, src) combination
 * reachable in the draw path has a LUT, enumerated and asserted at init". That
 * check needs one list that both the rasteriser and the table generator read.
 *
 * The list lives HERE, in the module with no dependencies, rather than with the
 * touch overlay that performs them -- otherwise the table generator would have
 * to link the rasteriser, which drags an 8x8 font and a scancode table into
 * every consumer of the console. Ownership follows the dependency that has to
 * exist, not the subsystem the colours belong to. */
typedef struct {
    U8 r;
    U8 g;
    U8 b;
    U8 a;
} T_OverlayBlendOp;

/* Indices into OverlayBlend_TouchOps(), in the order the draw path applies
 * them to a single button. */
enum {
    OVERLAY_OP_TOUCH_FILL_UNPRESSED = 0,
    OVERLAY_OP_TOUCH_FILL_PRESSED,
    OVERLAY_OP_TOUCH_OUTLINE, /* the original comment called this an outline; it
                                 is a second COMPLETE filled rounded rect */
    OVERLAY_OP_TOUCH_LABEL,
    OVERLAY_OP_TOUCH_COUNT
};

const T_OverlayBlendOp *OverlayBlend_TouchOps(void);

#ifdef __cplusplus
}
#endif

#endif /* GPU_OVERLAY_BLEND_H */
