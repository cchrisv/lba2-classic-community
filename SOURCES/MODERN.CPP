#include "MODERN.H"

#include "C_EXTERN.H"
#include "INPUT.H"
#include "JOYSTICK.H"
#include "OBJECT.H"
#include "KBM.H"
#include "FOLLOWCAM_CFG.H"
#include "GAMEMENU_MOUSE.H"
#include "CONSOLE/CONSOLE.H"
#include "CAMREL.H" /* CAMREL_ISO_SCREEN_UP */
#include "EXTRA.H"
#include "AMBIANCE.H"
#include "MESSAGE.H" /* FlagAnimWhoSpeak — dialogue modal */

#include "3DEXT/VAR_EXT.H"
#include "3DEXT/EXTERN.H"

#include <SYSTEM/MOUSE.H>
#include <SYSTEM/WINDOW.H>
#include <SYSTEM/KEYBOARD.H>
#include <SYSTEM/KEYBOARD_KEYS.H>
#include <3D/GETANG2D.H>
#include <3D/ROT2D.H>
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
static S32 s_prevDiveKey = 0;
static S32 s_lookIdleFrames = 0;
static S32 s_wasMoving = 0;
static S32 s_wasOwnable = 0;
static S32 s_lookRelative = 0;

/* ---- Odyssey velocity layer ------------------------------------------- */
static S32 s_motionActive = 0;
static S32 s_vx = 0, s_vy = 0, s_vz = 0;
static S32 s_speed = 0;     /* horizontal speed magnitude */
static S32 s_betaVel = 0;   /* angular velocity (angle units / tick) */
static S32 s_airborne = 0;
static S32 s_jumpHeld = 0;
static S32 s_cutJump = 0;   /* already applied variable-height cut */
static S32 s_coyote = 0;
static S32 s_jumpBuf = 0;
static S32 s_landFrames = 0; /* frames since last landing (chain window) */
static S32 s_diving = 0;
static S32 s_braking = 0;
static S32 s_idleFrames = 0;
static S32 s_animRate = 256; /* 256 = 1.0 */
static S32 s_leanAlpha = 0;
static S32 s_leanGamma = 0;
static S32 s_camLagX = 0, s_camLagY = 0, s_camLagZ = 0;
static S32 s_camLagInit = 0;
static S32 s_camHoldY = 0;
static S32 s_camDip = 0;
static S32 s_boomBase = 11000;
static S32 s_wantLandCut = 0; /* land into run / roll-out */
static S32 s_landLock = 0;    /* frames after land: block coyote re-entry */
static S32 s_airFrames = 0;   /* frames airborne (guards false early land) */

/* Tunables — world units per ~16 ms sim tick.
   Outdoor caps keep Odyssey momentum; indoor caps stay near classic brick
   stride so Twinsen doesn't skate across rooms. */
#ifndef MODERN_WALK_CAP
#define MODERN_WALK_CAP 100
#endif
#ifndef MODERN_RUN_CAP
#define MODERN_RUN_CAP 200
#endif
#ifndef MODERN_WALK_CAP_IN
#define MODERN_WALK_CAP_IN 48
#endif
#ifndef MODERN_RUN_CAP_IN
#define MODERN_RUN_CAP_IN 96
#endif
#ifndef MODERN_ACCEL
#define MODERN_ACCEL 14
#endif
#ifndef MODERN_ACCEL_IN
#define MODERN_ACCEL_IN 8
#endif
#ifndef MODERN_DECEL
#define MODERN_DECEL 12
#endif
#ifndef MODERN_BRAKE_DECEL
#define MODERN_BRAKE_DECEL 40
#endif
#ifndef MODERN_AIR_ACCEL
#define MODERN_AIR_ACCEL 8
#endif
#ifndef MODERN_TURN_CAP_SLOW
#define MODERN_TURN_CAP_SLOW 96
#endif
#ifndef MODERN_TURN_CAP_FAST
#define MODERN_TURN_CAP_FAST 40
#endif
#ifndef MODERN_TURN_ACCEL
#define MODERN_TURN_ACCEL 18
#endif
#ifndef MODERN_QUICKTURN_DEG
#define MODERN_QUICKTURN_DEG 1536 /* >135° in 4096-circle */
#endif
#ifndef MODERN_JUMP_VY
#define MODERN_JUMP_VY 150
#endif
#ifndef MODERN_JUMP_VY_RUN
#define MODERN_JUMP_VY_RUN 170
#endif
#ifndef MODERN_JUMP_CHAIN_MULT
#define MODERN_JUMP_CHAIN_MULT 307 /* 1.2x in 256-fixed */
#endif
#ifndef MODERN_GRAVITY
#define MODERN_GRAVITY 9
#endif
#ifndef MODERN_COYOTE_FRAMES
#define MODERN_COYOTE_FRAMES 6
#endif
#ifndef MODERN_JUMP_BUF_FRAMES
#define MODERN_JUMP_BUF_FRAMES 6
#endif
#ifndef MODERN_LAND_CHAIN_FRAMES
#define MODERN_LAND_CHAIN_FRAMES 12
#endif
#ifndef MODERN_DIVE_SPEED
#define MODERN_DIVE_SPEED 340
#endif
#ifndef MODERN_DIVE_VY
#define MODERN_DIVE_VY 60
#endif
#ifndef MODERN_LEAN_TURN
#define MODERN_LEAN_TURN 3 /* Gamma = betaVel * speed / (LEAN_TURN*256) */
#endif
#ifndef MODERN_LEAN_SPRINT
#define MODERN_LEAN_SPRINT 48 /* max Alpha pitch at full run */
#endif
#ifndef MODERN_LEAN_BRAKE
#define MODERN_LEAN_BRAKE 36
#endif
/* Outdoor cam: soft XZ lag (min-step ease + dirty while settling). */
#ifndef MODERN_CAM_XZ_EASE
#define MODERN_CAM_XZ_EASE 6
#endif
#ifndef MODERN_CAM_XZ_MIN_STEP
#define MODERN_CAM_XZ_MIN_STEP 2
#endif
#ifndef MODERN_CAM_Y_EASE
#define MODERN_CAM_Y_EASE 3
#endif
#ifndef MODERN_CAM_Y_MIN_STEP
#define MODERN_CAM_Y_MIN_STEP 4
#endif
#ifndef MODERN_LAND_LOCK_FRAMES
#define MODERN_LAND_LOCK_FRAMES 10
#endif
#ifndef MODERN_AIR_LAND_MIN_FRAMES
#define MODERN_AIR_LAND_MIN_FRAMES 4
#endif
#ifndef MODERN_JUMP_VY_IN
#define MODERN_JUMP_VY_IN 95
#endif
#ifndef MODERN_JUMP_VY_RUN_IN
#define MODERN_JUMP_VY_RUN_IN 115
#endif
#ifndef MODERN_BOOM_SPRINT
#define MODERN_BOOM_SPRINT 700 /* extra boom at full run */
#endif
#ifndef MODERN_BOOM_EASE
#define MODERN_BOOM_EASE 4
#endif
#ifndef MODERN_BOOM_MIN_STEP
#define MODERN_BOOM_MIN_STEP 8
#endif
#ifndef MODERN_CAM_DIP_FRAMES
#define MODERN_CAM_DIP_FRAMES 5
#endif
#ifndef MODERN_IDLE_FLOURISH
#define MODERN_IDLE_FLOURISH 600 /* ~10s at 60 Hz */
#endif
#ifndef MODERN_DUST_SPEED
#define MODERN_DUST_SPEED 160
#endif

/* Lakitu: only while holding pure camera-forward. */
#ifndef MODERN_LOOK_IDLE_FRAMES
#define MODERN_LOOK_IDLE_FRAMES 30
#endif
#ifndef MODERN_YAW_FOLLOW_DIV
#define MODERN_YAW_FOLLOW_DIV 18
#endif
#ifndef MODERN_YAW_FOLLOW_MIN
#define MODERN_YAW_FOLLOW_MIN 6
#endif

#define MODERN_ISO_FORWARD CAMREL_ISO_SCREEN_UP

/* ------------------------------------------------------------------ utils */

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

static S32 Abs32(S32 v) {
    return (v < 0) ? -v : v;
}

static S32 Clamp32(S32 v, S32 lo, S32 hi) {
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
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

/* 0..256 stick radius after deadzone (Chebyshev-ish Euclidean). */
static S32 StickMag256(S16 x, S16 y) {
    S32 ax = (x < 0) ? -(S32)x : (S32)x;
    S32 ay = (y < 0) ? -(S32)y : (S32)y;
    S32 dz = JoystickDeadzone;
    S32 mag;
    if (ax > 32767)
        ax = 32767;
    if (ay > 32767)
        ay = 32767;
    mag = (S32)sqrtf((float)ax * (float)ax + (float)ay * (float)ay);
    if (mag <= dz)
        return 0;
    mag = ((mag - dz) * 256) / (32767 - dz);
    return Clamp32(mag, 0, 256);
}

static S32 ShiftDown(void) {
    if (CheckKey(K_SHIFT) || CheckKey(K_SHIFT_RIGHT))
        return TRUE;
    return (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
}

static S32 CtrlDown(void) {
    return CheckKey(K_CTRL) || CheckKey(K_CTRL_RIGHT);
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
    if (ptrobj->WorkFlags & SKATING)
        return FALSE;
    /* Allow FALLING while we own air — classic exclusion would drop ownership
       mid-jump and kill air control. */
    if ((ptrobj->WorkFlags & FALLING) AND !s_airborne AND !s_motionActive)
        return FALSE;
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
           OR ptrobj->GenAnim == GEN_ANIM_SAUTE_DROIT
           OR s_diving;
}

static void SyncRunFile3D(S32 wantRun) {
    S32 want;

    if (Comportement != C_NORMAL AND Comportement != C_SPORTIF)
        return;
    if (Jumping & 1023)
        return;
    if (s_airborne OR s_diving)
        return;

    want = wantRun ? C_SPORTIF : C_NORMAL;
    if ((S32)Comportement != want)
        SetComportement((U8)want);
}

static void VelFromFacing(S32 speed, S32 facing, S32 *ox, S32 *oz) {
    Rotate(0, speed, facing);
    *ox = X0;
    *oz = Z0;
}

static S32 s_dustCool = 0;

static void SpawnDust(S32 x, S32 y, S32 z, S32 beta, S32 big) {
    S32 scale = big ? 1600 : 800;
    if (s_dustCool > 0 AND !big)
        return;
    s_dustCool = big ? 8 : 6;
    InitExtraPof(x, y + 20, z, 0,
                 (128 * MUL_ANGLE),
                 Wrap4096(beta),
                 big ? 35 : 22, 28,
                 scale, scale / 4, 0, 700, 350);
    if (big) {
        InitExtraPof(x, y + 20, z, 0,
                     (128 * MUL_ANGLE) + 40,
                     Wrap4096(beta + 700),
                     30, 28,
                     scale / 2, scale / 6, 0, 600, 300);
    }
}

static void PlayWhoosh(S32 x, S32 y, S32 z) {
    HQ_3D_MixSample(0, 0x1600, 0, 1, x, y, z);
}

static S32 WalkCap(void) {
    return (CubeMode == CUBE_EXTERIEUR) ? MODERN_WALK_CAP : MODERN_WALK_CAP_IN;
}

static S32 RunCap(void) {
    return (CubeMode == CUBE_EXTERIEUR) ? MODERN_RUN_CAP : MODERN_RUN_CAP_IN;
}

static S32 AccelStep(void) {
    return (CubeMode == CUBE_EXTERIEUR) ? MODERN_ACCEL : MODERN_ACCEL_IN;
}

/* Soft ease camera yaw toward facing — pure forward only. */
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

static void UpdateLean(void) {
    S32 targetA = 0, targetG = 0;
    S32 turnLean;
    S32 walkCap = WalkCap();
    S32 runCap = RunCap();

    if (s_braking)
        targetA = -MODERN_LEAN_BRAKE;
    else if (s_speed > walkCap)
        targetA = ((s_speed - walkCap) * MODERN_LEAN_SPRINT)
                  / (runCap - walkCap + 1);

    turnLean = (s_betaVel * s_speed) / (MODERN_LEAN_TURN * 64);
    targetG = Clamp32(turnLean, -100, 100);

    /* Display-only offsets restored after ObjectDisplay. */
    s_leanAlpha += (targetA - s_leanAlpha) / 3;
    s_leanGamma += (targetG - s_leanGamma) / 3;
}

static S32 JumpVy(S32 runBoost) {
    S32 vy;
    if (CubeMode == CUBE_EXTERIEUR)
        vy = runBoost ? MODERN_JUMP_VY_RUN : MODERN_JUMP_VY;
    else
        vy = runBoost ? MODERN_JUMP_VY_RUN_IN : MODERN_JUMP_VY_IN;
    if (s_landFrames > 0 AND s_landFrames < MODERN_LAND_CHAIN_FRAMES)
        vy = (vy * MODERN_JUMP_CHAIN_MULT) >> 8;
    return vy;
}

static void StartJump(T_OBJET *ptrobj, S32 fromDive) {
    S32 runBoost;

    if (Pushing OR FlagClimbing)
        return;

    /* Custom air Y + preserved XZ momentum. Land contract: never re-arm coyote
       on land; s_landLock blocks FALLING/airborne re-entry loops. */
    runBoost = (s_speed >= (RunCap() * 3) / 4);
    s_vy = fromDive ? MODERN_DIVE_VY : JumpVy(runBoost);
    s_airborne = 1;
    s_airFrames = 0;
    s_cutJump = fromDive ? 1 : 0;
    s_coyote = 0;
    s_jumpBuf = 0;
    s_diving = fromDive ? 1 : 0;
    s_wantLandCut = 0;
    s_landLock = 0;
    if (fromDive) {
        S32 dx, dz;
        s_speed = MODERN_DIVE_SPEED;
        if (CubeMode != CUBE_EXTERIEUR)
            s_speed = (MODERN_DIVE_SPEED * MODERN_RUN_CAP_IN) / (MODERN_RUN_CAP + 1);
        VelFromFacing(s_speed, s_facing, &dx, &dz);
        s_vx = dx;
        s_vz = dz;
    }
    Jumping = DO_NORMAL_JUMP;

    if (fromDive)
        InitAnim(GEN_ANIM_ESQUIVE_AVANT, ANIM_THEN, NUM_PERSO);
    else if (ptrobj->GenAnim == GEN_ANIM_MARCHE) {
        if (ptrobj->WorkFlags & LEFT_JUMP)
            InitAnim(GEN_ANIM_SAUTE_GAUCHE, ANIM_THEN, NUM_PERSO);
        else if (ptrobj->WorkFlags & RIGHT_JUMP)
            InitAnim(GEN_ANIM_SAUTE_DROIT, ANIM_THEN, NUM_PERSO);
        else
            InitAnim(GEN_ANIM_SAUTE, ANIM_THEN, NUM_PERSO);
    } else
        InitAnim(GEN_ANIM_SAUTE, ANIM_THEN, NUM_PERSO);

    SpawnDust(ptrobj->Obj.X, ptrobj->Obj.Y, ptrobj->Obj.Z, s_facing, fromDive);
    PlayWhoosh(ptrobj->Obj.X, ptrobj->Obj.Y, ptrobj->Obj.Z);
    s_camHoldY = ptrobj->Obj.Y;
    LastJoyFlag = FALSE;
}

static void StartDive(T_OBJET *ptrobj) {
    StartJump(ptrobj, TRUE);
}

static void TryJumpAndDive(T_OBJET *ptrobj) {
    S32 jumpKey = (Input & I_ACTION_M) != 0;
    S32 jumpPressed;
    S32 diveKey = CtrlDown();
    S32 divePressed = diveKey && !s_prevDiveKey;
    S32 canJump;

    if (FlagAnimWhoSpeak) {
        s_prevJumpKey = jumpKey ? 1 : 0;
        s_prevDiveKey = diveKey ? 1 : 0;
        s_jumpBuf = 0;
        s_jumpHeld = 0;
        return;
    }

    jumpPressed = jumpKey && !s_prevJumpKey;
    s_prevJumpKey = jumpKey;
    s_prevDiveKey = diveKey;
    s_jumpHeld = jumpKey;

    if (s_jumpBuf > 0)
        s_jumpBuf--;

    if (jumpPressed) {
        if (s_airborne AND !s_diving AND s_airFrames >= MODERN_AIR_LAND_MIN_FRAMES) {
            StartDive(ptrobj);
            return;
        }
        s_jumpBuf = MODERN_JUMP_BUF_FRAMES;
    }

    if (divePressed AND !s_airborne AND s_landLock == 0
            AND s_speed >= WalkCap()) {
        StartDive(ptrobj);
        return;
    }

    canJump = ((!s_airborne AND s_landLock == 0) OR s_coyote > 0)
              AND !(ptrobj->FlagAnim == ANIM_ALL_THEN
                        OR ptrobj->FlagAnim == ANIM_FINAL)
              AND !Pushing AND !FlagClimbing
              AND !s_diving;

    if (canJump AND s_jumpBuf > 0) {
        StartJump(ptrobj, FALSE);
        s_jumpBuf = 0;
    }
}

/* Integrate horizontal speed / facing from desired move. */
static void IntegrateGround(S32 hasMove, S32 targetFacing, S32 stickMag,
                            S32 runHeld, S32 strafe) {
    S32 walkCap = WalkCap();
    S32 runCap = RunCap();
    S32 cap, targetSpeed, err, absErr, angCap, step, dx, dz;
    S32 accel = AccelStep();

    cap = runHeld ? runCap : walkCap;
    if (hasMove) {
        if (stickMag > 0)
            targetSpeed = (cap * stickMag) >> 8;
        else
            targetSpeed = cap;
    } else if (strafe)
        targetSpeed = (cap * 3) / 4;
    else
        targetSpeed = 0;

    s_braking = 0;
    if (hasMove OR strafe) {
        err = AngleDiff(s_facing, targetFacing);
        absErr = Abs32(err);

        if (!strafe AND absErr > MODERN_QUICKTURN_DEG
                AND s_speed > walkCap / 2) {
            /* Plant-and-turn: hard brake, snap when slow. */
            s_braking = 1;
            s_speed -= MODERN_BRAKE_DECEL;
            if (s_speed < 0)
                s_speed = 0;
            s_betaVel = 0;
            if (s_speed < 40) {
                s_facing = targetFacing;
                s_speed = 0;
            }
            SpawnDust(ListObjet[NUM_PERSO].Obj.X,
                      ListObjet[NUM_PERSO].Obj.Y,
                      ListObjet[NUM_PERSO].Obj.Z,
                      s_facing, 0);
        } else {
            angCap = MODERN_TURN_CAP_SLOW
                     - (s_speed * (MODERN_TURN_CAP_SLOW - MODERN_TURN_CAP_FAST)
                        / (runCap + 1));
            if (angCap < MODERN_TURN_CAP_FAST)
                angCap = MODERN_TURN_CAP_FAST;

            if (err > s_betaVel)
                s_betaVel += MODERN_TURN_ACCEL;
            else if (err < s_betaVel)
                s_betaVel -= MODERN_TURN_ACCEL;
            s_betaVel = Clamp32(s_betaVel, -angCap, angCap);

            /* Snap residual when close. */
            if (Abs32(err) <= Abs32(s_betaVel) + 2) {
                s_facing = targetFacing;
                s_betaVel = 0;
            } else {
                s_facing = Wrap4096(s_facing + s_betaVel);
            }

            if (!strafe) {
                /* Face move direction (Mario); strafe keeps s_facing. */
                ;
            } else {
                /* Strafe: move sideways, facing unchanged — restore facing. */
                s_facing = Wrap4096(targetFacing); /* caller passes s_facing */
            }
        }
    } else {
        /* Decay angular vel when idle. */
        if (s_betaVel > 0) {
            s_betaVel -= MODERN_TURN_ACCEL;
            if (s_betaVel < 0)
                s_betaVel = 0;
        } else if (s_betaVel < 0) {
            s_betaVel += MODERN_TURN_ACCEL;
            if (s_betaVel > 0)
                s_betaVel = 0;
        }
    }

    /* Soft speed cap (Odyssey): accel below, decel above / on release. */
    if (s_speed < targetSpeed) {
        s_speed += accel;
        if (s_speed > targetSpeed)
            s_speed = targetSpeed;
    } else if (s_speed > targetSpeed) {
        step = s_braking ? MODERN_BRAKE_DECEL : MODERN_DECEL;
        s_speed -= step;
        if (s_speed < targetSpeed)
            s_speed = targetSpeed;
    }

    if (strafe AND hasMove == 0) {
        /* Pure Q/E: velocity along sidestep heading. */
        VelFromFacing(s_speed, targetFacing, &dx, &dz);
    } else {
        VelFromFacing(s_speed, s_facing, &dx, &dz);
    }
    s_vx = dx;
    s_vz = dz;
}

static void IntegrateAir(S32 hasMove, S32 targetFacing, S32 stickMag) {
    S32 want, dx, dz, ax, az, err, angCap;

    if (hasMove) {
        err = AngleDiff(s_facing, targetFacing);
        angCap = MODERN_TURN_CAP_FAST;
        if (err > angCap)
            err = angCap;
        else if (err < -angCap)
            err = -angCap;
        s_facing = Wrap4096(s_facing + err / 2);
        s_betaVel = err / 2;

        want = (stickMag > 0) ? ((RunCap() * stickMag) >> 8) : WalkCap();
        VelFromFacing(want, s_facing, &dx, &dz);
        ax = dx - s_vx;
        az = dz - s_vz;
        if (ax > MODERN_AIR_ACCEL)
            ax = MODERN_AIR_ACCEL;
        else if (ax < -MODERN_AIR_ACCEL)
            ax = -MODERN_AIR_ACCEL;
        if (az > MODERN_AIR_ACCEL)
            az = MODERN_AIR_ACCEL;
        else if (az < -MODERN_AIR_ACCEL)
            az = -MODERN_AIR_ACCEL;
        s_vx += ax;
        s_vz += az;
        s_speed = (S32)sqrtf((float)s_vx * (float)s_vx
                             + (float)s_vz * (float)s_vz);
    }

    if (!s_diving AND s_jumpHeld == 0 AND s_vy > 0 AND !s_cutJump) {
        s_vy = s_vy / 2;
        s_cutJump = 1;
    }
    s_vy -= MODERN_GRAVITY;
}

/* ------------------------------------------------------------------ API */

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

S32 Modern_OwnsMotion(void) {
    return ModernEnabled AND s_motionActive AND !CinemaMode AND !FlagAnimWhoSpeak;
}

S32 Modern_OwnsAir(void) {
    return Modern_OwnsMotion() AND s_airborne;
}

S32 Modern_AnimRate(void) {
    return s_animRate > 0 ? s_animRate : 256;
}

S32 Modern_LeanAlpha(void) {
    return s_leanAlpha;
}

S32 Modern_LeanGamma(void) {
    return s_leanGamma;
}

void Modern_ApplyMotion(S32 oldx, S32 oldy, S32 oldz,
                        S32 *nx, S32 *ny, S32 *nz) {
    if (!Modern_OwnsMotion())
        return;

    /* Feed XZ from velocity. Airborne also owns Y (after classic FALLING). */
    *nx = oldx + s_vx;
    *nz = oldz + s_vz;
    if (s_airborne)
        *ny = oldy + s_vy;
    else
        (void)ny;
}

void Modern_MotionResult(S32 dx, S32 dy, S32 dz) {
    if (!Modern_OwnsMotion())
        return;

    if (s_vx != 0 AND dx == 0)
        s_vx = 0;
    if (s_vz != 0 AND dz == 0)
        s_vz = 0;

    if (s_airborne) {
        /* Floor: descending but Y blocked. Guard takeoff with air-frame count. */
        if (s_vy < 0 AND dy >= 0
                AND s_airFrames >= MODERN_AIR_LAND_MIN_FRAMES) {
            S32 fallDist = -s_vy;
            if (StartYFalling > 0)
                fallDist = StartYFalling - ListObjet[NUM_PERSO].Obj.Y;
            Modern_OnLand(fallDist > 1 ? fallDist : 1);
            ListObjet[NUM_PERSO].WorkFlags &= ~FALLING;
            StartYFalling = 0;
        } else if (s_vy > 0 AND dy <= 0 AND dy < s_vy) {
            s_vy = 0;
        }
    } else if (s_landLock == 0 AND dy < 0 AND s_coyote == 0) {
        s_coyote = MODERN_COYOTE_FRAMES;
    }

    if (s_vx OR s_vz)
        s_speed = (S32)sqrtf((float)s_vx * (float)s_vx
                             + (float)s_vz * (float)s_vz);
    else if (!s_airborne AND !s_wasMoving)
        s_speed = 0;
}

S32 Modern_OnLand(S32 fallDist) {
    T_OBJET *ptrobj;
    S32 moving;

    if (!Modern_OwnsMotion())
        return FALSE;

    /* MotionResult and ReceptionObj can both see the same landing — only
       handle once. Returning TRUE skips classic's second InitAnim. */
    if (!s_airborne AND s_landLock > 0)
        return TRUE;

    ptrobj = &ListObjet[NUM_PERSO];
    s_airborne = 0;
    s_airFrames = 0;
    s_vy = 0;
    s_diving = 0;
    Jumping = FALSE;
    s_landFrames = 1;
    s_coyote = 0; /* never re-arm coyote on land */
    s_landLock = MODERN_LAND_LOCK_FRAMES;
    s_camDip = (fallDist > 1) ? MODERN_CAM_DIP_FRAMES : 0;
    s_camHoldY = 0;

    SpawnDust(ptrobj->Obj.X, ptrobj->Obj.Y, ptrobj->Obj.Z, s_facing,
              fallDist >= 8 * SIZE_BRICK_Y);

    if (fallDist >= 8 * SIZE_BRICK_Y)
        return FALSE;

    moving = (Input & (I_UP | I_DOWN | I_LEFT | I_RIGHT)) != 0;

    if (s_speed >= WalkCap() AND moving) {
        InitAnim(GEN_ANIM_ESQUIVE_AVANT, ANIM_THEN, NUM_PERSO);
        s_wantLandCut = 1;
        return TRUE;
    }

    if (s_speed > 16 AND moving) {
        InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);
        s_wantLandCut = 1;
        return TRUE;
    }

    if (fallDist > 1) {
        InitAnim(GEN_ANIM_RECEPTION, ANIM_ALL_THEN, NUM_PERSO);
        s_wantLandCut = moving ? 1 : 0;
        return TRUE;
    }
    InitAnim(GEN_ANIM_RIEN, ANIM_REPEAT, NUM_PERSO);
    s_wantLandCut = 0;
    return TRUE;
}

void Modern_OnFootstep(S32 x, S32 y, S32 z) {
    if (!Modern_OwnsMotion())
        return;
    if (s_airborne)
        return;
    if (s_speed < MODERN_DUST_SPEED)
        return;
    SpawnDust(x, y, z, s_facing, 0);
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
        s_boomBase = s_boom;
    } else {
        s_yaw = MODERN_ISO_FORWARD;
    }
    s_synced = TRUE;
    s_forceApply = TRUE;
    s_eyeLift = 0;
    s_groundSettling = 0;
    s_prevJumpKey = 0;
    s_prevDiveKey = 0;
    s_lookIdleFrames = 0;
    s_wasMoving = 0;
    s_vx = s_vy = s_vz = 0;
    s_speed = 0;
    s_betaVel = 0;
    s_airborne = 0;
    s_diving = 0;
    s_coyote = 0;
    s_jumpBuf = 0;
    s_landFrames = 0;
    s_braking = 0;
    s_idleFrames = 0;
    s_animRate = 256;
    s_leanAlpha = s_leanGamma = 0;
    s_camLagInit = 0;
    s_camDip = 0;
    s_motionActive = 0;
    s_wantLandCut = 0;
    s_landLock = 0;
    s_airFrames = 0;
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
    s_prevDiveKey = 1;
    s_jumpBuf = 0;
    s_jumpHeld = 0;
    s_motionActive = 0;
    s_airborne = 0;
    s_airFrames = 0;
    s_vy = 0;
    s_diving = 0;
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
            s_boomBase -= wy * FOLLOW_CAM_ZOOM_STEP * MOUSE_CAM_ZOOM_MULT;
            if (s_boomBase < FOLLOW_CAM_DIST_MIN)
                s_boomBase = FOLLOW_CAM_DIST_MIN;
            if (s_boomBase > FOLLOW_CAM_DIST_MAX)
                s_boomBase = FOLLOW_CAM_DIST_MAX;
            s_boom = s_boomBase;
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

static S32 EaseToward(S32 cur, S32 target, S32 div, S32 minStep) {
    S32 d, step;

    if (div < 1)
        div = 1;
    d = target - cur;
    if (d == 0)
        return cur;
    step = d / div;
    if (step == 0 OR(step > 0 AND step < minStep) OR(step < 0 AND step > -minStep))
        step = (d > 0) ? minStep : -minStep;
    if ((d > 0 AND step > d) OR(d < 0 AND step < d))
        return target;
    return cur + step;
}

void Modern_ApplyCamera(void) {
    T_OBJ_3D *hero;
    S32 dirty;
    S32 tx, ty, tz;
    S32 boomTarget;
    S32 boomExtra;
    S32 viewY;
    S32 dipPitch;
    S32 inAir;
    S32 ySettling;
    S32 boomSettling;

    if (!Modern_Active())
        return;
    if (CubeMode != CUBE_EXTERIEUR)
        return;
    EnsureSynced();

    hero = &ListObjet[NumObjFollow].Obj;

    if (!s_camLagInit) {
        s_camLagX = hero->X;
        s_camLagY = hero->Y;
        s_camLagZ = hero->Z;
        s_camLagInit = 1;
    }

    s_camLagX = EaseToward(s_camLagX, hero->X,
                           MODERN_CAM_XZ_EASE, MODERN_CAM_XZ_MIN_STEP);
    s_camLagZ = EaseToward(s_camLagZ, hero->Z,
                           MODERN_CAM_XZ_EASE, MODERN_CAM_XZ_MIN_STEP);

    inAir = s_airborne OR(Jumping & 1023)
            OR(ListObjet[NUM_PERSO].WorkFlags & FALLING);
    if (inAir) {
        if (s_camHoldY == 0)
            s_camHoldY = hero->Y;
        s_camLagY = s_camHoldY;
    } else {
        s_camHoldY = 0;
        s_camLagY = EaseToward(s_camLagY, hero->Y,
                               MODERN_CAM_Y_EASE, MODERN_CAM_Y_MIN_STEP);
    }
    ySettling = (!inAir AND s_camLagY != hero->Y)
                OR(s_camLagX != hero->X) OR(s_camLagZ != hero->Z);

    /* Sprint boom — ease so zoom doesn't hitch every speed change. */
    boomExtra = (s_speed * MODERN_BOOM_SPRINT) / (RunCap() + 1);
    boomTarget = s_boomBase + boomExtra;
    s_boom = EaseToward(s_boom, boomTarget, MODERN_BOOM_EASE, MODERN_BOOM_MIN_STEP);
    boomSettling = (s_boom != boomTarget);

    /* Landing dip. */
    dipPitch = 0;
    if (s_camDip > 0) {
        dipPitch = (s_camDip * 12) / MODERN_CAM_DIP_FRAMES;
        s_camDip--;
        s_forceApply = TRUE;
    }

    dirty = s_forceApply
            OR hero->X != s_prevHX OR hero->Y != s_prevHY OR hero->Z != s_prevHZ
            OR s_yaw != s_prevYaw OR s_pitch != s_prevPitch OR s_boom != s_prevBoom
            OR s_groundSettling OR s_camDip > 0 OR ySettling OR boomSettling;
    if (!dirty)
        return;
    s_forceApply = FALSE;

    tx = s_camLagX;
    ty = s_camLagY;
    tz = s_camLagZ;
    viewY = ty;

    Rotate(0, DISTANCE_VISEE / 2, s_yaw);
    VueOffsetX = tx + X0;
    VueOffsetY = viewY;
    VueOffsetZ = tz + Z0;
    StartXCube = VueOffsetX / SIZE_BRICK_XZ;
    StartYCube = VueOffsetY / SIZE_BRICK_Y;
    StartZCube = VueOffsetZ / SIZE_BRICK_XZ;

    AlphaCam = s_pitch + dipPitch;
    BetaCam = Wrap4096(2048 - s_yaw);
    GammaCam = DEFAULT_GAMMA_CAM;
    VueDistance = s_boom;
    AddBetaCam = Wrap4096(s_yaw - hero->Beta);
    FollowCamBaseDist = s_boomBase;

    CameraCenter(3);
    Modern_GroundClear(hero);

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
    S32 stickMag;
    S32 runHeld;
    S32 strafe;
    float deg;

    if (!CanOwn(ptrobj)) {
        /* Keep Space edge latched while we can't own (dialogue just ended
           with Space still held, cinema, etc.). */
        s_prevJumpKey = ((Input & I_ACTION_M) != 0) ? 1 : 0;
        s_jumpBuf = 0;
        s_motionActive = 0;
        s_wasOwnable = 0;
        return FALSE;
    }
    if (!s_wasOwnable) {
        /* First owned frame after a modal — never edge-jump on the same
           Space the player used to skip dialogue. */
        s_prevJumpKey = ((Input & I_ACTION_M) != 0) ? 1 : 0;
        s_jumpBuf = 0;
        s_wasOwnable = 1;
    }
    EnsureSynced();
    s_motionActive = 1;

    if (s_coyote > 0)
        s_coyote--;
    if (s_landLock > 0)
        s_landLock--;
    if (s_landFrames > 0 AND s_landFrames < 100000)
        s_landFrames++;
    if (s_dustCool > 0)
        s_dustCool--;
    if (s_airborne AND s_airFrames < 100000)
        s_airFrames++;

    TryJumpAndDive(ptrobj);

    if (!s_airborne
            AND(ptrobj->FlagAnim == ANIM_ALL_THEN OR ptrobj->FlagAnim == ANIM_FINAL)) {
        if ((ptrobj->GenAnim == GEN_ANIM_RECEPTION
                 OR ptrobj->GenAnim == GEN_ANIM_ESQUIVE_AVANT)
                AND(Input & (I_UP | I_DOWN | I_LEFT | I_RIGHT))
                    AND s_wantLandCut) {
            InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);
            s_wantLandCut = 0;
        }
        LastJoyFlag = FALSE;
        UpdateLean();
        return TRUE;
    }

    attacking = (Input & I_THROW) != 0;
    if (attacking AND(PtrComportement->Flags & CF_WEAPON) AND !s_airborne) {
        LastJoyFlag = TRUE;
        UpdateLean();
        return TRUE;
    }

    strafeL = CheckKey(K_Q) ? 1 : 0;
    strafeR = CheckKey(K_E) ? 1 : 0;
    if (strafeL && strafeR) {
        strafeL = 0;
        strafeR = 0;
    }
    strafe = (strafeL OR strafeR) AND !s_airborne;

    keyDeg = CamRel_KeyboardDegrees(Input & (I_UP | I_DOWN | I_LEFT | I_RIGHT));
    fromStick = StickPastDeadzone(&lx, &ly);
    stickMag = 0;
    hasCamMove = 0;
    deg = 0.0f;
    if (keyDeg >= 0) {
        deg = (float)keyDeg;
        fromStick = FALSE;
        hasCamMove = 1;
        stickMag = 256;
    } else if (fromStick) {
        deg = atan2f((float)-ly, (float)lx) * (180.0f / (float)M_PI);
        hasCamMove = 1;
        stickMag = StickMag256(lx, ly);
    }

    moveYaw = (CubeMode == CUBE_EXTERIEUR) ? s_yaw : MODERN_ISO_FORWARD;
    runHeld = ShiftDown() OR(s_speed > (WalkCap() + RunCap()) / 2);

    if (!s_airborne)
        SyncRunFile3D(ShiftDown() OR s_speed >= (WalkCap() * 5) / 4);

    if (s_airborne) {
        if (hasCamMove)
            IntegrateAir(1, CamRel_TargetBeta(moveYaw, deg), stickMag);
        else
            IntegrateAir(0, s_facing, 0);
        ptrobj->Obj.Beta = s_facing;
        if (!InJumpAnim(ptrobj) AND ptrobj->GenAnim != GEN_ANIM_TOMBE
                AND ptrobj->GenAnim != GEN_ANIM_ESQUIVE_AVANT)
            InitAnim(GEN_ANIM_TOMBE, ANIM_TEMPO, NUM_PERSO);
        s_animRate = 256;
        UpdateLean();
        LastJoyFlag = TRUE;
        return TRUE;
    }

    if (hasCamMove) {
        target = CamRel_TargetBeta(moveYaw, deg);
        IntegrateGround(1, target, stickMag, runHeld, 0);
        ptrobj->Obj.Beta = s_facing;

        if (Pushing)
            InitAnim(GEN_ANIM_POUSSE, ANIM_TEMPO, NUM_PERSO);
        else if (Input & I_ESQUIVE) {
            if (ptrobj->FlagAnim != ANIM_ALL_THEN)
                InitAnim(GEN_ANIM_ESQUIVE_AVANT, ANIM_ALL_THEN, NUM_PERSO);
        } else
            InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);

        /* Match stride cadence to speed (256 = walk baseline). */
        s_animRate = 180 + (s_speed * 100) / (RunCap() + 1);
        if (s_animRate < 160)
            s_animRate = 160;
        if (s_animRate > 320)
            s_animRate = 320;

        pureForward = !fromStick && keyDeg == 90;
        LakituAssist(pureForward);
        s_wasMoving = 1;
        s_idleFrames = 0;
        UpdateLean();
        LastJoyFlag = TRUE;
        return TRUE;
    }

    if (strafe) {
        target = strafeL ? Wrap4096(s_facing + 1024)
                         : Wrap4096(s_facing - 1024);
        /* Keep facing; move sideways. */
        {
            S32 savedFacing = s_facing;
            IntegrateGround(0, target, 256, runHeld, 1);
            s_facing = savedFacing;
            VelFromFacing(s_speed, target, &s_vx, &s_vz);
        }
        ptrobj->Obj.Beta = s_facing;
        if (Pushing)
            InitAnim(GEN_ANIM_POUSSE, ANIM_TEMPO, NUM_PERSO);
        else
            InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);
        s_animRate = 200;
        s_wasMoving = 1;
        s_idleFrames = 0;
        UpdateLean();
        LastJoyFlag = TRUE;
        return TRUE;
    }

    /* Idle — decelerate to stop, ease lean out. */
    IntegrateGround(0, s_facing, 0, 0, 0);
    ptrobj->Obj.Beta = s_facing;
    s_animRate = 256;

    if (s_speed < 8) {
        s_speed = 0;
        s_vx = s_vz = 0;
        if (s_wasMoving
                OR ptrobj->GenAnim == GEN_ANIM_MARCHE
                OR ptrobj->GenAnim == GEN_ANIM_RECULE
                OR ptrobj->GenAnim == GEN_ANIM_GAUCHE
                OR ptrobj->GenAnim == GEN_ANIM_DROITE
                OR ptrobj->GenAnim == GEN_ANIM_ESQUIVE_AVANT) {
            InitAnim(GEN_ANIM_RIEN, ANIM_REPEAT, NUM_PERSO);
        }
        s_wasMoving = 0;
        s_idleFrames++;
        /* Idle flourish — look around. */
        if (s_idleFrames == MODERN_IDLE_FLOURISH) {
            InitAnim(GEN_ANIM_GAUCHE, ANIM_THEN, NUM_PERSO);
            s_idleFrames = 0;
        }
    } else {
        InitAnim(GEN_ANIM_MARCHE, ANIM_REPEAT, NUM_PERSO);
        s_wasMoving = 1;
        s_idleFrames = 0;
    }

    UpdateLean();
    LastJoyFlag = FALSE;
    return TRUE;
}
