#ifndef GPU_OVERLAY_LUT_H
#define GPU_OVERLAY_LUT_H

#include <GL/GPU_OVERLAY.H>
#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* The overlay lookup tables — research/P3-composition-contract-v6.md §10.
 *
 * WHY TABLES. v3 of the contract claimed 8-bit operands are handled exactly in
 * a GLES2 `highp float`. That was false: highp is optional in fragment shaders,
 * its guaranteed relative precision is only about 2^-16, the touch blend's
 * numerator reaches 65,025, and GLSL ES does not require correctly-rounded
 * operations. v4 removed the assumption and v6 deleted the last float path
 * outright. What replaced it needs no precision guarantee at all: every blend
 * either has compile-time constant src and alpha, or is a fixed 3/5 scale, so
 * each collapses to a function of the destination byte and fits in 256 entries.
 * The GPU indexes the answer instead of computing it.
 *
 * ROWS AND CHAINS. The touch overlay composites per button — fill, then a
 * second complete filled rounded rect, then the label — so a pixel receives two
 * or three blends in sequence. Composing byte->byte functions is itself exact,
 * so each SEQUENCE gets one row rather than each operation. That is why the row
 * list below names chains, not operations.
 *
 * The pressed variant of a chain is always the NEXT row up. That convention is
 * what lets LIB386's compositor select a row from a mask byte plus a pressed
 * flag without knowing that buttons exist (see GL/GPU_OVERLAY.H). The
 * label-over-bare-background chain has no pressed variant, so it occupies two
 * identical rows rather than earning a special case.
 */

#define GPU_LUT_ROW_CONSOLE_DARKEN 0   /* floor(base * 3 / 5) */
#define GPU_LUT_ROW_TOUCH_BODY 1       /* fill -> outline        (+1 pressed) */
#define GPU_LUT_ROW_TOUCH_LABEL 3      /* fill -> outline -> label (+1 pressed) */
#define GPU_LUT_ROW_TOUCH_LABEL_ONLY 5 /* label alone; row 6 is its twin */
#define GPU_LUT_ROW_IDENTITY 7         /* pads the table to a power of two */
#define GPU_LUT_ROW_COUNT GPU_OVERLAY_LUT_ROWS

/* The whole table, GPU_OVERLAY_LUT_WIDTH * GPU_OVERLAY_LUT_ROWS bytes,
 * row-major. Built on first use from the same expressions the CPU compositors
 * call. */
const U8 *GpuOverlayLut_Table(void);

/* One entry. Out-of-range rows return `base` unchanged rather than reading past
 * the table — a wrong pixel is easier to see than a heap read, and both
 * compositors index this with a value derived from mask bytes. */
U8 GpuOverlayLut_Apply(S32 row, U8 base);

/* The init-time enumeration §10 requires: every (alpha, src) combination the
 * draw path can reach must have a table. Structural, not numeric — the numeric
 * check (every entry equals the CPU function over the whole domain) is
 * tests/gpu_overlay_lut, which recomputes independently.
 *
 * Returns 1 when the tables cover the draw path. On 0, `why` (if non-NULL)
 * receives a one-line reason. A fifth blend operation added to the touch
 * overlay without a matching chain is caught here. */
S32 GpuOverlayLut_Validate(char *why, U32 whyLen);

/* Run that check once, at startup, and remember the answer. Returns what
 * Validate returned; the CALLER logs, because this module deliberately links
 * against nothing (see the note in GPU_OVERLAY_BLEND.H).
 *
 * §10 wants an uncovered blend to "fail at startup rather than render wrong".
 * Failing here means GPU overlay composition is refused for the session and the
 * presenter uses the software path -- correct, and slower. It does NOT mean the
 * process exits: killing the game over a renderer capability would be a worse
 * outcome than the software renderer it already ships with.
 *
 * Called from PERSO.CPP once both overlays have registered, which is the first
 * point at which the whole draw path is known. */
S32 GpuOverlayLut_Init(char *why, U32 whyLen);

/* 0 until GpuOverlayLut_Init has run and passed, so a presenter that reaches
 * for GPU overlay composition without the startup check having happened gets
 * the safe answer rather than the convenient one. */
S32 GpuOverlayLut_IsUsable(void);

#ifdef __cplusplus
}
#endif

#endif /* GPU_OVERLAY_LUT_H */
