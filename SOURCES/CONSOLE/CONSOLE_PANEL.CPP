#include "CONSOLE_PANEL.H"

#include "CONSOLE.H"
#include "GPU_OVERLAY_LUT.H"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void ConsolePanel_FixedRgb(U8 idx, U8 *r, U8 *g, U8 *b) {
    switch (idx) {
    case CONSOLE_COL_BANNER:
        *r = 90;
        *g = 215;
        *b = 220;
        break; /* cyan (matches the terminal sink's bookend colour) */
    case CONSOLE_COL_DEBUG:
        *r = 130;
        *g = 130;
        *b = 130;
        break; /* dim grey */
    case CONSOLE_COL_WARN:
        *r = 235;
        *g = 205;
        *b = 50;
        break; /* yellow */
    case CONSOLE_COL_ERROR:
        *r = 235;
        *g = 70;
        *b = 60;
        break; /* red */
    default:
        *r = 255;
        *g = 255;
        *b = 255;
        break;
    }
}

void ConsolePanel_BuildOps(const T_ConsolePanelSrc *src, U8 *opRgba) {
    const U8 *borderCol;
    U32 y;
    U32 x;

    if (src == NULL || opRgba == NULL || src->indexed == NULL || src->paletteRgb == NULL)
        return;
    if (src->w == 0 || src->h == 0 || src->lineHeight <= 0)
        return;

    borderCol = src->paletteRgb + ((U32)src->textColour * 3u);

    for (y = 0; y < src->h; y++) {
        U8 *dstRow = opRgba + (size_t)y * (size_t)src->w * 4u;
        const U8 *srcRow = src->indexed + (size_t)y * (size_t)src->w;
        /* Per-row selection span (cells in [rs, re) invert). Hoisted out of the
         * x loop because the row index is constant across the scanline. */
        const S32 srow = (S32)(y / (U32)src->lineHeight);
        const S32 rs = (src->selStart != NULL && srow < src->rowCount && srow < src->selRowCap)
                           ? src->selStart[srow]
                           : -1;
        const S32 re = (rs >= 0) ? src->selEnd[srow] : -1;

        for (x = 0; x < src->w; x++) {
            const U8 idx = srcRow[x];
            U8 *cell = dstRow + (size_t)x * 4u;
            const S32 scol = ((S32)x >= 8) ? (S32)((x - 8) / 8) : -1;
            const int selected = (rs >= 0 && scol >= rs && scol < re);

            /* Bottom border line of the console panel (first, so a selection on
             * the input row can't paint over it). */
            if (y + 1 == src->h) {
                cell[0] = borderCol[0];
                cell[1] = borderCol[1];
                cell[2] = borderCol[2];
                cell[3] = GPU_OVERLAY_OP_OPAQUE;
            }
            /* Selection: inverted block. Selected cells render opaque (paper
             * bright, glyph dark), so the highlight reads the same over any
             * scene. */
            else if (selected) {
                const U8 v = (idx == 0) ? (U8)230 /* selection bar */ : (U8)20 /* selected glyph */;
                cell[0] = v;
                cell[1] = v;
                cell[2] = v;
                cell[3] = GPU_OVERLAY_OP_OPAQUE;
            } else if (idx == 0) {
                /* Background: darken the game image underneath. The only op
                 * here that depends on what is already on screen. */
                cell[0] = 0;
                cell[1] = 0;
                cell[2] = 0;
                cell[3] = (U8)(GPU_OVERLAY_OP_LUT0 + GPU_LUT_ROW_CONSOLE_DARKEN);
            } else if (idx >= CONSOLE_COL_BANNER && idx <= CONSOLE_COL_ERROR) {
                /* Reserved console inks (banner/severity): fixed RGB. */
                ConsolePanel_FixedRgb(idx, &cell[0], &cell[1], &cell[2]);
                cell[3] = GPU_OVERLAY_OP_OPAQUE;
            } else {
                /* Text: solid colour from the current palette. */
                const U8 *c = src->paletteRgb + ((U32)idx * 3u);
                cell[0] = c[0];
                cell[1] = c[1];
                cell[2] = c[2];
                cell[3] = GPU_OVERLAY_OP_OPAQUE;
            }
        }
    }
}

void ConsolePanel_ApplyOps(U32 *frameBuffer, U32 pitch, const U8 *opRgba, U32 w, U32 h) {
    U32 y;
    U32 x;

    if (frameBuffer == NULL || opRgba == NULL)
        return;

    for (y = 0; y < h; y++) {
        U32 *dstRow = (U32 *)((U8 *)frameBuffer + (size_t)y * (size_t)pitch);
        const U8 *opRow = opRgba + (size_t)y * (size_t)w * 4u;
        for (x = 0; x < w; x++) {
            const U8 *cell = opRow + (size_t)x * 4u;
            U8 r;
            U8 g;
            U8 b;

            if (cell[3] == GPU_OVERLAY_OP_NONE)
                continue;

            if (cell[3] == GPU_OVERLAY_OP_OPAQUE) {
                r = cell[0];
                g = cell[1];
                b = cell[2];
            } else {
                const S32 row = (S32)cell[3] - GPU_OVERLAY_OP_LUT0;
                const U32 base = dstRow[x];
                r = GpuOverlayLut_Apply(row, (U8)((base >> 16) & 0xFF));
                g = GpuOverlayLut_Apply(row, (U8)((base >> 8) & 0xFF));
                b = GpuOverlayLut_Apply(row, (U8)(base & 0xFF));
            }
            dstRow[x] = ((U32)0xFF << 24) | ((U32)r << 16) | ((U32)g << 8) | b;
        }
    }
}

#ifdef __cplusplus
}
#endif
