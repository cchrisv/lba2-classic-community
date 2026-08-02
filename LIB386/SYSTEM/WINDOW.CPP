#include <SYSTEM/WINDOW.H>

#include <SYSTEM/ANDROID.H>
#include <SYSTEM/FRAME_LIMIT.H>
#include <SYSTEM/LOG.H>
#include <SYSTEM/LOGPRINT.H>

#include <SDL3/SDL.h>
#include <assert.h>
#include <cstdlib>

// -----------------------------------------------------------------------------
#ifdef __cplusplus
extern "C" {
#endif

// TODO: Implement detection of app instance already running

// --- Public state ------------------------------------------------------------
bool AppActive = false;

// --- Private state -----------------------------------------------------------
bool windowSystemInitialized = false;
const char *windowTitle = NULL;
SDL_Window *sdlWindow = NULL;
SDL_Renderer *sdlRenderer = NULL;
SDL_Texture *sdlTexture = NULL;
U32 windowSurfaceResX = 0;
U32 windowSurfaceResY = 0;
bool windowFullscreenEnabled = false;

/* Lifecycle hooks. Registered by the game layer (SOURCES/LIFECYCLE_SAVE) so
   this platform file stays free of game dependencies; NULL until then, which
   is also the state for tools and tests that link LIB386 alone. */
static LifecycleHookFn s_lifecycleSaveRequest = NULL;
static LifecycleHookFn s_lifecycleLowMemory = NULL;
static LifecycleHookFn s_lifecycleCommitNow = NULL;
/* True once this background cycle has raised a save request, so WILL+DID (the
   Android pair) writes once while a DID-only backend still writes at all.
   Cleared when the app returns to the foreground. */
static bool s_backgroundRequestRaised = false;
static LifecycleQuitHookFn s_lifecycleQuitHook = NULL;
static bool s_quitRequested = false;
static bool s_quitDispatchStarted = false;

void Window_SetLifecycleHooks(LifecycleHookFn onSaveRequest, LifecycleHookFn onLowMemory) {
    s_lifecycleSaveRequest = onSaveRequest;
    s_lifecycleLowMemory = onLowMemory;
}

void Window_SetLifecycleCommitHook(LifecycleHookFn onCommitNow) {
    s_lifecycleCommitNow = onCommitNow;
}

void Window_SetLifecycleQuitHook(LifecycleQuitHookFn onQuit) {
    s_lifecycleQuitHook = onQuit;
}

/* SDL_AddEventWatch callback: see Window_SetLifecycleCommitHook in WINDOW.H for
   why these events are unreachable from the poll loop and why the commit cannot
   wait for the main loop.

   Threading: not a foreign-thread callback on the platforms this build targets.
   SDL_PumpEvents itself drives the Android lifecycle queue (SDL_events.c calls
   Android_PumpEvents, which runs Android_OnPause -> SDL_SendAppEvent inline), so
   this runs on the thread already inside ManageEvents -- the main thread, with
   the engine state it is about to serialize all to itself. The Java UI thread
   only enqueues a token in nativePause and returns. iOS is the same shape. That
   is what makes committing from here safe; SDL_AddEventWatch makes no such
   guarantee in general, so nothing beyond the game-layer hooks may be touched
   here.

   The return value is ignored for watches (SDL_events.h); true keeps the
   documented "permit the event" meaning if this is ever reused as a filter. */
static bool SDLCALL Window_LifecycleEventWatch(void *userdata, SDL_Event *event) {
    (void)userdata;

    if (event == NULL || !windowSystemInitialized)
        return true;

    switch (event->type) {
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_TERMINATING:
        /* Raise-then-commit in the same callback: this is the only window in
           which the write can still happen. The commit hook re-checks the
           engine's own steady-state predicate and declines if it is unsafe, in
           which case the request simply stays pending for the main loop, which
           is exactly the pre-existing behaviour. */
        s_backgroundRequestRaised = true;
        if (s_lifecycleSaveRequest != NULL)
            s_lifecycleSaveRequest();
        if (s_lifecycleCommitNow != NULL)
            s_lifecycleCommitNow();
        break;
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        /* Android's Android_OnPause raises WILL then DID back to back, so
           raising a second request here would write the Resume slot twice per
           background; after a WILL this is commit-only, which is a free retry
           if the WILL attempt was declined.

           But WILL is not universal: SDL's GDK backend sends DID on its own
           (SDL_gdk.cpp). Without a WILL there is no pending request, the commit
           would be a no-op, and that backend would silently keep the original
           data-loss bug -- so raise one here in that case. */
        if (!s_backgroundRequestRaised && s_lifecycleSaveRequest != NULL)
            s_lifecycleSaveRequest();
        s_backgroundRequestRaised = true;
        if (s_lifecycleCommitNow != NULL)
            s_lifecycleCommitNow();
        break;
    case SDL_EVENT_WILL_ENTER_FOREGROUND:
        /* Arm the next background cycle. */
        s_backgroundRequestRaised = false;
        break;
    case SDL_EVENT_LOW_MEMORY:
        if (s_lifecycleLowMemory != NULL)
            s_lifecycleLowMemory();
        break;
    default:
        break;
    }

    return true;
}

void Window_DispatchQuitRequest(void) {
    if (!s_quitRequested || s_quitDispatchStarted || s_lifecycleQuitHook == NULL)
        return;

    /* Mark before invoking the game callback. A failed/unsafe drain must not
       become an event-pump retry loop, and a test callback that returns must
       still observe exactly one attempted shutdown. */
    s_quitDispatchStarted = true;
    s_lifecycleQuitHook();
}

bool Window_QuitRequested(void) {
    return s_quitRequested;
}

#ifdef LBA2_WINDOW_QUIT_TEST
void Window_TestResetQuitState(S32 initialized) {
    windowSystemInitialized = initialized != 0;
    s_lifecycleSaveRequest = NULL;
    s_lifecycleLowMemory = NULL;
    s_lifecycleCommitNow = NULL;
    s_lifecycleQuitHook = NULL;
    s_quitRequested = false;
    s_quitDispatchStarted = false;
    s_backgroundRequestRaised = false;
}

/* Focused-test seam: registers the same watch InitWindow installs, without
   standing up a video window. The host suite has no other way to reach the
   app-lifecycle path, since SDL_PollEvent structurally never sees those
   events -- which is exactly how the defect stayed invisible to it. */
void Window_TestInstallLifecycleWatch(S32 install) {
    if (install)
        SDL_AddEventWatch(Window_LifecycleEventWatch, NULL);
    else
        SDL_RemoveEventWatch(Window_LifecycleEventWatch, NULL);
}
#endif

#ifdef LBA2_WINDOW_FOCUS_TEST
void Window_TestResetFocusState(void) {
    windowSystemInitialized = true;
    AppActive = false;
    s_lifecycleSaveRequest = NULL;
    s_lifecycleLowMemory = NULL;
    s_lifecycleQuitHook = NULL;
    s_quitRequested = false;
    s_quitDispatchStarted = false;
}
#endif

static void ApplyGameWindowHideSystemCursor(void) {
    SDL_HideCursor();
    /* Clear default cursor; some WMs still show an arrow until this runs. */
    SDL_SetCursor(NULL);
}

/* Tell SDL to present the framebuffer centered and aspect-fit (letterbox /
   pillarbox) at the given logical size. Applied whenever the renderer or
   texture is (re)created. SDL then owns both the on-screen present rect and the
   window<->framebuffer coordinate mapping (SDL_RenderCoordinatesFromWindow), so
   the present and input transforms can't drift apart and high-DPI displays map
   correctly. */
static void SetLogicalPresentation(U32 resX, U32 resY) {
    assert(sdlRenderer != NULL);
    if (!SDL_SetRenderLogicalPresentation(sdlRenderer, (int)resX, (int)resY,
                                          SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        Log_Warn("Unable to set SDL logical presentation to %ux%u.\n"
                 "\tSDL message: %s",
                 resX, resY, SDL_GetError());
    }
}

/* --- Frame limiter -----------------------------------------------------------
   Present-side frame cap, independent of vsync. Vsync alone is not a reliable
   pacer: it behaves differently across Metal/GL/Android drivers, does nothing
   when the compositor unthrottles occluded windows, and offers no way to cap
   below the display refresh (frame-budget cap on handhelds -- the saving comes
   from the render + present work the cap skips; the wait itself uses
   SDL_DelayPrecise, whose sub-millisecond spin tail is negligible next to a
   skipped frame). 0 = off. The deadline math lives in FRAME_LIMIT.CPP (pure,
   host-tested); the wait runs BEFORE the present, so even the re-anchor after
   a long stall can never put two frames on screen back to back. Pacing applies
   only to frame commits (PresentRendererFrame / UnlockAndPresentRendererTexture)
   -- event-driven repaints (window resize, fullscreen toggle) present
   immediately, so an event storm is never serialized through the limiter. */
static Uint64 frameLimitPeriodNs = 0;
static Uint64 frameLimitDeadlineNs = 0;

#ifdef LBA2_FRAME_LIMIT_TEST
static WindowFrameLimitTestNowFn s_frameLimitTestNowFn = NULL;
static WindowFrameLimitTestWaitFn s_frameLimitTestWaitFn = NULL;
static bool s_frameLimitTestBypassPresent = false;
static U32 s_frameLimitTestPresentCount = 0;
#endif

void Window_SetFrameLimit(int fps) {
    if (fps <= 0) {
        frameLimitPeriodNs = 0;
        frameLimitDeadlineNs = 0;
        return;
    }
    frameLimitPeriodNs = SDL_NS_PER_SECOND / (Uint64)fps;
    frameLimitDeadlineNs = 0; // re-anchor on the next paced present
}

static U64 FrameLimitNowNs(void) {
#ifdef LBA2_FRAME_LIMIT_TEST
    if (s_frameLimitTestNowFn != NULL)
        return s_frameLimitTestNowFn();
#endif
    return (U64)SDL_GetTicksNS();
}

static void FrameLimitWaitNs(U64 waitNs) {
#ifdef LBA2_FRAME_LIMIT_TEST
    if (s_frameLimitTestWaitFn != NULL) {
        s_frameLimitTestWaitFn(waitNs);
        return;
    }
#endif
    SDL_DelayPrecise((Uint64)waitNs);
}

static void PacePresentIfNeeded(bool paced) {
    if (!paced || frameLimitPeriodNs == 0)
        return;

    const U64 wait = FrameLimit_PlanWait(FrameLimitNowNs(), (U64)frameLimitPeriodNs,
                                         (U64 *)&frameLimitDeadlineNs);
    if (wait != 0)
        FrameLimitWaitNs(wait);
}

static void PresentCurrentTexture(bool paced) {
#ifdef LBA2_FRAME_LIMIT_TEST
    if (s_frameLimitTestBypassPresent) {
        PacePresentIfNeeded(paced);
        s_frameLimitTestPresentCount++;
        return;
    }
#endif
    assert(sdlRenderer != NULL);
    assert(sdlTexture != NULL);

    SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, 255);
    SDL_RenderClear(sdlRenderer);
    SDL_RenderTexture(sdlRenderer, sdlTexture, NULL, NULL);

    PacePresentIfNeeded(paced);

    SDL_RenderPresent(sdlRenderer);
}

#ifdef LBA2_FRAME_LIMIT_TEST
void Window_TestResetFrameLimitState(void) {
    frameLimitPeriodNs = 0;
    frameLimitDeadlineNs = 0;
    s_frameLimitTestNowFn = NULL;
    s_frameLimitTestWaitFn = NULL;
    s_frameLimitTestBypassPresent = true;
    s_frameLimitTestPresentCount = 0;
    windowSystemInitialized = true;
}

void Window_TestSetFrameLimitHooks(WindowFrameLimitTestNowFn nowFn,
                                   WindowFrameLimitTestWaitFn waitFn) {
    s_frameLimitTestNowFn = nowFn;
    s_frameLimitTestWaitFn = waitFn;
}

void Window_TestPresentFrame(S32 paced) {
    PresentCurrentTexture(paced != 0);
}

U64 Window_TestFrameLimitPeriodNs(void) {
    return (U64)frameLimitPeriodNs;
}

U64 Window_TestFrameLimitDeadlineNs(void) {
    return (U64)frameLimitDeadlineNs;
}

U32 Window_TestFrameLimitPresentCount(void) {
    return s_frameLimitTestPresentCount;
}
#endif

// --- Initialization ----------------------------------------------------------
bool InitWindow(const char *title) {
    assert(title != NULL);
    assert(windowSystemInitialized == false);

    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to initialize SDL Window/Video subsystem.\n"
                  "\tSDL Message: %s",
                  errorMsg);

        windowSystemInitialized = false;
        return false;
    }

    windowTitle = title;
    windowSystemInitialized = true;

    /* The app-lifecycle events are only observable here, not in the poll loop --
       see Window_SetLifecycleCommitHook in WINDOW.H. Registered after the video
       subsystem is up; a failure is logged rather than fatal, since it costs
       backgrounding durability, not the run. */
    if (!SDL_AddEventWatch(Window_LifecycleEventWatch, NULL)) {
        Log_Warn("Unable to register the lifecycle event watch; a background "
                 "may not autosave.\n\tSDL Message: %s",
                 SDL_GetError());
    }

    return true;
}

void EndWindow() {
    if (windowSystemInitialized) {
        /* Paired with the registration in InitWindow. Android sends
           SDL_EVENT_TERMINATING from onDestroy, which can land while the engine
           is already tearing down; the watch must not survive to run a commit
           against state this call is dismantling. */
        SDL_RemoveEventWatch(Window_LifecycleEventWatch, NULL);

        DestroyWindowSurface();

        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        windowSystemInitialized = false;
    }
}

bool IsWindowInitialized() {
    return windowSystemInitialized;
}

// --- Interface ---------------------------------------------------------------
bool CreateWindowSurface(U32 resX, U32 resY, bool fullscreen) {
    assert(windowSystemInitialized == true);
    assert(sdlWindow == NULL);

    /* Seed the cached state from the caller's choice so a fullscreen boot is
       fullscreen from the first frame. The create-time property below asks SDL
       to bring the window up fullscreen directly (no windowed flash); the
       post-create apply is kept as a fallback for backends that ignore it. */
    windowFullscreenEnabled = fullscreen;

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, windowTitle);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, resX);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, resY);
    /* Resizable allows OS-driven window resizing on desktop. On Android,
     * SDL translates the resizable flag into SCREEN_ORIENTATION_UNSPECIFIED,
     * which permits portrait rotation and triggers a SDL internal
     * use-after-free on mutex during surfaceChanged. Lock landscape via
     * manifest + non-resizable window. */
#if defined(__ANDROID__)
    /* Android TV: fullscreen at creation avoids a later surface transition
     * (1920×984 → 1920×1080 when system UI hides on focus gain) that
     * triggers EGL_BAD_DISPLAY on some Mali GPUs. Phone: skip the property
     * here to avoid a hwuiTask crash (pthread_mutex_lock on destroyed mutex). */
    if (IsAndroidTVDevice())
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
#else
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, fullscreen);
#endif
    sdlWindow = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (sdlWindow == NULL) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to create SDL window.\n"
                  "\tResolution: %ux%u.\n"
                  "\tSDL message: %s",
                  resX, resY, errorMsg);
        return false;
    }

    if (windowFullscreenEnabled && !SDL_SetWindowFullscreen(sdlWindow, true)) {
        const char *errorMsg = SDL_GetError();
        Log_Warn("Unable to switch SDL window to fullscreen.\n"
                 "\tSDL message: %s",
                 errorMsg);
        windowFullscreenEnabled = false;
    }

    sdlRenderer = SDL_CreateRenderer(sdlWindow, NULL);
    if (sdlRenderer == NULL) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to create SDL renderer.\n"
                  "\tSDL message: %s",
                  errorMsg);
        SDL_DestroyWindow(sdlWindow);
        sdlWindow = NULL;
        return false;
    }

    SDL_SetRenderVSync(sdlRenderer, 1);

    sdlTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                   SDL_TEXTUREACCESS_STREAMING, resX, resY);
    if (sdlTexture == NULL) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to create SDL streaming texture.\n"
                  "\tSize: %ux%u.\n"
                  "\tSDL message: %s",
                  resX, resY, errorMsg);
        SDL_DestroyRenderer(sdlRenderer);
        sdlRenderer = NULL;
        SDL_DestroyWindow(sdlWindow);
        sdlWindow = NULL;
        return false;
    }

    SDL_SetTextureScaleMode(sdlTexture, SDL_SCALEMODE_NEAREST);
    windowSurfaceResX = resX;
    windowSurfaceResY = resY;
    SetLogicalPresentation(resX, resY);

    /* Game draws the pointer in the framebuffer; hide the OS cursor to avoid double cursors. */
    ApplyGameWindowHideSystemCursor();

    return true;
}

bool Window_GetDisplayDimensions(U32 *outW, U32 *outH) {
    if (outW == NULL || outH == NULL || sdlWindow == NULL) {
        return false;
    }
    SDL_DisplayID display = SDL_GetDisplayForWindow(sdlWindow);
    if (display == 0) {
        return false;
    }
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display);
    if (mode == NULL || mode->w <= 0 || mode->h <= 0) {
        return false;
    }
    *outW = (U32)mode->w;
    *outH = (U32)mode->h;
    return true;
}

bool Window_GetPrimaryDisplayDimensions(U32 *outW, U32 *outH) {
    if (outW == NULL || outH == NULL) {
        return false;
    }
    /* Boot-path query: no window exists yet, so go straight to the primary
       display. Requires the video subsystem to be up (the caller brings it
       up before sizing the framebuffer). */
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        return false;
    }
    /* Never auto-detect under the headless drivers. The test harness runs
       with SDL_VIDEODRIVER=dummy and pins --resolution, but guard anyway so a
       stray dummy boot can't pick up the driver's synthetic display mode. */
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver == NULL || SDL_strcmp(driver, "dummy") == 0 ||
        SDL_strcmp(driver, "offscreen") == 0) {
        return false;
    }
    SDL_DisplayID display = SDL_GetPrimaryDisplay();
    if (display == 0) {
        return false;
    }
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display);
    if (mode == NULL || mode->w <= 0 || mode->h <= 0) {
        return false;
    }
    *outW = (U32)mode->w;
    *outH = (U32)mode->h;
    return true;
}

bool ResizeWindowSurface(U32 newW, U32 newH) {
    /* No-op if the surface was never created.  Caller should fall through to
       CreateWindowSurface in that case (boot path), not Resize. */
    if (sdlWindow == NULL || sdlRenderer == NULL) {
        return false;
    }

    /* In windowed mode this resizes the visible window; in fullscreen SDL
       ignores the dimension change but the texture below still needs the new
       size so the renderer scales the correct pixel count to fit the
       physical display. */
    SDL_SetWindowSize(sdlWindow, (int)newW, (int)newH);

    /* The streaming texture is fixed-dimension at creation; recreate at the
       new size.  Renderer and window survive untouched, so fullscreen state,
       focus, and multi-monitor placement are preserved. */
    if (sdlTexture) {
        SDL_DestroyTexture(sdlTexture);
        sdlTexture = NULL;
    }
    sdlTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                   SDL_TEXTUREACCESS_STREAMING, (int)newW, (int)newH);
    if (sdlTexture == NULL) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to recreate SDL streaming texture at %ux%u.\n"
                  "\tSDL message: %s",
                  newW, newH, errorMsg);
        return false;
    }
    SDL_SetTextureScaleMode(sdlTexture, SDL_SCALEMODE_NEAREST);

    windowSurfaceResX = newW;
    windowSurfaceResY = newH;
    SetLogicalPresentation(newW, newH);
    return true;
}

void DestroyWindowSurface() {
    if (sdlTexture) {
        SDL_DestroyTexture(sdlTexture);
        sdlTexture = NULL;
    }
    if (sdlRenderer) {
        SDL_DestroyRenderer(sdlRenderer);
        sdlRenderer = NULL;
    }
    if (sdlWindow) {
        SDL_DestroyWindow(sdlWindow);
        sdlWindow = NULL;
    }

    windowSurfaceResX = 0;
    windowSurfaceResY = 0;
}

void PresentRendererFrame(const void *pixels, U32 pitch) {
    assert(sdlRenderer != NULL);
    assert(sdlTexture != NULL);
    assert(pixels != NULL);

    SDL_UpdateTexture(sdlTexture, NULL, pixels, (int)pitch);
    PresentCurrentTexture(true);
}

bool LockRendererTexture(void **pixels, int *pitch) {
    assert(sdlRenderer != NULL);
    assert(sdlTexture != NULL);
    assert(pixels != NULL);
    assert(pitch != NULL);

    return SDL_LockTexture(sdlTexture, NULL, pixels, pitch);
}

void UnlockAndPresentRendererTexture() {
    assert(sdlRenderer != NULL);
    assert(sdlTexture != NULL);

    SDL_UnlockTexture(sdlTexture);
    PresentCurrentTexture(true);
}

/* Map a window pixel to a framebuffer pixel via SDL's logical presentation (set
   in CreateWindowSurface / ResizeWindowSurface), then clamp to a valid index.
   SDL extrapolates past the framebuffer for points in the letterbox / pillarbox
   bars, so the clamp keeps callers (mouse / touch picking) in range. */
void WindowToSurfaceCoords(S32 windowX, S32 windowY, S32 *surfaceX, S32 *surfaceY) {
    assert(surfaceX != NULL);
    assert(surfaceY != NULL);

    if ((sdlRenderer == NULL) || (windowSurfaceResX == 0) || (windowSurfaceResY == 0)) {
        *surfaceX = windowX;
        *surfaceY = windowY;
        return;
    }

    float logicalX = 0.0f;
    float logicalY = 0.0f;
    SDL_RenderCoordinatesFromWindow(sdlRenderer, (float)windowX, (float)windowY, &logicalX,
                                    &logicalY);

    S32 sx = (S32)logicalX;
    S32 sy = (S32)logicalY;
    if (sx < 0) {
        sx = 0;
    } else if (sx >= (S32)windowSurfaceResX) {
        sx = (S32)windowSurfaceResX - 1;
    }
    if (sy < 0) {
        sy = 0;
    } else if (sy >= (S32)windowSurfaceResY) {
        sy = (S32)windowSurfaceResY - 1;
    }
    *surfaceX = sx;
    *surfaceY = sy;
}

void SetWindowRelativeMouse(bool enable) {
    if (sdlWindow != NULL)
        SDL_SetWindowRelativeMouseMode(sdlWindow, enable);
}

void SetWindowFullscreen(bool fullscreen) {
    windowFullscreenEnabled = fullscreen;

    if (sdlWindow == NULL) {
        return;
    }

    if (!SDL_SetWindowFullscreen(sdlWindow, fullscreen)) {
        const char *errorMsg = SDL_GetError();
        Log_Warn("Unable to change SDL fullscreen state to %d.\n"
                 "\tSDL message: %s",
                 fullscreen ? 1 : 0, errorMsg);
        windowFullscreenEnabled = !fullscreen;
        return;
    }

    if ((sdlRenderer != NULL) && (sdlTexture != NULL)) {
        PresentCurrentTexture(false); /* event repaint: never paced */
    }
}

bool GetWindowFullscreen() {
    return windowFullscreenEnabled;
}

/* The window's *actual* fullscreen state per SDL, rather than the cached request
   flag above (which can disagree when a mode change fails — e.g. SDL refusing to
   leave fullscreen). For accurate reporting / diagnostics. */
bool Window_IsFullscreen(void) {
    return (sdlWindow != NULL) &&
           ((SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_FULLSCREEN) != 0);
}

bool Window_SupportsWindowedMode(void) {
#if defined(__ANDROID__)
    /* Android phones and TVs run the game fullscreen (landscape-locked via
       manifest + non-resizable window, see CreateWindowSurface). There is no
       windowed mode to switch to, so the fullscreen toggle is meaningless. */
    return false;
#else
    return true;
#endif
}

void Window_SetVSync(int enabled) {
    if (sdlRenderer != NULL) {
        SDL_SetRenderVSync(sdlRenderer, enabled ? 1 : 0);
    }
}

void ManageWindow() {
    // Empty
}

void HandleEventsWindow(const void *event) {
    assert(event != NULL);

    // Handle nothing if system was not initialized yet
    if (!windowSystemInitialized) {
        return;
    }

    const SDL_Event *sdlEvent = (SDL_Event *)(event);
    switch (sdlEvent->type) {
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        AppActive = true;
        AppFocusAudio_OnChange(true);
        if (sdlWindow != NULL) {
            ApplyGameWindowHideSystemCursor();
        }
        break;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
        if (sdlWindow != NULL) {
            ApplyGameWindowHideSystemCursor();
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        AppActive = false;
        AppFocusAudio_OnChange(false);
        break;
    case SDL_EVENT_WINDOW_RESIZED:
        if ((sdlRenderer != NULL) && (sdlTexture != NULL)
#ifdef LBA2_FRAME_LIMIT_TEST
            || s_frameLimitTestBypassPresent
#endif
        ) {
            PresentCurrentTexture(false); /* event repaint: never paced */
        }
        break;
    /* The app-lifecycle signals (backgrounding, imminent termination, memory
       pressure) are deliberately absent here. SDL_SendAppEvent never puts them
       on the queue, so cases for them in this switch are unreachable on every
       platform -- they are handled in Window_LifecycleEventWatch instead. Do not
       add them back; that is the defect this seam was rewritten to fix. */
    case SDL_EVENT_QUIT:
        /* Request-only SDL callback: the shared event pump observes the flag
           after this batch and invokes the game-layer bounded drain. */
        if (s_lifecycleSaveRequest != NULL)
            s_lifecycleSaveRequest();
        s_quitRequested = true;
        break;
    default:
        break;
    }
}

// =============================================================================
#ifdef __cplusplus
}
#endif
