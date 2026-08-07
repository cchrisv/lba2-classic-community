#include <SVGA/SDL.H>

#include <SVGA/DIRTYBOX.H> // For BoxStaticAdd and BoxCleanClip
#include <SVGA/SCREEN.H>   // For ModeDesiredX, ModeDesiredY and Log buffer
#include <SVGA/STAGING_BUFFER.H>
#include <GL/GPU_PRESENT.H>
#include <SYSTEM/GPU_PRESENT_STATE.H>
#include <SYSTEM/LOG.H>
#include <SYSTEM/LOGPRINT.H>
#include <SYSTEM/WINDOW.H>

#ifdef USE_GPURENDERER
#include <GL/RENDER_GL.H>
extern S32 GPURendererActive;
extern S32 DisplayTexFilter;
#endif

#include <SDL3/SDL.h>
#include <assert.h>
#include <cstdlib>
#include <string.h>

// -----------------------------------------------------------------------------
#ifdef __cplusplus
extern "C" {
#endif

// -----------------------------------------------------------------------------
#define PAL_MAX_COLORS 256

// --- Public state ------------------------------------------------------------
void *Phys;
U32 ModeResX;
U32 ModeResY;
U32 TabOffPhysLine[ADELINE_MAX_Y_RES];

// --- Private state -----------------------------------------------------------
SDL_Palette *sdlPalette = NULL;
S32 screenLockCount = 0;
bool frameDirty = false;
static PrePresentFn s_prePresent = NULL;
static PrePresentFn s_overlayPrePresent = NULL;
static PresentTimingFn s_presentBegin = NULL;
static PresentTimingFn s_presentEnd = NULL;
static PostPresentFn s_postPresent = NULL;
/* §11.10's supporting trace check: "for every measured frame [...] CPU resolve
   and both framebuffer-mutating callbacks NOT invoked". Counting them here is
   the only place that can answer it, since this is where they happen. */
static U32 s_cpuResolves = 0;
static U32 s_cpuCallbacks = 0;
static U32 paletteLUT[PAL_MAX_COLORS];
#if defined(__ANDROID__)
/* Persistent staging buffer for the Android present path (see
 * AcquirePresentTarget): reused across frames, resized on demand, freed in
 * DestroyVideoSurface. */
static StagingBuffer s_androidStaging = {NULL, 0, 0};
#endif
/* Used on every platform in GPU mode, where there is no SDL streaming texture
   to lock -- see Window_UsesStagingPresent. Kept separate from the Android one
   so that path keeps its own lifetime and its own reason. */
static StagingBuffer s_glStaging = {NULL, 0, 0};

// --- Private functions -------------------------------------------------------
static void PresentFrame();
static void PostPresent();

const U32 *GL_GetPaletteLUT(void) {
    return paletteLUT;
}

static void RebuildPaletteLUT() {
    if (!sdlPalette) {
        return;
    }
    for (int i = 0; i < PAL_MAX_COLORS; ++i) {
        SDL_Color c = sdlPalette->colors[i];
        paletteLUT[i] = ((U32)0xFF << 24) | ((U32)c.r << 16) | ((U32)c.g << 8) | c.b;
    }
}

// --- Initialization ----------------------------------------------------------
bool InitVideo() {
    if (!IsWindowInitialized()) {
        Log_Error("Unable to initialize Video subsystem.\n"
                  "\tWindow subsystem was not initialized beforehand.");

        return false;
    }

    return true;
}

void EndVideo() {
    DestroyVideoSurface();
}

void DestroyVideoSurface() {
#if defined(__ANDROID__)
    StagingBufferFree(&s_androidStaging);
#endif
    StagingBufferFree(&s_glStaging);
    if (Phys) {
        free(Phys);
        Phys = NULL;
    }
    if (sdlPalette) {
        SDL_DestroyPalette(sdlPalette);
        sdlPalette = NULL;
    }
}

bool ResizeVideoSurface(U32 newW, U32 newH) {
    /* The palette survives a resize -- it's per-frame state, not
       dimension-dependent. Only Phys (the present buffer) needs to change
       size, plus TabOffPhysLine which is the per-row offset table the
       blitter walks. */
    if (Phys) {
        free(Phys);
    }
    Phys = malloc((size_t)newW * (size_t)newH);
    if (Phys == NULL) {
        return false;
    }
    ModeResX = newW;
    ModeResY = newH;
    S32 off = 0;
    for (S32 i = 0; i < ADELINE_MAX_Y_RES; i++) {
        TabOffPhysLine[i] = off;
        off += (S32)newW; /* VideoSurfacePitch() returns ModeResX. */
    }
    return true;
}

// --- Interface ---------------------------------------------------------------
bool CreateVideoSurface(U32 resX, U32 resY) {
    assert(sdlPalette == NULL);

    sdlPalette = SDL_CreatePalette(PAL_MAX_COLORS);
    if (sdlPalette == NULL) {
        const char *errorMsg = SDL_GetError();
        Log_Error("Unable to create SDL palette.\n"
                  "\tSDL message: %s",
                  errorMsg);

        return false;
    }

    ModeResX = resX;
    ModeResY = resY;

    Phys = malloc(resX * resY);

    S32 off = 0;
    for (S32 i = 0; i < ADELINE_MAX_Y_RES; i++) {
        TabOffPhysLine[i] = off;
        off += VideoSurfacePitch();
    }

    return true;
}

U32 VideoSurfacePitch() {
    return ModeResX;
}

void LockVideoSurface() {
    ++screenLockCount;
}

void UnlockVideoSurface() {
    if (screenLockCount > 0) {
        --screenLockCount;
    }

    if (screenLockCount == 0 && frameDirty) {
        if (s_presentBegin)
            s_presentBegin();
        PresentFrame();
        PostPresent();
        if (s_presentEnd)
            s_presentEnd();
        frameDirty = false;
    }
}

void WaitVideoSync() {
}

/**
 * @param src color sequence R G B, each color in palette requires 3 src entries
 * @param startIdx initial index in the color palette
 * @param count number of palette colors to update
 */
void SetVideoPalette(const U8 src[], S32 startIdx, S32 count) {
    assert(sdlPalette != NULL);

    static SDL_Color tmpColors[PAL_MAX_COLORS];

    if (startIdx < 0) {
        startIdx = 0;
    }

    for (U32 i = startIdx; i < count; ++i) {
        tmpColors[i].r = src[0];
        tmpColors[i].g = src[1];
        tmpColors[i].b = src[2];
        tmpColors[i].a = 0xFF;
        src += 3;
    }

    if (!SDL_SetPaletteColors(sdlPalette, tmpColors, startIdx, count)) {
        const char *errorMsg = SDL_GetError();
        Log_Warn("Unable to set SDL palette color.\n"
                 "\tSDL message: %s",
                 errorMsg);
    }

    RebuildPaletteLUT();
}

void SetVideoPaletteCol(S32 colorIdx, U8 r, U8 g, U8 b) {
    assert(sdlPalette != NULL);

    if ((colorIdx < 0) || (colorIdx >= PAL_MAX_COLORS)) {
        return;
    }

    SDL_Color tmpColor = {r, g, b, 0xFF};

    if (!SDL_SetPaletteColors(sdlPalette, &tmpColor, colorIdx, 1)) {
        const char *errorMsg = SDL_GetError();
        Log_Warn("Unable to set SDL palette color.\n"
                 "\tSDL message: %s",
                 errorMsg);
    }

    paletteLUT[colorIdx] = ((U32)0xFF << 24) | ((U32)r << 16) | ((U32)g << 8) | b;
}

void SetVideoPaletteSync(const U8 src[]) {
    SetVideoPalette(src, 0, PAL_MAX_COLORS);
}

void CopyVideoArea(void *dst, const void *src, const U32 tabOffDst[],
                   const T_BOX *area) {
    assert((src != Phys) && "SDL Surface as 'src' is not supported");
    assert((src != dst) && "Copy to same video memory is not supported");

    if (dst == Phys) {
        frameDirty = true;
        return;
    }

    U8 *dstMem = (U8 *)dst;
    U8 *srcMem = (U8 *)src;
    U32 pitch = tabOffDst[1];

    for (int y = area->y0; y < area->y1; ++y) {
        U8 *srcRow = srcMem + (y * pitch) + area->x0;
        U8 *dstRow = dstMem + (y * pitch) + area->x0;
        memcpy(dstRow, srcRow, area->x1 - area->x0);
    }
}

void SetPrePresentCallback(PrePresentFn fn) {
    s_prePresent = fn;
}

void SetOverlayPrePresentCallback(PrePresentFn fn) {
    s_overlayPrePresent = fn;
}

void Video_GetSoftwarePresentCounters(U32 *resolves, U32 *callbacks) {
    if (resolves)
        *resolves = s_cpuResolves;
    if (callbacks)
        *callbacks = s_cpuCallbacks;
}

const U32 *Video_GetPaletteLut(void) {
    return paletteLUT;
}

void SetPostPresentCallback(PostPresentFn fn) {
    s_postPresent = fn;
}

void SetPresentTimingCallbacks(PresentTimingFn begin, PresentTimingFn end) {
    s_presentBegin = begin;
    s_presentEnd = end;
}

/* --- Present target: the one real platform difference, confined --------------
 * Desktop locks the renderer texture and writes ARGB straight into it
 * (zero-copy), then unlocks and presents. Android can't: on Android 16+ with
 * MTE, SDL_LockTexture can hand back texture-internal memory that is freed and
 * reallocated between frames, so the pointer carries a stale MTE tag
 * (SEGV_ACCERR). Android instead stages into a persistent buffer (reused across
 * frames, reallocated only on a mode change -- no per-frame allocation) and
 * uploads with SDL_UpdateTexture. PresentFrame itself stays platform-agnostic:
 * acquire a write target + its pitch, fill it, commit. */
static bool AcquirePresentTarget(void **pixels, U32 *pitch) {
    if (Window_UsesStagingPresent()) {
#if defined(__ANDROID__)
        StagingBuffer *sb = &s_androidStaging;
#else
        StagingBuffer *sb = &s_glStaging;
#endif
        void *p = StagingBufferEnsure(sb, ModeDesiredX, ModeDesiredY);
        if (p == NULL) {
            return false;
        }
        *pixels = p;
        *pitch = ModeDesiredX * sizeof(U32);
        return true;
    }

    {
        int texPitch;
        if (!LockRendererTexture(pixels, &texPitch)) {
            return false;
        }
        *pitch = (U32)texPitch;
        return true;
    }
}

static void CommitPresentTarget(void *pixels, U32 pitch) {
    if (Window_UsesStagingPresent()) {
        PresentRendererFrame(pixels, pitch);
        return;
    }
    UnlockAndPresentRendererTexture();
}

#ifdef USE_GPURENDERER
/* OpenGL 2.1 / GLES 2.0 3D world renderer present path (#457). Distinct from the
   P3 GpuPresent composition path: when GPURendererActive the 2D overlay is
   composited through GL_Present on top of the 3D FBO. */
static bool PresentFrameGpuRenderer(void) {
    if (!GPURendererActive)
        return false;

    /* Begin new GL frame: clear depth buffer before any 3D drawing. */
    GL_BeginFrame();

    /* GL path: convert 8-bit → ARGB on CPU, then upload via GL texture
       with optional bilinear filtering. The palette conversion is the
       same work as the SDL path; the difference is GL handles the
       upscale filtering. */
    static U32 *s_glyStaging = NULL;
    static U32 s_glyStagingSize = 0;
    U32 needed = ModeDesiredX * ModeDesiredY;
    if (s_glyStagingSize < needed) {
        free(s_glyStaging);
        s_glyStaging = (U32 *)malloc(needed * sizeof(U32));
        s_glyStagingSize = s_glyStaging ? needed : 0;
    }
    if (s_glyStaging == NULL) {
        return true;
    }

    /* Palette index 0 is the transparent colour: the 3D FBO content
       shows through wherever the 2D overlay has index 0.  Force alpha
       to 0 so those pixels are fully transparent when composited. */
    paletteLUT[0] &= 0x00FFFFFF;

    U8 *logMem = (U8 *)Log;
    for (U32 y = 0; y < ModeDesiredY; ++y) {
        U8 *srcRow = logMem + y * ModeDesiredX;
        U32 *dstRow = s_glyStaging + y * ModeDesiredX;
        for (U32 x = 0; x < ModeDesiredX; ++x) {
            dstRow[x] = paletteLUT[srcRow[x]];
        }
    }

    /* Overlay callbacks (console overlay, etc.) */
    if (s_prePresent || s_overlayPrePresent) {
        static U8 paletteRgb[256 * 3];
        for (int i = 0; i < 256; i++) {
            U32 c = paletteLUT[i];
            paletteRgb[i * 3 + 0] = (U8)(c >> 16);
            paletteRgb[i * 3 + 1] = (U8)(c >> 8);
            paletteRgb[i * 3 + 2] = (U8)(c);
        }
        if (s_prePresent)
            s_prePresent(s_glyStaging, ModeDesiredX * 4, ModeResX, ModeResY, paletteRgb);
        if (s_overlayPrePresent)
            s_overlayPrePresent(s_glyStaging, ModeDesiredX * 4, ModeResX, ModeResY, paletteRgb);
    }

    GL_Present(s_glyStaging, ModeDesiredX * 4, ModeDesiredX, ModeDesiredY, DisplayTexFilter);
    return true;
}
#endif

/* The CPU resolve + CPU overlays, into an ARGB target. Unchanged from what the
   engine has always done, and still the reference every GPU frame is measured
   against (§10, §11.12). */
static void PresentFrameSoftware() {
    void *stagingPixels;
    U32 stagingPitch;
    if (!AcquirePresentTarget(&stagingPixels, &stagingPitch)) {
        return;
    }

    U8 *logMem = (U8 *)Log;

    s_cpuResolves++;

    for (U32 y = 0; y < ModeDesiredY; ++y) {
        U8 *srcRow = logMem + y * ModeDesiredX;
        U32 *dstRow = (U32 *)((U8 *)stagingPixels + y * stagingPitch);
        for (U32 x = 0; x < ModeDesiredX; ++x) {
            dstRow[x] = paletteLUT[srcRow[x]];
        }
    }

    if (s_prePresent || s_overlayPrePresent) {
        /* Build the 256-entry RGB table once; both callbacks take the same. */
        static U8 paletteRgb[256 * 3];
        for (int i = 0; i < 256; i++) {
            U32 c = paletteLUT[i];
            paletteRgb[i * 3 + 0] = (U8)(c >> 16);
            paletteRgb[i * 3 + 1] = (U8)(c >> 8);
            paletteRgb[i * 3 + 2] = (U8)(c);
        }
        if (s_prePresent) {
            s_cpuCallbacks++;
            s_prePresent((U32 *)stagingPixels, stagingPitch, ModeResX, ModeResY, paletteRgb);
        }
        if (s_overlayPrePresent) {
            s_cpuCallbacks++;
            s_overlayPrePresent((U32 *)stagingPixels, stagingPitch, ModeResX, ModeResY, paletteRgb);
        }
    }

    CommitPresentTarget(stagingPixels, stagingPitch);
}

static void PresentFrame() {
    assert(sdlPalette != NULL);
    assert(Log != NULL);

    /* research/P3-composition-contract-v6.md §7. GPU_PRESENT_STATE decides who
       presents; this function does not compare against state constants, so
       adding a state later cannot silently change the answer.

       INIT and RECOVERING present through software on purpose: a frame during
       resource creation still has to reach the screen, and in GPU mode it
       reaches it through the same GL context and the same letterbox, so
       nothing visibly changes hands. */
    /* Recovery is driven from here, once per present request, so it happens in
       the running game rather than only when a console verb asks for it. §7's
       "recreation failure, retries exhausted -> software_fallback" needs
       somewhere to actually occur. */
    GpuPresent_ServiceRecovery();

#ifdef USE_GPURENDERER
    if (PresentFrameGpuRenderer())
        return;
#endif

    if (GpuPresent_IsGpuPresenting(GpuPresent_Current())) {
        if (Window_GlPresentFrame(Log, paletteLUT))
            return;

        /* The GPU could not present this frame. §7 requires the software frame
           on the FIRST present request after the failure -- recovery retries
           may not delay it -- so it happens here, in the same call, rather
           than on some later frame. */
        GpuPresent_Apply(GPU_EV_PRESENT_FAILED);
        Log_Warn("GPU present failed; the frame is going out through software "
                 "and the presenter is recovering.");
    }

    PresentFrameSoftware();
}

/* Runs after every present, GPU or software. The game layer hangs its capture
   products and its gate comparisons here rather than inside PresentFrame, so
   this library keeps knowing nothing about consoles, screenshots or acceptance
   tests. */
static void PostPresent() {
    if (s_postPresent)
        s_postPresent();
}

void HandleEventsVideo(const void *event) {
    assert(event != NULL);

    const SDL_Event *sdlEvent = (SDL_Event *)(event);
    switch (sdlEvent->type) {
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        if (!AppActive) {
            BoxStaticAdd(0, 0, ModeDesiredX - 1, ModeDesiredY - 1);
            BoxCleanClip = TRUE;
        }
        break;
    default:
        break;
    }
}

void PresentCurrentFrame(void) {
    PresentFrame();
}

// =============================================================================
#ifdef __cplusplus
}
#endif
