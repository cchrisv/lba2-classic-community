#include "KBM.H"

#include "C_EXTERN.H"
#include "CAMREL.H"
#include "INPUT_INTENT.H"
#include "INPUT.H"
#include "FOLLOWCAM_CFG.H"

#include "3DEXT/VAR_EXT.H"

#include <SYSTEM/KEYBOARD_KEYS.H>
#include <SYSTEM/MOUSE.H>
#include <SYSTEM/INPUT.H> /* InitInput via DefineInputKeys chain */

#include <string.h>

/* Declared in INPUT.CPP — rebuild CombinedInputKeys after DefKeys change. */
extern void InitInput(void);
extern T_DEF_KEY DefKeysDefault95[];
extern T_DEF_KEY DefKeys[];

S32 KbmPackEnabled = FALSE;

/* Over-shoulder resting elevation / boom. Lower than DefAlphaCam[0]=300 and
   the default HD pitch gain so 720p does not tip into top-down. */
#define KBM_SHOULDER_ALPHA 200
#define KBM_SHOULDER_DIST 11000
#define KBM_HD_PITCH_GAIN 40

/* Modern keyboard layout. Arrows stay on Key2 so a pad-less player can still
   use them. Conflicts with classic secondaries (S=save, W=talk) are cleared. */
static const T_DEF_KEY KbmKeysModern[MAX_INPUT + 1] = {
    {K_W, K_GRAY_UP},           /* 0  I_UP */
    {K_S, K_GRAY_DOWN},         /* 1  I_DOWN */
    {K_A, K_GRAY_LEFT},         /* 2  I_LEFT */
    {K_D, K_GRAY_RIGHT},        /* 3  I_RIGHT */
    {K_ALT, 0},                 /* 4  I_THROW (LMB also via Kbm_AugmentInput) */
    {K_CTRL, 0},                /* 5  I_COMPORTEMENT */
    {K_TAB, K_I},               /* 6  I_INVENTORY — Shift freed for run */
    {K_SPACE, K_NUMPAD_5},      /* 7  I_ACTION_M */
    {K_E, K_GRAY_END},          /* 8  I_ACTION_ALWAYS — was W */
    {K_ENTER, K_NUMPAD_ENTER},  /* 9  I_RETURN */
    {K_F10, 0},                 /* 10 I_MENUS */
    {K_H, 0},                   /* 11 I_HOLOMAP — Tab moved to inventory */
    {K_P, 0},                   /* 12 I_PAUSE */
    {K_X, 0},                   /* 13 I_ESQUIVE */
    {K_F5, 0},                  /* 14 I_NORMAL */
    {K_F6, 0},                  /* 15 I_SPORTIF */
    {K_F7, 0},                  /* 16 I_AGRESSIF */
    {K_F8, 0},                  /* 17 I_DISCRET */
    {K_F1, 0},                  /* 18 I_HELP */
    {K_F2, 0},                  /* 19 I_SAVE — Key2 was K_S, clashes with back */
    {K_F3, K_L},                /* 20 I_LOAD */
    {K_F4, K_O},                /* 21 I_OPTIONS */
    {K_BACKSPACE, 0},           /* 22 I_CAMERA */
    {K_NUMPAD_PLUS, K_GRAY_PAGE_UP},
    {K_NUMPAD_MOINS, K_GRAY_PAGE_DOWN},
    {K_1, 0},
    {K_2, 0},
    {K_3, 0},
    {K_4, 0},
    {K_5, 0},
    {K_6, 0},
    {K_7, 0},
    {K_N, 0},
    {K_J, 0},
    {K_C, 0},
    {K_F, 0},
};

void Kbm_Apply(void) {
    memcpy(DefKeys, KbmKeysModern, sizeof(T_DEF_KEY) * MAX_INPUT);
    InitInput();

    CamRelEnabled = TRUE;
    IntentLayerEnabled = TRUE;
    FollowCamera = TRUE;
    FlagMouseCamera = TRUE;
    FlagMouseCameraDrag = FALSE; /* free look — motion orbits without RMB */

    AlphaCam = KBM_SHOULDER_ALPHA;
    if (AlphaCam < FOLLOW_CAM_ALPHA_MIN)
        AlphaCam = FOLLOW_CAM_ALPHA_MIN;
    FollowCamBaseDist = KBM_SHOULDER_DIST;
    FollowCamHDPitchGain = KBM_HD_PITCH_GAIN;

    KbmPackEnabled = TRUE;
}

void Kbm_Restore(void) {
    memcpy(DefKeys, DefKeysDefault95, sizeof(T_DEF_KEY) * MAX_INPUT);
    InitInput();

    CamRelEnabled = FALSE;
    IntentLayerEnabled = FALSE;
    FlagMouseCameraDrag = TRUE; /* classic RMB-drag orbit */
    FollowCamHDPitchGain = FOLLOW_CAM_HD_PITCH_GAIN_DEFAULT;
    /* Leave FollowCamera / AlphaCam / boom as the player last set them. */

    KbmPackEnabled = FALSE;
}

void Kbm_AugmentInput(void) {
    if (!KbmPackEnabled)
        return;
    /* Left mouse button → attack (I_THROW). Right button is free-look only. */
    if (Click & 1)
        Input |= I_THROW;
}
