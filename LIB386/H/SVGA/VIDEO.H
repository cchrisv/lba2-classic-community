#pragma once

#include <SYSTEM/ADELINE_TYPES.H>
#include <SYSTEM/LIMITS.H>

// -----------------------------------------------------------------------------
#ifdef __cplusplus
extern "C" {
#endif

// --- Public state ------------------------------------------------------------
extern void *Phys;
extern U32 ModeResX;                          ///< X resolution for Phys
extern U32 ModeResY;                          ///< Y resolution for Phys
extern U32 TabOffPhysLine[ADELINE_MAX_Y_RES]; ///< Line offsets for Phys

// --- Initialization ----------------------------------------------------------
bool InitVideo();
void EndVideo();

// --- Interface ---------------------------------------------------------------
bool CreateVideoSurface(U32 resX, U32 resY);

/** Free the Phys buffer and the SDL palette without taking the SDL_INIT_VIDEO
 *  subsystem down — paired with CreateVideoSurface for the runtime resolution
 *  switcher (docs/RUNTIME_RESOLUTION.md). EndVideo() is still the lifetime
 *  teardown called from EndAdeline. */
void DestroyVideoSurface();

/** Resize the Phys buffer in place (free + re-malloc at newW * newH) and
 *  recompute TabOffPhysLine. Palette stays. Used by the runtime resolution
 *  switcher; pairs with WINDOW.H ResizeWindowSurface. Returns true on
 *  success. */
bool ResizeVideoSurface(U32 newW, U32 newH);
U32 VideoSurfacePitch();
void LockVideoSurface();
void UnlockVideoSurface();
void WaitVideoSync();
void SetVideoPalette(const U8 src[], S32 startIdx, S32 count);
void SetVideoPaletteCol(S32 colorIdx, U8 r, U8 g, U8 b);
void SetVideoPaletteSync(const U8 src[]);
void CopyVideoArea(void *dst, const void *src, const U32 tabOffDst[],
                   const T_BOX *area);

void HandleEventsVideo(const void *event);

/** Optional overlay: called after Log→ARGB conversion, before present. pitch = row stride in bytes; palette_rgb = 256*3 bytes (R,G,B per entry). */
typedef void (*PrePresentFn)(U32 *frameBuffer, U32 pitch, U32 width, U32 height, const U8 *palette_rgb);
void SetPrePresentCallback(PrePresentFn fn);

/** Optional overlay rendered after the main pre-present callback. Used by the
 *  touch virtual gamepad overlay on Android so it draws on top of the console
 *  overlay. Same signature as PrePresentFn. */
void SetOverlayPrePresentCallback(PrePresentFn fn);

/** Optional timing taps around the present path (palette LUT scan + texture upload + GL submit + vsync wait).
    Both callbacks must be set together (or both NULL); called at most once per UnlockVideoSurface. */
typedef void (*PresentTimingFn)(void);
void SetPresentTimingCallbacks(PresentTimingFn begin, PresentTimingFn end);

/** Called once after every present, GPU or software.
 *
 *  The game layer hangs its capture products and its acceptance-gate
 *  comparisons here rather than inside the present itself, so this library
 *  keeps knowing nothing about consoles, screenshots or acceptance tests.
 *  Unlike the PrePresent callbacks it receives no framebuffer: by this point
 *  the frame is on screen, and anything that wants its pixels must ask the
 *  presenter for a capture (which is counted -- see
 *  research/P3-composition-contract-v6.md §10's readback policy). */
typedef void (*PostPresentFn)(void);
void SetPostPresentCallback(PostPresentFn fn);

/** The live 256-entry ARGB palette the resolve is using. Read by the GPU
 *  presenter, which watches it for changes rather than being told about them
 *  (§5), and by the CPU reference the GPU output is compared against. */
const U32 *Video_GetPaletteLut(void);

/** How many times the CPU has resolved a frame, and how many times the
 *  framebuffer-mutating pre-present callbacks have run.
 *
 *  research/P3-composition-contract-v6.md §11.10 keeps trace assertions as a
 *  SUPPORTING check alongside the pixel comparison: for every measured frame,
 *  the CPU resolve and both callbacks must not have been invoked. These two
 *  counters are how that is answered -- a GPU frame that quietly fell back
 *  would move them. */
void Video_GetSoftwarePresentCounters(U32 *resolves, U32 *callbacks);

/** Force-present the current Log buffer to the screen. Used by the renderer
 *  switch (GPU/Software toggle) so the player sees the frame immediately
 *  in the new renderer instead of a blank window until the next game-loop
 *  present. */
void PresentCurrentFrame(void);

/** Return a read-only pointer to the internal palette LUT (256 × ARGB8888).
 *  Used by the GL 3D world renderer to upload the palette as a texture. */
const U32 *GL_GetPaletteLUT(void);

// -----------------------------------------------------------------------------
#define Palette(Pal) SetVideoPalette(Pal, 0, 256)
#define PalOne(col, r, g, b) SetVideoPaletteCol(col, r, g, b)

// =============================================================================
#ifdef __cplusplus
}
#endif
