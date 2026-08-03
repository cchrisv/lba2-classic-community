/* P3 present-path state machine (research/P3-composition-contract-v6.md §7).
 *
 * The transition is a pure function of (state, event), so this does not sample
 * behaviour: it compares all 60 state x event cells against a literal matrix
 * transcribed from §7, then asserts the invariants that outlive the table. */
#include <cstdio>
#include <SYSTEM/GPU_PRESENT_STATE.H>

static int failures = 0;

static void check(bool ok, const char *what, T_GpuPresentState from,
                  T_GpuPresentEvent ev, T_GpuPresentState got,
                  T_GpuPresentState want) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s: %s + ev%d -> %s (want %s)\n", what,
                     GpuPresent_StateName(from), (int)ev,
                     GpuPresent_StateName(got), GpuPresent_StateName(want));
        failures++;
    }
}

static void expect(T_GpuPresentState from, T_GpuPresentEvent ev,
                   T_GpuPresentState want, const char *what) {
    T_GpuPresentState got = GpuPresent_Next(from, ev);
    check(got == want, what, from, ev, got, want);
}

int main() {
    const T_GpuPresentState ALL[] = {
        GPU_PRESENT_SOFTWARE, GPU_PRESENT_INIT, GPU_PRESENT_ACTIVE,
        GPU_PRESENT_RECOVERING, GPU_PRESENT_FALLBACK, GPU_PRESENT_SHUTDOWN};
    const int NSTATES = 6, NEVENTS = 10;

    /* ---- the contract's table, transition by transition ---- */
    expect(GPU_PRESENT_SOFTWARE, GPU_EV_OPT_IN, GPU_PRESENT_INIT, "opt-in");
    expect(GPU_PRESENT_INIT, GPU_EV_INIT_OK, GPU_PRESENT_ACTIVE, "init ok");
    expect(GPU_PRESENT_INIT, GPU_EV_INIT_FAILED, GPU_PRESENT_FALLBACK, "init failed");
    expect(GPU_PRESENT_ACTIVE, GPU_EV_CONTEXT_LOST, GPU_PRESENT_RECOVERING, "context lost");
    expect(GPU_PRESENT_ACTIVE, GPU_EV_PRESENT_FAILED, GPU_PRESENT_RECOVERING, "present failed");
    expect(GPU_PRESENT_ACTIVE, GPU_EV_RESIZE_FAILED_DIRTY, GPU_PRESENT_RECOVERING, "resize dirty");
    expect(GPU_PRESENT_RECOVERING, GPU_EV_RECOVERED, GPU_PRESENT_ACTIVE, "recovered");
    expect(GPU_PRESENT_RECOVERING, GPU_EV_RECOVERY_EXHAUSTED, GPU_PRESENT_FALLBACK, "exhausted");

    /* THE correction the contract makes over its own earlier draft: a resize
       that fails but rolls back cleanly must NOT tear down known-good
       resources, because that opens a route to permanent software fallback
       under nothing worse than transient memory pressure. */
    expect(GPU_PRESENT_ACTIVE, GPU_EV_RESIZE_FAILED_ROLLED_BACK, GPU_PRESENT_ACTIVE,
           "clean rollback stays active");

    /* ---- invariants over the whole table ---- */

    /* Shutdown is reachable from every state, including mid-init and
       mid-recovery, which the contract requires to be safe. */
    for (int i = 0; i < NSTATES; i++)
        expect(ALL[i], GPU_EV_SHUTDOWN, GPU_PRESENT_SHUTDOWN, "shutdown from anywhere");

    /* Fallback is terminal for the session: nothing but shutdown leaves it. A
       path back to the GPU would let a hard-failed renderer oscillate under a
       player mid-game. */
    for (int e = 0; e < NEVENTS; e++) {
        T_GpuPresentEvent ev = (T_GpuPresentEvent)e;
        if (ev == GPU_EV_SHUTDOWN) continue;
        expect(GPU_PRESENT_FALLBACK, ev, GPU_PRESENT_FALLBACK, "fallback terminal");
        expect(GPU_PRESENT_SHUTDOWN, ev, GPU_PRESENT_SHUTDOWN, "shutdown terminal");
    }

    /* An event that is meaningless in a state leaves it untouched, so firing
       events out of order cannot drive the machine somewhere unsanctioned. */
    expect(GPU_PRESENT_SOFTWARE, GPU_EV_INIT_OK, GPU_PRESENT_SOFTWARE, "no skipping init");
    expect(GPU_PRESENT_SOFTWARE, GPU_EV_CONTEXT_LOST, GPU_PRESENT_SOFTWARE, "software ignores loss");
    expect(GPU_PRESENT_ACTIVE, GPU_EV_OPT_IN, GPU_PRESENT_ACTIVE, "already active");
    expect(GPU_PRESENT_INIT, GPU_EV_RECOVERED, GPU_PRESENT_INIT, "init ignores recovered");

    /* A further loss while recovering restarts recovery rather than escalating
       to fallback -- backgrounding twice in quick succession is ordinary on
       Android and must not cost the session its GPU path. */
    expect(GPU_PRESENT_RECOVERING, GPU_EV_CONTEXT_LOST, GPU_PRESENT_RECOVERING, "loss while recovering");

    /* THE table, transcribed from contract §7 as a literal matrix, and every
       one of the 60 cells compared.

       An earlier version of this test looped over all pairs but only asserted
       that the result was *some* valid enum value -- which an implementation
       returning SOFTWARE for almost everything would have passed, while the
       comment claimed the pairs were checked. This is that claim made true.

       Rows are states in ALL[] order; columns are events in enum order:
       OPT_IN, INIT_OK, INIT_FAILED, CONTEXT_LOST, PRESENT_FAILED,
       RESIZE_ROLLED_BACK, RESIZE_DIRTY, RECOVERED, RECOVERY_EXHAUSTED, SHUTDOWN. */
    const T_GpuPresentState SW = GPU_PRESENT_SOFTWARE;
    const T_GpuPresentState IN = GPU_PRESENT_INIT;
    const T_GpuPresentState AC = GPU_PRESENT_ACTIVE;
    const T_GpuPresentState RC = GPU_PRESENT_RECOVERING;
    const T_GpuPresentState FB = GPU_PRESENT_FALLBACK;
    const T_GpuPresentState SD = GPU_PRESENT_SHUTDOWN;

    const T_GpuPresentState EXPECTED[6][10] = {
        /* software   */ { IN, SW, SW, SW, SW, SW, SW, SW, SW, SD },
        /* gpu_init   */ { IN, AC, FB, IN, IN, IN, IN, IN, IN, SD },
        /* gpu_active */ { AC, AC, AC, RC, RC, AC, RC, AC, AC, SD },
        /* recovering */ { RC, RC, RC, RC, RC, RC, RC, AC, FB, SD },
        /* fallback   */ { FB, FB, FB, FB, FB, FB, FB, FB, FB, SD },
        /* shutdown   */ { SD, SD, SD, SD, SD, SD, SD, SD, SD, SD },
    };

    for (int i = 0; i < NSTATES; i++) {
        for (int e = 0; e < NEVENTS; e++) {
            T_GpuPresentState got = GpuPresent_Next(ALL[i], (T_GpuPresentEvent)e);
            check(got == EXPECTED[i][e], "table cell", ALL[i],
                  (T_GpuPresentEvent)e, got, EXPECTED[i][e]);
        }
    }

    /* Exactly one presenter per state, and never zero except at shutdown:
       there is no frame during which nobody draws. */
    for (int i = 0; i < NSTATES; i++) {
        int gpu = GpuPresent_IsGpuPresenting(ALL[i]);
        int sw = GpuPresent_IsSoftwarePresenting(ALL[i]);
        bool ok = (ALL[i] == GPU_PRESENT_SHUTDOWN) ? (!gpu && !sw) : (gpu + sw == 1);
        check(ok, "exactly one presenter", ALL[i], GPU_EV_SHUTDOWN, ALL[i], ALL[i]);
    }

    /* The fallback EDGE detector. Note what is asserted and what is not: it
       reports the crossing, and staying in fallback is not a crossing. It does
       NOT enforce once-per-session -- it is pure, so the same pair answers TRUE
       every time it is asked, and the session flag belongs to the presenter
       that owns the state. Pinned here so the weaker guarantee cannot quietly
       be mistaken for the stronger one again. */
    check(GpuPresent_IsFallbackEntry(GPU_PRESENT_INIT, GPU_PRESENT_FALLBACK) == 1,
          "entry is an edge", GPU_PRESENT_INIT, GPU_EV_INIT_FAILED,
          GPU_PRESENT_FALLBACK, GPU_PRESENT_FALLBACK);
    check(GpuPresent_IsFallbackEntry(GPU_PRESENT_FALLBACK, GPU_PRESENT_FALLBACK) == 0,
          "staying is not an edge", GPU_PRESENT_FALLBACK, GPU_EV_PRESENT_FAILED,
          GPU_PRESENT_FALLBACK, GPU_PRESENT_FALLBACK);
    check(GpuPresent_IsFallbackEntry(GPU_PRESENT_ACTIVE, GPU_PRESENT_RECOVERING) == 0,
          "recovery is not a fallback", GPU_PRESENT_ACTIVE, GPU_EV_CONTEXT_LOST,
          GPU_PRESENT_RECOVERING, GPU_PRESENT_RECOVERING);
    check(GpuPresent_IsFallbackEntry(GPU_PRESENT_INIT, GPU_PRESENT_FALLBACK) == 1,
          "pure: same pair answers the same twice", GPU_PRESENT_INIT,
          GPU_EV_INIT_FAILED, GPU_PRESENT_FALLBACK, GPU_PRESENT_FALLBACK);

    /* ---- the session latch: the once-per-session guarantee the pure
       function could not hold, now tested where it actually lives ---- */
    {
        GpuPresent_ResetSession();
        check(GpuPresent_Current() == GPU_PRESENT_SOFTWARE, "session starts software",
              GPU_PRESENT_SOFTWARE, GPU_EV_OPT_IN, GpuPresent_Current(), GPU_PRESENT_SOFTWARE);
        check(GpuPresent_ConsumeFallbackNotice() == 0, "no notice at start",
              GPU_PRESENT_SOFTWARE, GPU_EV_OPT_IN, GPU_PRESENT_SOFTWARE, GPU_PRESENT_SOFTWARE);

        GpuPresent_Apply(GPU_EV_OPT_IN);
        GpuPresent_Apply(GPU_EV_INIT_FAILED);
        check(GpuPresent_Current() == GPU_PRESENT_FALLBACK, "init failure falls back",
              GPU_PRESENT_INIT, GPU_EV_INIT_FAILED, GpuPresent_Current(), GPU_PRESENT_FALLBACK);
        check(GpuPresent_ConsumeFallbackNotice() == 1, "notice raised once",
              GPU_PRESENT_INIT, GPU_EV_INIT_FAILED, GPU_PRESENT_FALLBACK, GPU_PRESENT_FALLBACK);
        check(GpuPresent_ConsumeFallbackNotice() == 0, "and consumed",
              GPU_PRESENT_FALLBACK, GPU_EV_INIT_FAILED, GPU_PRESENT_FALLBACK, GPU_PRESENT_FALLBACK);

        /* A driver that flaps must not produce a second notice. Fallback is
           terminal, so re-entry cannot happen from here -- but the latch is
           also independently guarded, and this pins that. */
        GpuPresent_Apply(GPU_EV_CONTEXT_LOST);
        GpuPresent_Apply(GPU_EV_RECOVERY_EXHAUSTED);
        check(GpuPresent_ConsumeFallbackNotice() == 0, "never announces twice",
              GPU_PRESENT_FALLBACK, GPU_EV_RECOVERY_EXHAUSTED, GPU_PRESENT_FALLBACK,
              GPU_PRESENT_FALLBACK);

        /* A session that recovers rather than failing says nothing at all. */
        GpuPresent_ResetSession();
        GpuPresent_Apply(GPU_EV_OPT_IN);
        GpuPresent_Apply(GPU_EV_INIT_OK);
        GpuPresent_Apply(GPU_EV_CONTEXT_LOST);
        GpuPresent_Apply(GPU_EV_RECOVERED);
        check(GpuPresent_Current() == GPU_PRESENT_ACTIVE, "recovered to active",
              GPU_PRESENT_RECOVERING, GPU_EV_RECOVERED, GpuPresent_Current(), GPU_PRESENT_ACTIVE);
        check(GpuPresent_ConsumeFallbackNotice() == 0, "recovery is silent",
              GPU_PRESENT_ACTIVE, GPU_EV_RECOVERED, GPU_PRESENT_ACTIVE, GPU_PRESENT_ACTIVE);
        GpuPresent_ResetSession();
    }

    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("PASS: all 60 table cells, terminals, presenter invariant, edge + session latch\n");
    return 0;
}
