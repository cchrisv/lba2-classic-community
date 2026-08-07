#include "MODERN.H"

#include "C_EXTERN.H"
#include "INPUT.H"
#include "JOYSTICK.H"
#include "OBJECT.H"
#include "KBM.H"
#include "FOLLOWCAM_CFG.H"
#include "GAMEMENU_MOUSE.H"
#include "CONSOLE/CONSOLE.H"
#include "MESSAGE.H"
#include "CAMREL.H" /* CAMREL_ISO_SCREEN_UP */

#include "3DEXT/VAR_EXT.H"
#include "3DEXT/EXTERN.H"

#include <SYSTEM/MOUSE.H>
#include <SYSTEM/WINDOW.H>
#include <SYSTEM/KEYBOARD.H>
#include <SYSTEM/KEYBOARD_KEYS.H>
#include <3D/GETANG2D.H>
#include <SDL3/SDL_keyboard.h>
#include <math.h>

/* Independent look state — never written as AddBetaCam+hero.Beta. */
S32 ModernEnabled = FALSE;

static S32 s_yaw = 0;   /* world heading the camera looks along (0..4095) */
static S32 s_pitch = 200;
static S32 s_boom = 11000;
static S32 s_facing = 0; /* Mario facing — follows move dir (0..4095) */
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
static S32 s_prevJumpKey = 0;
static S32 s_lookIdleFrames = 0;
static S32 s_wasMoving = 0;
static S32 s_wasOwnable = 0;
static S32 s_lookRelative = 0;

/* Turn lerp — divisor 3 splits the difference between CamRel's snappy 2 and
   the floaty 5 that made outdoor feel disconnected from the keys. */
#ifndef MODERN_ROT_DIVISOR
#define MODERN_ROT_DIVISOR 3
#endif
#ifndef MODERN_ROT_MIN_STEP
#define MODERN_ROT_MIN_STEP 6
#endif
#ifndef MODERN_ROT_THRESHOLD
#define MODERN_ROT_THRESHOLD 10
#endif

/* Lakitu: only while holding pure camera-forward. Lateral input + yaw follow
   forms a feedback spiral (A turns facing, assist rotates cam, A retargets). */
#ifndef MODERN_LOOK_IDLE_FRAMES
#define MODERN_LOOK_IDLE_FRAMES 30
#endif
#ifndef MODERN_YAW_FOLLOW_DIV
#define MODERN_YAW_FOLLOW_DIV 18
#endif
#ifndef MODERN_YAW_FOLLOW_MIN
#define MODERN_YAW_FOLLOW_MIN 6
#endif

/* Iso screen-up — same constant as CamRel (LongProjectPointIso). */
#define MODERN_ISO_FORWARD CAMREL_ISO_SCREEN_UP

static void EnsureSynced(void) {
    if (NumCube != s_lastCube) {
        s_lastCube = NumCube;
        s_synced = FALSE;
    }
    if (!s_synced)
        Modern_SyncFromWorld();
}

static S32 Wrap4096(S32 a) {
    return a & 4095;
}

static S32 AngleDiff(S32 from, S32 to) {
    S32 d = Wrap4096(to - from);
    if (d > 2048)
        d -= 4096;
    return d;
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

static S32 ShiftDown(void) {
    if (CheckKey(K_SHIFT) || CheckKey(K_SHIFT_RIGHT))
        return TRUE;
    return (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
}

/* TRUE when the modern brain may own NUM_PERSO this tick. */
static S32 CanOwn(T_OBJET *ptrobj) {
    if (!ModernEnabled)
        return FALSE;
    if (CinemaMode)
        return FALSE;
    /* Dialogue / WhoSpeak modal: Space advances the line (I_ACTION). Must not
       own loco or treat Space as jump — that was crashing mid-Zoe talk. */
    if (FlagAnimWhoSpeak)
        return FALSE;
    if (FlagClimbing || PtrZoneClimb != NULL)
        return FALSE;
    if (ptrobj == NULL || ptrobj->Move != MOVE_MANUAL)
        return FALSE;
    if (ptrobj->WorkFlags & (SKATING | FALLING))
        return FALSE;
    /* Equipment / vehicles stay on classic. Locomotion modes only. */
    if (Comportement > C_DISCRET)
        return FALSE;
    if (ptrobj->GenAnim == GEN_ANIM_ARRIMAGE)
        return FALSE;
    return TRUE;
}

static S32 InJumpAnim(T_OBJET *ptrobj) {
    return (Jumping & 1023)
           OR ptrobj->GenAnim == GEN_ANIM_SAUTE
           OR ptrobj->GenAnim == GEN_ANIM_SAUTE_GAUCHE
           OR ptrobj->GenAnim == GEN_ANIM_SAUTE_DROIT;
}

/* File3D sync for scripts (LF_COMPORTEMENT_HERO). Not a comportement wheel.
   Swaps immediately — even mid-stride — so Shift toggles run while moving
   (Mario). Only fires on an actual state change, so no repeated reload hitch.
   MARCHE is re-inited by the caller right after, keeping the stride alive
   through the File3D swap. */
static void SyncRunFile3D(S32 runHeld) {
    S32 want;

    if (Comportement != C_NORMAL AND Comportement != C_SPORTIF)
        return;
    /* Never swap mid-jump: SetComportement resets the anim and would eat
       the SAUTE displacement. */
    if (Jumping & 1023)
        return;

    want = runHeld ? C_SPORTIF : C_NORMAL;
    if ((S32)Comportement != want)
        SetComportement((U8)want);
}

static void TryJump(T_OBJET *ptrobj) {
    S32 jumpKey = (Input & I_ACTION_M) != 0;
    S32 jumpPressed;

    /* After a dialogue modal, Space is often still down (player was skipping
       lines). Sync the edge latch so we don't fire a jump the first frame
       ownership returns — that InitAnim(SAUTE) during Dial teardown crashed. */
    if (FlagAnimWhoSpeak) {
        s_prevJumpKey = jumpKey ? 1 : 0;
        return;
    }

    jumpPressed = jumpKey && !s_prevJumpKey;
    s_prevJumpKey = jumpKey;

    if (!jumpPressed)
        return;
    if (Pushing OR FlagClimbing)
        return;
    if (ptrobj->WorkFlags & (FALLING | ANIM_MASTER_GRAVITY))
        return;
    if (ptrobj->FlagAnim == ANIM_ALL_THEN OR ptrobj->FlagAnim == ANIM_FINAL)
        return;
    if (InJumpAnim(ptrobj))
        return;

    if (ptrobj->GenAnim == GEN_ANIM_MARCHE) {
        if (ptrobj->WorkFlags & LEFT_JUMP)
            Jumping = DO_LEFT_JUMP;
        else if (ptrobj->WorkFlags & RIGHT_JUMP)
            Jumping = DO_RIGHT_JUMP;
        else
            Jumping = DO_NORMAL_JUMP;
    } else {
        Jumping = DO_NORMAL_JUMP;
    }

    switch (Jumping) {
    case DO_LEFT_JUMP:
        InitAnim(GEN_ANIM_SAUTE_GAUCHE, ANIM_THEN, NUM_PERSO);
        break;
    case DO_RIGHT_JUMP:
        InitAnim(GEN_ANIM_SAUTE_DROIT, ANIM_THEN, NUM_PERSO);
        break;
    default:
        Jumping = DO_NORMAL_JUMP;
        InitAnim(GEN_ANIM_SAUTE, ANIM_THEN, NUM_PERSO);
        break;
    }
    LastJoyFlag = FALSE;
}

/* Soft ease camera yaw toward facing — pure forward only (see s_lookIdle). */
static void LakituAssist(S32 pureForward) {
    S32 d, step;

    if (CubeMode != CUBE_EXTERIEUR)
        return;
    if (!pureForward)
        return;
    if (s_lookIdleFrames < MODERN_LOOK_IDLE_FRAMES)
        return;

    d = AngleDiff(s_yaw, s_facing);
    if (d > -MODERN_YAW_FOLLOW_MIN AND d < MODERN_YAW_FOLLOW_MIN) {
        s_yaw = Wrap4096(s_facing);
        return;
    }
    step = d / MODERN_YAW_FOLLOW_DIV;
    if (step == 0)
        step = (d > 0) ? MODERN_YAW_FOLLOW_MIN : -MODERN_YAW_FOLLOW_MIN;
    s_yaw = Wrap4096(s_yaw + step);
    s_forceApply = TRUE;
}

S32 Modern_Active(void) {
    if (!ModernEnabled)
        return FALSE;
    if (CinemaMode || CameraZone)
        return FALSE;
    if (FlagAnimWhoSpeak)
        return FALSE;
    return TRUE;
}

S32 Modern_OwnsLeftStick(void) {
    return CanOwn(&ListObjet[NUM_PERSO]);
}

void Modern_SyncFromWorld(void) {
    T_OBJ_3D *hero = &ListObjet[NUM_PERSO].Obj;
    s_facing = Wrap4096(hero->Beta);
    if (CubeMode == CUBE_EXTERIEUR) {
        s_yaw = Wrap4096(2048 - BetaCam);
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
    s_prevJumpKey = 0;
    s_lookIdleFrames = 0;
    s_wasMoving = 0;
    s_wasOwnable = 0;
    s_lookRelative = 0;
}

void Modern_Recenter(void) {
    s_yaw = Wrap4096(s_facing);
    s_forceApply = TRUE;
    FirstTime = AFF_ALL_FLIP;
}

void Modern_OnDialogueBegin(void) {
    /* Dial() nests inside MainLoop — UpdateLook/UpdatePlayer won't run until
       the modal returns. Release relative mouse now, and latch Space so the
       first owned frame after ClearWhoSpeak doesn't edge-trigger a jump. */
    if (s_lookRelative) {
        SetWindowRelativeMouse(false);
        s_lookRelative = 0;
    }
    s_prevJumpKey = 1; /* eat next Space edge even if key is still down */
    s_wasOwnable = 0;
}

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
    S32 wantRelative = 0;

    if (FlagAnimWhoSpeak) {
        Modern_OnDialogueBegin();
        return;
    }

    if (!Modern_Active()) {
        if (s_lookRelative) {
            SetWindowRelativeMouse(false);
            s_lookRelative = 0;
        }
        return;
    }
    if (CubeMode != CUBE_EXTERIEUR)
        return;
    EnsureSynced();

    if (MenuMouse_GetRefCount() == 0 && !Console_IsOpen())
        wantRelative = 1;
    if (wantRelative != s_lookRelative) {
        SetWindowRelativeMouse(wantRelative ? true : false);
        s_lookRelative = wantRelative;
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
        s_lookIdleFrames = 0;
    } else if (s_lookIdleFrames < 100000) {
        s_lookIdleFrames++;
    }
}

void Modern_ApplyCamera(void) {
    T_OBJ_3D *hero;
    S32 dirty;
    S32 forceFlip;
    S32 orbitChanged;

    if (!Modern_Active())
        return;
    if (CubeMode != CUBE_EXTERIEUR)
        return;
    EnsureSynced();

    hero = &ListObjet[NumObjFollow].Obj;

    forceFlip = s_forceApply;
    dirty = forceFlip
            OR hero->X != s_prevHX OR hero->Y != s_prevHY OR hero->Z != s_prevHZ
            OR s_yaw != s_prevYaw OR s_pitch != s_prevPitch OR s_boom != s_prevBoom
            OR s_groundSettling;
    if (!dirty)
        return;
    s_forceApply = FALSE;

    orbitChanged = (s_yaw != s_prevYaw) OR (s_pitch != s_prevPitch)
                   OR (s_boom != s_prevBoom);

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
    AddBetaCam = Wrap4096(s_yaw - hero->Beta);
    FollowCamBaseDist = s_boom;

    CameraCenter(3);
    Modern_GroundClear(hero);

    /* Full terrain flip on orbit/zoom/force — not every walk frame.
       Sticky AFF_ALL_FLIP into Dial/SpeakAnimation was crash-prone. */
    if (forceFlip OR orbitChanged)
        FirstTime = AFF_ALL_FLIP;

    s_prevHX = hero->X;
    s_prevHY = hero->Y;
    s_prevHZ = hero->Z;
    s_prevYaw = s_yaw;
    s_prevPitch = s_pitch;
    s_prevBoom = s_boom;
}

S32 Modern_UpdatePlayer(void *p) {
    T_OBJET *ptrobj = (T_OBJET *)p;
    S16 lx = 0, ly = 0;
    S32 fromStick;
    S32 strafeL, strafeR;
    S32 moveYaw;
    S32 attacking;
    S32 keyDeg;
    S32 hasCamMove;
    S32 target;
    S32 pureForward;
    float deg;

    if (!CanOwn(ptrobj)) {
        /* Keep Space edge latched while we can't own (dialogue just ended
           with Space still held, cinema, etc.). */
        s_prevJumpKey = ((Input & I_ACTION_M) != 0) ? 1 : 0;
        s_wasOwnable = 0;
        return FALSE;
    }
    if (!s_wasOwnable) {
        /* First owned frame after a modal — never edge-jump on the same
           Space the player used to skip dialogue. */
        s_prevJumpKey = ((Input & I_ACTION_M) != 0) ? 1 : 0;
        s_wasOwnable = 1;
    }
    EnsureSynced();

    TryJump(ptrobj);

    /* Uninterruptible / mid-jump: keep ownership, do not overwrite anims. */
    if (ptrobj->FlagAnim == ANIM_ALL_THEN OR ptrobj->FlagAnim == ANIM_FINAL) {
        LastJoyFlag = FALSE;
        return TRUE;
    }
    if (InJumpAnim(ptrobj)) {
        LastJoyFlag = FALSE;
        return TRUE;
    }

    /* Attack holds body — don't fight weapon anims with MARCHE. */
    attacking = (Input & I_THROW) != 0;
    if (attacking AND(PtrComportement->Flags & CF_WEAPON)) {
        LastJoyFlag = TRUE;
        return TRUE;
    }

    strafeL = CheckKey(K_Q) ? 1 : 0;
    strafeR = CheckKey(K_E) ? 1 : 0;
    if (strafeL && strafeR) {
        strafeL = 0;
        strafeR = 0;
    }

    /* Cam-relative heading via CamRel helpers (host-tested indoors + out).
       Keyboard wins over stick drift. */
    keyDeg = CamRel_KeyboardDegrees(Input & (I_UP | I_DOWN | I_LEFT | I_RIGHT));
    fromStick = StickPastDeadzone(&lx, &ly);
    hasCamMove = 0;
    deg = 0.0f;
    if (keyDeg >= 0) {
        deg = (float)keyDeg;
        fromStick = FALSE;
        hasCamMove = 1;
    } else if (fromStick) {
        deg = atan2f((float)-ly, (float)lx) * (180.0f / (float)M_PI);
        hasCamMove = 1;
    }

    /* Mario everywhere: every direction is face-and-run, indoors included.
       The iso S-backpedal special case read as "walking backwards all the
       time" — RECULE while facing away from the camera. */
    moveYaw = (CubeMode == CUBE_EXTERIEUR) ? s_yaw : MODERN_ISO_FORWARD;

    /* Shift run: swap File3D now (works while moving); MARCHE is re-inited
       just below so the stride continues with the new anim set. */
    SyncRunFile3D(ShiftDown());

    if (hasCamMove) {
        target = CamRel_TargetBeta(moveYaw, deg);

        s_facing = target;
        ptrobj->Obj.Beta = CamRel_LerpBeta(ptrobj->Obj.Beta, target,
                                           MODERN_ROT_DIVISOR,
                                           MODERN_ROT_MIN_STEP,
                                           MODERN_ROT_THRESHOLD);

        if (Pushing)
            InitAnim(GEN_ANIM_POUSSE, ANIM_TEMPO, NUM_PERSO);
        else if (Input & I_ESQUIVE) {
            if (ptrobj->FlagAnim != ANIM_ALL_THEN)
                InitAnim(GEN_ANIM_ESQUIVE_AVANT, ANIM_ALL_THEN, NUM_PERSO);
        } else
            InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);

        pureForward = !fromStick && keyDeg == 90;
        LakituAssist(pureForward);
        s_wasMoving = 1;
        LastJoyFlag = TRUE;
        return TRUE;
    }

    /* Q/E body strafe: lerp Beta to sidestep heading; s_facing unchanged. */
    if (strafeL OR strafeR) {
        target = strafeL ? Wrap4096(s_facing + 1024)
                         : Wrap4096(s_facing - 1024);
        ptrobj->Obj.Beta = CamRel_LerpBeta(ptrobj->Obj.Beta, target,
                                           MODERN_ROT_DIVISOR,
                                           MODERN_ROT_MIN_STEP,
                                           MODERN_ROT_THRESHOLD);
        if (Pushing)
            InitAnim(GEN_ANIM_POUSSE, ANIM_TEMPO, NUM_PERSO);
        else
            InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);
        s_wasMoving = 1;
        LastJoyFlag = TRUE;
        return TRUE;
    }

    /* Idle — ease facing back after strafe, stop walk loop. */
    ptrobj->Obj.Beta = CamRel_LerpBeta(ptrobj->Obj.Beta, s_facing,
                                       MODERN_ROT_DIVISOR,
                                       MODERN_ROT_MIN_STEP,
                                       MODERN_ROT_THRESHOLD);
    if (s_wasMoving
            OR ptrobj->GenAnim == GEN_ANIM_MARCHE
            OR ptrobj->GenAnim == GEN_ANIM_RECULE
            OR ptrobj->GenAnim == GEN_ANIM_GAUCHE
            OR ptrobj->GenAnim == GEN_ANIM_DROITE) {
        InitAnim(GEN_ANIM_RIEN, ANIM_REPEAT, NUM_PERSO);
    }
    s_wasMoving = 0;
    LastJoyFlag = FALSE;
    return TRUE;
}
