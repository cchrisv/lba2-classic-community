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

    /* ---- Visible-row window (pagination) -------------------------------- */
    {
        /* Same config-screen metrics as the cap block above. */
        const unsigned ROWS = 36, PITCH = 10, CHROME = 115;

        /* 640x480 at scale 1 fits the whole list, so pagination must be inert
           there and the classic layout must not gain a scrollbar's worth of
           behaviour it never had: (480-115)/10 = 36.5 -> capped at 36. */
        unsigned v480 = (unsigned)UiScale_VisibleRows(1, PITCH, CHROME, 480, ROWS);
        check(v480 == ROWS, "rows: 640x480 scale 1 shows all", 480, v480, ROWS);

        /* 720p at scale 2 -- the case pagination exists for. Capping the scale
           to fit all 36 rows pinned this resolution to scale 1; with a window,
           (720-230)/20 = 24 rows are visible at double size. */
        unsigned v720 = (unsigned)UiScale_VisibleRows(2, PITCH, CHROME, 720, ROWS);
        check(v720 == 24, "rows: 1280x720 scale 2 shows 24", 720, v720, 24);

        /* 1080p at scale 3: (1080-345)/30 = 24.5 -> 24. */
        unsigned v1080 = (unsigned)UiScale_VisibleRows(3, PITCH, CHROME, 1080, ROWS);
        check(v1080 == 24, "rows: 1920x1080 scale 3 shows 24", 1080, v1080, 24);

        /* Never exceeds the list length even with height to spare. */
        unsigned vBig = (unsigned)UiScale_VisibleRows(1, PITCH, CHROME, 4000, ROWS);
        check(vBig == ROWS, "rows: capped at maxRows", 4000, vBig, ROWS);

        /* Floor is 1 while the list is non-empty, including when chrome alone
           overflows: an empty panel would hide the layout bug. */
        unsigned vTiny = (unsigned)UiScale_VisibleRows(3, PITCH, CHROME, 100, ROWS);
        check(vTiny == 1, "rows: floor is 1 when chrome overflows", 100, vTiny, 1);

        /* Exactly chrome-sized is the boundary of that floor. */
        unsigned vExactChrome = (unsigned)UiScale_VisibleRows(1, PITCH, CHROME, CHROME, ROWS);
        check(vExactChrome == 1, "rows: chrome-exact floors to 1", CHROME, vExactChrome, 1);

        /* One pitch above chrome is the first row that genuinely fits. */
        unsigned vOne = (unsigned)UiScale_VisibleRows(1, PITCH, CHROME, CHROME + PITCH, ROWS);
        check(vOne == 1, "rows: one row above chrome", CHROME + PITCH, vOne, 1);

        /* An empty list has no rows to show -- distinct from the floor above,
           which only applies while there is something to draw. */
        unsigned vNone = (unsigned)UiScale_VisibleRows(1, PITCH, CHROME, 480, 0);
        check(vNone == 0, "rows: empty list shows none", 480, vNone, 0);

        /* Degenerate pitch must not divide by zero. */
        unsigned vNoPitch = (unsigned)UiScale_VisibleRows(1, 0, CHROME, 480, ROWS);
        check(vNoPitch == 0, "rows: zero pitch is not a crash", 480, vNoPitch, 0);

        /* Scale 0 is defensive; it must behave as scale 1, not divide by zero. */
        unsigned vZeroScale = (unsigned)UiScale_VisibleRows(0, PITCH, CHROME, 480, ROWS);
        check(vZeroScale == ROWS, "rows: zero scale floors to 1", 480, vZeroScale, ROWS);

        /* More height never shows fewer rows, at fixed scale. */
        for (unsigned h = 120; h <= 1200; h += 7) {
            unsigned a = (unsigned)UiScale_VisibleRows(2, PITCH, CHROME, h, ROWS);
            unsigned b = (unsigned)UiScale_VisibleRows(2, PITCH, CHROME, h + 7, ROWS);
            check(b >= a, "rows: monotonic in height", h, b, a);
        }
    }

    /* ---- Scroll follow ---------------------------------------------------- */
    {
        const unsigned TOTAL = 36, VIS = 24;

        /* The whole list fitting must pin the window at 0 -- this is what keeps
           640x480 bit-identical to the un-paginated layout, not merely close. */
        check(UiScale_ScrollFollow(0, 35, TOTAL, TOTAL) == 0,
              "follow: full list never scrolls", 35,
              (unsigned)UiScale_ScrollFollow(0, 35, TOTAL, TOTAL), 0);
        check(UiScale_ScrollFollow(0, 0, TOTAL + 10, TOTAL) == 0,
              "follow: window larger than list", 0,
              (unsigned)UiScale_ScrollFollow(0, 0, TOTAL + 10, TOTAL), 0);

        /* Minimal movement: a selection already on screen leaves it alone. */
        check(UiScale_ScrollFollow(5, 5, VIS, TOTAL) == 5,
              "follow: top of window is stable", 5,
              (unsigned)UiScale_ScrollFollow(5, 5, VIS, TOTAL), 5);
        check(UiScale_ScrollFollow(5, 28, VIS, TOTAL) == 5,
              "follow: bottom of window is stable", 28,
              (unsigned)UiScale_ScrollFollow(5, 28, VIS, TOTAL), 5);

        /* Stepping one past each edge scrolls by exactly one row. */
        check(UiScale_ScrollFollow(5, 4, VIS, TOTAL) == 4,
              "follow: step above window", 4,
              (unsigned)UiScale_ScrollFollow(5, 4, VIS, TOTAL), 4);
        check(UiScale_ScrollFollow(5, 29, VIS, TOTAL) == 6,
              "follow: step below window", 29,
              (unsigned)UiScale_ScrollFollow(5, 29, VIS, TOTAL), 6);

        /* The last row pins the window to the end -- never past it, which would
           show blank rows under the final entry. */
        check(UiScale_ScrollFollow(0, TOTAL - 1, VIS, TOTAL) == TOTAL - VIS,
              "follow: last row clamps to end", TOTAL - 1,
              (unsigned)UiScale_ScrollFollow(0, TOTAL - 1, VIS, TOTAL), TOTAL - VIS);

        /* Jumping to row 0 (the wrap from the footer) returns to the top. */
        check(UiScale_ScrollFollow(TOTAL - VIS, 0, VIS, TOTAL) == 0,
              "follow: first row returns to top", 0,
              (unsigned)UiScale_ScrollFollow(TOTAL - VIS, 0, VIS, TOTAL), 0);

        /* A scroll left stale beyond the end is pulled back into range. */
        check(UiScale_ScrollFollow(TOTAL, 0, VIS, TOTAL) == 0,
              "follow: over-scrolled state recovers", 0,
              (unsigned)UiScale_ScrollFollow(TOTAL, 0, VIS, TOTAL), 0);
        check(UiScale_ScrollFollow(TOTAL, TOTAL - 1, VIS, TOTAL) == TOTAL - VIS,
              "follow: over-scrolled clamps to end", TOTAL - 1,
              (unsigned)UiScale_ScrollFollow(TOTAL, TOTAL - 1, VIS, TOTAL), TOTAL - VIS);

        /* Out-of-range selection must not read past the list. */
        check(UiScale_ScrollFollow(0, TOTAL + 5, VIS, TOTAL) == TOTAL - VIS,
              "follow: selection past end is clamped", TOTAL + 5,
              (unsigned)UiScale_ScrollFollow(0, TOTAL + 5, VIS, TOTAL), TOTAL - VIS);

        /* A single-row window still tracks, and never underflows at row 0. */
        check(UiScale_ScrollFollow(0, 0, 1, TOTAL) == 0,
              "follow: single-row window at top", 0,
              (unsigned)UiScale_ScrollFollow(0, 0, 1, TOTAL), 0);
        check(UiScale_ScrollFollow(0, 7, 1, TOTAL) == 7,
              "follow: single-row window tracks", 7,
              (unsigned)UiScale_ScrollFollow(0, 7, 1, TOTAL), 7);

        /* Degenerate window is defensive, not reachable; must not divide or
           underflow its way into a wild offset. */
        check(UiScale_ScrollFollow(3, 9, 0, TOTAL) == 0,
              "follow: zero window floors to 0", 9,
              (unsigned)UiScale_ScrollFollow(3, 9, 0, TOTAL), 0);

        /* THE INVARIANT, over every reachable state: the selected row always
           lands inside the returned window, and the window never runs off
           either end. Walking it exhaustively is what makes the wrap and clamp
           cases above regression-proof rather than merely spot-checked. */
        for (unsigned vis = 1; vis <= TOTAL; vis++) {
            for (unsigned scroll = 0; scroll <= TOTAL; scroll++) {
                for (unsigned sel = 0; sel < TOTAL; sel++) {
                    unsigned got = (unsigned)UiScale_ScrollFollow(scroll, sel, vis, TOTAL);
                    unsigned span = (vis >= TOTAL) ? TOTAL : vis;
                    check(sel >= got && sel < got + span,
                          "follow: selection always visible", sel, got, scroll);
                    check(got + span <= TOTAL, "follow: window stays in range",
                          sel, got + span, TOTAL);
                }
            }
        }
    }

    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("PASS: thresholds, curated modes, monotonicity, floor, content cap\n");
    return 0;
}
