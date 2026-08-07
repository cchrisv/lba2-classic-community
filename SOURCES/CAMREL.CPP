#include "CAMREL.H"

#include <math.h>

/* P2 camera-relative locomotion. See CAMREL.H and PORT_PLAN §5.2.
   The angle helpers below are pure and host-tested; the ownership/drive
   path that follows needs the live engine and is excluded from that build. */

S32 CamRelEnabled = FALSE;

/* Hero turn feel: match the tight ManualCamera orbit lerp (divisor 2) so the
   body keeps up with a camera the player is also orbiting. Tunable later; not
   derived from anything measured yet. */
#ifndef CAMREL_ROT_DIVISOR
#define CAMREL_ROT_DIVISOR 2
#endif
#ifndef CAMREL_ROT_MIN_STEP
#define CAMREL_ROT_MIN_STEP 3
#endif
#ifndef CAMREL_ROT_THRESHOLD
#define CAMREL_ROT_THRESHOLD 10
#endif

S32 CamRel_CameraForward(S32 betaCam) {
    return (2048 - (betaCam & 4095)) & 4095;
}

S32 CamRel_ViewForward(S32 betaCam, S32 isIso) {
    if (isIso)
        return CAMREL_ISO_SCREEN_UP;
    return CamRel_CameraForward(betaCam);
}

S32 CamRel_StickDegreesToOffset(float deg) {
    /* Screen-up (90°) → offset 0.
       Engine ground truth: ManualRealAngle maps I_LEFT → +Beta and I_RIGHT →
       −Beta (OBJECT.CPP). The digitiser maps stick-left → I_LEFT. So stick-left
       must add +1024 to camera-forward and stick-right −1024:
           offset = (deg - 90) * 4096/360
       (The first draft had the sign flipped and the host tests rubber-stamped
       it; the convention is pinned against I_LEFT/I_RIGHT now.) */
    float wrapped = deg;
    while (wrapped < 0.0f)
        wrapped += 360.0f;
    while (wrapped >= 360.0f)
        wrapped -= 360.0f;

    S32 units = (S32)lroundf((wrapped - 90.0f) * (4096.0f / 360.0f));
    return units & 4095;
}

S32 CamRel_TargetBeta(S32 camForward, float stickDeg) {
    return (camForward + CamRel_StickDegreesToOffset(stickDeg)) & 4095;
}

S32 CamRel_KeyboardDegrees(U32 joyBits) {
    /* joyBits is Input & (I_UP|I_DOWN|I_LEFT|I_RIGHT). Opposing axes cancel. */
    S32 up = (joyBits & 1) != 0;      /* I_UP */
    S32 down = (joyBits & 2) != 0;    /* I_DOWN */
    S32 left = (joyBits & 4) != 0;    /* I_LEFT */
    S32 right = (joyBits & 8) != 0;   /* I_RIGHT */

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
    return 0; /* right */
}

S32 CamRel_LerpBeta(S32 current, S32 target, S32 divisor, S32 minStep,
                    S32 threshold) {
    S32 cur = current & 4095;
    S32 tgt = target & 4095;
    S32 diff = tgt - cur;

    if (diff > 2048)
        diff -= 4096;
    if (diff < -2048)
        diff += 4096;

    if (diff <= threshold && diff >= -threshold)
        return tgt;

    if (divisor < 1)
        divisor = 1;
    if (minStep < 1)
        minStep = 1;

    S32 step = diff / divisor;
    if (step >= 0 && step < minStep)
        step = (diff > 0) ? minStep : -minStep;
    else if (step < 0 && step > -minStep)
        step = -minStep;

    return (cur + step) & 4095;
}

#ifndef LBA2_CAMREL_TEST

#include "C_EXTERN.H"
#include "JOYSTICK.H"
#include "INPUT.H"
#include "OBJECT.H"
#include "KBM.H"

#include "3DEXT/VAR_EXT.H"

/* Euclidean deadzone — same predicate as ApplyStickDirection (JOYSTICK.CPP).
   A Chebyshev test here opened a diagonal band where ownership blocked the
   digitiser but TryDrive refused to drive, leaving the stick dead. */
static S32 StickPastDeadzone(S16 *outX, S16 *outY) {
    S16 x = 0, y = 0;
    S32 ax, ay, mag2, dz;

    JoystickGetLeftStick(&x, &y);
    *outX = x;
    *outY = y;

    ax = (x < 0) ? -(S32)x : (S32)x;
    ay = (y < 0) ? -(S32)y : (S32)y;
    if (ax > 32767)
        ax = 32767;
    if (ay > 32767)
        ay = 32767;
    mag2 = ax * ax + ay * ay;
    dz = JoystickDeadzone;
    /* ApplyStickDirection rejects mag2 < dz², so equality is live there.
       Match that edge exactly. */
    return mag2 >= dz * dz;
}

static S32 EdgeModeBlocks(T_OBJET *ptrobj) {
    if (!CamRelEnabled)
        return TRUE;
    /* Interiors stay tank unless the modern KBM pack is on — then WASD is
       screen-relative against the iso view's BetaCam, matching the pack's
       advertised layout indoors and outdoors. */
    if (CubeMode != CUBE_EXTERIEUR && !KbmPackEnabled)
        return TRUE;
    if (CinemaMode)
        return TRUE;
    if (FlagClimbing || PtrZoneClimb != NULL)
        return TRUE;
    if (ptrobj == NULL)
        return TRUE;
    if (ptrobj->Move != MOVE_MANUAL)
        return TRUE;
    if (ptrobj->WorkFlags & (SKATING | FALLING))
        return TRUE;
    if (ptrobj->WorkFlags & ANIM_MASTER_ROT)
        return TRUE;
    /* Equipment (jetpack, protopack, conque, …) still reads I_UP from Input
       for takeoff / special paths BEFORE CamRel_TryDrive runs. Owning the
       stick there would strip the digitiser's I_UP and make stick-only
       jetpack takeoff impossible — the same bug class as ARRIMAGE hover.
       Same cutoff the intent layer uses (Comportement > C_DISCRET). */
    if (Comportement > C_DISCRET)
        return TRUE;
    /* DoDir returns before CamRel_TryDrive on ARRIMAGE (jetpack hover). If we
       still claimed the stick, UpdateJoystick would skip digitising it and the
       stick would be dead for the whole hover. Same predicate owns and drives. */
    if (ptrobj->GenAnim == GEN_ANIM_ARRIMAGE)
        return TRUE;
    return FALSE;
}

S32 CamRel_OwnsLeftStick(void) {
    /* JOYSTICK polls before DoDir; ListObjet[NUM_PERSO] is always the hero. */
    return !EdgeModeBlocks(&ListObjet[NUM_PERSO]);
}

S32 CamRel_TryDrive(void *p) {
    T_OBJET *ptrobj = (T_OBJET *)p;
    S16 lx, ly;
    float deg;
    S32 keyDeg = -1;
    S32 target;
    S32 allowWalk;
    S32 fromStick;
    S32 backpedal;
    S32 camForward;
    S32 oldBeta;
    S32 newBeta;
    S32 dBeta;

    if (EdgeModeBlocks(ptrobj))
        return FALSE;

    /* Keyboard wins over stick: a connected pad with stick drift past the
       deadzone used to steal the path with atan2(noise) and ignore WASD. */
    keyDeg = CamRel_KeyboardDegrees(Input & (I_UP | I_DOWN | I_LEFT | I_RIGHT));
    fromStick = StickPastDeadzone(&lx, &ly);
    if (keyDeg >= 0) {
        deg = (float)keyDeg;
        fromStick = FALSE;
    } else if (fromStick) {
        /* atan2(-y, x): 0° = east, 90° = north. Same convention as
           ApplyStickDirection (JOYSTICK.CPP). */
        deg = atan2f((float)-ly, (float)lx) * (180.0f / (float)M_PI);
    } else {
        return FALSE;
    }

    /* Iso interiors: BetaCam is not the view (SetAngleCamera zeroes it for
       TYPE_ISO). Use CubeMode — TypeProj flips during inventory/holomap UI.
       Free-look follow outdoors: AddBetaCam+hero is the orbit yaw the follow
       cam aims at (tracks mouse immediately). Fixed/zone cameras use BetaCam. */
    if (CubeMode != CUBE_EXTERIEUR) {
        camForward = CamRel_ViewForward(BetaCam, TRUE);
    } else if (FollowCamera && !CameraZone) {
        camForward = (AddBetaCam + ptrobj->Obj.Beta) & 4095;
    } else {
        camForward = CamRel_ViewForward(BetaCam, FALSE);
    }

    /* Pure keyboard/D-pad S: face the camera and backpedal. Facing 180° and
       MARCHE-toward-camera is the old tank "turn and run" feel and reads as
       directions being "way off" with free look. Stick keeps face-stick+walk
       (including south) — that is the pad convention. */
    backpedal = !fromStick && keyDeg == 270;
    if (backpedal)
        target = camForward;
    else
        target = CamRel_TargetBeta(camForward, deg);

    /* Mid-jump: freeze player turn, matching ManualRealAngle's RestartMove
       when (Jumping & 1023). We still claim the stick so the digitizer does
       not inject tank LEFT/RIGHT under the hero mid-air. Clear LastJoyFlag
       too: a walk that entered the jump left it TRUE and LastMyJoy forced to
       I_UP, so stick release would hit the tank idle gate and InitAnim(RIEN)
       — cancelling the ANIM_THEN jump. Tank avoids that by clearing
       LastJoyFlag when I_UP is held into a jump (OBJECT.CPP). */
    if (Jumping & 1023) {
        LastJoyFlag = FALSE;
        return TRUE;
    }

    oldBeta = ptrobj->Obj.Beta;
    newBeta = CamRel_LerpBeta(oldBeta, target,
                              CAMREL_ROT_DIVISOR,
                              CAMREL_ROT_MIN_STEP,
                              CAMREL_ROT_THRESHOLD);
    /* FollowCam always aims "behind hero" via (AddBetaCam + hero.Beta). If the
       hero turns under CamRel without compensating AddBetaCam, the camera
       orbits with him — screen-forward rotates while A/D is held and WASD
       feels like tank-turn, not screen-space strafe. Keep world camera yaw
       fixed; mouse/stick orbit still change AddBetaCam on their own. */
    dBeta = (newBeta - oldBeta) & 4095;
    if (dBeta > 2048)
        dBeta -= 4096;
    if (dBeta != 0)
        AddBetaCam = (AddBetaCam - dBeta) & 4095;
    ptrobj->Obj.Beta = newBeta;

    /* Walk / backpedal when the tank path would honour move — not while
       firing a weapon (unless ActionNormal). Jumping&1024 is the run-jump
       wind-up and still walks (OBJECT.CPP keeps MARCHE through it). */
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

#endif /* !LBA2_CAMREL_TEST */
