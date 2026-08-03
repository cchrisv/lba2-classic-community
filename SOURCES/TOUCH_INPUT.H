#pragma once

#include <GL/GPU_OVERLAY.H>
#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Touch screen virtual gamepad for Android / mobile devices.
 *
 * Provides an on-screen overlay with a D-pad (left side), action buttons
 * (bottom right), and utility buttons (top corners). Touch events map to
 * keyboard scancodes injected into the game's input system. The overlay
 * renders semi-transparent buttons onto the ARGB framebuffer just before
 * presentation via the PrePresent callback.
 *
 * All coordinates use normalised 0.0–1.0 range so the layout adapts to
 * any resolution and aspect ratio.
 *
 * Enabled at runtime via TouchOverlay_Init / TouchOverlay_Shutdown.
 * TouchOverlay_HandleEvent must be called from the event loop on
 * SDL_EVENT_FINGER_DOWN / SDL_EVENT_FINGER_UP / SDL_EVENT_FINGER_MOTION.
 * TouchOverlay_Render must be called from the PrePresent chain.
 */

void TouchOverlay_Init(void);
void TouchOverlay_Shutdown(void);

/* Returns S32 so the event filter can forward the return: 1 if the event was
 * consumed (finger on overlay), 0 if it should pass through to the game. For
 * SDL_EVENT_FINGER_DOWN/UP/MOTION only; other event types return 0. */
S32 TouchOverlay_HandleEvent(const void *sdlEvent);

/* Draw the semi-transparent overlay onto the ARGB framebuffer. Called from
 * the PrePresent chain. Parameters match the PrePresentFn signature. */
void TouchOverlay_Render(U32 *frameBuffer, U32 pitch, U32 width, U32 height,
                         const U8 *palette_rgb);

/* Hand the GPU compositor the pixel classification and the pressed vector
 * (research/P3-composition-contract-v6.md §2: the overlays composite on the
 * GPU, because resolving there and reading back to run these callbacks stalls
 * every frame). Returns 0 -- and the GPU path then skips the touch overlay --
 * when the overlay is hidden, or when the classification could not be built.
 *
 * The mask is cached at the current framebuffer size and rebuilt on a
 * resolution change, so this is cheap enough to call every frame. */
S32 TouchOverlay_GetGpuMask(U32 fbWidth, U32 fbHeight, T_GpuOverlayMask *out);

/* Drop the cached classification (shutdown, and before a resolution change if
 * the caller wants the memory back early). Safe to call twice. */
void TouchOverlay_FreeMask(void);

/* Whether the overlay is currently visible and accepting input. Toggled at
 * runtime by TouchOverlay_Enable / TouchOverlay_Disable. */
S32 TouchOverlay_IsActive(void);
void TouchOverlay_SetActive(S32 active);

/* Follow gamepad presence: hide the overlay while a pad is connected, show it
   again when the last pad disconnects. Called from the gamepad add/remove
   events (so modal sub-loops, which pump events without reaching MainLoop,
   react immediately) and once per frame as a backstop for state the events
   missed. Idempotent and cheap -- TV detection is cached at init, leaving a
   pointer test. A manual show/hide by the player pins the state for the
   session; see TouchOverlay_NoteManualToggle. No-op off Android and on
   Android TV. */
void TouchOverlay_UpdateForGamepad(void);
void TouchOverlay_NoteManualToggle(void);
void ApplyVirtualKeys(void);

#ifdef __cplusplus
}
#endif
