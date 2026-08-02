// Host regression test for the frame limiter's pure deadline scheduler and
// its real Window present policy. The Window test seam supplies a deterministic
// clock and records waits; it never initializes SDL video or creates a window.

#include <SYSTEM/ADELINE_TYPES.H>
#include <SYSTEM/FRAME_LIMIT.H>
#include <SYSTEM/WINDOW.H>

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
                         __LINE__, #cond);                              \
            std::abort();                                               \
        }                                                               \
    } while (0)

static U64 s_nowNs = 0;
static U64 s_waits[16];
static U32 s_waitCount = 0;

static U64 TestNowNs(void) {
    return s_nowNs;
}

static void TestWaitNs(U64 waitNs) {
    CHECK(s_waitCount < sizeof(s_waits) / sizeof(s_waits[0]));
    s_waits[s_waitCount++] = waitNs;
}

static void ResetWindowPolicy(void) {
    Window_TestResetFrameLimitState();
    Window_TestSetFrameLimitHooks(TestNowNs, TestWaitNs);
    s_nowNs = 0;
    s_waitCount = 0;
}

int main() {
    const U64 P = (U64)SDL_NS_PER_SECOND / 60;

    // Off: no wait, deadline reset (so re-enabling re-anchors).
    {
        U64 deadline = 12345;
        CHECK(FrameLimit_PlanWait(1000, 0, &deadline) == 0);
        CHECK(deadline == 0);
    }

    // Every accepted frame-limit value converts by integer nanoseconds, with
    // no floating point rounding or wall-clock dependency.
    {
        const int fpsValues[] = {15, 30, 60, 120, 240};
        for (U32 i = 0; i < sizeof(fpsValues) / sizeof(fpsValues[0]); i++) {
            ResetWindowPolicy();
            Window_SetFrameLimit(fpsValues[i]);
            CHECK(Window_TestFrameLimitPeriodNs() ==
                  (U64)SDL_NS_PER_SECOND / (U64)fpsValues[i]);
            CHECK(Window_TestFrameLimitDeadlineNs() == 0);
        }
    }

    // Fresh anchor: first paced present goes out immediately; deadline lands
    // one period out.
    {
        U64 deadline = 0;
        CHECK(FrameLimit_PlanWait(1000, P, &deadline) == 0);
        CHECK(deadline == 1000 + P);
    }

    // Drift-free pacing: early frames wait to an arithmetic sequence of
    // deadlines regardless of their rendering cost within a slot.
    {
        U64 deadline = 0;
        U64 now = 1000;
        CHECK(FrameLimit_PlanWait(now, P, &deadline) == 0);
        for (int i = 1; i <= 5; i++) {
            now += 2000000;
            const U64 expectedDeadline = 1000 + (U64)i * P;
            const U64 wait = FrameLimit_PlanWait(now, P, &deadline);
            CHECK(wait == expectedDeadline - now);
            CHECK(deadline == expectedDeadline + P);
            now = expectedDeadline;
        }
    }

    // Small overruns keep the existing sequence; a long stall re-anchors one
    // period forward, so the next frame still waits rather than bursting.
    {
        U64 deadline = 0;
        FrameLimit_PlanWait(0, P, &deadline);
        CHECK(FrameLimit_PlanWait(P + P / 2, P, &deadline) == 0);
        CHECK(deadline == 2 * P);
        CHECK(FrameLimit_PlanWait(10 * P, P, &deadline) == 0);
        CHECK(deadline == 11 * P);
        CHECK(FrameLimit_PlanWait(10 * P + 1000000, P, &deadline) ==
              P - 1000000);
        CHECK(deadline == 12 * P);
    }

    // Exactly at the re-anchor boundary is still a small overrun.
    {
        U64 deadline = 0;
        FrameLimit_PlanWait(0, P, &deadline);
        CHECK(FrameLimit_PlanWait(P + FRAME_LIMIT_REANCHOR_PERIODS * P, P,
                                  &deadline) == 0);
        CHECK(deadline == 2 * P);
    }

    // Exercise the production Window paced-present policy with no real clock
    // or wait. Changing the cap resets its deadline; disabling it prevents a
    // wait and keeps the deadline clear.
    {
        ResetWindowPolicy();
        s_nowNs = 1000;
        Window_SetFrameLimit(60);
        Window_TestPresentFrame(true);
        CHECK(Window_TestFrameLimitPresentCount() == 1);
        CHECK(s_waitCount == 0);
        CHECK(Window_TestFrameLimitDeadlineNs() == 1000 + P);

        s_nowNs = 2000;
        Window_TestPresentFrame(true);
        CHECK(s_waitCount == 1);
        CHECK(s_waits[0] == 1000 + P - 2000);
        CHECK(Window_TestFrameLimitDeadlineNs() == 1000 + 2 * P);

        Window_SetFrameLimit(30);
        CHECK(Window_TestFrameLimitDeadlineNs() == 0);
        s_nowNs = 3000;
        Window_TestPresentFrame(true);
        CHECK(s_waitCount == 1);
        CHECK(Window_TestFrameLimitDeadlineNs() == 3000 +
              (U64)SDL_NS_PER_SECOND / 30);

        Window_SetFrameLimit(0);
        CHECK(Window_TestFrameLimitPeriodNs() == 0);
        CHECK(Window_TestFrameLimitDeadlineNs() == 0);
        Window_TestPresentFrame(true);
        CHECK(s_waitCount == 1);
        CHECK(Window_TestFrameLimitDeadlineNs() == 0);
    }

    // The resize event reaches the real event-driven repaint path, but that
    // repaint never consumes a pacing wait or deadline slot.
    {
        ResetWindowPolicy();
        Window_SetFrameLimit(60);
        s_nowNs = 1000;
        Window_TestPresentFrame(true);
        const U64 deadlineBeforeResize = Window_TestFrameLimitDeadlineNs();
        const U32 presentsBeforeResize = Window_TestFrameLimitPresentCount();

        SDL_Event event;
        SDL_zero(event);
        event.type = SDL_EVENT_WINDOW_RESIZED;
        s_nowNs = 2000;
        HandleEventsWindow(&event);
        CHECK(Window_TestFrameLimitPresentCount() == presentsBeforeResize + 1);
        CHECK(s_waitCount == 0);
        CHECK(Window_TestFrameLimitDeadlineNs() == deadlineBeforeResize);
    }

    // The Window API treats non-positive values as disabled. Configuration and
    // console validation are source-owned by PERSO/CONSOLE; their accepted
    // 15..240 range is pinned above without mutating persisted configuration.
    {
        ResetWindowPolicy();
        Window_SetFrameLimit(-1);
        CHECK(Window_TestFrameLimitPeriodNs() == 0);
        CHECK(Window_TestFrameLimitDeadlineNs() == 0);
    }

    std::printf("test_frame_limit: all checks passed\n");
    return 0;
}
