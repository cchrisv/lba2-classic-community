#include "UI_SCALE.H"

#ifndef LBA2_UI_SCALE_TEST
#include <SVGA/SCREEN.H>
#endif

/* DESIGN.md §4. See UI_SCALE.H for why this is integer-only and height-keyed. */
U32 UiScale_FromHeight(U32 framebufferHeight) {
    if (framebufferHeight < 600)
        return 1;
    if (framebufferHeight < 900)
        return 2;
    return 3;
}

U32 UiScale_FitRowsFrom(U32 ceiling, U32 rows, U32 rowPitchAtScale1,
                        U32 chromeAtScale1, U32 availableHeight) {
    U32 scale = (ceiling < 1) ? 1 : ceiling;
    while (scale > 1) {
        const U32 needed = (rows * rowPitchAtScale1 + chromeAtScale1) * scale;
        if (needed <= availableHeight)
            break;
        scale--;
    }
    return scale;
}

U32 UiScale_FitRows(U32 rows, U32 rowPitchAtScale1, U32 chromeAtScale1,
                    U32 availableHeight) {
    return UiScale_FitRowsFrom(UiScale_Current(), rows, rowPitchAtScale1,
                               chromeAtScale1, availableHeight);
}

U32 UiScale_VisibleRows(U32 scale, U32 rowPitchAtScale1, U32 chromeAtScale1,
                        U32 availableHeight, U32 maxRows) {
    U32 pitch;
    U32 chrome;
    U32 rows;

    if (scale < 1)
        scale = 1;

    pitch = rowPitchAtScale1 * scale;
    chrome = chromeAtScale1 * scale;

    if (pitch == 0 || maxRows == 0)
        return 0;

    /* Chrome can exceed the framebuffer at a scale the caller picked for other
       reasons; report 1 rather than 0 so the focused row is still drawn. A
       screen in that state has a layout problem no row count can fix, and
       returning 0 would hide it behind an empty panel. */
    if (availableHeight <= chrome)
        return 1;

    rows = (availableHeight - chrome) / pitch;

    if (rows < 1)
        return 1;
    if (rows > maxRows)
        return maxRows;
    return rows;
}

U32 UiScale_ScrollFollow(U32 scroll, U32 selected, U32 visible, U32 total) {
    U32 last;

    /* Whole list on screen: there is no window to move, and returning 0 keeps
       the un-paginated layout bit-identical rather than merely equivalent. */
    if (visible == 0 || visible >= total)
        return 0;

    if (selected >= total)
        selected = total - 1;

    if (selected < scroll)
        scroll = selected;
    else if (selected >= scroll + visible)
        /* selected >= visible here, so this cannot underflow. */
        scroll = selected - visible + 1;

    /* Never scroll past the end and leave blank rows below the last entry.
       visible < total above, so this subtraction is safe. */
    last = total - visible;
    if (scroll > last)
        scroll = last;

    return scroll;
}

U32 UiScale_Current(void) {
#ifdef LBA2_UI_SCALE_TEST
    return 1;
#else
    /* Guard the pre-video-init window: ModeDesiredY is 0 until CreateWindowSurface
       runs, and a scale of 0 would collapse every derived metric to nothing. */
    if (ModeDesiredY == 0)
        return 1;
    return UiScale_FromHeight(ModeDesiredY);
#endif
}
