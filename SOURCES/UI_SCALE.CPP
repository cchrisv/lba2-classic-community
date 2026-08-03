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
