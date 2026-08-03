#ifndef GPU_PRESENT_STATE_H
#define GPU_PRESENT_STATE_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* P3 present-path state machine — research/P3-composition-contract-v6.md §7,
 * accepted by the owner 2026-08-03.
 *
 * The GPU present path can fail in more ways than it can succeed: the context is
 * lost on Android whenever the app is backgrounded, resources can be corrupted,
 * a resolution change can fail halfway. This is the contract's transition table
 * expressed as code, kept as a PURE function of (state, event) so it can be
 * exhaustively host-tested without a GL context.
 *
 * Two properties are worth stating because the contract had to correct earlier
 * drafts on both:
 *
 *   - A resize failure that ROLLS BACK CLEANLY stays in GPU_ACTIVE. An earlier
 *     draft forced recovery here, which destroys known-good resources and opens
 *     a route to permanent software fallback under transient memory pressure.
 *   - SOFTWARE_FALLBACK is terminal FOR THE SESSION. There is no path back to
 *     the GPU without a restart, deliberately: retrying a path that has already
 *     failed hard, mid-session, risks oscillating between renderers while the
 *     player is trying to play.
 */

typedef enum {
    GPU_PRESENT_SOFTWARE = 0,   /* CPU resolve + CPU overlays: the shipped path */
    GPU_PRESENT_INIT,           /* creating context/shaders/textures */
    GPU_PRESENT_ACTIVE,         /* GPU resolve + GPU overlays (design A) */
    GPU_PRESENT_RECOVERING,     /* recreating resources after a loss */
    GPU_PRESENT_FALLBACK,       /* gave up for this session; terminal */
    GPU_PRESENT_SHUTDOWN
} T_GpuPresentState;

typedef enum {
    GPU_EV_OPT_IN = 0,          /* GPU enabled at startup */
    GPU_EV_INIT_OK,
    GPU_EV_INIT_FAILED,         /* context / shader / texture creation failed */
    GPU_EV_CONTEXT_LOST,        /* also: resource corruption */
    GPU_EV_PRESENT_FAILED,      /* upload or present failed */
    GPU_EV_RESIZE_FAILED_ROLLED_BACK,  /* old resolution intact */
    GPU_EV_RESIZE_FAILED_DIRTY,        /* rollback itself failed */
    GPU_EV_RECOVERED,
    GPU_EV_RECOVERY_EXHAUSTED,  /* retries used up */
    GPU_EV_SHUTDOWN
} T_GpuPresentEvent;

/* The transition. Pure: no globals, no GL, no allocation. An event that is not
 * meaningful in the current state returns that state unchanged, so a caller
 * cannot drive the machine somewhere the contract does not sanction by firing
 * events out of order. */
T_GpuPresentState GpuPresent_Next(T_GpuPresentState state, T_GpuPresentEvent ev);

/* TRUE when the GPU path owns the frame. The present code asks this rather than
 * comparing against a state constant, so adding a state later cannot silently
 * change who presents. */
S32 GpuPresent_IsGpuPresenting(T_GpuPresentState state);

/* TRUE when the software path must present this frame -- every state that is
 * not actively presenting on the GPU, including the transient ones. There is no
 * frame during which nobody presents. */
S32 GpuPresent_IsSoftwarePresenting(T_GpuPresentState state);

/* TRUE when a transition CROSSES INTO software fallback. This is an edge
 * detector and nothing more: it is pure, so calling it twice with the same pair
 * answers TRUE twice.
 *
 * It therefore does not by itself deliver the once-per-session notice the owner
 * chose (2026-08-03) -- that needs a session-scoped "already announced" flag,
 * which belongs to the presenter that owns the state variable, not here. An
 * earlier version of this header claimed the stronger guarantee; it could not
 * keep it, because a pure function has no session to remember. */
S32 GpuPresent_IsFallbackEntry(T_GpuPresentState from, T_GpuPresentState to);

/* ---- Session owner ------------------------------------------------------
 *
 * The stateful half, kept deliberately separate from the pure transition above.
 * This is where the once-per-session guarantee actually lives -- review was
 * right that a pure function cannot hold it.
 */

/* Advance the session's state by one event. Returns the new state, and raises
   the announce latch exactly once if this event crossed into fallback. */
T_GpuPresentState GpuPresent_Apply(T_GpuPresentEvent ev);

/* The session's current state. */
T_GpuPresentState GpuPresent_Current(void);

/* TRUE at most ONCE per session: the first time fallback is entered. Consumes
   the latch, so the caller shows the player one notice however many times a
   flapping driver re-enters fallback. */
S32 GpuPresent_ConsumeFallbackNotice(void);

/* Reset to a fresh session (startup, and the harness). */
void GpuPresent_ResetSession(void);

/* Stable name for logs and the bench trace. */
const char *GpuPresent_StateName(T_GpuPresentState state);

#ifdef __cplusplus
}
#endif

#endif /* GPU_PRESENT_STATE_H */
