#!/usr/bin/env python3
# One-shot patch: Odyssey Phase 3/4/5 onto current MODERN.CPP
from pathlib import Path

p = Path("SOURCES/MODERN.CPP")
t = p.read_text()


def must_replace(src, old, new, label):
    if old not in src:
        raise SystemExit("missing block: " + label)
    return src.replace(old, new)


t = must_replace(
    t,
    "static S32 s_wantLandCut = 0; /* land into run / roll-out */\n\n/* Tunables",
    "static S32 s_wantLandCut = 0; /* land into run / roll-out */\n"
    "static S32 s_landLock = 0;    /* frames after land: block coyote re-entry */\n"
    "static S32 s_airFrames = 0;   /* frames airborne (guards false early land) */\n\n/* Tunables",
    "state vars",
)

t = must_replace(
    t,
    "/* Outdoor cam: lock XZ to the hero (classic FollowCam). Integer lag on the\n"
    "   target used to freeze mid-catch-up when the hero stopped (dirty check only\n"
    "   watched hero pos) — that read as stuttery \"catching up\". Soften Y and boom\n"
    "   with min-step eases instead. */\n"
    "#ifndef MODERN_CAM_Y_EASE\n"
    "#define MODERN_CAM_Y_EASE 3\n"
    "#endif\n"
    "#ifndef MODERN_CAM_Y_MIN_STEP\n"
    "#define MODERN_CAM_Y_MIN_STEP 4\n"
    "#endif\n",
    "/* Outdoor cam: soft XZ lag (min-step ease + dirty while settling). */\n"
    "#ifndef MODERN_CAM_XZ_EASE\n"
    "#define MODERN_CAM_XZ_EASE 6\n"
    "#endif\n"
    "#ifndef MODERN_CAM_XZ_MIN_STEP\n"
    "#define MODERN_CAM_XZ_MIN_STEP 2\n"
    "#endif\n"
    "#ifndef MODERN_CAM_Y_EASE\n"
    "#define MODERN_CAM_Y_EASE 3\n"
    "#endif\n"
    "#ifndef MODERN_CAM_Y_MIN_STEP\n"
    "#define MODERN_CAM_Y_MIN_STEP 4\n"
    "#endif\n"
    "#ifndef MODERN_LAND_LOCK_FRAMES\n"
    "#define MODERN_LAND_LOCK_FRAMES 10\n"
    "#endif\n"
    "#ifndef MODERN_AIR_LAND_MIN_FRAMES\n"
    "#define MODERN_AIR_LAND_MIN_FRAMES 4\n"
    "#endif\n"
    "#ifndef MODERN_JUMP_VY_IN\n"
    "#define MODERN_JUMP_VY_IN 95\n"
    "#endif\n"
    "#ifndef MODERN_JUMP_VY_RUN_IN\n"
    "#define MODERN_JUMP_VY_RUN_IN 115\n"
    "#endif\n",
    "cam defines",
)

t = must_replace(
    t,
    "static void SpawnDust(S32 x, S32 y, S32 z, S32 beta, S32 big) {\n"
    "    /* Dust POF spawn stays off — InitExtraPof from the loco tick was a\n"
    "       soft-lock / crash suspect and isn't needed for feel tuning. */\n"
    "    (void)x;\n"
    "    (void)y;\n"
    "    (void)z;\n"
    "    (void)beta;\n"
    "    (void)big;\n"
    "}\n"
    "\n"
    "static void PlayWhoosh(S32 x, S32 y, S32 z) {\n"
    "    (void)x;\n"
    "    (void)y;\n"
    "    (void)z;\n"
    "}\n",
    "static void SpawnDust(S32 x, S32 y, S32 z, S32 beta, S32 big) {\n"
    "    S32 scale = big ? 1600 : 800;\n"
    "    if (s_dustCool > 0 AND !big)\n"
    "        return;\n"
    "    s_dustCool = big ? 8 : 6;\n"
    "    InitExtraPof(x, y + 20, z, 0,\n"
    "                 (128 * MUL_ANGLE),\n"
    "                 Wrap4096(beta),\n"
    "                 big ? 35 : 22, 28,\n"
    "                 scale, scale / 4, 0, 700, 350);\n"
    "    if (big) {\n"
    "        InitExtraPof(x, y + 20, z, 0,\n"
    "                     (128 * MUL_ANGLE) + 40,\n"
    "                     Wrap4096(beta + 700),\n"
    "                     30, 28,\n"
    "                     scale / 2, scale / 6, 0, 600, 300);\n"
    "    }\n"
    "}\n"
    "\n"
    "static void PlayWhoosh(S32 x, S32 y, S32 z) {\n"
    "    HQ_3D_MixSample(0, 0x1600, 0, 1, x, y, z);\n"
    "}\n",
    "dust/whoosh",
)

t = must_replace(
    t,
    "static void UpdateLean(void) {\n"
    "    /* Display lean deferred — keep Obj.Alpha/Gamma at classic 0 until the\n"
    "       feel pass is solid (Patch_Alpha is strict about hero Alpha). */\n"
    "    s_leanAlpha = 0;\n"
    "    s_leanGamma = 0;\n"
    "}\n",
    "static void UpdateLean(void) {\n"
    "    S32 targetA = 0, targetG = 0;\n"
    "    S32 turnLean;\n"
    "    S32 walkCap = WalkCap();\n"
    "    S32 runCap = RunCap();\n"
    "\n"
    "    if (s_braking)\n"
    "        targetA = -MODERN_LEAN_BRAKE;\n"
    "    else if (s_speed > walkCap)\n"
    "        targetA = ((s_speed - walkCap) * MODERN_LEAN_SPRINT)\n"
    "                  / (runCap - walkCap + 1);\n"
    "\n"
    "    turnLean = (s_betaVel * s_speed) / (MODERN_LEAN_TURN * 64);\n"
    "    targetG = Clamp32(turnLean, -100, 100);\n"
    "\n"
    "    /* Display-only offsets restored after ObjectDisplay. */\n"
    "    s_leanAlpha += (targetA - s_leanAlpha) / 3;\n"
    "    s_leanGamma += (targetG - s_leanGamma) / 3;\n"
    "}\n",
    "lean",
)

# Replace from StartJump through end of TryJumpAndDive by markers
start = t.find("static void StartJump(T_OBJET *ptrobj, S32 fromDive) {")
end = t.find("/* Integrate horizontal speed / facing from desired move. */")
if start < 0 or end < 0:
    raise SystemExit("StartJump/Integrate markers missing")

jump_block = r'''static S32 JumpVy(S32 runBoost) {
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

'''
t = t[:start] + jump_block + t[end:]

# Enable IntegrateAir
t = t.replace(
    "#if 0 /* Custom air integrator — re-enable with Modern_OwnsAir() */\nstatic void IntegrateAir",
    "static void IntegrateAir",
)
t = t.replace(
    "    s_vy -= MODERN_GRAVITY;\n}\n#endif\n\n/* ------------------------------------------------------------------ API */",
    "    s_vy -= MODERN_GRAVITY;\n}\n\n/* ------------------------------------------------------------------ API */",
)

start = t.find("S32 Modern_OwnsAir(void) {")
end = t.find("void Modern_OnFootstep(S32 x, S32 y, S32 z) {")
if start < 0 or end < 0:
    raise SystemExit("OwnsAir/OnFootstep markers missing")

api_block = r'''S32 Modern_OwnsAir(void) {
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

'''
t = t[:start] + api_block + t[end:]

t = must_replace(
    t,
    "    s_motionActive = 0;\n"
    "    s_wantLandCut = 0;\n"
    "    s_wasOwnable = 0;\n"
    "    s_lookRelative = 0;\n"
    "}\n",
    "    s_motionActive = 0;\n"
    "    s_wantLandCut = 0;\n"
    "    s_landLock = 0;\n"
    "    s_airFrames = 0;\n"
    "    s_wasOwnable = 0;\n"
    "    s_lookRelative = 0;\n"
    "}\n",
    "sync reset",
)

t = must_replace(
    t,
    "    s_jumpBuf = 0;\n"
    "    s_jumpHeld = 0;\n"
    "    s_motionActive = 0;\n"
    "    s_wasOwnable = 0;\n"
    "}\n",
    "    s_jumpBuf = 0;\n"
    "    s_jumpHeld = 0;\n"
    "    s_motionActive = 0;\n"
    "    s_airborne = 0;\n"
    "    s_airFrames = 0;\n"
    "    s_vy = 0;\n"
    "    s_diving = 0;\n"
    "    s_wasOwnable = 0;\n"
    "}\n",
    "dialogue begin",
)

t = must_replace(
    t,
    "    /* Lock XZ to the hero — same contract as UpdateFollowCameraExt. */\n"
    "    if (!s_camLagInit) {\n"
    "        s_camLagX = hero->X;\n"
    "        s_camLagY = hero->Y;\n"
    "        s_camLagZ = hero->Z;\n"
    "        s_camLagInit = 1;\n"
    "    }\n"
    "    s_camLagX = hero->X;\n"
    "    s_camLagZ = hero->Z;\n"
    "\n"
    "    /* Jump/fall Y-hold (use classic Jumping/FALLING — s_airborne stays off). */\n"
    "    inAir = (Jumping & 1023) OR(ListObjet[NUM_PERSO].WorkFlags & FALLING);\n"
    "    if (inAir) {\n"
    "        if (s_camHoldY == 0)\n"
    "            s_camHoldY = hero->Y;\n"
    "        s_camLagY = s_camHoldY;\n"
    "    } else {\n"
    "        s_camHoldY = 0;\n"
    "        s_camLagY = EaseToward(s_camLagY, hero->Y,\n"
    "                               MODERN_CAM_Y_EASE, MODERN_CAM_Y_MIN_STEP);\n"
    "    }\n"
    "    ySettling = (!inAir AND s_camLagY != hero->Y);\n",
    "    if (!s_camLagInit) {\n"
    "        s_camLagX = hero->X;\n"
    "        s_camLagY = hero->Y;\n"
    "        s_camLagZ = hero->Z;\n"
    "        s_camLagInit = 1;\n"
    "    }\n"
    "\n"
    "    s_camLagX = EaseToward(s_camLagX, hero->X,\n"
    "                           MODERN_CAM_XZ_EASE, MODERN_CAM_XZ_MIN_STEP);\n"
    "    s_camLagZ = EaseToward(s_camLagZ, hero->Z,\n"
    "                           MODERN_CAM_XZ_EASE, MODERN_CAM_XZ_MIN_STEP);\n"
    "\n"
    "    inAir = s_airborne OR(Jumping & 1023)\n"
    "            OR(ListObjet[NUM_PERSO].WorkFlags & FALLING);\n"
    "    if (inAir) {\n"
    "        if (s_camHoldY == 0)\n"
    "            s_camHoldY = hero->Y;\n"
    "        s_camLagY = s_camHoldY;\n"
    "    } else {\n"
    "        s_camHoldY = 0;\n"
    "        s_camLagY = EaseToward(s_camLagY, hero->Y,\n"
    "                               MODERN_CAM_Y_EASE, MODERN_CAM_Y_MIN_STEP);\n"
    "    }\n"
    "    ySettling = (!inAir AND s_camLagY != hero->Y)\n"
    "                OR(s_camLagX != hero->X) OR(s_camLagZ != hero->Z);\n",
    "apply camera lag",
)

# UpdatePlayer body from coyote tick through hasCamMove
start = t.find("    if (s_coyote > 0)\n        s_coyote--;")
end = t.find("    if (hasCamMove) {\n        target = CamRel_TargetBeta(moveYaw, deg);")
if start < 0 or end < 0:
    raise SystemExit("UpdatePlayer markers missing")

player_mid = r'''    if (s_coyote > 0)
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

'''
t = t[:start] + player_mid + t[end:]

p.write_text(t)
print("OK", p, "lines", t.count("\n") + 1)
for s in ("s_landLock", "IntegrateAir", "MODERN_CAM_XZ_EASE", "JumpVy", "StartDive"):
    assert s in t, s
print("sanity ok")
