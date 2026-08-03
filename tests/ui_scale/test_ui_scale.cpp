/* Host test for the UI scale derivation (SOURCES/UI_SCALE.CPP, DESIGN.md §4).
 *
 * Pure function of framebuffer height, so it is tested without engine state.
 * What this pins:
 *   1. The exact DESIGN.md thresholds, including both boundary values, because
 *      an off-by-one at 600 or 900 silently gives 1080p the 720p layout.
 *   2. Monotonicity across the whole legal height range (200..1080 per
 *      RES_CATALOG) -- a taller framebuffer must never scale DOWN.
 *   3. Integer-only results >= 1. A zero would collapse every derived metric;
 *      a fractional scale is impossible by type but the >=1 floor is what
 *      protects the pre-init window (ModeDesiredY == 0).
 */
#include "UI_SCALE.H"

#include <cstdio>

static int failures = 0;

static void check(bool ok, const char *what, unsigned h, unsigned got, unsigned want) {
    if (ok)
        return;
    std::fprintf(stderr, "FAIL %s: height=%u got=%u want=%u\n", what, h, got, want);
    failures++;
}

int main() {
    /* Exact thresholds, both sides of each boundary. */
    struct { unsigned h, want; } cases[] = {
        {200, 1}, {480, 1}, {540, 1}, {599, 1},   /* below 600 */
        {600, 2}, {720, 2}, {800, 2}, {899, 2},   /* 600..899  */
        {900, 3}, {1080, 3},                       /* 900+      */
    };
    for (const auto &c : cases) {
        unsigned got = (unsigned)UiScale_FromHeight(c.h);
        check(got == c.want, "threshold", c.h, got, c.want);
    }

    /* The curated modes from DESIGN.md §4 land where the table says. */
    check(UiScale_FromHeight(480) == 1, "640x480/848x480", 480, (unsigned)UiScale_FromHeight(480), 1);
    check(UiScale_FromHeight(540) == 1, "960x540", 540, (unsigned)UiScale_FromHeight(540), 1);
    check(UiScale_FromHeight(720) == 2, "1280x720", 720, (unsigned)UiScale_FromHeight(720), 2);
    check(UiScale_FromHeight(1080) == 3, "1920x1080", 1080, (unsigned)UiScale_FromHeight(1080), 3);

    /* Monotonic and >= 1 across the whole legal range. A taller framebuffer
       must never produce a smaller UI. */
    unsigned prev = 0;
    for (unsigned h = 200; h <= 1080; h++) {
        unsigned s = (unsigned)UiScale_FromHeight(h);
        if (s < 1) {
            std::fprintf(stderr, "FAIL floor: height=%u gave %u\n", h, s);
            failures++;
        }
        if (s < prev) {
            std::fprintf(stderr, "FAIL monotonic: height=%u gave %u after %u\n", h, s, prev);
            failures++;
        }
        prev = s;
    }

    /* Content-aware cap. Under LBA2_UI_SCALE_TEST, UiScale_Current() is pinned
       to 1, so these assert the cap never EXCEEDS the ceiling and never drops
       below 1 -- the shape of the rule, independent of framebuffer height. */
    {
        /* Fits trivially: capped by the ceiling, not by content. */
        unsigned s1 = (unsigned)UiScale_FitRows(36, 10, 55, 10000);
        check(s1 == 1, "fit: ceiling-bound", 0, s1, 1);

        /* Cannot fit even at scale 1 -> still 1, never 0. Invisible UI would
           hide the layout problem rather than surface it. */
        unsigned s0 = (unsigned)UiScale_FitRows(36, 10, 55, 10);
        check(s0 == 1, "fit: floor is 1", 0, s0, 1);

        /* Zero rows is a degenerate but reachable case (an empty list). */
        unsigned sz = (unsigned)UiScale_FitRows(0, 10, 55, 480);
        check(sz >= 1, "fit: zero rows", 0, sz, 1);
    }

    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("PASS: thresholds, curated modes, monotonicity, floor, content cap\n");
    return 0;
}
