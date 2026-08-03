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

    /* Content-aware cap, exercised through the ceiling-taking form so the
       reduction loop actually runs. The previous version called the wrapper,
       whose ceiling is pinned to 1 under the test define, so no reduction ever
       happened and the cap was untested. */
    {
        /* CONFIG.CPP's real numbers: 36 rows, 10-px pitch, 115-px chrome
           (CFG_Y0 10 + list remainder 35 + gap 5 + menu 40 + gap 5 + status 20).
           Total at scale 1 = 475. */
        const unsigned ROWS = 36, PITCH = 10, CHROME = 115;

        /* 1080p: scale 3 needs 1425 (over), scale 2 needs 950 -> 2. */
        unsigned s1080 = (unsigned)UiScale_FitRowsFrom(3, ROWS, PITCH, CHROME, 1080);
        check(s1080 == 2, "cap: 1920x1080 -> 2", 1080, s1080, 2);

        /* 1600x900: ceiling is 3; 3 needs 1425 and 2 needs 950, both over 900,
           so it must fall to 1. The first version used chrome=55, computed
           830 <= 900, wrongly allowed 2, and pushed the status block 50 px
           off-screen. This case is that bug. */
        unsigned s900 = (unsigned)UiScale_FitRowsFrom(3, ROWS, PITCH, CHROME, 900);
        check(s900 == 1, "cap: 1600x900 -> 1 (not 2)", 900, s900, 1);

        /* 720p: ceiling 2 needs 950 > 720 -> 1. */
        unsigned s720 = (unsigned)UiScale_FitRowsFrom(2, ROWS, PITCH, CHROME, 720);
        check(s720 == 1, "cap: 1280x720 -> 1", 720, s720, 1);

        /* Exact-fit boundary: 950 available is exactly scale 2. */
        unsigned sExact = (unsigned)UiScale_FitRowsFrom(3, ROWS, PITCH, CHROME, 950);
        check(sExact == 2, "cap: exact fit at 950", 950, sExact, 2);

        /* One pixel short of exact fit must step down. */
        unsigned sShort = (unsigned)UiScale_FitRowsFrom(3, ROWS, PITCH, CHROME, 949);
        check(sShort == 1, "cap: 949 steps down", 949, sShort, 1);

        /* Never returns 0, even when nothing fits: invisible UI would hide the
           layout problem instead of surfacing it. */
        unsigned sTiny = (unsigned)UiScale_FitRowsFrom(3, ROWS, PITCH, CHROME, 10);
        check(sTiny == 1, "cap: floor is 1", 10, sTiny, 1);

        /* A ceiling of 0 is defensive, not reachable, but must not underflow. */
        unsigned sZero = (unsigned)UiScale_FitRowsFrom(0, ROWS, PITCH, CHROME, 1080);
        check(sZero == 1, "cap: zero ceiling floors to 1", 1080, sZero, 1);
    }

    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("PASS: thresholds, curated modes, monotonicity, floor, content cap\n");
    return 0;
}
