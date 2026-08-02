#include "LIFECYCLE_SAVE.H"

#include "C_EXTERN.H"
#include "COMMON.H"
#include "SAVEGAME.H"

#include <SYSTEM/LOG.H>

static bool s_pending = false;

void LifecycleSave_Request(void) {
    if (!s_pending) {
        s_pending = true;
        Log_Debug("lifecycle: autosave requested (deferred to the next safe tick)");
    }
}

bool LifecycleSave_IsPending(void) {
    return s_pending;
}

void LifecycleSave_Cancel(void) {
    s_pending = false;
}

/* Steady-state predicate. Mirrors the gating Res_Switch uses for the same
   reason -- these are the states where engine buffers are mid-transition or a
   modal sub-loop owns them:
     - no game in progress / no scene: nothing coherent to serialise
     - saving disabled by the game (intro, scripted sequences)
     - a cinematic owns the framebuffer and its own wall-clock loop
     - a cube change is in flight, so world state is between scenes */
static bool SafeToSaveNow(void) {
    /* Implicit-save suppression: this write is implicit by definition (nobody
       asked for it), so it honours the same switch AutoSaveGame does. A
       harness run must not rewrite the player's Resume slot. */
    if (Save_AutoDisabled())
        return false;
    if (!GameInProgress)
        return false;
    if (!SavingEnable)
        return false;
    if (FlagPlayAcf)
        return false;
    if (PtrScene == NULL || NumCube < 0)
        return false;
    if (FlagChgCube || FlagLoadGame)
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
       CurrentSaveGame handles its own naming and version flags. */
    s_pending = false;
    CurrentSaveGame();
    Log_Info("lifecycle: autosaved to the Resume slot");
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
