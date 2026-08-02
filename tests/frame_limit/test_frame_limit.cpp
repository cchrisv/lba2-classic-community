// Host-only test for the frame limiter's pure deadline scheduler
// (LIB386/SYSTEM/FRAME_LIMIT.CPP). The state machine is exercised with a
// synthetic clock: no SDL, no real waits. Invariants under test: deadlines
// advance as a drift-free arithmetic sequence; the wait is returned before
// the present (so a re-anchor can never produce a back-to-back frame pair);
// small overruns are absorbed without oscillation; long stalls re-anchor
// instead of sprinting; disabling resets cleanly.

#include <cstdio>
#include <cstdlib>

#include <SYSTEM/ADELINE_TYPES.H>
#include <SYSTEM/FRAME_LIMIT.H>

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
                         __LINE__, #cond);                              \
            std::abort();                                               \
        }                                                               \
    } while (0)

int main() {
    const U64 P = 16666667; // ~60 fps period in ns

    // Off: no wait, deadline reset (so re-enabling re-anchors).
    {
        U64 deadline = 12345;
        CHECK(FrameLimit_PlanWait(1000, 0, &deadline) == 0);
        CHECK(deadline == 0);
    }

    // Fresh anchor: first paced present goes out immediately; deadline lands
    // one period out.
    {
        U64 deadline = 0;
        CHECK(FrameLimit_PlanWait(1000, P, &deadline) == 0);
        CHECK(deadline == 1000 + P);
    }

    // Drift-free pacing: a fast renderer arriving early waits exactly to each
    // deadline; deadlines form an arithmetic sequence regardless of when the
    // frames arrive within their slots.
    {
        U64 deadline = 0;
        U64 now = 1000;
        CHECK(FrameLimit_PlanWait(now, P, &deadline) == 0); // anchor
        for (int i = 1; i <= 5; i++) {
            now += 2000000; // renders take 2 ms; frame is early
            const U64 expectedDeadline = 1000 + (U64)i * P;
            const U64 wait = FrameLimit_PlanWait(now, P, &deadline);
            CHECK(wait == expectedDeadline - now);
            CHECK(deadline == expectedDeadline + P);
            now = expectedDeadline; // caller waits; present lands on the deadline
        }
    }

    // Small overrun (late by less than the re-anchor window): present
    // immediately, keep the sequence -- the next on-time frame re-syncs.
    {
        U64 deadline = 0;
        FrameLimit_PlanWait(0, P, &deadline); // anchor; deadline = P
        const U64 late = P + P / 2;           // half a period late
        CHECK(FrameLimit_PlanWait(late, P, &deadline) == 0);
        CHECK(deadline == 2 * P); // sequence preserved, not re-anchored
    }

    // Long stall: re-anchor one period from now -- no sprint through the
    // backlog, and the very next frame is still paced (nonzero wait), so a
    // stall can never emit a back-to-back pair.
    {
        U64 deadline = 0;
        FrameLimit_PlanWait(0, P, &deadline); // anchor; deadline = P
        const U64 stallEnd = 10 * P;
        CHECK(FrameLimit_PlanWait(stallEnd, P, &deadline) == 0);
        CHECK(deadline == stallEnd + P);
        const U64 next = stallEnd + 1000000; // next frame renders in 1 ms
        const U64 wait = FrameLimit_PlanWait(next, P, &deadline);
        CHECK(wait == (stallEnd + P) - next);
        CHECK(wait > 0);
    }

    // Boundary: late by exactly the re-anchor window is still absorbed (the
    // re-anchor needs MORE than FRAME_LIMIT_REANCHOR_PERIODS periods).
    {
        U64 deadline = 0;
        FrameLimit_PlanWait(0, P, &deadline); // deadline = P
        const U64 late = P + FRAME_LIMIT_REANCHOR_PERIODS * P;
        CHECK(FrameLimit_PlanWait(late, P, &deadline) == 0);
        CHECK(deadline == 2 * P); // absorbed, sequence kept
    }

    std::printf("test_frame_limit: all checks passed\n");
    return 0;
}
