#include "TOUCH_OVERLAY_DRAW.H"

#include "GPU_OVERLAY_BLEND.H"
#include "GPU_OVERLAY_LUT.H"

#include <SYSTEM/KEYBOARD_KEYS.H>

#include <string.h>

/* Embedded 8x8 bitmap font from SVGA (AFFSTR.CPP). */
extern "C" U8 Font8x8[];
extern "C" U32 SizeChar;

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------------------
 * Layout
 * ---------------------------------------------------------------------------
 * Normalised 0..1 coordinates, tuned for a ~16:9 landscape phone held in both
 * hands, thumbs on the screen. Moved here verbatim from TOUCH_INPUT.CPP.
 *
 *    +--(ESC)---------(HIDE)---------(MEN)(CAM)-+
 *    |                                           |
 *    |      (U)               (MD) (ACT) (USE)   |
 *    |   (L) (D) (R)          (THR) (INV) (W)    |
 *    +-------------------------------------------+
 */
static const T_TouchButton kButtons[TOUCH_OVERLAY_BUTTON_COUNT] = {
    /* Top-left: ESC */
    {TOUCH_BTN_ESC, "ESC", 0.065f, 0.045f, 0.055f, 0.038f, K_ESC},
    /* Top-centre: HIDE toggle */
    {TOUCH_BTN_HIDE, "HIDE", 0.48f, 0.045f, 0.055f, 0.038f, 0},
    /* Top-right: Menu (F10) + Camera toggle */
    {TOUCH_BTN_MENU, "MEN", 0.85f, 0.045f, 0.055f, 0.038f, K_F10},
    {TOUCH_BTN_CAMERA, "CAM", 0.96f, 0.045f, 0.045f, 0.038f, K_BACKSPACE},
    /* Bottom-left: D-pad (thumb zone) */
    {TOUCH_BTN_DPAD_UP, "U", 0.10f, 0.65f, 0.055f, 0.048f, K_UP},
    {TOUCH_BTN_DPAD_DOWN, "D", 0.10f, 0.85f, 0.055f, 0.048f, K_DOWN},
    {TOUCH_BTN_DPAD_LEFT, "L", 0.04f, 0.75f, 0.040f, 0.048f, K_LEFT},
    {TOUCH_BTN_DPAD_RIGHT, "R", 0.16f, 0.75f, 0.040f, 0.048f, K_RIGHT},
    /* Bottom-right corner: action cluster */
    {TOUCH_BTN_CTRL, "MD", 0.68f, 0.84f, 0.055f, 0.045f, K_CTRL},
    {TOUCH_BTN_SPACE, "ACT", 0.81f, 0.84f, 0.065f, 0.050f, K_SPACE},
    {TOUCH_BTN_ENTER, "USE", 0.94f, 0.84f, 0.055f, 0.045f, K_ENTER},
    {TOUCH_BTN_ALT, "THR", 0.68f, 0.95f, 0.055f, 0.045f, K_ALT},
    {TOUCH_BTN_SHIFT, "INV", 0.81f, 0.95f, 0.055f, 0.045f, K_SHIFT},
    {TOUCH_BTN_ACTION, "W", 0.94f, 0.95f, 0.055f, 0.045f, K_W},
};

const T_TouchButton *TouchDraw_Buttons(void) {
    return kButtons;
}

const T_TouchBlendOp *TouchDraw_BlendOps(void) {
    return OverlayBlend_TouchOps();
}

/* ---------------------------------------------------------------------------
 * Geometry
 * --------------------------------------------------------------------------- */

S32 TouchDraw_ButtonRect(U32 index, U32 width, U32 height, S32 *x0, S32 *y0, S32 *x1, S32 *y1) {
    const T_TouchButton *btn;
    S32 ax0;
    S32 ay0;
    S32 ax1;
    S32 ay1;

    if (index >= TOUCH_OVERLAY_BUTTON_COUNT || width == 0 || height == 0)
        return 0;

    btn = &kButtons[index];
    /* Truncating casts and inclusive endpoints, exactly as the original draw
       path computed them -- the contract calls this out (§10) because a GPU
       mask generator that rounded instead would agree at 640x480 and differ by
       an edge pixel at 1288x724. */
    ax0 = (S32)((btn->cx - btn->rx) * (float)width);
    ay0 = (S32)((btn->cy - btn->ry) * (float)height);
    ax1 = (S32)((btn->cx + btn->rx) * (float)width);
    ay1 = (S32)((btn->cy + btn->ry) * (float)height);

    if (ax0 < 0)
        ax0 = 0;
    if (ay0 < 0)
        ay0 = 0;
    if (ax1 >= (S32)width)
        ax1 = (S32)width - 1;
    if (ay1 >= (S32)height)
        ay1 = (S32)height - 1;
    if (ax0 > ax1 || ay0 > ay1)
        return 0;

    *x0 = ax0;
    *y0 = ay0;
    *x1 = ax1;
    *y1 = ay1;
    return 1;
}

/* The corner radius the filled rounded rect uses, after the same two
 * successive clamps the original applied (the second clamp sees the value the
 * first may already have reduced). */
static S32 CornerRadius(S32 x0, S32 y0, S32 x1, S32 y1) {
    S32 radius = 6;
    if (radius < 0)
        radius = 0;
    if (radius > (x1 - x0) / 2)
        radius = (x1 - x0) / 2;
    if (radius > (y1 - y0) / 2)
        radius = (y1 - y0) / 2;
    return radius;
}

/* Is (x, y) inside the rounded rect? The four corner tests are transcribed from
 * DrawFilledRoundRect unchanged, including their asymmetric -1/+1 offsets. */
static S32 InsideRoundRect(S32 x, S32 y, S32 x0, S32 y0, S32 x1, S32 y1, S32 radius) {
    const S32 rsq = radius * radius;
    S32 dx;
    S32 dy;

    if (x < x0 + radius && y < y0 + radius) {
        dx = (x0 + radius - 1) - x;
        dy = (y0 + radius - 1) - y;
        return (dx * dx + dy * dy > rsq) ? 0 : 1;
    }
    if (x > x1 - radius && y < y0 + radius) {
        dx = x - (x1 - radius + 1);
        dy = (y0 + radius - 1) - y;
        return (dx * dx + dy * dy > rsq) ? 0 : 1;
    }
    if (x < x0 + radius && y > y1 - radius) {
        dx = (x0 + radius - 1) - x;
        dy = y - (y1 - radius + 1);
        return (dx * dx + dy * dy > rsq) ? 0 : 1;
    }
    if (x > x1 - radius && y > y1 - radius) {
        dx = x - (x1 - radius + 1);
        dy = y - (y1 - radius + 1);
        return (dx * dx + dy * dy > rsq) ? 0 : 1;
    }
    return 1;
}

/* Where the label starts, matching the original's integer centring. */
static void LabelOrigin(const T_TouchButton *btn, S32 x0, S32 y0, S32 x1, S32 y1, S32 *tx, S32 *ty) {
    const S32 textW = (S32)(strlen(btn->label) * SizeChar);
    const S32 textH = (S32)SizeChar;
    *tx = ((x0 + x1) / 2) - (textW / 2);
    *ty = ((y0 + y1) / 2) - (textH / 2);
}

/* ---------------------------------------------------------------------------
 * Mask
 * --------------------------------------------------------------------------- */

S32 TouchDraw_BuildMask(U8 *mask, U32 width, U32 height) {
    U32 i;
    S32 ok = 1;

    if (mask == NULL || width == 0 || height == 0)
        return 0;

    memset(mask, 0, TOUCH_MASK_BYTES(width, height));

    for (i = 0; i < TOUCH_OVERLAY_BUTTON_COUNT; i++) {
        const T_TouchButton *btn = &kButtons[i];
        S32 x0;
        S32 y0;
        S32 x1;
        S32 y1;
        S32 radius;
        S32 x;
        S32 y;

        if (!TouchDraw_ButtonRect(i, width, height, &x0, &y0, &x1, &y1))
            continue;
        radius = CornerRadius(x0, y0, x1, y1);

        for (y = y0; y <= y1; y++) {
            U8 *row = mask + ((size_t)y * (size_t)width) * 2u;
            for (x = x0; x <= x1; x++) {
                if (!InsideRoundRect(x, y, x0, y0, x1, y1, radius))
                    continue;
                if (row[x * 2] != TOUCH_CLASS_NONE)
                    ok = 0; /* two buttons over one pixel: see the header */
                row[x * 2] = TOUCH_CLASS_BODY;
                row[x * 2 + 1] = (U8)i;
            }
        }

        /* Labels last, so a glyph pixel upgrades the body class it sits on. */
        if (btn->label != NULL && btn->label[0] != '\0') {
            S32 tx;
            S32 ty;
            const char *s = btn->label;
            U8 character;
            LabelOrigin(btn, x0, y0, x1, y1, &tx, &ty);
            while ((character = (U8)*s++) != 0) {
                const U8 *glyph = &Font8x8[character * SizeChar];
                U32 gr;
                for (gr = 0; gr < SizeChar; gr++) {
                    const U8 line = glyph[gr];
                    U32 bit = 0x80;
                    U32 gc;
                    for (gc = 0; gc < SizeChar; gc++) {
                        const S32 px = tx + (S32)gc;
                        const S32 py = ty + (S32)gr;
                        if ((line & bit) && px >= 0 && py >= 0 && px < (S32)width &&
                            py < (S32)height) {
                            U8 *cell = mask + (((size_t)py * (size_t)width) + (size_t)px) * 2u;
                            if (cell[0] == TOUCH_CLASS_BODY && cell[1] == (U8)i) {
                                cell[0] = TOUCH_CLASS_LABEL;
                            } else if (cell[0] == TOUCH_CLASS_NONE) {
                                /* A glyph pixel that missed its own button's
                                   rounded rect -- possible in principle at a
                                   small framebuffer, where the label can be
                                   wider than the button. It receives the label
                                   blend alone, which is a different chain. */
                                cell[0] = TOUCH_CLASS_LABEL_ONLY;
                                cell[1] = (U8)i;
                            } else {
                                ok = 0; /* someone else's pixel */
                            }
                        }
                        bit >>= 1;
                    }
                }
                tx += (S32)SizeChar;
            }
        }
    }

    return ok;
}

void TouchDraw_ApplyMask(U32 *frameBuffer, U32 pitch, U32 width, U32 height, const U8 *mask,
                         const U8 *pressed) {
    const S32 pitchPixels = (S32)(pitch / sizeof(U32));
    U32 i;

    if (frameBuffer == NULL || mask == NULL || pressed == NULL || width == 0 || height == 0)
        return;

    for (i = 0; i < TOUCH_OVERLAY_BUTTON_COUNT; i++) {
        S32 x0;
        S32 y0;
        S32 x1;
        S32 y1;
        S32 x;
        S32 y;

        if (!TouchDraw_ButtonRect(i, width, height, &x0, &y0, &x1, &y1))
            continue;

        /* A label can extend past its button's rect, so widen the scan to the
           glyph run. Clamped back into the framebuffer; the mask itself is what
           decides whether a pixel is touched. */
        {
            const T_TouchButton *btn = &kButtons[i];
            if (btn->label != NULL && btn->label[0] != '\0') {
                S32 tx;
                S32 ty;
                S32 tw;
                LabelOrigin(btn, x0, y0, x1, y1, &tx, &ty);
                tw = (S32)(strlen(btn->label) * SizeChar);
                if (tx < x0)
                    x0 = tx;
                if (tx + tw - 1 > x1)
                    x1 = tx + tw - 1;
                if (ty < y0)
                    y0 = ty;
                if (ty + (S32)SizeChar - 1 > y1)
                    y1 = ty + (S32)SizeChar - 1;
                if (x0 < 0)
                    x0 = 0;
                if (y0 < 0)
                    y0 = 0;
                if (x1 >= (S32)width)
                    x1 = (S32)width - 1;
                if (y1 >= (S32)height)
                    y1 = (S32)height - 1;
            }
        }

        for (y = y0; y <= y1; y++) {
            const U8 *maskRow = mask + ((size_t)y * (size_t)width) * 2u;
            U32 *fbRow = frameBuffer + (size_t)y * (size_t)pitchPixels;
            for (x = x0; x <= x1; x++) {
                const U8 cls = maskRow[x * 2];
                const U8 owner = maskRow[x * 2 + 1];
                S32 row;
                U32 src;
                U8 sr;
                U8 sg;
                U8 sb;

                if (cls == TOUCH_CLASS_NONE || owner != (U8)i)
                    continue;

                row = (S32)cls - 1 + (pressed[owner] ? 1 : 0);
                src = fbRow[x];
                sr = (U8)(src >> 16);
                sg = (U8)(src >> 8);
                sb = (U8)(src);
                fbRow[x] = ((U32)0xFF << 24) | ((U32)GpuOverlayLut_Apply(row, sr) << 16) |
                           ((U32)GpuOverlayLut_Apply(row, sg) << 8) |
                           (U32)GpuOverlayLut_Apply(row, sb);
            }
        }
    }
}

/* ---------------------------------------------------------------------------
 * The original per-button rasteriser
 * ---------------------------------------------------------------------------
 * Transcribed from TOUCH_INPUT.CPP's DrawFilledRoundRect / DrawStringARGB /
 * BlendPixel, with one change: the blend arithmetic now calls
 * OverlayBlend_Alpha instead of spelling itself out, so this and the tables
 * cannot disagree about what the blend IS while still being able to disagree
 * about how many of them a pixel gets -- which is the thing worth testing.
 *
 * See the header for why it is still here. */

static void BlendPixel(U32 *pixel, U8 r, U8 g, U8 b, U8 a) {
    const U32 src = *pixel;
    const U8 sr = (U8)(src >> 16);
    const U8 sg = (U8)(src >> 8);
    const U8 sb = (U8)(src);
    *pixel = ((U32)0xFF << 24) | ((U32)OverlayBlend_Alpha(sr, r, a) << 16) |
             ((U32)OverlayBlend_Alpha(sg, g, a) << 8) | (U32)OverlayBlend_Alpha(sb, b, a);
}

static void DrawStringARGB(U32 *fb, S32 pitchInPixels, S32 x, S32 y, const char *str, U8 r, U8 g,
                           U8 b, U8 a, U32 fbW, U32 fbH) {
    U8 character;
    while ((character = (U8)*str++) != 0) {
        U8 *glyph = &Font8x8[character * SizeChar];
        for (U32 row = 0; row < SizeChar; row++) {
            U8 line = glyph[row];
            U32 mask = 0x80;
            for (U32 col = 0; col < SizeChar; col++) {
                if (line & mask) {
                    S32 px = x + (S32)col;
                    S32 py = y + (S32)row;
                    if (px >= 0 && py >= 0 && (U32)px < fbW && (U32)py < fbH)
                        BlendPixel(&fb[py * pitchInPixels + px], r, g, b, a);
                }
                mask >>= 1;
            }
        }
        x += (S32)SizeChar;
    }
}

static void DrawFilledRoundRect(U32 *fb, S32 pitchInPixels, S32 x0, S32 y0, S32 x1, S32 y1, U8 r,
                                U8 g, U8 b, U8 a, S32 radius) {
    if (x0 > x1) {
        S32 t = x0;
        x0 = x1;
        x1 = t;
    }
    if (y0 > y1) {
        S32 t = y0;
        y0 = y1;
        y1 = t;
    }
    if (radius < 0)
        radius = 0;
    if (radius > (x1 - x0) / 2)
        radius = (x1 - x0) / 2;
    if (radius > (y1 - y0) / 2)
        radius = (y1 - y0) / 2;

    S32 xlim = pitchInPixels - 1;
    for (S32 y = y0; y <= y1 && y >= 0; y++) {
        U32 *row = fb + y * pitchInPixels;
        for (S32 x = x0; x <= x1 && x >= 0 && x <= xlim; x++) {
            if (InsideRoundRect(x, y, x0, y0, x1, y1, radius))
                BlendPixel(&row[x], r, g, b, a);
        }
    }
}

void TouchDraw_RenderDirect(U32 *frameBuffer, U32 pitch, U32 width, U32 height,
                            const U8 *pressed) {
    const S32 pitchPixels = (S32)(pitch / sizeof(U32));
    U32 i;

    if (frameBuffer == NULL || pressed == NULL || width == 0 || height == 0)
        return;

    for (i = 0; i < TOUCH_OVERLAY_BUTTON_COUNT; i++) {
        const T_TouchButton *btn = &kButtons[i];
        const T_TouchBlendOp *fill =
            &TouchDraw_BlendOps()[pressed[i] ? TOUCH_OP_FILL_PRESSED : TOUCH_OP_FILL_UNPRESSED];
        const T_TouchBlendOp *outline = &TouchDraw_BlendOps()[TOUCH_OP_OUTLINE];
        const T_TouchBlendOp *label = &TouchDraw_BlendOps()[TOUCH_OP_LABEL];
        S32 x0;
        S32 y0;
        S32 x1;
        S32 y1;

        if (!TouchDraw_ButtonRect(i, width, height, &x0, &y0, &x1, &y1))
            continue;

        DrawFilledRoundRect(frameBuffer, pitchPixels, x0, y0, x1, y1, fill->r, fill->g, fill->b,
                            fill->a, 6);
        DrawFilledRoundRect(frameBuffer, pitchPixels, x0, y0, x1, y1, outline->r, outline->g,
                            outline->b, outline->a, 6);

        if (btn->label && btn->label[0]) {
            S32 tx;
            S32 ty;
            LabelOrigin(btn, x0, y0, x1, y1, &tx, &ty);
            DrawStringARGB(frameBuffer, pitchPixels, tx, ty, btn->label, label->r, label->g,
                           label->b, label->a, width, height);
        }
    }
}

#ifdef __cplusplus
}
#endif
