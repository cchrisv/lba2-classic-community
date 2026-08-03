#ifndef GPU_OVERLAY_H
#define GPU_OVERLAY_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* The wire format between the game layer's overlays and the GPU presenter.
 * research/P3-composition-contract-v6.md §2 (design A) and §10.
 *
 * WHY THERE IS A WIRE FORMAT AT ALL. §2 forbids the easy route -- resolve on
 * the GPU, read the frame back, run the existing CPU callbacks -- because a
 * per-frame readback stalls. So the overlays have to composite on the GPU, and
 * the GPU has to be told what they want drawn without ever being told anything
 * about consoles or touch buttons: LIB386 is the platform layer and may not
 * depend on SOURCES.
 *
 * WHAT MAKES IT EXACT. §10 deletes every float-precision argument and requires
 * exactness by construction, via lookup tables. Every blend an overlay performs
 * is a function of the destination byte ALONE -- the console's darken is
 * floor(base*3/5), and each of the touch operations has compile-time constant
 * src and alpha -- so each one collapses to a 256-entry byte->byte table. The
 * GPU never evaluates the blend; it indexes the answer. No GLES2 precision
 * guarantee is needed for the arithmetic, because there is none.
 *
 * The game layer builds the tables from the very expressions its CPU
 * compositor uses (SOURCES/GPU_OVERLAY_BLEND.H), so a change to one is a change
 * to both. This header only carries the bytes.
 *
 * TWO SHAPES OF OVERLAY, because the two real ones differ in what changes:
 *
 *   PANEL  a small image, anchored at the framebuffer origin, whose CONTENT
 *          changes every frame (console text, cursor blink, selection). Each
 *          texel names its own operation.
 *   MASK   a framebuffer-sized classification whose content changes only on a
 *          resize (touch button geometry), paired with a tiny per-frame state
 *          vector (which buttons are held). Splitting them is what keeps a
 *          button press from re-uploading a full-screen texture.
 */

/* --- Lookup tables ---------------------------------------------------------
 * One row per distinct blend, 256 columns indexed by the destination byte.
 * Padded to a power-of-two height: NPOT textures are legal in GLES2 with
 * NEAREST + CLAMP_TO_EDGE, but padding costs 768 bytes and removes the
 * question entirely. */
#define GPU_OVERLAY_LUT_WIDTH 256
#define GPU_OVERLAY_LUT_ROWS 8

/* --- Panel op codes (the alpha byte of a panel texel) ---------------------- */
#define GPU_OVERLAY_OP_NONE 0   /* leave the pixel as it is */
#define GPU_OVERLAY_OP_OPAQUE 1 /* replace with the texel's own RGB */
/* >= 2: apply LUT row (op - GPU_OVERLAY_OP_LUT0) to each channel. */
#define GPU_OVERLAY_OP_LUT0 2

/* --- Mask class codes (the luminance byte of a mask texel) -----------------
 * 0 leaves the pixel alone. Otherwise the texel selects LUT row
 * (class - 1 + pressed), where `pressed` is 1 when the button named by the
 * texel's alpha byte is held.
 *
 * The +pressed convention is why this header needs no notion of a "button":
 * an overlay with no pressed state simply allocates two identical adjacent
 * rows. Nothing here knows why a row is chosen. */
#define GPU_OVERLAY_CLASS_NONE 0

/* Maximum number of independently pressable elements a mask may reference.
 * Fixed because it sizes the state texture, which is uploaded per frame. */
#define GPU_OVERLAY_MASK_MAX_ELEMENTS 16

typedef struct {
    const U8 *rgba; /* w*h*4, RGBA8; A is the op code, RGB used only by OPAQUE */
    U32 w;
    U32 h;
} T_GpuOverlayPanel;

typedef struct {
    const U8 *classAndElement; /* w*h*2: [class, elementIndex] per texel */
    U32 w;
    U32 h;
    U32 revision;      /* bumped by the producer when the bytes change */
    const U8 *pressed; /* elementCount bytes, 0 or 1 */
    U32 elementCount;
} T_GpuOverlayMask;

/* THREE answers, not two:
 *
 *    1  composite this overlay; `out` is filled.
 *    0  nothing to composite -- the overlay is hidden or empty. Skipping it is
 *       correct and the frame is still design A.
 *   -1  the overlay IS visible but cannot be expressed in this format. The
 *       presenter must NOT skip it: dropping a visible overlay is a wrong
 *       frame, not a degradation. It falls back to the software present for
 *       this mode, which §10 permits as a runtime degradation (and which,
 *       per §2, does not satisfy P3's exit while it is in force).
 *
 * The distinction exists because it was got wrong once: a provider that
 * returned 0 for "cannot represent" would silently erase the touch controls at
 * the framebuffer heights where the button layout overlaps itself.
 *
 * The frame context is passed in rather than read from globals so the providers
 * answer for the frame being composited -- the same reason the existing
 * PrePresentFn callbacks take it. `paletteRgb` is the 256x3 table the resolve
 * is using this frame, which a panel needs to colour its own text. */
typedef S32 (*GpuOverlayPanelFn)(U32 fbW, U32 fbH, const U8 *paletteRgb, T_GpuOverlayPanel *out);
typedef S32 (*GpuOverlayMaskFn)(U32 fbW, U32 fbH, T_GpuOverlayMask *out);

#ifdef __cplusplus
}
#endif

#endif /* GPU_OVERLAY_H */
