/*
  ▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀

                ██████┐ ██████┐ ██┐ ██┐ ██████┐ ██████┐ ██████┐
                ██┌───┘ ██┌─██│ ███┐██│ ██┌───┘ └─██┌─┘ ██┌───┘
                ██│     ██│ ██│ ██████│ █████┐    ██│   ██│███┐
                ██│     ██│ ██│ ██┌███│ ██┌──┘    ██│   ██│└██│
                ██████┐ ██████│ ██│└██│ ██│     ██████┐ ██████│
                └─────┘ └─────┘ └─┘ └─┘ └─┘     └─────┘ └─────┘

                        (Menu de configuration du clavier)

  ▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
  ▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
*/

#include "C_EXTERN.H"
#include "CONFIG.H"
#include "IMAGE_LOAD.H"
#include "DIRECTORIES.H"
#include "INPUT.H"
#include "GAMEPAD_PRESET.H"
#include "UI_SCALE.H"

#include <SVGA/AFFSTR.H>
#include "GAMEMENU.H"

#include <FILEIO/SAVEPNG.H>

#include <stdio.h>

#include <SVGA/SCREEN.H>
#include <SVGA/VIDEO.H>
#include <SYSTEM/KEYBOARD.H>
#include <SYSTEM/KEYBOARD_KEYS.H>
#include <SYSTEM/STRING.H>

#define CONFIG_SHADE_LVL MENU_SHADE_LVL

#define START_ACTION_TXT 100
#define START_STATUS_TXT 150
#define START_MENUS_TXT 160
#define START_KEYS_TXT 200

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
#define KEY_STRING_LEN 50
#define KEY_STRING_EMPTY ".............."

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
#define STATUS_MENU 0
#define STATUS_PRESS 1
#define STATUS_ERROR 2
#define STATUS_NOTHING 3

#define CFG_TXT_ACTION 0
#define CFG_TXT_KEY1 1
#define CFG_TXT_KEY2 2
#define CFG_TXT_DEFAUT 3
#define CFG_TXT_LAST 4
#define CFG_TXT_OK 5

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
S32 SelectConfig = 0;
S32 SelectKey = 0;

/* Layout metrics, scaled per DESIGN.md §4 (SOURCES/UI_SCALE.H).

   Historically this was a fixed 620-px-wide three-column block, merely CENTRED
   at larger framebuffers -- so 1080p showed a postage stamp of 8-px text in the
   middle of the screen. Every metric now multiplies by an integer scale.

   CFG_SCALE is content-capped, not just height-derived. It used to be capped
   against all MAX_INPUT rows, which meant a resolution that could not show 36
   scaled rows at once was pinned to scale 1 forever -- 1280x720 needed ~950 px
   for the list alone, so it kept 8-px text on a 720-px screen. The list now
   scrolls, so the cap only has to guarantee a WINDOW worth reading, and the
   scale is free to follow the framebuffer. */
/* Chrome is 115 at scale 1, not 55: CFG_Y0 10 + list remainder 35 + list->menu
   gap 5 + menu block 40 + menu->status gap 5 + status block 20. Understating it
   let scale 2 pass at 900-px heights and pushed the status block off-screen. */

/* Smallest window worth scaling up for. Below this the player is scrolling
   more than reading, so the extra legibility is not worth the lost context and
   the scale steps down instead. */
#define CFG_MIN_ROWS 8

#define CFG_SCALE ((S32)UiScale_FitRows(CFG_MIN_ROWS, 10, 115, ModeDesiredY))

/* Rows of the action list on screen at once. At 640x480 this is all 36, so the
   window covers the whole list, s_configScroll never leaves 0, and every path
   below reduces to the classic layout unchanged. */
#define CFG_VISIBLE_ROWS                                                       \
    ((S32)UiScale_VisibleRows((U32)CFG_SCALE, 10, 115, ModeDesiredY, MAX_INPUT))
#define CFG_HALFW (310 * CFG_SCALE)
#define CFG_ROW (10 * CFG_SCALE)

#define CFG_X0 ((S32)ModeDesiredX / 2 - CFG_HALFW)
#define CFG_Y0 (10 * CFG_SCALE)
#define CFG_X1 ((S32)ModeDesiredX / 2 + CFG_HALFW)
#define CFG_Y1 (CFG_Y0 + CFG_VISIBLE_ROWS * CFG_ROW + 35 * CFG_SCALE)

#define ACTION_X (CFG_X0 + 20 * CFG_SCALE)
#define KEY1_X (CFG_X0 + 371 * CFG_SCALE)
#define KEY2_X (CFG_X0 + 501 * CFG_SCALE)

#define CFG_MENU_X0 CFG_X0
#define CFG_MENU_Y0 (CFG_Y1 + 5 * CFG_SCALE)
#define CFG_MENU_X1 CFG_X1
#define CFG_MENU_Y1 (CFG_MENU_Y0 + CFG_ROW + 3 * CFG_ROW)

#define CFG_TXT_X0 CFG_X0
#define CFG_TXT_Y0 (CFG_MENU_Y1 + 5 * CFG_SCALE)
#define CFG_TXT_X1 CFG_X1
#define CFG_TXT_Y1_NORMAL (CFG_TXT_Y0 + 20 * CFG_SCALE)

// Set while drawing / using the gamepad remap screen (footer text differs;
// layout height stays the same so the bottom menu stays within 480px).
static S32 s_ConfigGamepadTripleFooter = 0;

/* Index of the first action row on screen. Always 0 when the whole list fits
   (CFG_VISIBLE_ROWS == MAX_INPUT), which is every 480-px framebuffer. */
static S32 s_configScroll = 0;

/* Scroll the window so the focused row is on screen. Returns TRUE when the
   window actually moved, which tells the caller to repaint the whole list
   rather than the usual two-row touch-up.

   Focus on the three menu rows below the list leaves the window alone: they are
   always on screen, so scrolling for them would yank the list out from under
   the player for no reason -- including on the wrap from the first action row
   up into the footer, which would otherwise slam the list to its end. */
static S32 ConfigScrollFollow(void) {
    const S32 memo = s_configScroll;

    if (SelectConfig >= MAX_INPUT)
        return FALSE;

    s_configScroll = (S32)UiScale_ScrollFollow((U32)s_configScroll,
                                               (U32)SelectConfig,
                                               (U32)CFG_VISIBLE_ROWS,
                                               (U32)MAX_INPUT);

    return s_configScroll != memo;
}

/* old colors (Programmer's colors !)
#define COUL_TXT        (12*16+11)
#define COUL_CADRE      (255)
#define COUL_STATUS     (2*16+13)
#define COUL_ERROR      (4*16+13)
#define COUL_CONFIG     (255)
#define COUL_KEY        (255)
#define COUL_MENU       (8*16+11)
*/

// new colors (Artist's colors !)
#define COUL_TXT (12 * 16 + 11)
/* DESIGN.md §2 `text.dim`. The one colour role the design system names that had
   no implementation here: "Disabled, secondary, unbound-key placeholder". */
#define COUL_DIM (12 * 16 + 6)
#define COUL_CADRE (2 * 16 + 13)
#define COUL_STATUS (2 * 16 + 13)
#define COUL_ERROR (4 * 16 + 10)
#define COUL_CONFIG (255)
#define COUL_KEY (255)
#define COUL_MENU (10 * 16 + 14)

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
char KeyStrings[MAX_INPUT * 2][KEY_STRING_LEN]; // 14 char max

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
U8 ScanKnown[] =
    {
        K_NUMPAD_1,
        K_NUMPAD_2,
        K_NUMPAD_3,
        K_NUMPAD_4,
        K_NUMPAD_5,
        K_NUMPAD_6,
        K_NUMPAD_7,
        K_NUMPAD_8,
        K_NUMPAD_9,
        K_NUMPAD_0,
        K_NUMPAD_POINT,
        K_NUMPAD_ENTER,
        K_NUMPAD_DIV,
        K_NUMPAD_MUL,
        K_NUMPAD_PLUS,
        K_NUMPAD_MOINS,

        K_GRAY_UP,
        K_GRAY_DOWN,
        K_GRAY_LEFT,
        K_GRAY_RIGHT,
        K_GRAY_HOME,
        K_GRAY_END,
        K_GRAY_PAGE_UP,
        K_GRAY_PAGE_DOWN,
        K_GRAY_INSER,
        K_GRAY_SUPPR,

        K_SHIFT_LEFT,
        K_SHIFT_RIGHT,
        K_CTRL_LEFT,
        K_CTRL_RIGHT,
        K_ALT_LEFT,
        K_ALT_RIGHT,

        K_TAB,
        K_NUMLOCK,
        K_CAPSLOCK,

        K_F1,
        K_F2,
        K_F3,
        K_F4,
        K_F5,
        K_F6,
        K_F7,
        K_F8,
        K_F9,
        K_F10,
        K_F11,
        K_F12,

        K_1,
        K_2,
        K_3,
        K_4,
        K_5,
        K_6,
        K_7,
        K_8,
        K_9,
        K_0,

        K_SPACE,
        K_ENTER,

        K_WINDOWS_LEFT,
        K_WINDOWS_RIGHT,
        K_APPLICATION,

        K_BACKSPACE,
        K_PAUSE,
        K_SCROLLLOCK,
        K_PRINTSCR,

        K_SHIFT,
        K_CTRL,
        K_ALT,

        0 // End
};

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DrawConfigFire(S32 xmin, S32 ymin, S32 xmax, S32 ymax, S32 coul) {
    Struc_Point TabPoint[4];

    TabPoint[0].Pt_XE = (S16)xmin;
    TabPoint[0].Pt_YE = (S16)ymin;
    TabPoint[0].Pt_MapU = (U16)0;
    TabPoint[0].Pt_MapV = (U16)0;

    TabPoint[1].Pt_XE = (S16)xmin;
    TabPoint[1].Pt_YE = (S16)ymax;
    TabPoint[1].Pt_MapU = (U16)0; //(16<<8);
    TabPoint[1].Pt_MapV = (U16)((63 << 8) + 250);

    TabPoint[2].Pt_XE = (S16)xmax;
    TabPoint[2].Pt_YE = (S16)ymax;
    TabPoint[2].Pt_MapU = (U16)(2 * ((63 << 8) + 250)); //(16<<8);
    TabPoint[2].Pt_MapV = (U16)((63 << 8) + 250);

    TabPoint[3].Pt_XE = (S16)xmax;
    TabPoint[3].Pt_YE = (S16)ymin;
    TabPoint[3].Pt_MapU = (U16)(2 * ((63 << 8) + 250));
    TabPoint[3].Pt_MapV = (U16)0;

    RepMask = 0x3f3f; // repmask x=32 y=32

    switch (coul) {
    case FIRE_SELECT_MENU:
    case FIRE_INPUT_NAME:
        SelectPlasmaBank(12);
        break;

    case FIRE_SLIDER_MENU:
        SelectPlasmaBank(4);
        break;
    }

    DoTextureAnimation();

    FixePlasmaPtrMap();

    Fill_Poly(POLY_TEXTURE, 0, 4, TabPoint);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void GetKeyText(char *string, U32 scan) {
    if (scan == 0) {
        strcpy(string, KEY_STRING_EMPTY);
        return;
    }

    if (scan >= K_GAMEPAD_BASE && scan < K_GAMEPAD_BASE + K_GAMEPAD_COUNT) {
        // Friendly labels for the SDL-positional gamepad virtual scancodes.
        static const char *kNames[K_GAMEPAD_COUNT] = {
            "Action Down",
            "Action Right",
            "Action Left",
            "Action Up",
            "Back",
            "Guide",
            "Start",
            "L-Axis Btn",
            "R-Axis Btn",
            "LB",
            "RB",
            "D-Up",
            "D-Down",
            "D-Left",
            "D-Right",
            "L-Axis Up",
            "L-Axis Down",
            "L-Axis Left",
            "L-Axis Right",
            "R-Axis Up",
            "R-Axis Down",
            "R-Axis Left",
            "R-Axis Right",
            "LT",
            "RT",
        };
        const char *name = kNames[scan - K_GAMEPAD_BASE];
        snprintf(string, KEY_STRING_LEN, "%s", name);
        string[14] = 0;
        return;
    }

    if (scan < 256) {
        GetKeyScancodeName(string, 14, scan);
    } else {
        S32 joy;
        S32 button;
        char rest[30];

        scan -= 256;

        joy = 1 + (scan >> 6);
        button = scan & 63;
        (void)snprintf(string, KEY_STRING_LEN, "Joy %d ", joy);

        if (button < 32) {
            (void)snprintf(rest, sizeof(rest), "Btn %d", button + 1);
        } else {
            switch (button) {
            case 32:
            case 33:
            case 34:
            case 35:
                button -= 32;
                break;
            case 36:
            case 37:
                button -= 34;
                strcat(string, "Z ");
                break;
            case 38:
            case 39:
                button -= 36;
                strcat(string, "R ");
                break;
            case 40:
            case 41:
                button -= 38;
                strcat(string, "U ");
                break;
            case 42:
            case 43:
                button -= 40;
                strcat(string, "V ");
                break;
            default:
                button -= 44;
                strcat(string, "H ");
                break;
            }

            button = 3 - button;
            GetMultiText(START_KEYS_TXT + 16 + button, rest);
        }

        strcat(string, rest);
        string[14] = 0;
    }
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void InitKeyStrings(void) {
    S32 n;

    for (n = 0; n < MAX_INPUT; n++) {
        GetKeyText(KeyStrings[n * 2], DefKeys[n].Key1);
        GetKeyText(KeyStrings[n * 2 + 1], DefKeys[n].Key2);
    }
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
/* Set the ink for a key cell about to be drawn (DESIGN.md §2).
 *
 * An unbound binding is a state the player needs to read at a glance. Drawn in
 * the same ink as a real binding, a screen of 36 rows reads as uniformly
 * populated and the empty slots have to be hunted for.
 *
 * Two deliberate details:
 *   - the FOCUSED cell is never dimmed. §2 allows exactly one focus accent, and
 *     dimming it would remove the only thing telling the player where they are.
 *   - "unbound" is read from DefKeys, not by sniffing the placeholder string.
 *     That is the authoritative source (GetKeyText emits KEY_STRING_EMPTY
 *     exactly when the scancode is 0), and it also leaves the rebind blink --
 *     which overwrites KeyStrings with spaces -- alone.
 */
static void CoulKeyCell(S32 n, S32 slot) {
    /* DrawOneConfig is shared by the keyboard and gamepad screens, and they have
       separate binding tables. Reading DefKeys unconditionally made a gamepad
       cell's colour follow the KEYBOARD binding of the same action -- a real
       gamepad bind shown dim, or an unbound one shown solid. */
    const T_DEF_KEY *keys = s_ConfigGamepadTripleFooter ? GamepadKeys : DefKeys;
    const U32 scan = (slot == 0) ? keys[n].Key1 : keys[n].Key2;

    /* The focused cell already carries the accent its own branch set. */
    if (n == SelectConfig AND SelectKey == slot)
        return;

    /* Set the colour for EVERY cell, never only when dimming. CoulText is
       global: leaving a bound cell to inherit meant an unbound Key 1 dimmed the
       bound Key 2 beside it, since nothing between them reset the ink. */
    /* Braces are load-bearing: CoulText is a brace-block macro
       (LIB386/H/SVGA/AFFSTR.H:27), so an unbraced arm expands to `{...};` and
       the stray semicolon detaches the following else. */
    if (scan == 0) {
        CoulText(COUL_DIM, -1);
    } else if (n == SelectConfig) {
        CoulText(COUL_CONFIG, -1);
    } else {
        CoulText(COUL_TXT, -1);
    }
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DrawOneConfig(S32 n) {
    char string[100];
    /* Position by window row, not list index. Rows outside the window are not
       drawn at all -- clipping them at the panel edge instead would still cost
       a full-width CopyBlock + ShadeBoxBlk per off-screen row, 12 of them per
       repaint at 1080p, and would leave BoxStaticAdd registering dirty
       rectangles for pixels nobody can see. */
    const S32 row = n - s_configScroll;
    S32 y;
    S32 x = ACTION_X;
    S32 x0, y0, x1, y1;

    if (row < 0 || row >= CFG_VISIBLE_ROWS)
        return;

    y = CFG_Y0 + 30 * CFG_SCALE + row * CFG_ROW;

    // Action

    x0 = CFG_X0 + 5 * CFG_SCALE;
    y0 = y - 2 * CFG_SCALE;
    x1 = KEY1_X - 15 * CFG_SCALE;
    y1 = y + 8 * CFG_SCALE;

    CopyBlock(x0, y0, x1, y1, Screen, x0, y0, Log);

    //      if( FlagShadeMenu )
    {
        ShadeBoxBlk(x0, y0, x1, y1, CONFIG_SHADE_LVL);
    }

    if (n == SelectConfig) {
        CoulText(COUL_CONFIG, -1);
        x -= 5 * CFG_SCALE;
    } else {
        CoulText(COUL_TXT, -1);
    }

    BoxStaticAdd(x0, y0, x1, y1);

    GetMultiText(START_ACTION_TXT + n, string);
    GraphPrintf(FALSE, x, y, string);

    // Key 1

    x0 = KEY1_X - 5 * CFG_SCALE;
    y0 = y - 2 * CFG_SCALE;
    x1 = KEY2_X - 15 * CFG_SCALE;
    y1 = y + 8 * CFG_SCALE;

    CopyBlock(x0, y0, x1, y1, Screen, x0, y0, Log);

    //      if( FlagShadeMenu )
    {
        ShadeBoxBlk(x0, y0, x1, y1, CONFIG_SHADE_LVL);
    }

    BackupAngles(x0, y0, x1, y1);

    x = KEY1_X;

    if (n == SelectConfig) {
        if (SelectKey == 0) {
            CoulText(COUL_KEY, -1);
            DrawConfigFire(x0, y0, x1, y1, FIRE_SELECT_MENU);
            DrawCadre(x0, y0, x1, y1, ALL_ANGLES);
        } else
            x -= 5 * CFG_SCALE;
    }

    RestoreAngles(x0, y0, x1, y1);
    BoxStaticAdd(x0, y0, x1, y1);

    CoulKeyCell(n, 0);
    GraphPrintf(FALSE, x, y, KeyStrings[n * 2]);

    // Key 2

    x0 = KEY2_X - 5 * CFG_SCALE;
    y0 = y - 2 * CFG_SCALE;
    x1 = CFG_X1 - 5 * CFG_SCALE;
    y1 = y + 8 * CFG_SCALE;

    CopyBlock(x0, y0, x1, y1, Screen, x0, y0, Log);

    //      if( FlagShadeMenu )
    {
        ShadeBoxBlk(x0, y0, x1, y1, CONFIG_SHADE_LVL);
    }

    BackupAngles(x0, y0, x1, y1);

    x = KEY2_X;

    if (n == SelectConfig) {
        if (SelectKey == 1) {
            CoulText(COUL_KEY, -1);
            DrawConfigFire(x0, y0, x1, y1, FIRE_SELECT_MENU);
            DrawCadre(x0, y0, x1, y1, ALL_ANGLES);
        } else {
            CoulText(COUL_CONFIG, -1);
            x -= 5 * CFG_SCALE;
        }
    }

    RestoreAngles(x0, y0, x1, y1);
    BoxStaticAdd(x0, y0, x1, y1);

    CoulKeyCell(n, 1);
    GraphPrintf(FALSE, x, y, KeyStrings[n * 2 + 1]);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DrawOneConfigMenu(S32 n) {
    char txt[100];
    S32 x0, y0, x1, y1;
    S32 y;

    if (n < MAX_INPUT) {
        DrawOneConfig(n);
        return;
    }

    n -= MAX_INPUT;
    y = CFG_MENU_Y0 + 7 * CFG_SCALE + n * CFG_ROW;

    S32 boxchars;
    if (n == 0 && s_ConfigGamepadTripleFooter) {
        // Gamepad screen: the defaults row is the preset selector. It names
        // the live preset (derived from the binding table) and Enter applies
        // the built-in default. The box is sized to the wider of the two
        // states so a Default<->Custom flip repaints cleanly.
        char alt[100];
        const char *fmt = GetLocalizedMenuLabel(MENU_LABEL_GAMEPAD_PRESET);
        S32 isDefault =
            !strcmp(GetGamepadPresetId(), GAMEPAD_PRESET_BUILTIN_DEFAULT_V1);

        FormatUtf8ToCp850(txt, sizeof(txt), fmt,
                          GetLocalizedMenuLabel(isDefault
                                                    ? MENU_LABEL_GAMEPAD_PRESET_DEFAULT
                                                    : MENU_LABEL_GAMEPAD_PRESET_CUSTOM));
        FormatUtf8ToCp850(alt, sizeof(alt), fmt,
                          GetLocalizedMenuLabel(isDefault
                                                    ? MENU_LABEL_GAMEPAD_PRESET_CUSTOM
                                                    : MENU_LABEL_GAMEPAD_PRESET_DEFAULT));
        boxchars = (S32)(strlen(txt) > strlen(alt) ? strlen(txt) : strlen(alt));
    } else {
        GetMultiText(START_MENUS_TXT + CFG_TXT_DEFAUT + n, txt);
        boxchars = (S32)strlen(txt);
    }

    x0 = (S32)ModeDesiredX / 2 - (boxchars * (S32)SizeChar * CFG_SCALE) / 2 - 10 * CFG_SCALE;
    y0 = y - 2 * CFG_SCALE;
    x1 = (S32)ModeDesiredX / 2 + (boxchars * (S32)SizeChar * CFG_SCALE) / 2 + 10 * CFG_SCALE;
    y1 = y + 8 * CFG_SCALE;

    CopyBlock(x0, y0, x1, y1, Screen, x0, y0, Log);

    //      if( FlagShadeMenu )
    {
        ShadeBoxBlk(x0, y0, x1, y1, CONFIG_SHADE_LVL);
    }

    if ((SelectConfig - MAX_INPUT) == n) {
        CoulText(COUL_KEY, -1);
        BackupAngles(x0, y0, x1, y1);
        DrawConfigFire(x0, y0, x1, y1, FIRE_SELECT_MENU);
        DrawCadre(x0, y0, x1, y1, ALL_ANGLES);
        RestoreAngles(x0, y0, x1, y1);
    } else {
        CoulText(COUL_MENU, -1);
    }

    GraphPrintf(FALSE, (S32)ModeDesiredX / 2 - ((S32)strlen(txt) * (S32)SizeChar * CFG_SCALE) / 2, y, txt);

    BoxStaticAdd(x0, y0, x1, y1);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DrawCadreConfig(S32 x0, S32 y0, S32 x1, S32 y1, S32 flagclean) {
    if (flagclean) {
        CopyBlock(x0, y0, x1, y1, Screen,
                  x0, y0, Log);
    }

    BackupAngles(x0, y0, x1, y1);

    //      if( FlagShadeMenu )
    {
        ShadeBoxBlk(x0, y0, x1, y1, CONFIG_SHADE_LVL);
    }

    DrawCadre(x0, y0, x1, y1, ALL_ANGLES);
    RestoreAngles(x0, y0, x1, y1);

    if (flagclean) {
        BoxStaticAdd(x0, y0, x1, y1);
    }
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DrawStatusConfig(S32 num) {
    char txt[100];

    if (num == STATUS_MENU && s_ConfigGamepadTripleFooter) {
        char lineBuf[220];
        char kExit[KEY_STRING_LEN];
        char kSel[KEY_STRING_LEN];
        char kClr[KEY_STRING_LEN];

        DrawCadreConfig(CFG_TXT_X0, CFG_TXT_Y0, CFG_TXT_X1, CFG_TXT_Y1_NORMAL, TRUE);
        CoulText(COUL_STATUS, -1);

        if (GamepadKeys[9].Key1 != 0)
            GetKeyText(kExit, GamepadKeys[9].Key1);
        else if (GamepadKeys[9].Key2 != 0)
            GetKeyText(kExit, GamepadKeys[9].Key2);
        else
            strcpy(kExit, "---");

        if (GamepadKeys[8].Key1 != 0)
            GetKeyText(kSel, GamepadKeys[8].Key1);
        else if (GamepadKeys[8].Key2 != 0)
            GetKeyText(kSel, GamepadKeys[8].Key2);
        else
            strcpy(kSel, "---");

        if (GamepadKeys[7].Key1 != 0)
            GetKeyText(kClr, GamepadKeys[7].Key1);
        else if (GamepadKeys[7].Key2 != 0)
            GetKeyText(kClr, GamepadKeys[7].Key2);
        else
            strcpy(kClr, "---");

        FormatUtf8ToCp850(lineBuf, sizeof(lineBuf),
                          GetLocalizedMenuLabel(MENU_LABEL_KEYCFG_FOOTER), kExit, kSel, kClr);
        GraphPrintf(FALSE, (S32)ModeDesiredX / 2 - ((S32)strlen(lineBuf) * (S32)SizeChar * CFG_SCALE) / 2, CFG_TXT_Y0 + 6 * CFG_SCALE, lineBuf);
        return;
    }

    GetMultiText(START_STATUS_TXT + num, txt);

    DrawCadreConfig(CFG_TXT_X0, CFG_TXT_Y0, CFG_TXT_X1, CFG_TXT_Y1_NORMAL, TRUE);

    if (num == STATUS_ERROR) {
        CoulText(COUL_ERROR, -1);
    } else {
        CoulText(COUL_STATUS, -1);
    }

    GraphPrintf(FALSE, (S32)ModeDesiredX / 2 - ((S32)strlen(txt) * (S32)SizeChar * CFG_SCALE) / 2, CFG_TXT_Y0 + 7 * CFG_SCALE, txt);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DrawScreenConfig(S32 gamepadTripleFooter) {
    S32 n;
    char string[100];

    s_ConfigGamepadTripleFooter = gamepadTripleFooter;

    CopyScreen(Screen, Log);

    // Fenetres Action/Key1/Key2

    DrawCadreConfig(CFG_X0, CFG_Y0, KEY1_X - 11 * CFG_SCALE, CFG_Y0 + 20 * CFG_SCALE, FALSE);
    DrawCadreConfig(KEY1_X - 9 * CFG_SCALE, CFG_Y0, KEY2_X - 11 * CFG_SCALE, CFG_Y0 + 20 * CFG_SCALE, FALSE);
    DrawCadreConfig(KEY2_X - 9 * CFG_SCALE, CFG_Y0, CFG_X1, CFG_Y0 + 20 * CFG_SCALE, FALSE);

    DrawCadreConfig(CFG_X0, CFG_Y0 + 22 * CFG_SCALE, KEY1_X - 11 * CFG_SCALE, CFG_Y1, FALSE);
    DrawCadreConfig(KEY1_X - 9 * CFG_SCALE, CFG_Y0 + 22 * CFG_SCALE, KEY2_X - 11 * CFG_SCALE, CFG_Y1, FALSE);
    DrawCadreConfig(KEY2_X - 9 * CFG_SCALE, CFG_Y0 + 22 * CFG_SCALE, CFG_X1, CFG_Y1, FALSE);

    CoulText(COUL_CADRE, -1);

    GetMultiText(START_MENUS_TXT + CFG_TXT_ACTION, string);
    GraphPrintf(FALSE, ACTION_X, CFG_Y0 + 7 * CFG_SCALE, string);

    GetMultiText(START_MENUS_TXT + CFG_TXT_KEY1, string);
    GraphPrintf(FALSE, KEY1_X, CFG_Y0 + 7 * CFG_SCALE, string);

    GetMultiText(START_MENUS_TXT + CFG_TXT_KEY2, string);
    GraphPrintf(FALSE, KEY2_X, CFG_Y0 + 7 * CFG_SCALE, string);

    /* Range indicator, right-aligned in the Action header, only when the list
       is actually windowed. Without it a scrolling list reads as a complete one
       that mysteriously changes contents: the rows move, but nothing on screen
       says how much list there is or where in it you are. Numbers rather than
       arrow glyphs because the face is CP850 and a caret would be the only
       symbol on a screen made of words.

       Suppressed entirely at 640x480, where the window is the whole list -- the
       classic layout gains nothing from being told it shows 1-36 of 36. */
    if (CFG_VISIBLE_ROWS < MAX_INPUT) {
        char range[32];
        S32 rx;

        snprintf(range, sizeof(range), "%d-%d/%d", (int)(s_configScroll + 1),
                 (int)(s_configScroll + CFG_VISIBLE_ROWS), (int)MAX_INPUT);

        /* Width must carry CFG_SCALE: the glyphs are scaled, so measuring in
           unscaled SizeChar would under-shoot and run the text off the panel. */
        rx = KEY1_X - 11 * CFG_SCALE - 5 * CFG_SCALE
             - (S32)strlen(range) * (S32)SizeChar * CFG_SCALE;

        CoulText(COUL_STATUS, -1);
        GraphPrintf(FALSE, rx, CFG_Y0 + 7 * CFG_SCALE, range);
        CoulText(COUL_CADRE, -1);
    }

    // Menu

    DrawCadreConfig(CFG_MENU_X0, CFG_MENU_Y0, CFG_MENU_X1, CFG_MENU_Y1, FALSE);

    // Barre de Status

    DrawStatusConfig(STATUS_MENU);

    for (n = s_configScroll; n < s_configScroll + CFG_VISIBLE_ROWS && n < MAX_INPUT; n++) {
        DrawOneConfig(n);
    }

    for (n = MAX_INPUT; n < MAX_INPUT + 3; n++) {
        DrawOneConfigMenu(n);
    }

    BoxStaticAdd(0, 0, ModeDesiredX, ModeDesiredY);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
S32 CheckKeyConfig(S32 key) {
    S32 n;

    for (n = 0; n < MAX_INPUT; n++) {
        if (DefKeys[n].Key1 == key OR DefKeys[n].Key2 == key) {
            return n;
        }
    }

    return -1;
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
#define REPEATDELAY 400
#define REPEATRATE 40

/* Harness capture state — see Config_RequestCapture() in CONFIG.H. When the
   path is non-empty, MenuConfig's modal loop counts down per iteration; on
   reaching zero it SavePNGs the rendered config screen and sets `ok = TRUE`
   so the loop exits cleanly without modifying the saved key bindings.
   Mirror of Menu_RequestCapture (GAMEMENU.CPP) / Inv_RequestCapture etc. */
static char s_config_capture_path[ADELINE_MAX_PATH] = "";
static int s_config_capture_countdown = 0;

void Config_RequestCapture(const char *path) {
    if (!path || !path[0]) {
        s_config_capture_path[0] = '\0';
        s_config_capture_countdown = 0;
        return;
    }
    strncpy(s_config_capture_path, path, ADELINE_MAX_PATH - 1);
    s_config_capture_path[ADELINE_MAX_PATH - 1] = '\0';
    s_config_capture_countdown = 60; /* ~1 s at fixed-dt 16 — past fade-in
                                        + initial DrawScreenConfig settle */
}

/* Full harness entry: set up the state MenuConfig expects from its in-game
   invocation chain (Main Menu → Options → Controls), arm the capture, and call
   MenuConfig. Mirror of GAMEMENU.CPP's Menu_MainCapture, including the same
   three pre-pass calls that hook already makes -- see the long comment at
   GAMEMENU.CPP:3390. Omitting them here produced a capture that looked like an
   engine bug but was purely harness infidelity:

       StopSpeak()      -- terminate active dialogue speech, otherwise its
                           portrait strip bleeds through the key columns.
       InitDial(0)      -- switch the text bank to SYS, where the menu strings
                           live. MenuConfig reads its action labels with
                           GetMultiText(START_ACTION_TXT + n) (line 398); with a
                           scene's dialogue bank still loaded those indices
                           resolve to dialogue lines, so the action column reads
                           "By graduating from magic school..." instead of the
                           action names. The same requirement is noted in the
                           original French comment at line 1530.
       InitPlasmaMenu() -- initialise the plasma texture. DrawConfigFire draws
                           the selection highlight as a textured quad, so
                           without it the focus bars render as empty frames.

   The screen background stays the menu PCX rather than Menu_MainCapture's
   AffScene: this screen is reached from the Main Menu, so the PCX *is* what the
   player sees behind it.

   Both bits of state are UNWOUND on the way out, because unlike the in-game
   path this is invoked from the debug console mid-scene and returns to a
   running game:

     - The text bank is restored. InitDial() overwrites BufOrder / BufText /
       MaxText in place (MESSAGE.CPP:1107-1119) and FindText()/GetText() read
       those globals directly, so leaving SYS loaded makes the scene's next
       dialogue line read the wrong strings. The in-game path unwinds this the
       same way at PERSO.CPP:1253.
     - ClearPlasmaMenu() deregisters the plasma from the global texture-effect
       list (ANIMTEX.CPP:366); without it DoTextureAnimation keeps animating the
       menu plasma during gameplay. Again mirrored from PERSO.CPP:1251.

   Menu_MainCapture (GAMEMENU.CPP:2509) leaks both and should get the same
   treatment; it is a separate pre-existing defect, not a licence for this one. */
void Config_MainCapture(const char *path, S32 startRow) {
    char tmpFilePathScreen[ADELINE_MAX_PATH];
    /* Saved before InitDial(0) so the scene's bank can be put back on exit.
       -1 means no bank was ever loaded, and there is nothing to restore. */
    const S32 memobank = LastFileInit;
    /* Only set the plasma up (and tear it down) if nobody else already owns it.
       Init/Clear are not refcounted -- a nested pair registers a second plasma
       and strands the outer caller's -- so when an outer caller has it active
       we use theirs untouched. See ANIMTEX.CPP's PlasmaMenuActive. */
    const S32 ownplasma = !PlasmaMenuActive;
    U8 memoplasmacolors[PLASMA_MENU_MAX_COLORS];

    if (startRow >= 0)
        SelectConfig = (startRow < MAX_INPUT + 3) ? startRow : MAX_INPUT + 2;

    StopSpeak();
    InitDial(0);
    if (ownplasma)
        InitPlasmaMenu();
    else
        /* Borrowing: MenuConfig's DrawConfigFire calls SelectPlasmaBank, which
           rewrites the shared ramp in place, so save it to put back on exit. */
        SavePlasmaMenuColors(memoplasmacolors);

    GetResPath(tmpFilePathScreen, ADELINE_MAX_PATH, SCREEN_HQR_NAME);
    Image_LoadStretched(tmpFilePathScreen, Screen, PCR_MENU);
    CopyScreen(Screen, Log);
    PtrPal = PtrPalNormal;
    PaletteSync(PtrPalNormal);

    Config_RequestCapture(path);
    MenuConfig();
    Config_RequestCapture(NULL); /* disarm if MenuConfig exited some other way */

    if (ownplasma)
        ClearPlasmaMenu();
    else
        RestorePlasmaMenuColors(memoplasmacolors);
    if (memobank >= 0)
        InitDial(memobank);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void MenuConfig(void) {
    /* Scale the glyphs with the layout (DESIGN.md §4). Scaling boxes without the
       font was why the first attempt was rejected: bigger panels around the same
       8-px text. This screen is modal and owns its event loop, so the scale is
       set here and restored on exit -- leaking a non-1 TextScale would enlarge
       text in whatever drew next. */
    const U32 memotextscale = TextScale;
    TextScale = (U32)CFG_SCALE;

    S32 oldselect;
    U32 lasttime;
    U32 repeattime;
    S32 ok = FALSE;
    S32 memoclipwindow = FALSE;

    if (ClipWindowYMin > 0) {
        // on vient du jeu en cinema mode
        MemoClipWindow();
        UnsetClipWindow();
        memoclipwindow = TRUE;
    }

    // premiere fois
    if (!KeyStrings[0][0])
        InitKeyStrings();

    PaletteSync(PtrPalNormal);

    /* SelectConfig persists between visits, so open the window on wherever the
       player left focus rather than at the top with focus off-screen. */
    s_configScroll = 0;
    ConfigScrollFollow();

    DrawScreenConfig(0);

    WaitNoInput();

    oldselect = SelectConfig;

    memcpy(MemoDefKeys, DefKeys, sizeof(T_DEF_KEY) * MAX_INPUT);

    MyKey = 0;
    ManageTime();
    lasttime = TimerRefHR;

    while (!ok) {
        S32 oldkey;
        S32 time;

        DrawOneConfigMenu(SelectConfig);

        BoxUpdate();

        if (s_config_capture_path[0] && --s_config_capture_countdown <= 0) {
            SavePNG(s_config_capture_path, Log, (S32)ModeDesiredX,
                    (S32)ModeDesiredY, PtrPal);
            s_config_capture_path[0] = '\0';
            ok = TRUE; /* exit cleanly without restoring MemoDefKeys */
            break;
        }

        oldkey = MyKey;
        DetectJoys();
        MyGetInput();

        switch (MyKey) {
        case K_NUMPAD_8:
            MyKey = K_UP;
            break;
        case K_NUMPAD_2:
            MyKey = K_DOWN;
            break;
        case K_NUMPAD_4:
            MyKey = K_LEFT;
            break;
        case K_NUMPAD_6:
        case K_TAB:
            MyKey = K_RIGHT;
            break;
        case K_NUMPAD_9:
            MyKey = K_PAGE_UP;
            break;
        case K_NUMPAD_3:
            MyKey = K_PAGE_DOWN;
            break;
        case K_NUMPAD_7:
            MyKey = K_HOME;
            break;
        case K_NUMPAD_1:
            MyKey = K_END;
            break;
        case K_NUMPAD_POINT:
        case K_BACKSPACE:
            MyKey = K_SUPPR;
            break;
        case K_NUMPAD_ENTER:
        case K_SPACE:
            MyKey = K_ENTER;
            break;
        case K_UP:
        case K_DOWN:
        case K_LEFT:
        case K_RIGHT:
        case K_PAGE_UP:
        case K_PAGE_DOWN:
        case K_HOME:
        case K_END:
        case K_SUPPR:
        case K_ENTER:
        case K_ESC:
            break;
        default:
            MyKey = 0;
            break;
        }

#if defined(DEBUG_TOOLS) || defined(TEST_TOOLS)
        CheckSaveLogPcx(PtrPalNormal);
#endif
        if (!MyKey) {
            if (Input & I_UP) {
                MyKey = K_UP;
            } else if (Input & I_DOWN) {
                MyKey = K_DOWN;
            } else if (Input & I_LEFT) {
                MyKey = K_LEFT;
            } else if (Input & I_RIGHT) {
                MyKey = K_RIGHT;
            }

            if (Input & ~I_JOY) {
                MyKey = K_ENTER;
            }
        }

        if (!MyKey) {
            MyKey = JoystickMenuAction();
        }
        ManageTime();
        time = TimerRefHR;

        if (oldkey == MyKey) {
            if (MyKey == K_ESC) {
                continue;
            }
            if (time - lasttime < REPEATDELAY) {
                repeattime = 0;
                continue;
            }

            if (repeattime) {
                if (time - repeattime < REPEATRATE) {
                    continue;
                }
                repeattime += REPEATRATE;
            } else {
                repeattime = time;
            }
        } else {
            lasttime = time;
        }

        if (MyKey == K_UP) {
            SelectConfig--;
            if (SelectConfig < 0)
                SelectConfig = MAX_INPUT - 1 + 3;
        } else if (MyKey == K_DOWN) {
            SelectConfig++;
            if (SelectConfig >= (MAX_INPUT + 3))
                SelectConfig = 0;
        } else if (MyKey == K_ENTER) {
            if (SelectConfig < MAX_INPUT) {
                S32 memokey;
                U32 *ptr;

                // define new key
                if (SelectKey == 0) {
                    ptr = &DefKeys[SelectConfig].Key1;
                } else {
                    ptr = &DefKeys[SelectConfig].Key2;
                }

                memokey = *ptr;

                WaitNoInput();

                *ptr = 0;

                KeyDown();
                MyKey = 0;
                while (!MyKey) {
                    MyKey = KeyDown();
                    // Input-source guard: this is the keyboard rebind screen,
                    // so ignore any gamepad scancode the user happens to press.
                    // The parallel Game Controller screen handles pad bindings.
                    if (MyKey >= (S32)K_GAMEPAD_BASE) {
                        MyKey = 0;
                    }

                    if ((TimerRefHR & 0xFF) < 127) // aff 2/3 eff 1/3
                    {
                        DrawStatusConfig(STATUS_NOTHING);
                        strcpy(KeyStrings[SelectConfig * 2 + SelectKey], "              ");
                    } else {
                        DrawStatusConfig(STATUS_PRESS);
                        strcpy(KeyStrings[SelectConfig * 2 + SelectKey], KEY_STRING_EMPTY);
                    }

                    DrawOneConfig(SelectConfig);

                    BoxUpdate();
                }

                if (MyKey == K_ESC) {
                    MyKey = memokey;
                    DrawStatusConfig(STATUS_MENU);
                } else {
                    if (CheckKeyConfig(MyKey) != -1) {
                        PlayErrorSample();
                        MyKey = memokey;
                        DrawStatusConfig(STATUS_ERROR);
                    } else {
                        DrawStatusConfig(STATUS_MENU);
                    }
                }

                *ptr = MyKey;
                GetKeyText(KeyStrings[SelectConfig * 2 + SelectKey], MyKey);

                WaitNoInput();
            } else {
                switch ((SelectConfig - MAX_INPUT)) {
                case 0: // Configuration par Défaut
                    memcpy(MemoDefKeys, DefKeys, sizeof(T_DEF_KEY) * MAX_INPUT);
                    RestoreInput();
                    InitKeyStrings();
                    DrawScreenConfig(0);
                    break;

                case 1: // Restaurer Configuration Précédente
                    memcpy(DefKeys, MemoDefKeys, sizeof(T_DEF_KEY) * MAX_INPUT);
                    InitKeyStrings();
                    DrawScreenConfig(0);
                    break;

                case 2: // Accepter Configuration
                    // memo config ici
                    ok = TRUE;
                    break;
                }
            }
        }

        switch (MyKey) {
        case K_PAGE_UP:
            SelectConfig -= 10;
            if (SelectConfig < 0)
                SelectConfig = 0;
            break;

        case K_PAGE_DOWN:
            SelectConfig += 10;
            if (SelectConfig >= (MAX_INPUT + 3))
                SelectConfig = MAX_INPUT - 1 + 3;
            break;

        case K_HOME:
            SelectConfig = 0;
            break;

        case K_END:
            SelectConfig = MAX_INPUT - 1 + 3;
            break;

        case K_ESC:
            if (SelectConfig != MAX_INPUT + 2) {
                SelectConfig = MAX_INPUT + 2; // Menu Accepter Configuration
            } else {
                goto endloop;
            }
            break;
        }

        if (oldselect != SelectConfig) {
            /* Moving focus off the window's edge scrolls, which changes every
               row's position -- so the usual "un-highlight the row we left"
               touch-up is not enough and the list is repainted whole. */
            if (ConfigScrollFollow())
                DrawScreenConfig(s_ConfigGamepadTripleFooter);
            else
                DrawOneConfigMenu(oldselect);
            oldselect = SelectConfig;
        }

        if (SelectConfig < MAX_INPUT) {
            if (MyKey == K_LEFT OR MyKey == K_RIGHT) {
                SelectKey ^= 1;
            }

            if (MyKey == K_SUPPR) {
                if (SelectKey == 0)
                    DefKeys[SelectConfig].Key1 = 0;
                else
                    DefKeys[SelectConfig].Key2 = 0;

                strcpy(KeyStrings[SelectConfig * 2 + SelectKey], KEY_STRING_EMPTY);
            }
        }
    }
endloop:
    if (!ok) // Sortie par <ESC>
    {
        // restaure config
        memcpy(DefKeys, MemoDefKeys, sizeof(T_DEF_KEY) * MAX_INPUT);
        InitKeyStrings();
    }

    TextScale = memotextscale;

    CopyScreen(Screen, Log);
    BoxStaticAdd(0, 0, ModeDesiredX, ModeDesiredY);

    InitInput();

    InitWaitNoInput(Input | I_MENUS | I_FIRE);
    InitWaitNoKey();

    if (memoclipwindow) {
        RestoreClipWindow();
    }
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
// Gamepad remap — parallel GamepadKeys[] (Key1 OR Key2 per row). Rebind
// capture accepts only K_GAMEPAD_* (not keyboard). See GP_MENU_ROW_* for
// footer / edge-detected menu gestures.

#define GP_MENU_ROW_CLEAR 7
#define GP_MENU_ROW_ENTER 8
#define GP_MENU_ROW_EXIT 9

static S32 GamepadBindHeld(const T_DEF_KEY *k) {
    return ((k->Key1 != 0 && CheckKey(k->Key1)) OR(k->Key2 != 0 && CheckKey(k->Key2)));
}

static S32 GamepadRebindAllowed(S32 scan) {
    if (scan == K_ESC)
        return TRUE;
    if (scan < (S32)K_GAMEPAD_BASE OR scan >= (S32)(K_GAMEPAD_BASE + K_GAMEPAD_COUNT))
        return FALSE;
    if (scan == (S32)K_GAMEPAD_GUIDE)
        return FALSE;
    return TRUE;
}

static void InitGamepadKeyStrings(void) {
    for (S32 n = 0; n < MAX_INPUT; n++) {
        GetKeyText(KeyStrings[n * 2], GamepadKeys[n].Key1);
        GetKeyText(KeyStrings[n * 2 + 1], GamepadKeys[n].Key2);
    }
}

static S32 CheckGamepadKeyConfig(S32 key) {
    for (S32 n = 0; n < MAX_INPUT; n++) {
        if ((S32)GamepadKeys[n].Key1 == key OR(S32) GamepadKeys[n].Key2 == key) {
            return n;
        }
    }
    return -1;
}

void MenuGamepadConfig(void) {
    /* Scale the glyphs with the layout (DESIGN.md §4). Scaling boxes without
       the font was why the first attempt was rejected: bigger panels around the
       same 8-px text. Both config screens are modal and own their event loop, so
       the scale is set on entry and restored on every exit below -- leaking a
       non-1 TextScale would enlarge text in whatever drew next. */
    const U32 memotextscale = TextScale;
    TextScale = (U32)CFG_SCALE;

    S32 oldselect;
    U32 lasttime;
    U32 repeattime;
    S32 ok = FALSE;
    S32 memoclipwindow = FALSE;
    T_DEF_KEY MemoGamepadKeys[MAX_INPUT];
    S32 padMenuPrev7 = 0;
    S32 padMenuPrev8 = 0;
    S32 padMenuPrev9 = 0;
    S32 padMenuPrevStart = 0;
    S32 padMenuPrevBack = 0;

    if (ClipWindowYMin > 0) {
        MemoClipWindow();
        UnsetClipWindow();
        memoclipwindow = TRUE;
    }

    PaletteSync(PtrPalNormal);

    InitGamepadKeyStrings();

    /* Same as MenuConfig: open on the retained focus, not the top. */
    s_configScroll = 0;
    ConfigScrollFollow();

    DrawScreenConfig(1);

    WaitNoInput();

    oldselect = SelectConfig;
    SelectKey = 0;

    memcpy(MemoGamepadKeys, GamepadKeys, sizeof(MemoGamepadKeys));

    MyKey = 0;
    ManageTime();
    lasttime = TimerRefHR;

    while (!ok) {
        S32 oldkey;
        S32 time;
        S32 g7;
        S32 g8;
        S32 g9;
        S32 gStart;
        S32 gBack;

        DrawOneConfigMenu(SelectConfig);
        BoxUpdate();

        oldkey = MyKey;
        DetectJoys();
        MyGetInput();

        switch (MyKey) {
        case K_NUMPAD_8:
            MyKey = K_UP;
            break;
        case K_NUMPAD_2:
            MyKey = K_DOWN;
            break;
        case K_NUMPAD_9:
            MyKey = K_PAGE_UP;
            break;
        case K_NUMPAD_3:
            MyKey = K_PAGE_DOWN;
            break;
        case K_NUMPAD_7:
            MyKey = K_HOME;
            break;
        case K_NUMPAD_1:
            MyKey = K_END;
            break;
        case K_NUMPAD_POINT:
        case K_BACKSPACE:
            MyKey = K_SUPPR;
            break;
        case K_NUMPAD_ENTER:
        case K_SPACE:
            MyKey = K_ENTER;
            break;
        case K_UP:
        case K_DOWN:
        case K_PAGE_UP:
        case K_PAGE_DOWN:
        case K_HOME:
        case K_END:
        case K_SUPPR:
        case K_ENTER:
        case K_ESC:
            break;
        default:
            MyKey = 0;
            break;
        }

        g7 = GamepadBindHeld(&GamepadKeys[GP_MENU_ROW_CLEAR]);
        g8 = GamepadBindHeld(&GamepadKeys[GP_MENU_ROW_ENTER]);
        g9 = GamepadBindHeld(&GamepadKeys[GP_MENU_ROW_EXIT]);
        // Unconditional rescue: Start=Enter, Back=Exit. Ensures the pad is
        // never trapped if the user clears rows 7/8/9.
        gStart = CheckKey(K_GAMEPAD_START) ? 1 : 0;
        gBack = CheckKey(K_GAMEPAD_BACK) ? 1 : 0;
        if (!MyKey) {
            if (g7 && !padMenuPrev7)
                MyKey = K_SUPPR;
            else if (g8 && !padMenuPrev8)
                MyKey = K_ENTER;
            else if (g9 && !padMenuPrev9)
                MyKey = K_ESC;
            else if (gStart && !padMenuPrevStart)
                MyKey = K_ENTER;
            else if (gBack && !padMenuPrevBack)
                MyKey = K_ESC;
        }
        padMenuPrev7 = g7;
        padMenuPrev8 = g8;
        padMenuPrev9 = g9;
        padMenuPrevStart = gStart;
        padMenuPrevBack = gBack;

        if (!MyKey) {
            MyKey = JoystickMenuNavOnly();
        }

        ManageTime();
        time = TimerRefHR;

        if (oldkey == MyKey) {
            if (MyKey == K_ESC) {
                continue;
            }
            if (time - lasttime < REPEATDELAY) {
                repeattime = 0;
                continue;
            }
            if (repeattime) {
                if (time - repeattime < REPEATRATE) {
                    continue;
                }
                repeattime += REPEATRATE;
            } else {
                repeattime = time;
            }
        } else {
            lasttime = time;
        }

        if (MyKey == K_UP) {
            SelectConfig--;
            if (SelectConfig < 0)
                SelectConfig = MAX_INPUT - 1 + 3;
        } else if (MyKey == K_DOWN) {
            SelectConfig++;
            if (SelectConfig >= (MAX_INPUT + 3))
                SelectConfig = 0;
        } else if (MyKey == K_ENTER) {
            if (SelectConfig < MAX_INPUT) {
                S32 memokey;
                U32 *ptr =
                    (SelectKey == 0) ? &GamepadKeys[SelectConfig].Key1 : &GamepadKeys[SelectConfig].Key2;
                memokey = (S32)*ptr;

                WaitNoInput();
                *ptr = 0;

                KeyDown();
                MyKey = 0;
                while (!MyKey) {
                    MyKey = KeyDown();
                    if (MyKey != 0 && MyKey != K_ESC && !GamepadRebindAllowed(MyKey)) {
                        MyKey = 0;
                    }

                    if ((TimerRefHR & 0xFF) < 127) {
                        DrawStatusConfig(STATUS_NOTHING);
                        strcpy(KeyStrings[SelectConfig * 2 + SelectKey], "              ");
                    } else {
                        DrawStatusConfig(STATUS_PRESS);
                        strcpy(KeyStrings[SelectConfig * 2 + SelectKey], KEY_STRING_EMPTY);
                    }

                    DrawOneConfig(SelectConfig);
                    BoxUpdate();
                }

                if (MyKey == K_ESC) {
                    MyKey = memokey;
                    DrawStatusConfig(STATUS_MENU);
                } else {
                    if (CheckGamepadKeyConfig(MyKey) != -1) {
                        PlayErrorSample();
                        MyKey = memokey;
                        DrawStatusConfig(STATUS_ERROR);
                    } else {
                        DrawStatusConfig(STATUS_MENU);
                    }
                }

                *ptr = (U32)MyKey;
                GetKeyText(KeyStrings[SelectConfig * 2 + SelectKey], (U32)MyKey);
                DrawOneConfigMenu(MAX_INPUT); // preset row tracks edits live
                WaitNoInput();
            } else {
                switch ((SelectConfig - MAX_INPUT)) {
                case 0: // preset selector: apply the built-in default preset
                    memcpy(MemoGamepadKeys, GamepadKeys, sizeof(MemoGamepadKeys));
                    ApplyGamepadPreset(GAMEPAD_PRESET_BUILTIN_DEFAULT_V1);
                    InitGamepadKeyStrings();
                    DrawScreenConfig(1);
                    break;

                case 1: // restore previous
                    memcpy(GamepadKeys, MemoGamepadKeys, sizeof(GamepadKeys));
                    InitGamepadKeyStrings();
                    DrawScreenConfig(1);
                    break;

                case 2: // accept
                    ok = TRUE;
                    break;
                }
            }
        }

        switch (MyKey) {
        case K_PAGE_UP:
            SelectConfig -= 10;
            if (SelectConfig < 0)
                SelectConfig = 0;
            break;
        case K_PAGE_DOWN:
            SelectConfig += 10;
            if (SelectConfig >= (MAX_INPUT + 3))
                SelectConfig = MAX_INPUT - 1 + 3;
            break;
        case K_HOME:
            SelectConfig = 0;
            break;
        case K_END:
            SelectConfig = MAX_INPUT - 1 + 3;
            break;
        case K_ESC:
            if (SelectConfig != MAX_INPUT + 2) {
                SelectConfig = MAX_INPUT + 2;
            } else {
                goto endloop_pad;
            }
            break;
        }

        if (oldselect != SelectConfig) {
            /* Moving focus off the window's edge scrolls, which changes every
               row's position -- so the usual "un-highlight the row we left"
               touch-up is not enough and the list is repainted whole. */
            if (ConfigScrollFollow())
                DrawScreenConfig(s_ConfigGamepadTripleFooter);
            else
                DrawOneConfigMenu(oldselect);
            oldselect = SelectConfig;
        }

        if (SelectConfig < MAX_INPUT && MyKey == K_SUPPR) {
            if (SelectKey == 0)
                GamepadKeys[SelectConfig].Key1 = 0;
            else
                GamepadKeys[SelectConfig].Key2 = 0;
            GetKeyText(KeyStrings[SelectConfig * 2 + SelectKey], 0);
            DrawStatusConfig(STATUS_MENU);
            DrawOneConfigMenu(MAX_INPUT); // preset row tracks edits live
        }

        if (SelectConfig < MAX_INPUT && (MyKey == K_LEFT OR MyKey == K_RIGHT)) {
            SelectKey ^= 1;
        }
    }
endloop_pad:
    if (!ok) {
        // ESC without accepting — restore pre-entry values.
        memcpy(GamepadKeys, MemoGamepadKeys, sizeof(GamepadKeys));
    }

    s_ConfigGamepadTripleFooter = 0;
    TextScale = memotextscale;

    CopyScreen(Screen, Log);
    BoxStaticAdd(0, 0, ModeDesiredX, ModeDesiredY);

    // Repopulate KeyStrings from the keyboard table so the parent menu
    // continues to reflect keyboard bindings (the gamepad screen used the
    // shared storage for its own rendering).
    InitKeyStrings();

    InitInput();
    InitWaitNoInput(Input | I_MENUS | I_FIRE);
    InitWaitNoKey();

    if (memoclipwindow) {
        RestoreClipWindow();
    }
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
//
//              Petit Module pour demander l'insertion du CDROM
//
//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀

#define CONFIRM_SHADE_LVL 15

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DetourGraphPrintf(S32 flip, S32 coul, S32 x, S32 y, char *txt) {
    CoulText(0, -1);

    GraphPrintf(FALSE, x - 1, y - 1, txt);
    GraphPrintf(FALSE, x, y - 1, txt);
    GraphPrintf(FALSE, x + 1, y - 1, txt);
    GraphPrintf(FALSE, x - 1, y, txt);
    GraphPrintf(FALSE, x + 1, y, txt);
    GraphPrintf(FALSE, x - 1, y + 1, txt);
    GraphPrintf(FALSE, x, y + 1, txt);
    GraphPrintf(FALSE, x + 1, y + 1, txt);

    CoulText(coul, -1);
    GraphPrintf(flip, x, y, txt);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DrawCadreConfirm(S32 x0, S32 y0, S32 x1, S32 y1) {
    BackupAngles(x0, y0, x1, y1);
    ShadeBoxBlk(x0, y0, x1, y1, CONFIRM_SHADE_LVL);

    DrawCadre(x0, y0, x1, y1, ALL_ANGLES);
    RestoreAngles(x0, y0, x1, y1);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
void DrawConfirmChoice(S32 xlen, S32 y0, char *txt, S32 select) {
    S32 x0, x1, y1, coul = COUL_MENU;

    x0 = (S32)ModeDesiredX / 2 - xlen;
    x1 = (S32)ModeDesiredX / 2 + xlen;
    y1 = y0 + SizeChar + 3;
    y0--;

    CopyBlock(x0, y0, x1, y1, Screen, x0, y0, Log);

    if (select) {
        coul = COUL_KEY;
        BackupAngles(x0, y0, x1, y1);
        DrawConfigFire(x0, y0, x1, y1, FIRE_SELECT_MENU);
        DrawCadre(x0, y0, x1, y1, ALL_ANGLES);
        RestoreAngles(x0, y0, x1, y1);
    }

    DetourGraphPrintf(FALSE, coul, (S32)ModeDesiredX / 2 - (strlen(txt) * SizeChar) / 2, y0 + 3, txt);
    BoxStaticAdd(x0, y0, x1, y1);
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
S32 ConfirmMenu(char *ask, char *ok, char *cancel) {
    char *ptr;
    S32 larg = (strlen(ask) + 6) * SizeChar;
    S32 haut = 4 * SizeChar;
    S32 x0, y0, x1, y1;
    S32 by0, by1; // boutons y
    S32 blen;     // boutons lenght
    S32 select = 0;
    S32 oldselect = 1;
    S32 flag = -1;

    x0 = (S32)ModeDesiredX / 2 - larg / 2;
    x1 = (S32)ModeDesiredX / 2 + larg / 2;
    y0 = (S32)ModeDesiredY / 2 - haut / 2;
    y1 = (S32)ModeDesiredY / 2 + haut / 2;

    by0 = y1 + 2;
    by1 = by0 + 4 * SizeChar;

    DrawCadreConfig(x0, y0, x1, by1, FALSE);

    BoxStaticAdd(x0, y0, x1, by1);

    DetourGraphPrintf(FALSE, COUL_STATUS, x0 + 3 * SizeChar, y0 + 2 * SizeChar, ask);

    CopyScreen(Log, Screen);

    // ATTENTION: pas blindé si question trop petite ...
    blen = ((x1 - x0) / 2) - 80;

    InitWaitNoKey(); // attente de relache de touche dans la boucle

    // on va dessiner en premier le bouton cancel (car oldselect==1)
    ptr = cancel;

    while (flag == -1) {
        MyGetInput();

        switch (MyKey) {
        case K_ESC:
            flag = 1;
            select = 1;
            break;

        case K_ENTER:
            flag = select;
            break;

        // pave numerique
        case K_UP:
        case K_DOWN:
        case K_PAGE_UP:
        case K_PAGE_DOWN:
        case K_HOME:
        case K_END:

        // touches de controle
        case K_NUMPAD_8:
        case K_NUMPAD_2:
        case K_NUMPAD_9:
        case K_NUMPAD_3:
        case K_NUMPAD_7:
        case K_NUMPAD_1:
        case K_TAB:
            select ^= 1;
            break;
        }

        if (select != oldselect) {
            DrawConfirmChoice(blen, by0 + (SizeChar + 4) * oldselect, ptr, FALSE);

            if (select)
                ptr = cancel;
            else
                ptr = ok;

            oldselect = select;

            InitWaitNoKey(); // attente de relache de touche dans la boucle
        }

        DrawConfirmChoice(blen, by0 + (SizeChar + 4) * select, ptr, TRUE);
        BoxUpdate();
    }

    return (flag ^ 1); // ok=TRUE, cancel=FALSE
}

//▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀▀
S32 AskForCD(void) {
    S32 ret;
    char ask_txt[255];
    char ok_txt[20];
    char cancel_txt[20];
    char tmpFilePath[ADELINE_MAX_PATH];

    // ATTENTION: pour entrer là, le InitDial(0) doit etre fait avant !

    InitPlasmaMenu();

    switch (DistribVersion) {
    case UNKNOWN_VERSION:
    case EA_VERSION:
        GetMultiText(7, ask_txt);
        break;

    default:
        GetMultiText(6, ask_txt);
    }

    GetMultiText(8, ok_txt);
    GetMultiText(9, cancel_txt);

    ret = ConfirmMenu(ask_txt, ok_txt, cancel_txt);

    GetResPath(tmpFilePath, ADELINE_MAX_PATH, SCREEN_HQR_NAME);
    Image_LoadCentered(tmpFilePath, Log, PCR_CDROM);
    BoxStaticFullflip();

    return ret;
}
