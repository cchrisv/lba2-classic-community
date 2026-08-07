#include <SYSTEM/WINDOW.H>

#include <GL/GPU_PRESENT.H>
#include <SYSTEM/ANDROID.H>
#include <SYSTEM/FRAME_LIMIT.H>
#include <SYSTEM/LOG.H>
#include <SYSTEM/LOGPRINT.H>

#ifdef USE_GPURENDERER
#include <GL/RENDER_GL.H>
#include <SVGA/SCREEN.H> /* ModeDesiredX, ModeDesiredY */
extern S32 GPURendererActive;
#endif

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
/* GPU mode (research/P3-composition-contract-v6.md). When a GL context is up,
   sdlRenderer and sdlTexture stay NULL and every present goes through
   LIB386/GL/GPU_PRESENT.CPP -- §1's "one presenter", made structural rather
   than promised. When it is not, this file behaves exactly as it did before
   P3, which is what lets AT-4 keep its hash with the GPU path compiled in. */
static SDL_GLContext sdlGLContext = NULL;
/* The vsync the game last asked for, so a presenter created mid-session (the
   software fallback) comes up with the player's setting rather than SDL's
   default. */
static int s_vsyncRequested = 1;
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

/* --- GPU mode --------------------------------------------------------------
   The context, the swap and the drawable size live here because the window
   does; everything drawn through them lives in LIB386/GL/GPU_PRESENT.CPP. */

bool Window_IsGlMode(void) {
    return sdlGLContext != NULL;
}

void Window_GlDrawableSize(U32 *outW, U32 *outH) {
    int w = 0;
    int h = 0;
    if (outW == NULL || outH == NULL)
        return;
    *outW = 0;
    *outH = 0;
    if (sdlWindow == NULL)
        return;
    /* Pixels, not points: the GL viewport and the letterbox rect are in
       drawable pixels, and on a high-DPI display the two differ. */
    SDL_GetWindowSizeInPixels(sdlWindow, &w, &h);
    if (w > 0 && h > 0) {
        *outW = (U32)w;
        *outH = (U32)h;
    }
}

/* Points -> drawable pixels, for the input transform. SDL reports mouse and
   touch in points; PRESENT_RECT works in pixels and takes this as its scale. */
static void GlDpiScale(float *sx, float *sy) {
    int pw = 0;
    int ph = 0;
    int ww = 0;
    int wh = 0;
    *sx = 1.0f;
    *sy = 1.0f;
    if (sdlWindow == NULL)
        return;
    SDL_GetWindowSizeInPixels(sdlWindow, &pw, &ph);
    SDL_GetWindowSize(sdlWindow, &ww, &wh);
    if (ww > 0 && wh > 0 && pw > 0 && ph > 0) {
        *sx = (float)pw / (float)ww;
        *sy = (float)ph / (float)wh;
    }
}

void Window_GlPaceAndSwap(S32 paced) {
    /* The same pacing rule as the SDL path: the wait happens BEFORE the swap,
       so even the re-anchor after a long stall cannot put two frames on screen
       back to back. Gameplay commits are paced; event repaints are not (§1). */
    PacePresentIfNeeded(paced != 0);
    if (sdlWindow != NULL)
        SDL_GL_SwapWindow(sdlWindow);
}

/* Bring up a GL context on an already-created window. Returns false and leaves
   sdlGLContext NULL if anything fails, which is the caller's cue to fall back
   to the SDL renderer. */
static bool CreateGlContext(void) {
    sdlGLContext = SDL_GL_CreateContext(sdlWindow);
    if (sdlGLContext == NULL) {
        Log_Warn("Unable to create a GL context; falling back to the software "
                 "presenter.\n\tSDL message: %s",
                 SDL_GetError());
        return false;
    }
    if (!SDL_GL_MakeCurrent(sdlWindow, sdlGLContext)) {
        Log_Warn("Unable to make the GL context current; falling back to the "
                 "software presenter.\n\tSDL message: %s",
                 SDL_GetError());
        SDL_GL_DestroyContext(sdlGLContext);
        sdlGLContext = NULL;
        return false;
    }
    /* The player's choice, not a hardcoded 1: a context recreated by recovery
       would otherwise silently turn vsync back on. A refusal matters for
       pacing, and silently running at the wrong swap interval would also make
       any performance comparison against the software path meaningless. */
    if (!SDL_GL_SetSwapInterval(s_vsyncRequested ? 1 : 0))
        Log_Warn("The GL context would not take swap interval %d.\n\tSDL message: %s",
                 s_vsyncRequested, SDL_GetError());
    return true;
}

/* Bring up the SDL renderer and its streaming texture -- the presenter this
   file used before P3, and the one the session ends on if GL cannot be made to
   work. Idempotent. */
static bool CreateSdlPresenter(void) {
    if (sdlWindow == NULL)
        return false;
    if (sdlRenderer != NULL && sdlTexture != NULL)
        return true;
    if (sdlRenderer == NULL) {
        sdlRenderer = SDL_CreateRenderer(sdlWindow, NULL);
        if (sdlRenderer == NULL) {
            Log_Error("Unable to create the SDL renderer for the software presenter.\n"
                      "\tSDL message: %s",
                      SDL_GetError());
            return false;
        }
        SDL_SetRenderVSync(sdlRenderer, s_vsyncRequested ? 1 : 0);
    }
    if (sdlTexture == NULL) {
        sdlTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_STREAMING, (int)windowSurfaceResX,
                                       (int)windowSurfaceResY);
        if (sdlTexture == NULL) {
            Log_Error("Unable to create the SDL streaming texture at %ux%u.\n"
                      "\tSDL message: %s",
                      windowSurfaceResX, windowSurfaceResY, SDL_GetError());
            /* Do not leave half a presenter behind: a live renderer with no
               texture is a state every other function here would have to know
               about. The next frame retries from nothing. */
            SDL_DestroyRenderer(sdlRenderer);
            sdlRenderer = NULL;
            return false;
        }
        SDL_SetTextureScaleMode(sdlTexture, SDL_SCALEMODE_NEAREST);
    }
    SetLogicalPresentation(windowSurfaceResX, windowSurfaceResY);
    return true;
}

bool Window_GlHasContext(void) {
    return sdlGLContext != NULL;
}

bool Window_GlRecreateContext(void) {
    if (sdlWindow == NULL)
        return false;
    if (sdlGLContext != NULL) {
        /* The presenter's objects belong to the context that is about to go, so
           they are dropped first -- not because the driver needs it (it does
           not, the names die with the context) but because the module's own
           bookkeeping has to match, and that bookkeeping is what §6's
           allocation accounting reads. */
        GpuPresent_DestroyResources();
        SDL_GL_MakeCurrent(sdlWindow, NULL);
        SDL_GL_DestroyContext(sdlGLContext);
        sdlGLContext = NULL;
    }
    /* Deliberately NOT gated on there having been a context: a retry after a
       failed creation has to be able to succeed, and an early return on
       sdlGLContext == NULL would make every later attempt fail by definition. */
    return CreateGlContext();
}

void Window_FallBackToSoftwarePresenter(void) {
    /* One way, and terminal for the session (§7).
     *
     * ORDER MATTERS, and it took a review to get it right. Destroying the GL
     * context first and then hoping for a renderer leaves the window with NO
     * presenter if the renderer does not come -- which §7 does not allow ("no
     * state crashes or presents nothing"). So the replacement is proved first:
     *
     *   1. drop the GL resources while our context is still current, because
     *      deleting them afterwards, under someone else's context, is not
     *      defined;
     *   2. create the SDL renderer, which makes its own GL context current --
     *      ours survives, merely not current;
     *   3. only then destroy ours.
     *
     * If step 2 fails, step 3 does not happen: the session keeps a GL context
     * and recovery can rebuild its resources. The worst case is a slower path,
     * not a dead window. */
    if (sdlRenderer != NULL && sdlTexture != NULL) {
        /* Already handed over. */
        if (sdlGLContext != NULL) {
            SDL_GL_DestroyContext(sdlGLContext);
            sdlGLContext = NULL;
        }
        return;
    }

    if (sdlGLContext != NULL)
        GpuPresent_DestroyResources();

    if (!CreateSdlPresenter()) {
        Log_Error("The software presenter could not be created; keeping the GL context so "
                  "recovery can try again.");
        return;
    }

    if (sdlGLContext != NULL) {
        SDL_GL_DestroyContext(sdlGLContext);
        sdlGLContext = NULL;
    }
}

static void DestroyGlContext(void) {
    if (sdlGLContext != NULL) {
        GpuPresent_DestroyResources();
        SDL_GL_MakeCurrent(sdlWindow, NULL);
        SDL_GL_DestroyContext(sdlGLContext);
        sdlGLContext = NULL;
    }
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
    if (!SDL_RenderClear(sdlRenderer) || !SDL_RenderTexture(sdlRenderer, sdlTexture, NULL, NULL))
        Log_Warn("The software presenter could not draw this frame.\n\tSDL message: %s",
                 SDL_GetError());

    PacePresentIfNeeded(paced);

    if (!SDL_RenderPresent(sdlRenderer))
        Log_Warn("The software presenter could not present this frame.\n\tSDL message: %s",
                 SDL_GetError());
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

    /* GPU mode is decided before the window exists, because SDL_WINDOW_OPENGL
       cannot be added afterwards. The attributes must also be set before the
       window is created, not before the context. */
    const bool wantGl = GpuPresent_IsRequested() != 0;
    if (wantGl) {
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
        /* No depth buffer: stage 1 has none (§3). */
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
#if defined(__ANDROID__)
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#endif
    }

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, windowTitle);
    if (wantGl)
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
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

    if (wantGl && CreateGlContext()) {
        char why[256];
        /* GPU_EV_OPT_IN then INIT_OK / INIT_FAILED: the contract's §7 table,
           driven from the one place that knows whether the resources came up. */
        GpuPresent_Apply(GPU_EV_OPT_IN);
        if (GpuPresent_InitResources(resX, resY, why, sizeof(why))) {
            GpuPresent_Apply(GPU_EV_INIT_OK);
            windowSurfaceResX = resX;
            windowSurfaceResY = resY;
            ApplyGameWindowHideSystemCursor();
            Log_Info("Present: GPU (OpenGL), %ux%u.", resX, resY);
            return true;
        }
        Log_Warn("GPU present unavailable; using the software presenter.\n\t%s", why);
        GpuPresent_Apply(GPU_EV_INIT_FAILED);
        DestroyGlContext();
    } else if (wantGl) {
        GpuPresent_Apply(GPU_EV_OPT_IN);
        GpuPresent_Apply(GPU_EV_INIT_FAILED);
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

/* Put the window back to the size the presenter is still working at, and say so
   if it did not go: the engine composing at one size into a window of another
   is the kind of mismatch that looks like a rendering bug for a long time. */
static void RestoreWindowSize(void) {
    int gotW = 0;
    int gotH = 0;
    if (sdlWindow == NULL)
        return;
    SDL_SetWindowSize(sdlWindow, (int)windowSurfaceResX, (int)windowSurfaceResY);
    SDL_GetWindowSize(sdlWindow, &gotW, &gotH);
    if (gotW != (int)windowSurfaceResX || gotH != (int)windowSurfaceResY)
        Log_Warn("The window would not return to %ux%u; it is %dx%d.", windowSurfaceResX,
                 windowSurfaceResY, gotW, gotH);
}

bool ResizeWindowSurface(U32 newW, U32 newH) {
    /* No-op if the surface was never created.  Caller should fall through to
       CreateWindowSurface in that case (boot path), not Resize. */
    if (sdlWindow == NULL) {
        return false;
    }

    if (Window_IsGlMode()) {
        char why[256];
        S32 r;
        SDL_SetWindowSize(sdlWindow, (int)newW, (int)newH);
        r = GpuPresent_Resize(newW, newH, why, sizeof(why));
        if (r == 1) {
            windowSurfaceResX = newW;
            windowSurfaceResY = newH;
            return true;
        }
        /* §7 distinguishes these two sharply. A clean rollback keeps the old
           resolution AND stays in gpu_active, because tearing down known-good
           resources under transient memory pressure is how a candidate ends up
           permanently in software. Only a failed rollback goes to recovery. */
        if (r == 0) {
            Log_Warn("GPU resize to %ux%u failed; staying at %ux%u.\n\t%s", newW, newH,
                     windowSurfaceResX, windowSurfaceResY, why);
            RestoreWindowSize();
            GpuPresent_Apply(GPU_EV_RESIZE_FAILED_ROLLED_BACK);
        } else {
            Log_Error("GPU resize to %ux%u failed AND could not roll back.\n\t%s", newW, newH,
                      why);
            /* The window was resized before the presenter was asked to follow,
               so put it back too. Otherwise the engine composes at the old size
               into a window that is the new size, and recovery -- which uses
               the presenter's own dimensions -- rebuilds against a third
               number. */
            RestoreWindowSize();
            GpuPresent_Apply(GPU_EV_RESIZE_FAILED_DIRTY);
        }
        return false;
    }

    if (sdlRenderer == NULL) {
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
    DestroyGlContext();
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
    assert(pixels != NULL);

    if (Window_IsGlMode()) {
        /* A CPU-composited frame in GPU mode -- init, recovery, or fallback.
           It goes through the SAME context and the same letterbox as a GPU
           frame, so nothing the player sees or clicks moves when the presenter
           changes hands mid-session (§1, §7). */
        U32 outW = 0;
        U32 outH = 0;
        Window_GlDrawableSize(&outW, &outH);
        if (outW != 0 && outH != 0 &&
            GpuPresent_PresentSoftwareFrame(pixels, pitch, windowSurfaceResX, windowSurfaceResY,
                                            outW, outH, 1))
            return;

        /* GL cannot even upload and blit a finished frame -- the context is
           unusable, or its resources never came up. Presenting nothing is not
           an option §7 allows, so the session ends on the presenter the engine
           shipped with, starting with this frame. */
        Log_Error("The GL context cannot present at all; switching to the software "
                  "presenter for the rest of the session.");
        GpuPresent_Apply(GPU_EV_RECOVERY_EXHAUSTED);
        GpuPresent_Apply(GPU_EV_INIT_FAILED);
        Window_FallBackToSoftwarePresenter();
    }

    if ((sdlRenderer == NULL || sdlTexture == NULL) && !CreateSdlPresenter()) {
        /* Nothing can present this frame; the error is already logged. The
           next frame calls CreateSdlPresenter again, so a transient failure
           costs frames rather than the session. */
        return;
    }

    if (!SDL_UpdateTexture(sdlTexture, NULL, pixels, (int)pitch)) {
        /* Presenting the texture now would put its previous contents on screen
           and call it this frame. Skip it; the next frame uploads again. */
        Log_Warn("Unable to upload the frame to the SDL texture.\n\tSDL message: %s",
                 SDL_GetError());
        return;
    }
    PresentCurrentTexture(true);
}

bool Window_UsesStagingPresent(void) {
    /* The zero-copy path locks an SDL streaming texture, which exists only
       under the SDL renderer. Android already staged for its own reason (an
       MTE-tagged pointer that goes stale between frames); GPU mode stages
       because there is no SDL texture to lock at all. */
#if defined(__ANDROID__)
    return true;
#else
    return Window_IsGlMode();
#endif
}

bool LockRendererTexture(void **pixels, int *pitch) {
    assert(pixels != NULL);
    assert(pitch != NULL);

    if (Window_IsGlMode())
        return false; /* callers must use the staging path; see above */

    assert(sdlRenderer != NULL);
    assert(sdlTexture != NULL);
    return SDL_LockTexture(sdlTexture, NULL, pixels, pitch);
}

void UnlockAndPresentRendererTexture() {
    if (Window_IsGlMode())
        return; /* nothing was locked */

    assert(sdlRenderer != NULL);
    assert(sdlTexture != NULL);
    SDL_UnlockTexture(sdlTexture);
    PresentCurrentTexture(true);
}

/* Compose and present one gameplay frame on the GPU. Returns false when the
   frame did not reach the screen, and the caller must then present it through
   the software path IN THE SAME CALL -- §7 requires the software frame on the
   first present request after the failure, not after a recovery attempt. */
bool Window_GlPresentFrame(const void *log8, const U32 *paletteArgb) {
    U32 outW = 0;
    U32 outH = 0;
    if (!Window_IsGlMode())
        return false;
    Window_GlDrawableSize(&outW, &outH);
    if (outW == 0 || outH == 0)
        return false;
    return GpuPresent_ComposeAndPresent(log8, paletteArgb, windowSurfaceResX, windowSurfaceResY,
                                        outW, outH, 1) != 0;
}

/* Map a window pixel to a framebuffer pixel via SDL's logical presentation (set
   in CreateWindowSurface / ResizeWindowSurface), then clamp to a valid index.
   SDL extrapolates past the framebuffer for points in the letterbox / pillarbox
   bars, so the clamp keeps callers (mouse / touch picking) in range. */
void WindowToSurfaceCoords(S32 windowX, S32 windowY, S32 *surfaceX, S32 *surfaceY) {
    assert(surfaceX != NULL);
    assert(surfaceY != NULL);

    if ((windowSurfaceResX == 0) || (windowSurfaceResY == 0)) {
        *surfaceX = windowX;
        *surfaceY = windowY;
        return;
    }

#ifdef USE_GPURENDERER
    /* GL 3D renderer path: checked before Window_IsGlMode because both share
       the same GL context; GPURendererActive selects the #457 letterbox math. */
    if (GPURendererActive && sdlWindow != NULL &&
        ModeDesiredX > 0 && ModeDesiredY > 0) {
        int winW = 0, winH = 0;
        SDL_GetWindowSize(sdlWindow, &winW, &winH);
        if (winW > 0 && winH > 0) {
            double windowAspect = (double)winW / (double)winH;
            double contentAspect = (double)ModeDesiredX / (double)ModeDesiredY;
            int vpX = 0, vpY = 0, vpW = winW, vpH = winH;
            if (windowAspect > contentAspect) {
                vpH = winH;
                vpW = (int)((double)winH * contentAspect + 0.5);
                vpW = (vpW + 1) & ~1;
                if (vpW > winW) vpW = winW;
                vpX = (winW - vpW) / 2;
                vpY = 0;
            } else {
                vpW = winW;
                vpH = (int)((double)winW / contentAspect + 0.5);
                vpH = (vpH + 1) & ~1;
                if (vpH > winH) vpH = winH;
                vpX = 0;
                vpY = (winH - vpH) / 2;
            }
            S32 sx = (S32)((double)(windowX - vpX) * (double)ModeDesiredX / (double)vpW);
            S32 sy = (S32)((double)(windowY - vpY) * (double)ModeDesiredY / (double)vpH);
            if (sx < 0) sx = 0;
            else if (sx >= (S32)ModeDesiredX) sx = (S32)ModeDesiredX - 1;
            if (sy < 0) sy = 0;
            else if (sy >= (S32)ModeDesiredY) sy = (S32)ModeDesiredY - 1;
            *surfaceX = sx;
            *surfaceY = sy;
            return;
        }
    }
#endif

    if (Window_IsGlMode()) {
        /* §4: the GPU path has no SDL_Renderer to ask, so it takes over both
           directions. PRESENT_RECT replicates SDL's geometry bit for bit and
           tests/present_rect pins the two together over the §8 matrix, so the
           mouse does not move when the presenter changes hands. */
        U32 outW = 0;
        U32 outH = 0;
        T_PresentRect rect;
        float dpiX = 1.0f;
        float dpiY = 1.0f;
        Window_GlDrawableSize(&outW, &outH);
        GlDpiScale(&dpiX, &dpiY);
        if (outW == 0 || outH == 0 ||
            !GpuPresent_GetPresentRect(outW, outH, &rect)) {
            *surfaceX = windowX;
            *surfaceY = windowY;
            return;
        }
        PresentRect_WindowToSurface(&rect, windowSurfaceResX, windowSurfaceResY, dpiX, dpiY,
                                    (float)windowX, (float)windowY, surfaceX, surfaceY);
        return;
    }

    if (sdlRenderer == NULL) {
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

    if (Window_IsGlMode()) {
        U32 outW = 0;
        U32 outH = 0;
        Window_GlDrawableSize(&outW, &outH);
        if (outW != 0 && outH != 0)
            GpuPresent_RepaintWindow(outW, outH);
    } else if ((sdlRenderer != NULL) && (sdlTexture != NULL)) {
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
    s_vsyncRequested = enabled ? 1 : 0;
    if (Window_IsGlMode()) {
        SDL_GL_SetSwapInterval(enabled ? 1 : 0);
        return;
    }
    if (sdlRenderer != NULL) {
        SDL_SetRenderVSync(sdlRenderer, enabled ? 1 : 0);
    }
}

void ManageWindow() {
    // Empty
}

#ifdef USE_GPURENDERER
bool Window_CreateGLContext(void) {
    if (sdlGLContext != NULL) {
        return true; /* already created */
    }
    if (sdlWindow == NULL) {
        Log_Error("Cannot create GL context: no SDL window.");
        return false;
    }

    /* GL attributes (version, profile, double-buffer) are set by
       Window_RecreateWindowForGL before the window is created — SDL
       reads them at create-time, not at context-creation time. */

    sdlGLContext = SDL_GL_CreateContext(sdlWindow);
    if (sdlGLContext == NULL) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to create OpenGL context.\n"
                  "\tSDL message: %s",
                  errorMsg);
        return false;
    }

    if (!SDL_GL_MakeCurrent(sdlWindow, sdlGLContext)) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to make OpenGL context current.\n"
                  "\tSDL message: %s",
                  errorMsg);
        SDL_GL_DestroyContext(sdlGLContext);
        sdlGLContext = NULL;
        return false;
    }

    Log_Info("[GL] OpenGL context created successfully.");
    return true;
}

void Window_DestroyGLContext(void) {
    if (sdlGLContext != NULL) {
        SDL_GL_MakeCurrent(sdlWindow, NULL);
        SDL_GL_DestroyContext(sdlGLContext);
        sdlGLContext = NULL;
        Log_Info("[GL] OpenGL context destroyed.");
    }
}

/* Recreate the SDL window with SDL_WINDOW_OPENGL flag. Destroys the
   existing SDL_Renderer and streaming texture first; the caller must
   recreate them after switching back to the software path. */
bool Window_RecreateWindowForGL(U32 resX, U32 resY, bool fullscreen) {
    /* Tear down the existing SDL_Renderer + texture (but keep the window
       for now — we'll destroy and recreate it with the GL flag). */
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

    /* GL attributes must be set BEFORE the window with SDL_WINDOW_OPENGL
       is created — SDL reads them at create-time to pick the right backend. */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);

    /* Create a new window with SDL_WINDOW_OPENGL */
    windowFullscreenEnabled = fullscreen;

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, windowTitle);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, resX);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, resY);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
#if defined(__ANDROID__)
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
        Log_Error("Unable to create SDL window for GL.\n"
                  "\tResolution: %ux%u.\n"
                  "\tSDL message: %s",
                  resX, resY, errorMsg);
        return false;
    }

    windowSurfaceResX = resX;
    windowSurfaceResY = resY;

    /* Fallback: apply fullscreen if the create-time property was ignored
       by the backend (same as CreateWindowSurface). */
    if (windowFullscreenEnabled && !SDL_SetWindowFullscreen(sdlWindow, true)) {
        const char *errorMsg = SDL_GetError();
        Log_Warn("GL window: fullscreen fallback failed.\n"
                 "\tSDL message: %s",
                 errorMsg);
        windowFullscreenEnabled = false;
    }

    ApplyGameWindowHideSystemCursor();
    return true;
}

/* Recreate the SDL window WITHOUT SDL_WINDOW_OPENGL, restoring the
   SDL_Renderer path. Called when switching back from GL to Software. */
bool Window_RecreateWindowForSW(U32 resX, U32 resY, bool fullscreen) {
    /* Destroy GL context first if it exists */
    Window_DestroyGLContext();

    if (sdlWindow) {
        SDL_DestroyWindow(sdlWindow);
        sdlWindow = NULL;
    }

    /* Create a new window without GL */
    windowFullscreenEnabled = fullscreen;

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, windowTitle);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, resX);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, resY);
#if defined(__ANDROID__)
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
        Log_Error("Unable to recreate SDL window for SW renderer.\n"
                  "\tResolution: %ux%u.\n"
                  "\tSDL message: %s",
                  resX, resY, errorMsg);
        return false;
    }

    /* Recreate SDL_Renderer + streaming texture */
    sdlRenderer = SDL_CreateRenderer(sdlWindow, NULL);
    if (sdlRenderer == NULL) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to recreate SDL renderer.\n"
                  "\tSDL message: %s",
                  errorMsg);
        return false;
    }
    SDL_SetRenderVSync(sdlRenderer, 1);

    sdlTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                   SDL_TEXTUREACCESS_STREAMING, resX, resY);
    if (sdlTexture == NULL) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to recreate SDL streaming texture.\n"
                  "\tSDL message: %s",
                  errorMsg);
        return false;
    }
    SDL_SetTextureScaleMode(sdlTexture, SDL_SCALEMODE_NEAREST);

    windowSurfaceResX = resX;
    windowSurfaceResY = resY;
    SetLogicalPresentation(resX, resY);

    if (windowFullscreenEnabled && !SDL_SetWindowFullscreen(sdlWindow, true)) {
        const char *errorMsg = SDL_GetError();
        Log_Warn("SW window: fullscreen fallback failed.\n"
                 "\tSDL message: %s",
                 errorMsg);
        windowFullscreenEnabled = false;
    }

    ApplyGameWindowHideSystemCursor();
    return true;
}

bool Window_GLMakeCurrent(void) {
    if (sdlGLContext == NULL || sdlWindow == NULL) {
        return false;
    }
    return SDL_GL_MakeCurrent(sdlWindow, sdlGLContext);
}

void Window_GL_SwapWindow(void) {
    if (sdlWindow != NULL) {
        SDL_GL_SwapWindow(sdlWindow);
    }
}

SDL_Window *Window_GetSDLWindow(void) {
    return sdlWindow;
}

SDL_GLContext Window_GetGLContext(void) {
    return sdlGLContext;
}

void Window_SetWindowSize(U32 w, U32 h) {
    if (sdlWindow != NULL) {
        SDL_SetWindowSize(sdlWindow, (int)w, (int)h);
    }
    /* Keep cached dimensions in sync — mirrors ResizeWindowSurface (SW path).
       Without this, windowSurfaceResX/Y stay at the old resolution after a
       GL-path resize, causing WindowToSurfaceCoords and any other reader of
       these variables to use stale values. */
    windowSurfaceResX = w;
    windowSurfaceResY = h;
}
#endif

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
        if (Window_IsGlMode()) {
            U32 outW = 0;
            U32 outH = 0;
            Window_GlDrawableSize(&outW, &outH);
            if (outW != 0 && outH != 0)
                GpuPresent_RepaintWindow(outW, outH); /* event repaint: never paced */
        } else if ((sdlRenderer != NULL) && (sdlTexture != NULL)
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
