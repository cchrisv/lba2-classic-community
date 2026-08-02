#ifndef LIFECYCLE_SAVE_H
#define LIFECYCLE_SAVE_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Deferred autosave driven by app-lifecycle events (Android background /
   termination / memory pressure; harmless elsewhere).
 *
 * Why deferred rather than saving in the event handler: lifecycle events are
 * dispatched synchronously from the event pump, which can run while the engine
 * sits inside a modal sub-loop (dialogue, inventory, cinematic) with the game
 * clock parked. Serialising the context there would capture half-torn state.
 * Handlers therefore only raise a request; MainLoop performs the save at the
 * next point the engine is known to be in a steady state.
 *
 * Reality of the platform: Android promises no callback before a process is
 * killed. This is best-effort insurance, not a guarantee -- and that is why it
 * writes CURRENTSAVE (the Resume slot), never a player's named slot.
 */

/* Called from the SDL event handler for lifecycle events. Raises a request;
   never performs I/O. Every call advances a generation, so a request received
   during a commit remains outstanding for a later main-loop tick. */
void LifecycleSave_Request(void);

/* True when a request is outstanding. */
bool LifecycleSave_IsPending(void);

/* Called once per main-loop iteration from a steady state. Performs at most one
   save attempt for the current request generation, and only when the engine is
   in a state where the context is coherent (in game, scene loaded, not in a
   cinematic, saving enabled). Unsafe and failed attempts stay pending. */
void LifecycleSave_Tick(void);

/* Commit entry point for the lifecycle event watch (LIB386 WINDOW.CPP).
 *
 * Identical to LifecycleSave_Tick except that it additionally requires the
 * pumping context to be MainLoop's own input pump. Every modal sub-loop
 * (dialogue, menus, inventory) pumps SDL events too, so a background arriving
 * inside one would otherwise run the watch -- and the serializer borrows the
 * shared scratch buffers (BufSpeak, ImageStaging) that the modal is using. The
 * deferred design's whole point was that the commit happens from a steady main
 * loop; the watch does not get to bypass that. Declining leaves the request
 * pending, which is exactly the pre-watch behaviour. */
void LifecycleSave_CommitFromEvent(void);

/* Bracket MainLoop's own event pump so LifecycleSave_CommitFromEvent can tell
 * "the main loop is pumping" from "a modal is pumping". */
void LifecycleSave_BeginMainLoopPump(void);
void LifecycleSave_EndMainLoopPump(void);

/* Kept for ABI compatibility. A pending lifecycle request is retained until a
   committed save satisfies its generation. */
void LifecycleSave_Cancel(void);

/* Main-loop quit drain: make one bounded safe attempt, then report whether the
   request was satisfied. It never clears a failed or unsafe request. */
S32 LifecycleSave_DrainForQuit(void);

/* Memory-pressure hook: shed caches rather than allocate. Separate from the
   save request because LOW_MEMORY means "use less", not "write more". */
void LifecycleSave_OnLowMemory(void);

#ifdef LBA2_LIFECYCLE_TEST
typedef S32 (*LifecycleSaveTestSafeFn)(void);
typedef S32 (*LifecycleSaveTestCommitFn)(void);
typedef S32 (*LifecycleSaveTestBusyFn)(void);

void LifecycleSave_TestSetHooks(LifecycleSaveTestSafeFn safeFn,
                                LifecycleSaveTestCommitFn commitFn,
                                LifecycleSaveTestBusyFn busyFn);
void LifecycleSave_TestReset(void);
U32 LifecycleSave_TestRequestedGeneration(void);
U32 LifecycleSave_TestCommittedGeneration(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIFECYCLE_SAVE_H */
