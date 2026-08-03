#ifndef UI_SCALE_H
#define UI_SCALE_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Integer UI scale for the in-game interface (DESIGN.md §4).
 *
 * The interface is drawn with a fixed 8-px bitmap face into a framebuffer that
 * ranges from 640x480 to 1920x1080. Historically the config screen was a fixed
 * 620-px-wide block, merely CENTRED at larger framebuffers -- which at 1080p
 * leaves a postage stamp of unreadable text in the middle of the screen. This
 * derives a scale factor so every UI metric grows with the framebuffer.
 *
 * INTEGER ONLY, and that is the whole point rather than a simplification: the
 * bitmap face has no hinting, so a fractional scale resamples glyph stems to
 * uneven widths and destroys the crispness that is the original UI's one real
 * asset. 1.5x looks worse than 1x.
 *
 * Keyed to HEIGHT, not width: the text must stay legible, and legibility tracks
 * vertical resolution -- an ultrawide framebuffer has no more room for taller
 * glyphs than its height allows.
 *
 * Pure function of one number, so it is host-tested (tests/ui_scale) with no
 * engine state. Thresholds are DESIGN.md's table:
 *     h <  600 -> 1      (640x480, 848x480)
 *     h <  900 -> 2      (960x540, 1280x720)
 *     else     -> 3      (1920x1080)
 */
U32 UiScale_FromHeight(U32 framebufferHeight);

/* Largest integer scale <= UiScale_Current() at which `rows` rows plus fixed
 * chrome still fit in `availableHeight`.
 *
 * Uniform scaling does not survive contact with a long list, and the config
 * screen is the proof: 36 remappable actions at a 10-px pitch need ~415 px at
 * scale 1, but ~1225 px at scale 3 -- more than a 1080p framebuffer has. Without
 * this cap the bottom of the list, including the accept/cancel row, is simply
 * off-screen at the resolution the scale was introduced to serve.
 *
 * So the height-keyed scale is a CEILING (how large text may be for legibility),
 * and this is the floor imposed by content. Returns at least 1: a screen whose
 * content cannot fit even at scale 1 has a layout problem this cannot solve, and
 * clamping to 0 would hide it behind invisible UI.
 *
 * Pure; host-tested.
 */
U32 UiScale_FitRows(U32 rows, U32 rowPitchAtScale1, U32 chromeAtScale1,
                    U32 availableHeight);

/* Same reduction, with the ceiling supplied instead of read from the live
   framebuffer. This is the testable form: UiScale_FitRows is a thin wrapper
   that passes UiScale_Current(). Without it the cap could not be exercised at
   all under the host test, where UiScale_Current() is pinned to 1 and the
   reduction loop is therefore never entered -- which is exactly how the first
   version's cap tests came to be vacuous. */
U32 UiScale_FitRowsFrom(U32 ceiling, U32 rows, U32 rowPitchAtScale1,
                        U32 chromeAtScale1, U32 availableHeight);

/* How many rows of a scrolling list fit in `availableHeight` at `scale`, capped
 * at `maxRows`.
 *
 * The companion to UiScale_FitRows, and the two express opposite policies for
 * the same conflict between legibility and list length:
 *
 *   - UiScale_FitRows shrinks the TEXT until the whole list fits. Right for a
 *     screen that must show everything at once.
 *   - This keeps the text at the chosen scale and shows a WINDOW onto the list.
 *     Right for a screen whose caller can scroll, which is what lets the config
 *     screen's 36 actions benefit from scale 2 at 720p: capping the scale to fit
 *     all 36 pinned that resolution at scale 1 forever (DESIGN.md §4).
 *
 * Returns at least 1 whenever maxRows is non-zero, including when chrome alone
 * overflows the framebuffer: a visible focused row beats an empty panel, and
 * such a screen has a layout problem that a row count cannot fix.
 *
 * Pure; host-tested.
 */
U32 UiScale_VisibleRows(U32 scale, U32 rowPitchAtScale1, U32 chromeAtScale1,
                        U32 availableHeight, U32 maxRows);

/* New first-visible-row index that brings `selected` into a `visible`-row window
 * over a `total`-row list, given the current `scroll`.
 *
 * Minimal movement: a selection already inside the window does not move it, so
 * the list stays put while the player walks around within a page and scrolls
 * only when focus would otherwise leave the screen. Returns 0 whenever the
 * whole list fits, which is what keeps the un-paginated 640x480 layout
 * bit-identical rather than merely equivalent.
 *
 * Callers own the question of what `selected` means when focus is somewhere
 * other than the list (the config screen's footer rows, for instance) -- this
 * only answers where the window goes for a row in the list.
 *
 * Pure; host-tested, which is the point of it living here rather than inline in
 * the screen: the transitions are the part most likely to regress.
 */
U32 UiScale_ScrollFollow(U32 scroll, U32 selected, U32 visible, U32 total);

/* Current scale, derived from the live framebuffer (ModeDesiredY). Recomputed
   rather than cached, so a runtime resolution switch (Res_Switch) is picked up
   without a separate invalidation path. */
U32 UiScale_Current(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_SCALE_H */
