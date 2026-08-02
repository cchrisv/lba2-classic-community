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
   never performs I/O. Repeated calls before the save runs coalesce. */
void LifecycleSave_Request(void);

/* True when a request is outstanding. */
bool LifecycleSave_IsPending(void);

/* Called once per main-loop iteration from a steady state. Performs at most one
   save per request, and only when the engine is in a state where the context is
   coherent (in game, scene loaded, not in a cinematic, saving enabled). If it
   isn't, the request stays pending for a later tick. */
void LifecycleSave_Tick(void);

/* Drop a pending request without saving (used when the player has just saved
   anyway, e.g. an explicit save or a clean quit path). */
void LifecycleSave_Cancel(void);

/* Memory-pressure hook: shed caches rather than allocate. Separate from the
   save request because LOW_MEMORY means "use less", not "write more". */
void LifecycleSave_OnLowMemory(void);

#ifdef __cplusplus
}
#endif

#endif /* LIFECYCLE_SAVE_H */
