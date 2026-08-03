#ifndef TOUCH_OVERLAY_DRAW_H
#define TOUCH_OVERLAY_DRAW_H

#include "GPU_OVERLAY_BLEND.H"

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Touch overlay: layout, rasterisation, and the classification the GPU
 * compositor consumes. Split out of TOUCH_INPUT.CPP, which keeps the event and
 * hit-testing half.
 *
 * WHY THE SPLIT. research/P3-composition-contract-v6.md §10 requires the GPU
 * overlay composite to be exact BY CONSTRUCTION, and §11.10 requires the proof
 * to come from real gameplay rather than a test-only compositor. Both point the
 * same way: there must be exactly one description of where a touch button's
 * pixels are and what happens to each of them, used by the software path and
 * the GPU path alike.
 *
 * That description is the MASK. TouchDraw_BuildMask classifies every
 * framebuffer pixel once -- untouched, button body, label over a body, or label
 * over bare background -- and both compositors work from it: the CPU one walks
 * it and applies the lookup tables, the GPU one uploads it as a texture and the
 * shader does the same indexing. A disagreement between them is not possible in
 * the way it would be if each rasterised the geometry itself.
 *
 * The mask depends only on the framebuffer size, so it is rebuilt on a
 * resolution change and not on a button press: which buttons are held is a
 * separate 14-byte vector, which is what keeps a press from re-uploading a
 * full-screen texture every time a thumb lands.
 *
 * ORDERING (§10). The CPU composites PER BUTTON -- fill, then a second complete
 * filled rounded rectangle, then the label, then on to the next button -- not in
 * global passes. The mask preserves that by naming, for each pixel, the whole
 * composed chain that pixel receives; the chains are the composition of those
 * per-button operations in that order. A pixel covered by two buttons would
 * need a chain that is not in the table, so BuildMask reports it rather than
 * guessing (see its contract below).
 */

#define TOUCH_OVERLAY_BUTTON_COUNT 14

enum {
    TOUCH_BTN_ESC = 0,
    TOUCH_BTN_HIDE,
    TOUCH_BTN_MENU,
    TOUCH_BTN_CAMERA,
    TOUCH_BTN_DPAD_UP,
    TOUCH_BTN_DPAD_DOWN,
    TOUCH_BTN_DPAD_LEFT,
    TOUCH_BTN_DPAD_RIGHT,
    TOUCH_BTN_ACTION,
    TOUCH_BTN_SPACE,
    TOUCH_BTN_ENTER,
    TOUCH_BTN_ALT,
    TOUCH_BTN_SHIFT,
    TOUCH_BTN_CTRL
};

typedef struct {
    S32 id;
    const char *label;
    float cx; /* normalised centre X (0..1) */
    float cy;
    float rx; /* normalised half-width */
    float ry;
    U32 scanCode; /* SDL scancode to inject */
} T_TouchButton;

const T_TouchButton *TouchDraw_Buttons(void);

/* The blend operations the draw path performs, in the order it performs them.
 *
 * The table itself lives in GPU_OVERLAY_BLEND.H -- see the note there for why
 * the module with no dependencies has to own it. These are the local spellings;
 * both compositors and the table generator read the one list, so the "every
 * reachable (alpha, src) combination has a table" check §10 requires is a check
 * on real data rather than on a comment. A fifth operation added there without
 * a matching chain fails at init. */
typedef T_OverlayBlendOp T_TouchBlendOp;

#define TOUCH_OP_FILL_UNPRESSED OVERLAY_OP_TOUCH_FILL_UNPRESSED
#define TOUCH_OP_FILL_PRESSED OVERLAY_OP_TOUCH_FILL_PRESSED
#define TOUCH_OP_OUTLINE OVERLAY_OP_TOUCH_OUTLINE
#define TOUCH_OP_LABEL OVERLAY_OP_TOUCH_LABEL
#define TOUCH_OP_COUNT OVERLAY_OP_TOUCH_COUNT

const T_TouchBlendOp *TouchDraw_BlendOps(void);

/* Pixel classes written into the mask's luminance byte. The values are
 * LUT row + 1 (GPU_OVERLAY.H's convention), and the pressed variant is the
 * next row up, so nothing downstream needs to know what a button is. */
#define TOUCH_CLASS_NONE 0
#define TOUCH_CLASS_BODY 2       /* fill -> outline */
#define TOUCH_CLASS_LABEL 4      /* fill -> outline -> label */
#define TOUCH_CLASS_LABEL_ONLY 6 /* label alone, over bare background */

/* Inclusive on-screen extent of a button at this framebuffer size, after the
 * same truncating casts and clamps the draw path applies. Returns 0 when the
 * button is degenerate at this size (x0 > x1 or y0 > y1), which the draw path
 * skips. */
S32 TouchDraw_ButtonRect(U32 index, U32 width, U32 height, S32 *x0, S32 *y0, S32 *x1, S32 *y1);

/* Bytes TouchDraw_BuildMask needs for a width x height framebuffer. */
#define TOUCH_MASK_BYTES(w, h) ((size_t)(w) * (size_t)(h) * 2u)

/* Classify every pixel. `mask` is 2 bytes per pixel: [class, buttonIndex].
 *
 * Returns 1 on success, and 0 if any pixel would be covered by more than one
 * button. That case is not merely unhandled -- it is unrepresentable: a pixel
 * covered twice receives a chain of six operations that no single table row
 * describes.
 *
 * IT IS REACHABLE. tests/touch_overlay_mask enumerates the legal framebuffer
 * sizes exhaustively and finds five heights -- 205, 215, 225, 235, 245 -- where
 * the D-pad's UP button and its LEFT/RIGHT neighbours share a row, because the
 * 0.004 gap between them is under one pixel below height 250. That is a
 * property of the shipped layout, not of this code, and it is why the caller
 * must fall back to CPU overlay composition rather than skip the overlay. No
 * production mode and none of the §8 matrix's twelve is in the set. */
S32 TouchDraw_BuildMask(U8 *mask, U32 width, U32 height);

/* Composite the overlay onto an ARGB framebuffer using the mask. This is the
 * software path: byte-identical to the per-button rasterisation it replaces,
 * and byte-identical to what the GPU shader produces from the same mask and the
 * same tables. Iterates the button rects only, so it costs what the old
 * per-button drawing cost rather than a full-screen pass. */
void TouchDraw_ApplyMask(U32 *frameBuffer, U32 pitch, U32 width, U32 height, const U8 *mask,
                         const U8 *pressed);

/* The original per-button rasteriser, kept verbatim rather than deleted.
 *
 * It is the fallback for the case BuildMask reports it cannot represent
 * (overlapping buttons), so a future layout edit degrades to correct-and-slow
 * rather than to wrong. It is also the ORACLE: tests/touch_overlay_mask runs
 * this and the mask path over the §8 matrix and requires byte-identical
 * framebuffers, which is what makes "the mask is exact" a measurement rather
 * than an argument. */
void TouchDraw_RenderDirect(U32 *frameBuffer, U32 pitch, U32 width, U32 height, const U8 *pressed);

#ifdef __cplusplus
}
#endif

#endif /* TOUCH_OVERLAY_DRAW_H */
