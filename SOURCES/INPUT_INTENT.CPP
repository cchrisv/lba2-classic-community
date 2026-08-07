#include "C_EXTERN.H"
#include "INPUT_INTENT.H"
#include "INPUT.H"
#include "JOYSTICK.H"
#include "KBM.H"

#include <SYSTEM/KEYBOARD.H>
#include <SYSTEM/KEYBOARD_KEYS.H>

/* P2 input-intent layer. See INPUT_INTENT.H for the model and
   research/P2-behaviour-lease-design-v2.md for why each guard exists. */

/* Defined in OBJECT.CPP:32 and not exported by any header reachable from here.
   SetComportement itself consults it (OBJECT.CPP:890, 920) to tell a cube
   restore from a real change, which is exactly why the predicate must too. */
extern S32 FlagReinit;

S32 IntentLayerEnabled = FALSE;

static S32 s_scriptOwns = FALSE;
static U32 s_refused = 0;
static S32 s_aggressiveHold = 0;      /* ticks left before auto-returning */
/* Why the last refusal happened. Tuning needs this: "refused 41 times" is not
   actionable, "refused because Move != MOVE_MANUAL" is. */
static const char *s_lastRefusal = "none";
/* KBM Shift run latch: edge-toggles Athletic on/off (hold felt wrong for KB). */
static S32 s_runToggle = FALSE;
static S32 s_prevShift = FALSE;

/* Ticks Aggressive lingers after the last attack input. Long enough that a combo
   does not flicker the mode between blows, short enough that walking away from a
   fight returns control quickly. Tuning value, not a derived constant. */
#define AGGRESSIVE_LINGER_TICKS 90

/* Left-stick magnitude at or above this is a run. Expressed as a fraction of
   full deflection rather than raw SDL units so it survives a deadzone change. */
#define RUN_THRESHOLD_PCT 65

void Intent_ScriptTookMode(void) {
    s_scriptOwns = TRUE;
    /* A script's claim outranks anything the layer was mid-way through. */
    s_aggressiveHold = 0;
}

void Intent_PlayerTookMode(void) {
    s_scriptOwns = FALSE;
    s_aggressiveHold = 0;
}

void Intent_ResetOwnership(void) {
    s_scriptOwns = FALSE;
    s_aggressiveHold = 0;
    s_runToggle = FALSE;
    s_prevShift = FALSE;
}

S32 Intent_ScriptOwns(void) {
    return s_scriptOwns;
}

U32 Intent_RefusedCount(void) {
    return s_refused;
}

const char *Intent_LastRefusal(void) {
    return s_lastRefusal;
}

/* Refusals are counted per scene, not cumulatively: an intolerable hold shows
   up localised to one scripted sequence, and a running total from boot hides
   exactly that. Ownership is NOT touched here -- releasing on cube change is
   what the corpus evidence forbids (§3). */
void Intent_SceneChanged(void) {
    s_refused = 0;
    s_lastRefusal = "none";
}

void Intent_ResetStats(void) {
    s_refused = 0;
    s_lastRefusal = "none";
}

/* The safety predicate (§5). The first five conditions are the engine's own,
   copied from the shipping F1-F4 path at PERSO.CPP:1812-1816 so the layer is
   never permitted where a keypress was not; the rest are the additions a
   per-tick layer needs because it stresses cases a discrete press did not. */
#define REFUSE(why) do { s_lastRefusal = (why); return FALSE; } while (0)

static S32 SafeToSwitch(T_OBJET *ptrobj) {
    /* --- the shipping gate, unchanged --- */
    if (!(PtrComportement->Flags & CF_COMPORTEMENT))
        REFUSE("no CF_COMPORTEMENT");
    if (ptrobj->Obj.Body.Num == -1)
        REFUSE("no body");
    if (ptrobj->WorkFlags & SKATING)
        REFUSE("skating");
    if (ptrobj->Move != MOVE_MANUAL)
        REFUSE("Move != MOVE_MANUAL");

    /* Only the four locomotion values are the layer's business. This is
       deliberately STRICTER than the shipping F1-F4 whitelist, which also admits
       PROTOPACK / CONQUE / JETPACK: equipment states are entered for a reason
       and a per-tick layer nudging the player out of one would be a regression
       the keypress path never risked. Revisit only with a reason. */
    if (Comportement > C_DISCRET)
        REFUSE("equipment state");

    /* --- additions (§5) --- */

    /* MOVE_MANUAL does not exclude either of these. */
    if (ptrobj->WorkFlags & FALLING)
        REFUSE("falling");
    if (ptrobj->CarryBy != -1)
        REFUSE("carried");

    /* The engine's own interruptibility rule (InitAnim, OBJECT.CPP:2458-2490):
       ANIM_FINAL is never interruptible, ANIM_ALL_THEN refuses everything but a
       final. Reusing it makes the layer exactly as interruptible as any other
       animation request rather than inventing a second standard. */
    if (ptrobj->FlagAnim == ANIM_ALL_THEN || ptrobj->FlagAnim == ANIM_FINAL)
        REFUSE("anim owns body");

    /* A throw in flight; SetComportement reloads weapon state. */
    if (MagicBallFlags != 0)
        REFUSE("ball in flight");

    /* World stability. LIFECYCLE_SAVE.CPP:86-93 already gates autosave on
       nearly this set -- the same question asked for a different feature. */
    if (FlagPlayAcf || FlagChgCube || FlagLoadGame || FlagReinit)
        REFUSE("world transition");
    if (PtrScene == NULL || NumCube < 0)
        REFUSE("no scene");

    return TRUE;
}

/* Left-stick deflection as a percentage of full, deadzone removed. Returns 0
   when no pad is present, which keeps a keyboard-only session on C_NORMAL
   rather than oscillating. */
static S32 StickMagnitudePct(void) {
    S16 x = 0, y = 0;
    S32 ax, ay, mag;

    JoystickGetLeftStick(&x, &y);

    /* SDL's signed axis range is -32768..32767, so the negated magnitude can
       reach 32768 -- one past the positive limit. Clamp before any arithmetic
       that assumes 32767 is the maximum. */
    ax = (x < 0) ? -(S32)x : (S32)x;
    ay = (y < 0) ? -(S32)y : (S32)y;
    if (ax > 32767) ax = 32767;
    if (ay > 32767) ay = 32767;

    /* Chebyshev rather than a hypotenuse: no sqrt, and the run threshold is a
       tuning value anyway, so the small corner error is not worth the cost. */
    mag = (ax > ay) ? ax : ay;

    if (mag <= JoystickDeadzone)
        return 0;

    /* A deadzone of 32767 is configurable (INPUT.CPP:225) and would make the
       span zero. Nothing can exceed it anyway, so there is no run to detect. */
    if (JoystickDeadzone >= 32767)
        return 0;

    mag -= JoystickDeadzone;
    return (mag * 100) / (32767 - JoystickDeadzone);
}

/* What the player's current inputs mean, ignoring whether it may be applied. */
static S32 DesiredComportement(void) {
    /* NOTE: the explicit behaviour bindings (I_NORMAL/I_SPORTIF/I_AGRESSIF/
       I_DISCRET) are deliberately NOT handled here. The shipping block at
       PERSO.CPP:1812 already applies them on the same tick, and SetComportement
       is not idempotent -- it reloads body and animation -- so handling them in
       both places did the reload twice per press. This layer owns IMPLIED
       intent; explicit presses stay where they always were. */

    /* I_THROW ("Utilisation arme") is the unambiguous combat intent. I_FIRE is
       NOT usable here despite the name -- it is a composite mask that also
       covers inventory, return and the behaviour menu (INPUT.H:55), so it would
       enter Aggressive on a menu press. I_ACTION_M is likewise wrong: it is
       "Action du Comportement", whose meaning depends on the current mode, so
       triggering on it would hijack the Normal-mode context action. */
    if (Input & I_THROW) {
        s_aggressiveHold = AGGRESSIVE_LINGER_TICKS;
        return C_AGRESSIF;
    }

    /* Auto-return: Aggressive lingers so a combo does not flicker the mode,
       then hands back to the movement modes (owner: "auto on attack, auto back
       out"). Only unwound if WE entered it -- a script's Aggressive is the
       script's, and §6's hold means we never take it back. */
    if (s_aggressiveHold > 0) {
        s_aggressiveHold--;
        return C_AGRESSIF;
    }

    /* Keyboard run: Shift toggles Athletic while the KBM pack is on
       (inventory moved to Tab). Stick magnitude still drives hold-to-run
       on the pad. Explicit F5/F6 sync the latch so they are not undone. */
    if (KbmPackEnabled) {
        S32 shift = CheckKey(K_SHIFT) || CheckKey(K_SHIFT_RIGHT);
        if (Input & I_NORMAL)
            s_runToggle = FALSE;
        if (Input & I_SPORTIF)
            s_runToggle = TRUE;
        if (shift && !s_prevShift)
            s_runToggle = !s_runToggle;
        s_prevShift = shift;
        if (s_runToggle)
            return C_SPORTIF;
    } else {
        s_runToggle = FALSE;
        s_prevShift = FALSE;
    }

    return (StickMagnitudePct() >= RUN_THRESHOLD_PCT) ? C_SPORTIF : C_NORMAL;
}

/* Did the player express any movement/combat intent this tick? Used only for
   the refusal counter, so it errs towards counting. */
static S32 PlayerExpressedIntent(void) {
    return ((Input & (I_THROW | I_JOY)) != 0) || (StickMagnitudePct() > 0);
}

void Intent_Update(void) {
    T_OBJET *ptrobj = &ListObjet[NUM_PERSO];
    S32 want;

    if (!IntentLayerEnabled)
        return;

    /* Script ownership is absolute until the script writes again (§3, §6). The
       refusal is counted rather than silent: §6.1 warns this is where an
       intolerable hold surfaces, and it surfaces as "the controls stopped
       responding", not as a mode that looks stuck. */
    if (s_scriptOwns) {
        if (PlayerExpressedIntent()) {
            s_lastRefusal = "script owns mode";
            s_refused++;
        }
        return;
    }

    /* Safety BEFORE desire, and stale intent is discarded rather than queued.
       Starting the Aggressive linger while switching is unsafe would let an
       attack pressed during a fall or an uninterruptible animation fire minutes
       later, from input the player has long since released -- exactly the
       stale-intent failure §5 requires be designed out. */
    if (!SafeToSwitch(ptrobj)) {
        s_aggressiveHold = 0;
        if (PlayerExpressedIntent())
            s_refused++;
        return;
    }

    want = DesiredComportement();

    if ((S32)Comportement == want)
        return;

    SetComportement((U8)want);
}
