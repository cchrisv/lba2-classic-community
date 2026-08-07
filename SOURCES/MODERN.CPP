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
#include <SYSTEM/KEYBOARD.H>
#include <SYSTEM/KEYBOARD_KEYS.H>
#include <3D/GETANG2D.H>
#include <math.h>

/* Independent look state — never written as AddBetaCam+hero.Beta. */
S32 ModernEnabled = FALSE;

static S32 s_yaw = 0;   /* world heading the camera looks along (0..4095) */
static S32 s_pitch = 200;
static S32 s_boom = 11000;
static S32 s_facing = 0; /* body facing steered by A/D (0..4095) */
static S32 s_synced = FALSE;
static S32 s_lastCube = -2;
/* Dirty state for exterior AffScene: without AFF_ALL_FLIP the terrain mesh
   stays at the last full flip while CameraCenter moves the eye — hero looks
   buried in the ground the moment you leave the house. */
static S32 s_forceApply = TRUE;
static S32 s_prevHX = 0, s_prevHY = 0, s_prevHZ = 0;
static S32 s_prevYaw = -1, s_prevPitch = -1, s_prevBoom = -1;
static S32 s_eyeLift = 0;
static S32 s_groundSettling = 0;

#ifndef MODERN_TURN_SPEED
#define MODERN_TURN_SPEED 64 /* body steer per frame while A/D held */
#endif

static void EnsureSynced(void) {
    if (NumCube != s_lastCube) {
        s_lastCube = NumCube;
        s_synced = FALSE;
    }
    if (!s_synced)
        Modern_SyncFromWorld();
}

/* Iso screen-up — same constant as CamRel (LongProjectPointIso). */
#define MODERN_ISO_FORWARD CAMREL_ISO_SCREEN_UP

static S32 Wrap4096(S32 a) {
    return a & 4095;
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
    s_facing = Wrap4096(hero->Beta);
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
    s_forceApply = TRUE;
    s_eyeLift = 0;
    s_groundSettling = 0;
}

void Modern_Recenter(void) {
    /* Snap free-look behind the body facing. */
    s_yaw = Wrap4096(s_facing);
    s_forceApply = TRUE;
    FirstTime = AFF_ALL_FLIP;
}

/* Same terrain awareness as UpdateFollowCameraExt: lift the eye when a hill
   between camera and hero (or under the eye) would bury the sight line.
   Essential right outside Twinsen's house. Always full strength — modern
   free-look owns pitch, but an underground eye is worse than a slight re-aim. */
static void Modern_GroundClear(T_OBJ_3D *hero) {
    S32 hx, hy, hz, ex, ey, ez, targetEyeY, targetLift, d, effLift;
    static const S32 marchFrac[] = {40, 55, 70, 85, 100};
    S32 mi;

    if (!FollowCamGround)
        return;
    if (CameraX < 0 OR CameraX > 32768 OR CameraZ < 0 OR CameraZ > 32768) {
        s_groundSettling = 0;
        return;
    }

    hx = hero->X;
    hy = hero->Y;
    hz = hero->Z;
    ex = CameraX;
    ey = CameraY;
    ez = CameraZ;
    targetEyeY = ey;

    for (mi = 0; mi < 5; mi++) {
        S32 f = marchFrac[mi];
        S32 sx = hx + (ex - hx) * f / 100;
        S32 sz = hz + (ez - hz) * f / 100;
        S32 g, sightY, reqEyeY;
        if (sx < 0 OR sx > 32768 OR sz < 0 OR sz > 32768)
            continue;
        g = PtrCalculAltitudeY(sx, sz);
        sightY = hy + (ey - hy) * f / 100;
        if (g + FollowCamGroundClearance > sightY) {
            reqEyeY = hy + (g + FollowCamGroundClearance - hy) * 100 / f;
            if (reqEyeY > targetEyeY)
                targetEyeY = reqEyeY;
        }
    }

    targetLift = targetEyeY - ey;
    if (targetLift < 0)
        targetLift = 0;
    if (targetLift > FOLLOW_CAM_GROUND_MAX_LIFT)
        targetLift = FOLLOW_CAM_GROUND_MAX_LIFT;

    d = targetLift - s_eyeLift;
    if (d > FOLLOW_CAM_GROUND_SNAP OR d < -FOLLOW_CAM_GROUND_SNAP) {
        S32 step = d / FOLLOW_CAM_GROUND_EASE;
        if (step >= 0 AND step < FOLLOW_CAM_GROUND_MIN_STEP)
            step = FOLLOW_CAM_GROUND_MIN_STEP;
        else if (step < 0 AND step > -FOLLOW_CAM_GROUND_MIN_STEP)
            step = -FOLLOW_CAM_GROUND_MIN_STEP;
        s_eyeLift += step;
    } else {
        s_eyeLift = targetLift;
    }

    s_groundSettling = (s_eyeLift != targetLift) ? 1 : 0;

    effLift = s_eyeLift;
    if (effLift > 0) {
        SetPosCamera(ex, ey + effLift, ez);
        SetTargetCamera(VueOffsetX, VueOffsetY, VueOffsetZ, GammaCam);
    }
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
    S32 dirty;

    if (!Modern_Active())
        return;
    if (CubeMode != CUBE_EXTERIEUR)
        return;
    EnsureSynced();

    hero = &ListObjet[NumObjFollow].Obj;

    dirty = s_forceApply
            OR hero->X != s_prevHX OR hero->Y != s_prevHY OR hero->Z != s_prevHZ
            OR s_yaw != s_prevYaw OR s_pitch != s_prevPitch OR s_boom != s_prevBoom
            OR s_groundSettling;
    if (!dirty)
        return;
    s_forceApply = FALSE;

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
    Modern_GroundClear(hero);

    /* Exterior terrain only rebuilds on AFF_ALL_FLIP. FollowCam always set this
       when dirty; skipping it is what buried Twinsen the moment the house exit
       cube loaded and modern moved the eye. */
    FirstTime = AFF_ALL_FLIP;

    s_prevHX = hero->X;
    s_prevHY = hero->Y;
    s_prevHZ = hero->Z;
    s_prevYaw = s_yaw;
    s_prevPitch = s_pitch;
    s_prevBoom = s_boom;
}

S32 Modern_TryDrive(void *p) {
    T_OBJET *ptrobj = (T_OBJET *)p;
    S16 lx = 0, ly = 0;
    S32 fromStick;
    S32 wantFwd, wantBack, wantLeft, wantRight;
    S32 strafeL, strafeR;
    S32 steering;
    S32 moving;
    S32 allowWalk;
    S32 mx, mz;
    S32 hasMove;

    if (EdgeBlocks(ptrobj))
        return FALSE;
    EnsureSynced();

    /* Keyboard layout (KBM pack):
         W/S  — walk forward / backpedal along body facing
         A/D  — steer (turn body)
         Q/E  — strafe left / right
       Left stick: Y = forward/back, X = steer (same model). Camera is mouse /
       right stick only — movement is NOT camera-relative WASD. */
    wantFwd = (Input & I_UP) != 0;
    wantBack = (Input & I_DOWN) != 0;
    wantLeft = (Input & I_LEFT) != 0;
    wantRight = (Input & I_RIGHT) != 0;
    strafeL = CheckKey(K_Q) ? 1 : 0;
    strafeR = CheckKey(K_E) ? 1 : 0;

    fromStick = StickPastDeadzone(&lx, &ly);
    if (fromStick) {
        /* Stick overrides digital steer/forward when deflected on that axis. */
        if (lx < -JoystickDeadzone / 2)
            wantLeft = 1;
        else if (lx > JoystickDeadzone / 2)
            wantRight = 1;
        else {
            wantLeft = 0;
            wantRight = 0;
        }
        if (ly < -JoystickDeadzone / 2) /* SDL Y+ down → up is forward */
            wantFwd = 1;
        else if (ly > JoystickDeadzone / 2)
            wantBack = 1;
        else {
            wantFwd = 0;
            wantBack = 0;
        }
    }

    if (wantFwd && wantBack) {
        wantFwd = 0;
        wantBack = 0;
    }
    if (wantLeft && wantRight) {
        wantLeft = 0;
        wantRight = 0;
    }
    if (strafeL && strafeR) {
        strafeL = 0;
        strafeR = 0;
    }

    steering = wantLeft || wantRight;
    moving = wantFwd || wantBack || strafeL || strafeR;
    if (!steering && !moving)
        return FALSE;

    if (Jumping & 1023) {
        LastJoyFlag = FALSE;
        return TRUE;
    }

    /* Steer body facing. */
    if (wantLeft)
        s_facing = Wrap4096(s_facing + MODERN_TURN_SPEED);
    if (wantRight)
        s_facing = Wrap4096(s_facing - MODERN_TURN_SPEED);

    allowWalk = (!(Input & I_FIRE) || ActionNormal);

    if (moving && allowWalk) {
        /* Compose a ground move vector from forward/back + strafe, relative to
           body facing (not the camera). */
        mx = 0;
        mz = 0;
        hasMove = 0;
        if (wantFwd) {
            Rotate(0, 1024, s_facing);
            mx += X0;
            mz += Z0;
            hasMove = 1;
        }
        if (wantBack && !wantFwd) {
            /* Pure back: face body forward and play RECULE. */
            ptrobj->Obj.Beta = s_facing;
            if (Pushing)
                InitAnim(GEN_ANIM_POUSSE, ANIM_TEMPO, NUM_PERSO);
            else if (Input & I_ESQUIVE) {
                if (ptrobj->FlagAnim != ANIM_ALL_THEN)
                    InitAnim(GEN_ANIM_ESQUIVE_ARRIERE, ANIM_ALL_THEN, NUM_PERSO);
            } else
                InitAnim(GEN_ANIM_RECULE, ANIM_REPEAT, NUM_PERSO);
            LastJoyFlag = TRUE;
            return TRUE;
        }
        if (strafeL) {
            Rotate(0, 1024, Wrap4096(s_facing + 1024));
            mx += X0;
            mz += Z0;
            hasMove = 1;
        }
        if (strafeR) {
            Rotate(0, 1024, Wrap4096(s_facing - 1024));
            mx += X0;
            mz += Z0;
            hasMove = 1;
        }

        if (hasMove) {
            ptrobj->Obj.Beta = GetAngle2D(0, 0, mx, mz) & 4095;
            if (Pushing)
                InitAnim(GEN_ANIM_POUSSE, ANIM_TEMPO, NUM_PERSO);
            else if (Input & I_ESQUIVE) {
                if (ptrobj->FlagAnim != ANIM_ALL_THEN)
                    InitAnim(GEN_ANIM_ESQUIVE_AVANT, ANIM_ALL_THEN, NUM_PERSO);
            } else
                InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);
            LastJoyFlag = TRUE;
            return TRUE;
        }
    }

    /* Steer only — turn-in-place anims, body facing already updated. */
    ptrobj->Obj.Beta = s_facing;
    if (wantLeft)
        InitAnim(GEN_ANIM_GAUCHE, ANIM_REPEAT, NUM_PERSO);
    else if (wantRight)
        InitAnim(GEN_ANIM_DROITE, ANIM_REPEAT, NUM_PERSO);
    LastJoyFlag = TRUE;
    return TRUE;
}
