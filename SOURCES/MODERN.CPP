#include "MODERN.H"

#include "C_EXTERN.H"
#include "INPUT.H"
#include "JOYSTICK.H"
#include "OBJECT.H"
#include "FOLLOWCAM_CFG.H"
#include "GAMEMENU_MOUSE.H"
#include "CONSOLE/CONSOLE.H"
#include "CAMREL.H" /* CAMREL_ISO_SCREEN_UP */

#include "3DEXT/VAR_EXT.H"
#include "3DEXT/EXTERN.H"

#include <SYSTEM/MOUSE.H>
#include <SYSTEM/WINDOW.H>
#include <math.h>

/* Independent look state — never written as AddBetaCam+hero.Beta. */
S32 ModernEnabled = FALSE;

static S32 s_yaw = 0;   /* world heading the camera looks along (0..4095) */
static S32 s_pitch = 200;
static S32 s_boom = 11000;
static S32 s_synced = FALSE;
static S32 s_lastCube = -2;

static void EnsureSynced(void) {
    if (NumCube != s_lastCube) {
        s_lastCube = NumCube;
        s_synced = FALSE;
    }
    if (!s_synced)
        Modern_SyncFromWorld();
}

#ifndef MODERN_ROT_DIVISOR
#define MODERN_ROT_DIVISOR 2
#endif
#ifndef MODERN_ROT_MIN_STEP
#define MODERN_ROT_MIN_STEP 3
#endif
#ifndef MODERN_ROT_THRESHOLD
#define MODERN_ROT_THRESHOLD 10
#endif

/* Iso screen-up — same constant as CamRel (LongProjectPointIso). */
#define MODERN_ISO_FORWARD CAMREL_ISO_SCREEN_UP

static S32 Wrap4096(S32 a) {
    return a & 4095;
}

static S32 LerpBeta(S32 current, S32 target) {
    S32 cur = Wrap4096(current);
    S32 tgt = Wrap4096(target);
    S32 diff = tgt - cur;
    if (diff > 2048)
        diff -= 4096;
    if (diff < -2048)
        diff += 4096;
    if (diff <= MODERN_ROT_THRESHOLD && diff >= -MODERN_ROT_THRESHOLD)
        return tgt;
    S32 step = diff / MODERN_ROT_DIVISOR;
    if (step >= 0 && step < MODERN_ROT_MIN_STEP)
        step = (diff > 0) ? MODERN_ROT_MIN_STEP : -MODERN_ROT_MIN_STEP;
    else if (step < 0 && step > -MODERN_ROT_MIN_STEP)
        step = -MODERN_ROT_MIN_STEP;
    return Wrap4096(cur + step);
}

static S32 KeyboardDegrees(U32 joyBits) {
    S32 up = (joyBits & I_UP) != 0;
    S32 down = (joyBits & I_DOWN) != 0;
    S32 left = (joyBits & I_LEFT) != 0;
    S32 right = (joyBits & I_RIGHT) != 0;
    if (up && down) {
        up = 0;
        down = 0;
    }
    if (left && right) {
        left = 0;
        right = 0;
    }
    if (!up && !down && !left && !right)
        return -1;
    if (up && right)
        return 45;
    if (up && left)
        return 135;
    if (down && left)
        return 225;
    if (down && right)
        return 315;
    if (up)
        return 90;
    if (left)
        return 180;
    if (down)
        return 270;
    return 0;
}

/* Stick/key degrees (0=east, 90=screen-up) → offset from view-forward.
   Left = +1024 (engine turn-left), right = −1024. */
static S32 DegreesToOffset(float deg) {
    float wrapped = deg;
    while (wrapped < 0.0f)
        wrapped += 360.0f;
    while (wrapped >= 360.0f)
        wrapped -= 360.0f;
    return (S32)lroundf((wrapped - 90.0f) * (4096.0f / 360.0f)) & 4095;
}

static S32 StickPastDeadzone(S16 *outX, S16 *outY) {
    S16 x = 0, y = 0;
    JoystickGetLeftStick(&x, &y);
    *outX = x;
    *outY = y;
    S32 ax = (x < 0) ? -(S32)x : (S32)x;
    S32 ay = (y < 0) ? -(S32)y : (S32)y;
    if (ax > 32767)
        ax = 32767;
    if (ay > 32767)
        ay = 32767;
    S32 mag2 = ax * ax + ay * ay;
    S32 dz = JoystickDeadzone;
    return mag2 >= dz * dz;
}

static S32 EdgeBlocks(T_OBJET *ptrobj) {
    if (!ModernEnabled)
        return TRUE;
    if (CinemaMode)
        return TRUE;
    if (FlagClimbing || PtrZoneClimb != NULL)
        return TRUE;
    if (ptrobj == NULL || ptrobj->Move != MOVE_MANUAL)
        return TRUE;
    if (ptrobj->WorkFlags & (SKATING | FALLING | ANIM_MASTER_ROT))
        return TRUE;
    if (Comportement > C_DISCRET)
        return TRUE;
    if (ptrobj->GenAnim == GEN_ANIM_ARRIMAGE)
        return TRUE;
    return FALSE;
}

/* View-forward used for locomotion this frame. */
static S32 ViewForward(void) {
    if (CubeMode != CUBE_EXTERIEUR)
        return MODERN_ISO_FORWARD;
    return s_yaw;
}

S32 Modern_Active(void) {
    if (!ModernEnabled)
        return FALSE;
    if (CinemaMode || CameraZone)
        return FALSE;
    return TRUE;
}

S32 Modern_OwnsLeftStick(void) {
    return !EdgeBlocks(&ListObjet[NUM_PERSO]);
}

void Modern_SyncFromWorld(void) {
    T_OBJ_3D *hero = &ListObjet[NUM_PERSO].Obj;
    /* Prefer current BetaCam look if it looks initialised; else face hero. */
    if (CubeMode == CUBE_EXTERIEUR) {
        s_yaw = Wrap4096(2048 - BetaCam);
        /* If camera was never centered, fall back to hero facing. */
        if (BetaCam == (-64 * 4) || BetaCam == 0)
            s_yaw = Wrap4096(hero->Beta);
        s_pitch = AlphaCam;
        if (s_pitch < FOLLOW_CAM_ALPHA_MIN)
            s_pitch = 200;
        if (s_pitch > FOLLOW_CAM_ALPHA_MAX)
            s_pitch = FOLLOW_CAM_ALPHA_MAX;
        if (FollowCamBaseDist > 0)
            s_boom = FollowCamBaseDist;
        else
            s_boom = 11000;
    } else {
        s_yaw = MODERN_ISO_FORWARD;
    }
    s_synced = TRUE;
}

void Modern_Recenter(void) {
    T_OBJ_3D *hero = &ListObjet[NUM_PERSO].Obj;
    s_yaw = Wrap4096(hero->Beta);
    FirstTime = AFF_ALL_FLIP;
}

void Modern_UpdateLook(void) {
    S32 rawX, rawY, dx, dy, wy;
    S16 rsx = 0, rsy = 0;
    S32 dYaw = 0, dPitch = 0;
    static S32 prevRelative = 0;
    S32 wantRelative = 0;

    if (!Modern_Active())
        return;
    if (CubeMode != CUBE_EXTERIEUR)
        return;
    EnsureSynced();

    /* Free-look capture (same gates as the old mouse path). */
    if (MenuMouse_GetRefCount() == 0 && !Console_IsOpen())
        wantRelative = 1;
    if (wantRelative != prevRelative) {
        SetWindowRelativeMouse(wantRelative ? true : false);
        prevRelative = wantRelative;
    }

    if (wantRelative) {
        ManageMouse();
        rawX = MouseXDep;
        rawY = MouseYDep;
        if (rawX > -MOUSE_CAM_DEAD_ZONE && rawX < MOUSE_CAM_DEAD_ZONE)
            rawX = 0;
        if (rawY > -MOUSE_CAM_DEAD_ZONE && rawY < MOUSE_CAM_DEAD_ZONE)
            rawY = 0;
        dx = rawX * MouseCameraSensX / MouseCameraDivisor;
        dy = rawY * MouseCameraSensY / MouseCameraDivisor;
        if (MouseCameraInvertY)
            dy = -dy;
        /* Mouse right → turn look right → decrease yaw (+beta is left). */
        dYaw -= dx;
        dPitch += dy;

        wy = ConsumeMouseWheelY();
        if (wy != 0) {
            s_boom -= wy * FOLLOW_CAM_ZOOM_STEP * MOUSE_CAM_ZOOM_MULT;
            if (s_boom < FOLLOW_CAM_DIST_MIN)
                s_boom = FOLLOW_CAM_DIST_MIN;
            if (s_boom > FOLLOW_CAM_DIST_MAX)
                s_boom = FOLLOW_CAM_DIST_MAX;
            FirstTime = AFF_ALL_FLIP;
        }
        if (Click & 4)
            Modern_Recenter();
    } else if (prevRelative) {
        SetWindowRelativeMouse(false);
        prevRelative = 0;
    }

    if (JoystickIsPresent()) {
        JoystickGetRightStick(&rsx, &rsy);
        {
            S32 mag, den, step;
            S32 v = rsx;
            mag = (v < 0) ? -v : v;
            if (mag > JoystickDeadzone) {
                den = 32767 - JoystickDeadzone;
                if (den < 1)
                    den = 1;
                step = (mag - JoystickDeadzone) * GamepadCamMaxBeta / den;
                step = step * GamepadCameraSensX / 10;
                dYaw -= (v < 0) ? -step : step;
            }
            v = rsy;
            mag = (v < 0) ? -v : v;
            if (mag > JoystickDeadzone) {
                den = 32767 - JoystickDeadzone;
                if (den < 1)
                    den = 1;
                step = (mag - JoystickDeadzone) * GamepadCamMaxAlpha / den;
                step = step * GamepadCameraSensY / 10;
                if (GamepadCameraInvertY)
                    step = -step;
                dPitch += (v < 0) ? -step : step;
            }
        }
    }

    if (dYaw != 0 || dPitch != 0) {
        s_yaw = Wrap4096(s_yaw + dYaw);
        s_pitch += dPitch;
        if (s_pitch < FOLLOW_CAM_ALPHA_MIN)
            s_pitch = FOLLOW_CAM_ALPHA_MIN;
        if (s_pitch > FOLLOW_CAM_ALPHA_MAX)
            s_pitch = FOLLOW_CAM_ALPHA_MAX;
        FirstTime = AFF_ALL_FLIP;
    }
}

void Modern_ApplyCamera(void) {
    T_OBJ_3D *hero;

    if (!Modern_Active())
        return;
    if (CubeMode != CUBE_EXTERIEUR)
        return;
    EnsureSynced();

    hero = &ListObjet[NumObjFollow].Obj;

    /* Look-at: hero, with a short lean along look yaw so framing matches the
       old DISTANCE_VISEE feel without coupling yaw to hero.Beta. */
    Rotate(0, DISTANCE_VISEE / 2, s_yaw);
    VueOffsetX = hero->X + X0;
    VueOffsetY = hero->Y;
    VueOffsetZ = hero->Z + Z0;
    StartXCube = VueOffsetX / SIZE_BRICK_XZ;
    StartYCube = VueOffsetY / SIZE_BRICK_Y;
    StartZCube = VueOffsetZ / SIZE_BRICK_XZ;

    AlphaCam = s_pitch;
    BetaCam = Wrap4096(2048 - s_yaw);
    GammaCam = DEFAULT_GAMMA_CAM;
    VueDistance = s_boom;
    /* Keep legacy globals coherent so nothing else snaps them. */
    AddBetaCam = Wrap4096(s_yaw - hero->Beta);
    FollowCamBaseDist = s_boom;

    CameraCenter(3);
}

S32 Modern_TryDrive(void *p) {
    T_OBJET *ptrobj = (T_OBJET *)p;
    S16 lx, ly;
    float deg;
    S32 keyDeg;
    S32 fromStick;
    S32 fwd;
    S32 target;
    S32 backpedal;
    S32 allowWalk;

    if (EdgeBlocks(ptrobj))
        return FALSE;
    EnsureSynced();

    keyDeg = KeyboardDegrees(Input & (I_UP | I_DOWN | I_LEFT | I_RIGHT));
    fromStick = StickPastDeadzone(&lx, &ly);
    if (keyDeg >= 0) {
        deg = (float)keyDeg;
        fromStick = FALSE;
    } else if (fromStick) {
        deg = atan2f((float)-ly, (float)lx) * (180.0f / (float)M_PI);
    } else {
        return FALSE;
    }

    fwd = ViewForward();
    backpedal = !fromStick && keyDeg == 270;
    if (backpedal)
        target = fwd;
    else
        target = Wrap4096(fwd + DegreesToOffset(deg));

    if (Jumping & 1023) {
        LastJoyFlag = FALSE;
        return TRUE;
    }

    ptrobj->Obj.Beta = LerpBeta(ptrobj->Obj.Beta, target);

    allowWalk = (!(Input & I_FIRE) || ActionNormal);
    if (allowWalk) {
        if (Pushing) {
            InitAnim(GEN_ANIM_POUSSE, ANIM_TEMPO, NUM_PERSO);
        } else if (Input & I_ESQUIVE) {
            if (ptrobj->FlagAnim != ANIM_ALL_THEN)
                InitAnim(backpedal ? GEN_ANIM_ESQUIVE_ARRIERE
                                   : GEN_ANIM_ESQUIVE_AVANT,
                         ANIM_ALL_THEN, NUM_PERSO);
        } else if (backpedal) {
            InitAnim(GEN_ANIM_RECULE, ANIM_REPEAT, NUM_PERSO);
        } else {
            InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);
        }
        LastJoyFlag = TRUE;
    }
    return TRUE;
}
