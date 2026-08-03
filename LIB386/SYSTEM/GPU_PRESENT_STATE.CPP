#include <SYSTEM/GPU_PRESENT_STATE.H>

/* research/P3-composition-contract-v6.md §7. See the header for why the two
   non-obvious rules (clean-rollback stays active; fallback is terminal) are
   what they are. */

T_GpuPresentState GpuPresent_Next(T_GpuPresentState state, T_GpuPresentEvent ev) {
    /* Shutdown is reachable from anywhere, including mid-init and
       mid-recovery, and the contract requires that to be safe. Handled first so
       no state can accidentally swallow it. */
    if (ev == GPU_EV_SHUTDOWN)
        return GPU_PRESENT_SHUTDOWN;

    switch (state) {
    case GPU_PRESENT_SOFTWARE:
        if (ev == GPU_EV_OPT_IN)
            return GPU_PRESENT_INIT;
        break;

    case GPU_PRESENT_INIT:
        if (ev == GPU_EV_INIT_OK)
            return GPU_PRESENT_ACTIVE;
        if (ev == GPU_EV_INIT_FAILED)
            return GPU_PRESENT_FALLBACK;
        break;

    case GPU_PRESENT_ACTIVE:
        if (ev == GPU_EV_CONTEXT_LOST || ev == GPU_EV_PRESENT_FAILED
                || ev == GPU_EV_RESIZE_FAILED_DIRTY)
            return GPU_PRESENT_RECOVERING;
        /* Clean rollback: the old resolution is intact and the resources are
           known good, so tearing them down would be strictly worse. */
        if (ev == GPU_EV_RESIZE_FAILED_ROLLED_BACK)
            return GPU_PRESENT_ACTIVE;
        break;

    case GPU_PRESENT_RECOVERING:
        if (ev == GPU_EV_RECOVERED)
            return GPU_PRESENT_ACTIVE;
        if (ev == GPU_EV_RECOVERY_EXHAUSTED)
            return GPU_PRESENT_FALLBACK;
        /* A further loss while already recovering falls through to the ignored
           -event default below, which leaves the state at RECOVERING. An
           earlier version wrote that case out explicitly and claimed it
           "restarts recovery" -- but a pure state function returning the state
           it was already in cannot express a restart, so the code promised a
           side effect it had no way to perform, and the transition was not in
           the contract's table either. If recovery ever needs an explicit
           restart action, it belongs in the contract first and then as an
           OUTPUT of this function, not as a same-state edge. */
        break;

    case GPU_PRESENT_FALLBACK:
        /* Terminal for the session, deliberately. */
        break;

    case GPU_PRESENT_SHUTDOWN:
        break;
    }

    return state;
}

S32 GpuPresent_IsGpuPresenting(T_GpuPresentState state) {
    return (state == GPU_PRESENT_ACTIVE) ? 1 : 0;
}

S32 GpuPresent_IsSoftwarePresenting(T_GpuPresentState state) {
    /* INIT and RECOVERING present through software on purpose: a frame during
       resource creation still has to reach the screen.

       Enumerated rather than written as "anything that is not GPU", so an
       unrecognised or corrupted value does not silently select a presenter. A
       state this function does not know about is a bug, and quietly drawing
       through the software path would hide it behind a frame that looks fine. */
    switch (state) {
    case GPU_PRESENT_SOFTWARE:
    case GPU_PRESENT_INIT:
    case GPU_PRESENT_RECOVERING:
    case GPU_PRESENT_FALLBACK:
        return 1;
    case GPU_PRESENT_ACTIVE:
    case GPU_PRESENT_SHUTDOWN:
        return 0;
    }
    return 0;
}

S32 GpuPresent_IsFallbackEntry(T_GpuPresentState from, T_GpuPresentState to) {
    return (to == GPU_PRESENT_FALLBACK && from != GPU_PRESENT_FALLBACK) ? 1 : 0;
}

const char *GpuPresent_StateName(T_GpuPresentState state) {
    switch (state) {
    case GPU_PRESENT_SOFTWARE:   return "software";
    case GPU_PRESENT_INIT:       return "gpu_init";
    case GPU_PRESENT_ACTIVE:     return "gpu_active";
    case GPU_PRESENT_RECOVERING: return "gpu_recovering";
    case GPU_PRESENT_FALLBACK:   return "software_fallback";
    case GPU_PRESENT_SHUTDOWN:   return "shutdown";
    }
    return "unknown";
}

/* ---- Session owner -------------------------------------------------------
   The latch is here rather than in the transition function because a session is
   exactly the thing a pure function cannot have. */

static T_GpuPresentState s_state = GPU_PRESENT_SOFTWARE;
static S32 s_fallbackNoticePending = 0;
static S32 s_fallbackAnnounced = 0;

T_GpuPresentState GpuPresent_Apply(T_GpuPresentEvent ev) {
    const T_GpuPresentState from = s_state;
    const T_GpuPresentState to = GpuPresent_Next(from, ev);

    /* Raise the latch only on the crossing, and only if this session has not
       already announced -- so a driver that flaps between recovering and
       fallback cannot produce a message loop. */
    if (GpuPresent_IsFallbackEntry(from, to) && !s_fallbackAnnounced) {
        s_fallbackNoticePending = 1;
        s_fallbackAnnounced = 1;
    }

    s_state = to;
    return to;
}

T_GpuPresentState GpuPresent_Current(void) {
    return s_state;
}

S32 GpuPresent_ConsumeFallbackNotice(void) {
    const S32 pending = s_fallbackNoticePending;
    s_fallbackNoticePending = 0;
    return pending;
}

void GpuPresent_ResetSession(void) {
    s_state = GPU_PRESENT_SOFTWARE;
    s_fallbackNoticePending = 0;
    s_fallbackAnnounced = 0;
}
