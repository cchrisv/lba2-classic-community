#ifndef TOON_FILTER_H
#define TOON_FILTER_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* The game-side half of the toon filter (see LIB386/H/GL/GPU_PRESENT.H for the
 * pass itself, and docs/GFX_OPTIONS.md for what it looks like).
 *
 * TWO THINGS LIVE HERE. First, the depth provider: the presenter needs this
 * frame's Z-buffer to draw geometric outlines, and `PtrZBuffer` is engine state
 * that LIB386 may not reach for on its own -- it is the platform layer, so the
 * game hands it over rather than being read. Second, the setting: which state
 * the filter is in, whether the player can change it right now, and the words
 * the menu prints.
 *
 * WHERE THE SETTING ACTUALLY LIVES: in the presenter, not here. There is no
 * second copy of the flag to drift out of step with it, and the presenter
 * remembers a request made before it is up -- which is what lets the cfg value
 * be applied at boot, before the GL context exists.
 *
 * WHY THE Z-BUFFER IS NOT ALWAYS THERE, AND WHAT IS IN IT WHEN IT IS. Only the
 * exterior decor pass fills one. AffGrilleExt (SOURCES/EXTFUNC.CPP) selects the
 * FILL_POLY_FOG_ZBUFFER filler bank, clears the buffer, draws the horizon, the
 * terrain and the sky through it, then switches back to FILL_POLY_TEXTURES --
 * after which AffScene selects FILL_POLY_FOG for the sorted actors, sprites,
 * extras and shadows. Neither of those banks writes depth, so THE Z-BUFFER
 * DESCRIBES THE LANDSCAPE AND NOTHING ELSE: cliff edges and the terrain/sky
 * horizon are in it, characters are not. Outlining characters is the colour
 * detector's job, and in the interiors -- isometric brick blits with their own
 * occlusion masks, no depth written anywhere -- it is the only job. */

/* Register the depth provider with the presenter. Called once at startup. */
void ToonFilter_Register(void);

/* Turn the filter on or off. Returns the state it is actually in afterwards,
 * which is not always what was asked for: switching on allocates, and a
 * failure to allocate leaves it off (and logs why) rather than half-on. */
S32 ToonFilter_Set(S32 on);
S32 ToonFilter_IsOn(void);

/* Whether a change would have any visible effect right now. The filter is a
 * pass in the GPU present path, so with that path inactive -- Gpu=0, or a
 * session that fell back to the software presenter -- the setting is still
 * remembered and persisted, it simply does not draw. The menu says so rather
 * than offering a toggle that appears to do nothing. */
S32 ToonFilter_IsAvailable(void);

/* Apply a value read from lba2.cfg. Separate from Set because boot ordering
 * matters: this runs before the GL context exists, where Set's allocation
 * cannot happen and the presenter just records the request. */
void ToonFilter_ApplyConfig(S32 on);

#ifdef __cplusplus
}
#endif

#endif /* TOON_FILTER_H */
