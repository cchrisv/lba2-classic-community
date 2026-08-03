#ifndef CONSOLE_PANEL_H
#define CONSOLE_PANEL_H

#include <GL/GPU_OVERLAY.H>
#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* The console panel's composition, as a pure function of its inputs.
 *
 * research/P3-composition-contract-v6.md §2 requires the overlays to composite
 * on the GPU -- resolving there and reading the frame back to run
 * Console_PrePresent would stall every frame -- so the panel has to be
 * describable as data rather than as a loop over the framebuffer.
 *
 * The description is an OP IMAGE: one RGBA texel per panel pixel, whose alpha
 * byte names what happens to the pixel underneath. Every panel pixel is one of
 * exactly two things:
 *
 *   OPAQUE   a colour the console chose -- the bottom border, a selection
 *            block, a reserved ink, or scene-palette text. Independent of what
 *            is on screen.
 *   LUT      the game image showing through, darkened by floor(base * 3 / 5).
 *            The only op that reads the pixel underneath, and a function of
 *            that byte alone -- which is why §10's table mechanism applies and
 *            no arithmetic reaches the GPU.
 *
 * Both compositors consume the same image: ConsolePanel_ApplyOps walks it on
 * the CPU, and the GPU uploads it as a texture. Splitting it out of CONSOLE.CPP
 * is what lets a host test compare the result against the original inline
 * compositor without standing up a console, a font, or an SDL window.
 */

/* Everything the panel's appearance depends on. Pointers are borrowed for the
 * duration of the call. */
typedef struct {
    const U8 *indexed;  /* w * h, the panel's own 8-bit image */
    U32 w;              /* panel width, in pixels; also the row stride */
    U32 h;
    S32 lineHeight;     /* text row pitch, for mapping y to a selection row */
    S32 rowCount;       /* rows with recorded content */
    const S32 *selStart; /* selStart[row] / selEnd[row]: inverted cell span, */
    const S32 *selEnd;   /* or selStart[row] < 0 for no selection on that row */
    S32 selRowCap;       /* entries in selStart/selEnd */
    const U8 *paletteRgb; /* 256 * 3, the scene palette this frame */
    U8 textColour;        /* palette index the bottom border is drawn in */
} T_ConsolePanelSrc;

/* Fill `opRgba` (w * h * 4 bytes) from `src`. */
void ConsolePanel_BuildOps(const T_ConsolePanelSrc *src, U8 *opRgba);

/* The software compositor: apply an op image to an ARGB framebuffer, anchored
 * at the framebuffer origin. `pitch` is in BYTES, since the present target's
 * pitch need not be a multiple of four pixels. */
void ConsolePanel_ApplyOps(U32 *frameBuffer, U32 pitch, const U8 *opRgba, U32 w, U32 h);

/* Palette-independent RGB for the reserved console inks (CONSOLE_COL_*). Any
 * other ink is drawn from the scene palette by BuildOps; only these reserved
 * values resolve here, so "warn is yellow" / "banner is cyan" holds in every
 * scene. */
void ConsolePanel_FixedRgb(U8 idx, U8 *r, U8 *g, U8 *b);

#ifdef __cplusplus
}
#endif

#endif /* CONSOLE_PANEL_H */
