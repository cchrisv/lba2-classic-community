#include "LIFECYCLE_SAVE.H"

#ifndef LBA2_LIFECYCLE_TEST
#include "C_EXTERN.H"
#include "COMMON.H"
#include "SAVEGAME.H"
#endif

#include <stddef.h>
#include <SYSTEM/LOG.H>

static U32 s_requestedGeneration = 0;
static U32 s_committedGeneration = 0;
static U32 s_lastDeferredGeneration = 0;
static U32 s_lastFailedGeneration = 0;
static S32 s_drainInProgress = FALSE;

#ifdef LBA2_LIFECYCLE_TEST
static LifecycleSaveTestSafeFn s_testSafeFn = NULL;
static LifecycleSaveTestCommitFn s_testCommitFn = NULL;
static LifecycleSaveTestBusyFn s_testBusyFn = NULL;
#endif

static bool SafeToSaveNow(void);

static U32 LifecycleSave_NextGeneration(void) {
    s_requestedGeneration++;
    if (s_requestedGeneration == 0)
        s_requestedGeneration = 1;
    return s_requestedGeneration;
}

void LifecycleSave_Request(void) {
    const U32 generation = LifecycleSave_NextGeneration();
    Log_Debug("lifecycle: autosave requested (generation %u)", (unsigned int)generation);
}

bool LifecycleSave_IsPending(void) {
    return s_requestedGeneration != s_committedGeneration;
}

void LifecycleSave_Cancel(void) {
    /* A lifecycle request protects recoverable state. It can be satisfied only
       by the matching committed save, never by a caller dropping the flag. */
    if (LifecycleSave_IsPending())
        Log_Debug("lifecycle: pending autosave retained until commit");
}

#ifndef LBA2_LIFECYCLE_TEST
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
#endif

static bool SafeToSaveNow(void) {
#ifdef LBA2_LIFECYCLE_TEST
    return s_testSafeFn != NULL && s_testSafeFn() != 0;
#else
    /* Implicit-save suppression: this write is implicit by definition (nobody
       asked for it), so it honours the same switch AutoSaveGame does. A
       harness run must not rewrite the player's Resume slot. */
    if (Save_AutoDisabled())
        return false;
    if (DemoSlide)
        return false;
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
#endif
}

static S32 LifecycleSave_IsCommitBusy(void) {
#ifdef LBA2_LIFECYCLE_TEST
    return s_testBusyFn != NULL && s_testBusyFn() != 0;
#else
    return SaveGame_IsInProgress();
#endif
}

static S32 LifecycleSave_CommitCurrent(void) {
#ifdef LBA2_LIFECYCLE_TEST
    if (s_testCommitFn == NULL)
        return FALSE;
    return s_testCommitFn();
#else
    return CurrentSaveGame();
#endif
}

/* Non-zero only while MainLoop's own event pump is running. A modal sub-loop
   pumping events leaves this at zero, so a lifecycle event arriving there
   cannot drive a commit from the watch. Depth-counted rather than boolean: the
   pump is not formally guaranteed to be un-nested, and a stray decrement must
   not open the gate. */
static S32 s_mainLoopPumpDepth = 0;

void LifecycleSave_BeginMainLoopPump(void) {
    s_mainLoopPumpDepth++;
}

void LifecycleSave_EndMainLoopPump(void) {
    if (s_mainLoopPumpDepth > 0)
        s_mainLoopPumpDepth--;
}

void LifecycleSave_CommitFromEvent(void) {
    if (s_mainLoopPumpDepth <= 0) {
        /* A modal owns the buffers the serializer would borrow. Stay pending. */
        Log_Debug("lifecycle: autosave deferred (event outside the main-loop pump)");
        return;
    }
    LifecycleSave_Tick();
}

void LifecycleSave_Tick(void) {
    U32 generation;
    S32 saved;

    if (!LifecycleSave_IsPending())
        return;

    generation = s_requestedGeneration;
    if (s_drainInProgress || LifecycleSave_IsCommitBusy()) {
        if (s_lastDeferredGeneration != generation) {
            Log_Debug("lifecycle: autosave deferred (commit busy, generation %u)",
                      (unsigned int)generation);
            s_lastDeferredGeneration = generation;
        }
        return;
    }
    if (!SafeToSaveNow()) {
        if (s_lastDeferredGeneration != generation) {
            Log_Debug("lifecycle: autosave deferred (unsafe state, generation %u)",
                      (unsigned int)generation);
            s_lastDeferredGeneration = generation;
        }
        return;
    }

    /* Snapshot before the commit. A lifecycle request raised by code reached
       during serialization advances s_requestedGeneration and remains pending
       after this matching generation commits. */
    s_drainInProgress = TRUE;
    saved = LifecycleSave_CommitCurrent();
    s_drainInProgress = FALSE;

    if (saved) {
        s_committedGeneration = generation;
        Log_Info("lifecycle: autosave committed (Resume slot, generation %u)",
                 (unsigned int)generation);
        return;
    }

    if (s_lastFailedGeneration != generation) {
        Log_Warn("lifecycle: autosave failed; request remains pending (generation %u)",
                 (unsigned int)generation);
        s_lastFailedGeneration = generation;
    }
}

S32 LifecycleSave_DrainForQuit(void) {
    if (!LifecycleSave_IsPending())
        return TRUE;

    LifecycleSave_Tick();
    if (LifecycleSave_IsPending()) {
        Log_Warn("lifecycle: quit leaves Resume save pending and unsatisfied");
        return FALSE;
    }
    return TRUE;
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

#ifdef LBA2_LIFECYCLE_TEST
void LifecycleSave_TestSetHooks(LifecycleSaveTestSafeFn safeFn,
                                LifecycleSaveTestCommitFn commitFn,
                                LifecycleSaveTestBusyFn busyFn) {
    s_testSafeFn = safeFn;
    s_testCommitFn = commitFn;
    s_testBusyFn = busyFn;
}

void LifecycleSave_TestReset(void) {
    s_requestedGeneration = 0;
    s_committedGeneration = 0;
    s_lastDeferredGeneration = 0;
    s_lastFailedGeneration = 0;
    s_drainInProgress = FALSE;
    s_testSafeFn = NULL;
    s_testCommitFn = NULL;
    s_testBusyFn = NULL;
}

U32 LifecycleSave_TestRequestedGeneration(void) {
    return s_requestedGeneration;
}

U32 LifecycleSave_TestCommittedGeneration(void) {
    return s_committedGeneration;
}
#endif
