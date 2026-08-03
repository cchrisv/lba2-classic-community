/* The console panel's op-image compositor, against the inline loop it replaced.
 *
 * research/P3-composition-contract-v6.md §2 requires the console to composite
 * on the GPU, so its composition had to become describable as data. That is a
 * refactor of a shipping compositor, and the claim that matters is that it
 * changes no pixel.
 *
 * The oracle below is a VERBATIM TRANSCRIPTION of the pre-change loop, taken
 * from engine commit 9e519ab9, SOURCES/CONSOLE/CONSOLE.CPP's Console_PrePresent
 * -- including its own copy of console_fixed_rgb and its own spelling of the
 * darken as (base * 3) / 5. It shares nothing with the code under test: not the
 * blend function, not the reserved-ink table, not the op codes. If the new path
 * and this disagree by one byte, the refactor changed the picture.
 *
 * Do not "tidy" the oracle to call into the engine. Its whole value is that it
 * is the old code, frozen.
 */

#include "CONSOLE.H"
#include "CONSOLE_PANEL.H"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CONSOLE_LINE_HEIGHT 9
#define CONSOLE_TEXT_COLOUR 15
#define CONSOLE_MAX_ROWS 80

static int failures = 0;

/* ---- frozen oracle, transcribed from 9e519ab9 ---------------------------- */

static void oracle_fixed_rgb(U8 idx, U8 *r, U8 *g, U8 *b) {
    switch (idx) {
    case CONSOLE_COL_BANNER:
        *r = 90;
        *g = 215;
        *b = 220;
        break;
    case CONSOLE_COL_DEBUG:
        *r = 130;
        *g = 130;
        *b = 130;
        break;
    case CONSOLE_COL_WARN:
        *r = 235;
        *g = 205;
        *b = 50;
        break;
    case CONSOLE_COL_ERROR:
        *r = 235;
        *g = 70;
        *b = 60;
        break;
    default:
        *r = 255;
        *g = 255;
        *b = 255;
        break;
    }
}

static void oracle_composite(U32 *frameBuffer, U32 pitch, const U8 *panel, U32 panelW, U32 panelH,
                             int rowCount, const int *selStart, const int *selEnd,
                             const U8 *palette_rgb) {
    const U8 *borderCol = palette_rgb + (CONSOLE_TEXT_COLOUR * 3);
    U32 y;
    U32 x;

    for (y = 0; y < panelH; y++) {
        U32 *dstRow = (U32 *)((U8 *)frameBuffer + y * pitch);
        const U8 *srcRow = panel + y * panelW;
        int srow = (int)(y / CONSOLE_LINE_HEIGHT);
        int rs = (srow < rowCount && srow < CONSOLE_MAX_ROWS) ? selStart[srow] : -1;
        int re = (rs >= 0) ? selEnd[srow] : -1;
        for (x = 0; x < panelW; x++) {
            U8 idx = srcRow[x];
            U32 base = dstRow[x];
            U8 br = (U8)((base >> 16) & 0xFF);
            U8 bg = (U8)((base >> 8) & 0xFF);
            U8 bb = (U8)(base & 0xFF);
            U8 r, g, b;
            int scol = ((S32)x >= 8) ? (int)((x - 8) / 8) : -1;
            int selected = (rs >= 0 && scol >= rs && scol < re);

            if (y + 1 == panelH) {
                r = borderCol[0];
                g = borderCol[1];
                b = borderCol[2];
            } else if (selected) {
                if (idx == 0)
                    r = g = b = 230;
                else
                    r = g = b = 20;
            } else if (idx == 0) {
                r = (U8)((br * 3) / 5);
                g = (U8)((bg * 3) / 5);
                b = (U8)((bb * 3) / 5);
            } else if (idx >= CONSOLE_COL_BANNER && idx <= CONSOLE_COL_ERROR) {
                oracle_fixed_rgb(idx, &r, &g, &b);
            } else {
                const U8 *c = palette_rgb + (idx * 3);
                r = c[0];
                g = c[1];
                b = c[2];
            }
            dstRow[x] = ((U32)0xFF << 24) | ((U32)r << 16) | ((U32)g << 8) | b;
        }
    }
}

/* ---- inputs -------------------------------------------------------------- */

/* Every ink the panel can carry, arranged so each row exercises a different
 * mix: index 0 (the darken case) next to scene-palette text, reserved inks, and
 * the boundary values 249/250/253/254 either side of the reserved range. */
static void buildPanel(U8 *panel, U32 w, U32 h, unsigned salt) {
    U32 y;
    U32 x;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            const unsigned v = (x * 5u + y * 13u + salt);
            U8 idx;
            switch (v % 7u) {
            case 0:
                idx = 0;
                break; /* darken */
            case 1:
                idx = CONSOLE_COL_BANNER;
                break;
            case 2:
                idx = CONSOLE_COL_DEBUG;
                break;
            case 3:
                idx = CONSOLE_COL_WARN;
                break;
            case 4:
                idx = CONSOLE_COL_ERROR;
                break;
            case 5:
                idx = 249; /* just below the reserved range */
                break;
            default:
                idx = (U8)(1u + (v % 200u));
                break;
            }
            panel[(size_t)y * w + x] = idx;
        }
    }
}

static void buildPalette(U8 *pal) {
    int i;
    for (i = 0; i < 256; i++) {
        pal[i * 3 + 0] = (U8)((i * 7) & 0xFF);
        pal[i * 3 + 1] = (U8)((i * 11 + 3) & 0xFF);
        pal[i * 3 + 2] = (U8)((i * 3 + 200) & 0xFF);
    }
}

static void buildBackground(U32 *fb, U32 pitchPixels, U32 w, U32 h) {
    U32 y;
    U32 x;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            fb[(size_t)y * pitchPixels + x] = 0xFF000000u |
                                              ((U32)((x * 3 + y * 7) & 0xFF) << 16) |
                                              ((U32)((x * 13 + y) & 0xFF) << 8) |
                                              (U32)((x + y * 5) & 0xFF);
}

/* `pitchBytes` is deliberately allowed to exceed w*4: the desktop present
 * target is a locked SDL texture whose pitch carries padding, and the original
 * loop was written with a byte-based row offset for exactly that reason. */
static void checkOne(U32 w, U32 h, U32 pitchBytes, int withSelection, const char *what) {
    const U32 pitchPixels = pitchBytes / 4u;
    const size_t fbBytes = (size_t)pitchPixels * (size_t)h * sizeof(U32);
    U8 *panel = (U8 *)malloc((size_t)w * h);
    U8 *ops = (U8 *)malloc((size_t)w * h * 4u);
    U32 *fbNew = (U32 *)malloc(fbBytes);
    U32 *fbOld = (U32 *)malloc(fbBytes);
    U8 pal[256 * 3];
    int selStart[CONSOLE_MAX_ROWS];
    int selEnd[CONSOLE_MAX_ROWS];
    S32 selStart32[CONSOLE_MAX_ROWS];
    S32 selEnd32[CONSOLE_MAX_ROWS];
    int rowCount;
    int i;

    if (!panel || !ops || !fbNew || !fbOld) {
        std::printf("FAIL %s: out of memory\n", what);
        failures++;
        free(panel);
        free(ops);
        free(fbNew);
        free(fbOld);
        return;
    }

    buildPanel(panel, w, h, withSelection ? 3u : 0u);
    buildPalette(pal);
    buildBackground(fbNew, pitchPixels, w, h);
    memcpy(fbOld, fbNew, fbBytes);

    rowCount = (int)(h / CONSOLE_LINE_HEIGHT) + 1;
    if (rowCount > CONSOLE_MAX_ROWS)
        rowCount = CONSOLE_MAX_ROWS;
    for (i = 0; i < CONSOLE_MAX_ROWS; i++) {
        /* Spans that start before the 8-pixel left margin, straddle it, run off
         * the right edge, and are absent -- the four shapes the real selection
         * code produces. */
        if (!withSelection || (i % 4) == 3) {
            selStart[i] = -1;
            selEnd[i] = -1;
        } else {
            selStart[i] = (i % 4) * 3 - 1;
            selEnd[i] = selStart[i] + 5 + (i % 7);
        }
        selStart32[i] = selStart[i];
        selEnd32[i] = selEnd[i];
    }

    {
        T_ConsolePanelSrc src;
        src.indexed = panel;
        src.w = w;
        src.h = h;
        src.lineHeight = CONSOLE_LINE_HEIGHT;
        src.rowCount = rowCount;
        src.selStart = selStart32;
        src.selEnd = selEnd32;
        src.selRowCap = CONSOLE_MAX_ROWS;
        src.paletteRgb = pal;
        src.textColour = CONSOLE_TEXT_COLOUR;
        ConsolePanel_BuildOps(&src, ops);
        ConsolePanel_ApplyOps(fbNew, pitchBytes, ops, w, h);
    }

    oracle_composite(fbOld, pitchBytes, panel, w, h, rowCount, selStart, selEnd, pal);

    if (memcmp(fbNew, fbOld, fbBytes) != 0) {
        size_t idx;
        size_t differing = 0;
        size_t firstAt = 0;
        const U32 *a = fbNew;
        const U32 *b = fbOld;
        for (idx = 0; idx < fbBytes / sizeof(U32); idx++) {
            if (a[idx] != b[idx]) {
                if (differing == 0)
                    firstAt = idx;
                differing++;
            }
        }
        std::printf("FAIL %s (%ux%u pitch %u): %zu pixel(s) differ; first at (%u,%u) "
                    "new %08X old %08X\n",
                    what, w, h, pitchBytes, differing, (unsigned)(firstAt % pitchPixels),
                    (unsigned)(firstAt / pitchPixels), a[firstAt], b[firstAt]);
        failures++;
    }

    /* The comparison would also pass on two buffers neither path touched. */
    {
        U32 *pristine = (U32 *)malloc(fbBytes);
        if (pristine != NULL) {
            buildBackground(pristine, pitchPixels, w, h);
            if (memcmp(pristine, fbNew, fbBytes) == 0) {
                std::printf("FAIL %s: the panel composited nothing\n", what);
                failures++;
            }
            free(pristine);
        }
    }

    free(panel);
    free(ops);
    free(fbNew);
    free(fbOld);
}

int main() {
    /* Panel sizes are half the framebuffer height (or the 4-line minimum), so
       these are the panels the §8 matrix's extremes produce. */
    checkOne(640, 240, 640 * 4, 0, "640x240 no selection");
    checkOne(640, 240, 640 * 4, 1, "640x240 with selection");
    checkOne(1920, 540, 1920 * 4, 1, "1920x540 with selection");
    checkOne(320, 100, 320 * 4, 1, "320x100 with selection");
    checkOne(320, 36, 320 * 4, 1, "320x36 minimum panel");
    checkOne(1288, 362, 1288 * 4, 1, "1288x362 odd width");
    /* Padded pitch: the desktop present target's locked-texture stride. */
    checkOne(640, 240, 640 * 4 + 64, 1, "640x240 padded pitch");
    checkOne(1176, 332, 1176 * 4 + 4, 1, "1176x332 padded pitch");

    /* An op image is only ever built by BuildOps, but ApplyOps must still leave
       a pixel alone when told to -- that is what will make an overlay that
       covers part of the screen possible without a second code path. */
    {
        U32 fb[4] = {0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u};
        U8 ops[4 * 4];
        U32 expected[4];
        memcpy(expected, fb, sizeof(fb));
        memset(ops, 0, sizeof(ops));
        ops[3] = GPU_OVERLAY_OP_NONE;
        ops[7] = GPU_OVERLAY_OP_NONE;
        ops[11] = GPU_OVERLAY_OP_NONE;
        ops[15] = GPU_OVERLAY_OP_NONE;
        ConsolePanel_ApplyOps(fb, 4u * 4u, ops, 4, 1);
        if (memcmp(fb, expected, sizeof(fb)) != 0) {
            std::printf("FAIL: OP_NONE did not leave the pixels untouched\n");
            failures++;
        }
    }

    if (failures != 0) {
        std::printf("test_console_panel: %d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("test_console_panel: ok\n");
    return 0;
}
