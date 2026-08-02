//──────────────────────────────────────────────────────────────────────────
#include <SYSTEM/FRAME_LIMIT.H>

//──────────────────────────────────────────────────────────────────────────
U64 FrameLimit_PlanWait(U64 nowNs, U64 periodNs, U64 *deadlineNs) {
    if (periodNs == 0) {
        *deadlineNs = 0;
        return 0;
    }

    if (*deadlineNs == 0) {
        *deadlineNs = nowNs + periodNs;
        return 0;
    }

    if (nowNs < *deadlineNs) {
        const U64 wait = *deadlineNs - nowNs;
        *deadlineNs += periodNs;
        return wait;
    }

    if (nowNs - *deadlineNs > FRAME_LIMIT_REANCHOR_PERIODS * periodNs) {
        *deadlineNs = nowNs + periodNs;
        return 0;
    }

    *deadlineNs += periodNs;
    return 0;
}
