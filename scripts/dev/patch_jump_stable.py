#!/usr/bin/env python3
"""Stabilize jumps: classic SAUTE Y, no sample-0 whoosh, no false MotionResult lands.
Keep grounded XZ momentum, camera lag, and display lean."""
from pathlib import Path

p = Path("SOURCES/MODERN.CPP")
t = p.read_text()


def rep(old, new, label):
    global t
    if old not in t:
        raise SystemExit("missing: " + label)
    t = t.replace(old, new)


rep(
    """static void SpawnDust(S32 x, S32 y, S32 z, S32 beta, S32 big) {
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
""",
    """static void SpawnDust(S32 x, S32 y, S32 z, S32 beta, S32 big) {
    /* Disabled: InitExtraPof from loco still soft-locks / glitches jumps. */
    (void)x;
    (void)y;
    (void)z;
    (void)beta;
    (void)big;
}

static void PlayWhoosh(S32 x, S32 y, S32 z) {
    /* Never HQ_3D_MixSample(0,...) — sample 0 is the magic-ball / throw SFX. */
    (void)x;
    (void)y;
    (void)z;
}
""",
    "dust/whoosh",
)

# Replace JumpVy through TryJumpAndDive
start = t.find("static S32 JumpVy(S32 runBoost) {")
end = t.find("/* Integrate horizontal speed / facing from desired move. */")
if start < 0 or end < 0:
    raise SystemExit("jump markers missing")

t = (
    t[:start]
    + r"""static void StartJump(T_OBJET *ptrobj, S32 fromDive) {
    if (Pushing OR FlagClimbing)
        return;

    /* Classic SAUTE owns Y (ANIM_MASTER_GRAVITY / ReceptionObj). Custom vy
       + MotionResult floor detect false-landed mid-arc into RIEN idle loops.
       Clear XZ so SAUTE root-motion is not doubled by leftover velocity. */
    (void)fromDive;
    s_airborne = 0;
    s_airFrames = 0;
    s_vy = 0;
    s_cutJump = 0;
    s_coyote = 0;
    s_jumpBuf = 0;
    s_diving = 0;
    s_wantLandCut = 0;
    s_landLock = 0;
    s_vx = 0;
    s_vz = 0;
    s_speed = 0;
    s_betaVel = 0;
    Jumping = DO_NORMAL_JUMP;

    if (ptrobj->GenAnim == GEN_ANIM_MARCHE) {
        if (ptrobj->WorkFlags & LEFT_JUMP) {
            Jumping = DO_LEFT_JUMP;
            InitAnim(GEN_ANIM_SAUTE_GAUCHE, ANIM_THEN, NUM_PERSO);
        } else if (ptrobj->WorkFlags & RIGHT_JUMP) {
            Jumping = DO_RIGHT_JUMP;
            InitAnim(GEN_ANIM_SAUTE_DROIT, ANIM_THEN, NUM_PERSO);
        } else {
            Jumping = DO_NORMAL_JUMP;
            InitAnim(GEN_ANIM_SAUTE, ANIM_THEN, NUM_PERSO);
        }
    } else {
        Jumping = DO_NORMAL_JUMP;
        InitAnim(GEN_ANIM_SAUTE, ANIM_THEN, NUM_PERSO);
    }

    s_camHoldY = ptrobj->Obj.Y;
    LastJoyFlag = FALSE;
}

static void StartDive(T_OBJET *ptrobj) {
    /* Dive deferred until custom air Y is trustworthy — same as jump. */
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

    if (jumpPressed)
        s_jumpBuf = MODERN_JUMP_BUF_FRAMES;

    (void)divePressed; /* no custom dive while SAUTE owns air */

    canJump = (((!(ptrobj->WorkFlags & FALLING) AND !(Jumping & 1023))
                OR s_coyote > 0)
               AND s_landLock == 0
               AND !(ptrobj->FlagAnim == ANIM_ALL_THEN
                         OR ptrobj->FlagAnim == ANIM_FINAL)
               AND !Pushing AND !FlagClimbing);

    if (canJump AND s_jumpBuf > 0) {
        StartJump(ptrobj, FALSE);
        s_jumpBuf = 0;
    }
}

"""
    + t[end:]
)

# Wrap IntegrateAir in #if 0 again if still active
if "#if 0" not in t[t.find("static void IntegrateAir") - 20 : t.find("static void IntegrateAir") + 5]:
    t = t.replace(
        "static void IntegrateAir(S32 hasMove, S32 targetFacing, S32 stickMag) {",
        "#if 0 /* custom air off — classic SAUTE owns vertical */\n"
        "static void IntegrateAir(S32 hasMove, S32 targetFacing, S32 stickMag) {",
    )
    t = t.replace(
        "    s_vy -= MODERN_GRAVITY;\n}\n\n/* ------------------------------------------------------------------ API */",
        "    s_vy -= MODERN_GRAVITY;\n}\n#endif\n\n/* ------------------------------------------------------------------ API */",
    )

start = t.find("S32 Modern_OwnsAir(void) {")
end = t.find("void Modern_OnFootstep(S32 x, S32 y, S32 z) {")
if start < 0 or end < 0:
    raise SystemExit("api markers missing")

t = (
    t[:start]
    + r"""S32 Modern_OwnsAir(void) {
    /* Classic SAUTE / FALLING own Y. */
    return FALSE;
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

    /* Grounded XZ only. Skip during jump/fall so classic landing stays intact. */
    (void)oldy;
    (void)ny;
    if ((ListObjet[NUM_PERSO].WorkFlags & FALLING) OR(Jumping & 1023))
        return;

    *nx = oldx + s_vx;
    *nz = oldz + s_vz;
}

void Modern_MotionResult(S32 dx, S32 dy, S32 dz) {
    if (!Modern_OwnsMotion())
        return;

    (void)dz;

    if (s_vx != 0 AND dx == 0)
        s_vx = 0;
    if (s_vz != 0 AND dz == 0)
        s_vz = 0;

    if (!(ListObjet[NUM_PERSO].WorkFlags & FALLING) AND !(Jumping & 1023)
            AND s_landLock == 0) {
        if (dy < 0 AND s_coyote == 0)
            s_coyote = MODERN_COYOTE_FRAMES;
    }

    if (s_vx OR s_vz)
        s_speed = (S32)sqrtf((float)s_vx * (float)s_vx
                             + (float)s_vz * (float)s_vz);
    else if (!s_wasMoving)
        s_speed = 0;
}

S32 Modern_OnLand(S32 fallDist) {
    if (!Modern_OwnsMotion())
        return FALSE;

    /* Classic ReceptionObj owns land anims. Only reset modern state. */
    s_airborne = 0;
    s_airFrames = 0;
    s_vy = 0;
    s_diving = 0;
    Jumping = FALSE;
    s_landFrames = 1;
    s_coyote = 0;
    s_landLock = MODERN_LAND_LOCK_FRAMES;
    s_camDip = (fallDist > 1) ? MODERN_CAM_DIP_FRAMES : 0;
    s_camHoldY = 0;
    s_wantLandCut = (Input & (I_UP | I_DOWN | I_LEFT | I_RIGHT)) ? 1 : 0;
    s_vx = 0;
    s_vz = 0;
    s_speed = 0;
    return FALSE;
}

"""
    + t[end:]
)

# UpdatePlayer: replace airborne IntegrateAir path with classic jump hold
start = t.find("    if (s_coyote > 0)\n        s_coyote--;")
end = t.find("    if (hasCamMove) {\n        target = CamRel_TargetBeta(moveYaw, deg);")
if start < 0 or end < 0:
    raise SystemExit("UpdatePlayer markers missing")

t = (
    t[:start]
    + r"""    if (s_coyote > 0)
        s_coyote--;
    if (s_landLock > 0)
        s_landLock--;
    if (s_landFrames > 0 AND s_landFrames < 100000)
        s_landFrames++;
    if (s_dustCool > 0)
        s_dustCool--;

    TryJumpAndDive(ptrobj);

    /* Classic jump / fall: do not overwrite anims or feed XZ velocity. */
    if (InJumpAnim(ptrobj) OR(ptrobj->WorkFlags & FALLING)) {
        LastJoyFlag = FALSE;
        UpdateLean();
        return TRUE;
    }

    if (ptrobj->FlagAnim == ANIM_ALL_THEN OR ptrobj->FlagAnim == ANIM_FINAL) {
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
    if (attacking AND(PtrComportement->Flags & CF_WEAPON)) {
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
    strafe = (strafeL OR strafeR);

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

    SyncRunFile3D(ShiftDown() OR s_speed >= (WalkCap() * 5) / 4);

"""
    + t[end:]
)

# Camera inAir should use Jumping/FALLING not s_airborne primarily (already OR'd)
p.write_text(t)
print("OK", t.count("\n") + 1)
assert "HQ_3D_MixSample(0" not in t
assert "return Modern_OwnsMotion() AND s_airborne" not in t
assert "Classic SAUTE owns Y" in t
print("sanity ok")
