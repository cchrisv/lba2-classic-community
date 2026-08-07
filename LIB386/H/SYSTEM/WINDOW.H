#pragma once

#include <SYSTEM/ADELINE_TYPES.H>

// -----------------------------------------------------------------------------
#ifdef __cplusplus
extern "C" {
#endif

// --- Public state ------------------------------------------------------------
extern bool AppActive; ///< Application running and in focus status

// --- Initialization ----------------------------------------------------------
bool InitWindow(const char *title);
void EndWindow();
bool IsWindowInitialized();

// --- Interface ---------------------------------------------------------------
/** Create the SDL window, renderer, and streaming texture at resX*resY. When
 *  `fullscreen` is true the window is created fullscreen up front (via the
 *  SDL create-time property), avoiding a windowed-then-flipped frame on boot. */
bool CreateWindowSurface(U32 resX, U32 resY, bool fullscreen);
void DestroyWindowSurface();

/** Resize the existing window + streaming texture in place, without
 *  destroying the SDL window itself. Used by the runtime resolution switcher
 *  (docs/RUNTIME_RESOLUTION.md / SOURCES/RES_SWITCH.CPP) so a switch keeps
 *  focus, multi-monitor placement, and (in fullscreen) the fullscreen state
 *  without a destroy/recreate round-trip. Returns true on success. */
bool ResizeWindowSurface(U32 newW, U32 newH);

/** Query the current display's logical dimensions (the desktop the SDL
 *  window is on, via SDL_GetCurrentDisplayMode). Writes both outputs and
 *  returns true on success. Returns false if SDL hasn't initialised a
 *  window yet; *outW and *outH are untouched in that case. */
bool Window_GetDisplayDimensions(U32 *outW, U32 *outH);

/** Query the primary display's logical dimensions WITHOUT a window, for the
 *  boot path that needs the display size before CreateWindowSurface runs
 *  (SDL_GetPrimaryDisplay + SDL_GetCurrentDisplayMode). Requires
 *  SDL_INIT_VIDEO to be up. Returns false (outputs untouched) when video
 *  isn't initialised, no display is reported, or the driver is the headless
 *  dummy/offscreen one, so resolution auto-detection never fires under the
 *  test harness. */
bool Window_GetPrimaryDisplayDimensions(U32 *outW, U32 *outH);
void PresentRendererFrame(const void *pixels, U32 pitch);

/* --- GPU mode (research/P3-composition-contract-v6.md) ---------------------
 * True once a GL context is up. In that state sdlRenderer and sdlTexture stay
 * NULL and EVERY present -- gameplay commit, software fallback frame, and
 * event repaint alike -- goes through LIB386/GL/GPU_PRESENT.CPP. §1 asks for
 * exclusivity to be structural rather than promised; this is how. */
bool Window_IsGlMode(void);

/* Compose and present one gameplay frame on the GPU. Returns false when the
 * frame did not reach the screen; the caller must then present it through the
 * software path IN THE SAME PRESENT CALL, because §7 requires the software
 * frame on the first present request after the failure rather than after a
 * recovery attempt. */
bool Window_GlPresentFrame(const void *log8, const U32 *paletteArgb);

/* Whether the present target must be staged in our own buffer rather than
 * obtained by locking an SDL streaming texture. True on Android (a locked
 * pointer there can carry a stale MTE tag between frames) and in GPU mode
 * (there is no SDL texture to lock). */
bool Window_UsesStagingPresent(void);

/* The drawable size in PIXELS, which on a high-DPI display is not the window
 * size in points. */
void Window_GlDrawableSize(U32 *outW, U32 *outH);

/* Pace this present and swap. Called by the GPU presenter, which owns what is
 * drawn but not when it is shown. */
void Window_GlPaceAndSwap(S32 paced);

/* Destroy the GL context and create a fresh one on the same window.
 *
 * This is what a real context loss looks like from the application's side: every
 * object name from the old context becomes meaningless, and the drawable has to
 * be re-acquired. It is used by the production recovery path, and by the
 * test hook §6 requires -- which is why it must work with the process alive.
 * Returns false if the new context could not be created or made current, which
 * leaves GPU mode unrecoverable for the session. */
bool Window_GlRecreateContext(void);

/* Whether a GL context exists at all. Distinct from Window_IsGlMode only in
 * intent: recovery asks this to decide whether it can retry resources on the
 * context it has, or must go and get a new one. */
bool Window_GlHasContext(void);

/* End the session on the software presenter: destroy the GL context and bring
 * up the SDL renderer the engine shipped with.
 *
 * One way, matching §7's software_fallback being terminal for the session. The
 * two presenters are mutually exclusive -- an SDL renderer creates its own GL
 * context on the same window -- so this is a handover, not an addition, and the
 * GL context has to go before the renderer arrives.
 *
 * It is the last resort rather than a guarantee: if SDL will not give us a
 * renderer either, nothing in this process can reach the window, and that is
 * logged rather than papered over. PresentRendererFrame retries the creation on
 * each later frame, so a transient failure costs frames and not the session. */
void Window_FallBackToSoftwarePresenter(void);
bool LockRendererTexture(void **pixels, int *pitch);
void UnlockAndPresentRendererTexture();
void WindowToSurfaceCoords(S32 windowX, S32 windowY, S32 *surfaceX, S32 *surfaceY);
void SetWindowFullscreen(bool fullscreen);
bool GetWindowFullscreen();
// Actual SDL window fullscreen state (queries SDL_GetWindowFlags), not the
// cached request flag — for accurate reporting.
bool Window_IsFullscreen(void);

// Whether this platform has a meaningful windowed/fullscreen choice. True on
// desktop; false on always-fullscreen devices (Android phones/TVs), where a
// "Windowed" option is meaningless. Lets UI hide the fullscreen toggle without
// platform #ifdefs at the call site.
bool Window_SupportsWindowedMode(void);

// Toggle renderer vsync at runtime. On (the default) paces presents to the display
// refresh; off lets the loop run flat-out. The control harness turns it off so a
// scripted run is not capped at ~60 fps -- presentation only, no effect on rendered
// pixels or simulation state.
void Window_SetVSync(int enabled);

// Present-side frame cap independent of vsync (0 = off). A reliability backstop
// where vsync misbehaves (driver differences, unthrottled/occluded windows) and
// a frame-budget cap on handhelds. Paces the present with a drift-free
// deadline; presentation only, no effect on rendered pixels or simulation
// state (the fixed-timestep sim keeps speed correct at any presented rate).
void Window_SetFrameLimit(int fps);

/* App-lifecycle notification hooks (Android background / termination / memory
   pressure). The window layer only forwards the signal; the game layer decides
   what to do and when -- these fire from the event pump, which can run while a
   modal sub-loop owns engine buffers. Pass NULL to unregister. */
typedef void (*LifecycleHookFn)(void);
void Window_SetLifecycleHooks(LifecycleHookFn onSaveRequest, LifecycleHookFn onLowMemory);

/* Optional commit hook for the app-lifecycle path.

   SDL never queues SDL_EVENT_WILL_ENTER_BACKGROUND / _DID_ENTER_BACKGROUND /
   _WILL_ENTER_FOREGROUND / _DID_ENTER_FOREGROUND / _TERMINATING / _LOW_MEMORY.
   SDL_SendAppEvent hands those six straight to the event watches and returns
   without touching the queue, so SDL_PollEvent cannot observe them on any
   platform -- SDL_events.h states on each one that it "must be handled in a
   callback set with SDL_AddEventWatch()". SDL_EVENT_QUIT is not in that set and
   is queued normally, which is why the quit seam works from the poll loop and
   the background seam never fired.

   Raising a request for the main loop is not enough either. On Android the
   backgrounding events come from SDL_PumpEvents itself (SDL_events.c calls
   Android_PumpEvents, which runs Android_OnPause inline), and with
   SDL_HINT_ANDROID_BLOCK_ON_PAUSE at its default the very next pump parks this
   thread until the app is resumed -- which may never happen, since the OS is
   free to kill a backgrounded process. So the main loop gets no iteration
   between the signal and the kill, and a deferred write is never written.

   The watch therefore runs this hook synchronously, in the one window where the
   write can still land. The game layer is expected to point it at a commit that
   applies its own steady-state predicate and declines when the engine is
   mid-transition: the watch adds an opportunity to commit, it does not weaken
   what counts as safe to commit. Optional, so LIB386 keeps no dependency on the
   game layer. */
void Window_SetLifecycleCommitHook(LifecycleHookFn onCommitNow);

/* SDL_EVENT_QUIT only records a request in the event handler. The common
   post-dispatch event-loop observation point invokes this optional game-layer
   hook once, on the main thread, so menus and modal loops reach the same
   bounded drain and normal termination path as gameplay. */
typedef void (*LifecycleQuitHookFn)(void);
void Window_SetLifecycleQuitHook(LifecycleQuitHookFn onQuit);

/* Called by the shared event pump after it has dispatched every SDL event in
   the current batch. It never runs from HandleEventsWindow's SDL callback. */
void Window_DispatchQuitRequest(void);

/* Set by the SDL quit event after the lifecycle request hook has run. */
bool Window_QuitRequested(void);

#ifdef LBA2_WINDOW_QUIT_TEST
/* Focused-test seam: enables only the real SDL quit dispatch without creating
   a video window. Production builds do not compile this API. */
void Window_TestResetQuitState(S32 initialized);

/* Focused-test seam: install (nonzero) or remove (zero) the app-lifecycle event
   watch that InitWindow registers. Production builds do not compile this API. */
void Window_TestInstallLifecycleWatch(S32 install);
#endif

void SetWindowRelativeMouse(bool enable);
void ManageWindow();
void HandleEventsWindow(const void *event);

#ifdef USE_GPURENDERER
struct SDL_Window;

/** Create an OpenGL 2.1 context on the existing SDL window.
 *  Returns true on success. Safe to call multiple times (idempotent). */
bool Window_CreateGLContext(void);

/** Destroy the OpenGL context and release GL resources. */
void Window_DestroyGLContext(void);

/** Recreate the SDL window with SDL_WINDOW_OPENGL for GL renderer mode.
 *  Tears down the SDL_Renderer and streaming texture. The GL context
 *  must be created separately after this call. */
bool Window_RecreateWindowForGL(U32 resX, U32 resY, bool fullscreen);

/** Recreate the SDL window without OpenGL, restoring SDL_Renderer.
 *  Called when switching back from GL to Software renderer. */
bool Window_RecreateWindowForSW(U32 resX, U32 resY, bool fullscreen);

/** Make the GL context current on this thread. */
bool Window_GLMakeCurrent(void);

/** Resize the window to the given dimensions (works for both SW and GL). */
void Window_SetWindowSize(U32 w, U32 h);

/** Swap the GL window buffers (present). */
void Window_GL_SwapWindow(void);

/** Access the underlying SDL window (for GL renderer). */
SDL_Window *Window_GetSDLWindow(void);
#endif

// Pause audio while the window is not focused. The window layer feeds focus
// changes to AppFocusAudio_OnChange(); the audio/game layer registers what to
// pause (on focus lost) and resume (on focus gained). A once-per-cycle guard
// inside AppFocusAudio_OnChange ensures one pause and one resume per focus
// cycle, mirroring the original PauseMiles/ResumeMiles + `milespaused`. The
// policy lives in FOCUS_AUDIO.CPP (no SDL) so the guard is host-testable.
// Install the pause/resume hooks as a pair. An incomplete or late
// registration never replays a focus edge: a focus pause can only have the
// matching resume callback that was present when it was issued.
typedef void (*AppFocusAudioFn)(void);
void SetAppFocusAudioHooks(AppFocusAudioFn onFocusLost, AppFocusAudioFn onFocusGained);
void AppFocusAudio_OnChange(bool gainedFocus);

#ifdef LBA2_FRAME_LIMIT_TEST
/* Focused-test seam for the real Window present policy. The production target
   has no synthetic clock, wait, or bypass-present path. */
typedef U64 (*WindowFrameLimitTestNowFn)(void);
typedef void (*WindowFrameLimitTestWaitFn)(U64 waitNs);
void Window_TestResetFrameLimitState(void);
void Window_TestSetFrameLimitHooks(WindowFrameLimitTestNowFn nowFn,
                                   WindowFrameLimitTestWaitFn waitFn);
void Window_TestPresentFrame(S32 paced);
U64 Window_TestFrameLimitPeriodNs(void);
U64 Window_TestFrameLimitDeadlineNs(void);
U32 Window_TestFrameLimitPresentCount(void);
#endif

#ifdef LBA2_WINDOW_FOCUS_TEST
/* Focused-test seam for dispatching real SDL focus events through
   HandleEventsWindow without initializing SDL video or creating a window. */
void Window_TestResetFocusState(void);
#endif

// =============================================================================
#ifdef __cplusplus
}
#endif
