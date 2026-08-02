#include "LIFECYCLE_SAVE.H"

#include "C_EXTERN.H"
#include "COMMON.H"
#include "SAVEGAME.H"

#include <SYSTEM/LOG.H>

static bool s_pending = false;

static bool SafeToSaveNow(void);

void LifecycleSave_Request(void) {
    if (!s_pending) {
        s_pending = true;
        Log_Debug("lifecycle: autosave requested");
    }

    /* Try immediately as well as on the next tick. Lifecycle events are raised
       from whatever pump is running, which may be a modal sub-loop (menus,
       dialogue) that never returns to MainLoop before the process is killed --
       exactly the case this protects against. The attempt is a no-op unless
       the predicate passes, and the predicate is what makes it safe to run
       here at all: a modal owns its own buffers, but the serialised game
       context is not one of them. */
    LifecycleSave_Tick();
}

bool LifecycleSave_IsPending(void) {
    return s_pending;
}

void LifecycleSave_Cancel(void) {
    s_pending = false;
}

/* Steady-state predicate. Two sources feed it:
     - the states where engine buffers are mid-transition or a modal sub-loop
       owns them (the same reasoning Res_Switch gates on), and
     - the hero-eligibility test the player-facing save path already applies
       (PERSO.CPP, the quick-save branch): a live, visible hero, outside the
       phantom cube and the ending. Without it a background during a death
       animation could replace Resume with an unrecoverable save, because
       SavingEnable alone stays true there. */
static bool HeroSaveEligible(void) {
    const T_OBJET *ptrobj = &ListObjet[NUM_PERSO];

    if (ptrobj->LifePoint <= 0)
        return false;
    if (ptrobj->Obj.Body.Num == -1)
        return false;
    if (ptrobj->Flags & INVISIBLE)
        return false;
    if (NumCube == NUM_CUBE_PHANTOM)
        return false;
    if (PLAY_THE_END)
        return false;
    return true;
}

static bool SafeToSaveNow(void) {
    /* Implicit-save suppression: this write is implicit by definition (nobody
       asked for it), so it honours the same switch AutoSaveGame does. A
       harness run must not rewrite the player's Resume slot. */
    if (Save_AutoDisabled())
        return false;
    /* Deliberately NOT GameInProgress: that flag marks "a game exists to
       return to" for the menu, and is FALSE for the whole of MainLoop (see
       GAMEMENU.CPP), so gating on it would make this never fire during
       gameplay -- which is the only time it matters. Being in a playable
       state is what the flags below establish. */
    if (!SavingEnable)
        return false;
    if (FlagPlayAcf)
        return false;
    if (PtrScene == NULL || NumCube < 0)
        return false;
    if (FlagChgCube || FlagLoadGame)
        return false;
    if (!HeroSaveEligible())
        return false;
    return true;
}

void LifecycleSave_Tick(void) {
    if (!s_pending)
        return;
    if (!SafeToSaveNow())
        return; /* stay pending; a later tick may be safe */

    /* CURRENTSAVE only: this is the Resume slot, so an unattended
       background-kill save never overwrites a slot the player owns.
       CurrentSaveGame handles its own naming and version flags.

       Durability note: the write is only as crash-safe as the underlying
       Save(). A kill *during* this write can still damage the Resume slot
       unless Save() commits atomically -- which is the point of the
       crash-safe-save work; land that first (see docs/SAVEGAME.md). Until
       then this trades a small new risk window for a much larger recovered
       one, and the log says "attempted" rather than claiming success. */
    s_pending = false;
    CurrentSaveGame();
    Log_Info("lifecycle: autosave attempted (Resume slot)");
}

void LifecycleSave_OnLowMemory(void) {
    /* Memory pressure must not be answered with allocation or I/O -- the
       process is being asked to shrink, and a save would do the opposite. It
       deliberately does NOT raise a save request.

       Shedding is left to the engine's own HQR cache policy: the caches are
       sized once at init (MEM.CPP) and evict on demand, and there is no
       supported mid-game "shrink now" entry point -- AdjustHQRMem is init-time
       sizing, not a runtime flush, so calling it here would resize pools the
       running scene holds pointers into. The signal is logged so a real
       eviction path can be added against evidence from a device that actually
       reports pressure. */
    Log_Warn("lifecycle: low-memory signal (no cache eviction path yet; not saving)");
}
