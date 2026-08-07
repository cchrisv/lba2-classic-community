#include "GPU_VERIFY.H"

#include "CONSOLE/CONSOLE.H"
#include "RES_SWITCH.H"
#include "TOUCH_INPUT.H"

#include <GL/GPU_PRESENT.H>
#include <SVGA/SCREEN.H>
#include <SVGA/VIDEO.H>
#include <SYSTEM/GPU_PRESENT_STATE.H>
#include <SYSTEM/LOG.H>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

static S32 s_armed = 0;
static U32 s_remaining = 0;
static U32 s_stride = 1;
static U32 s_sinceLast = 0;
static U32 s_compared = 0;
static U32 s_failed = 0;
static U32 s_frameIndex = 0;
static U32 s_prevCpuResolves = 0;
static U32 s_prevCpuCallbacks = 0;
static U32 s_prevGpuFrames = 0;
static U32 s_prevPanelComposites = 0;
static U32 s_prevMaskComposites = 0;
/* What was on screen when the frame was measured, asked per frame rather than
   remembered from when verification was armed: the console can be opened or
   closed and the touch layer shown or hidden while a route runs, and the two
   are independent -- a console-only desktop route has no touch mask to
   composite and a touch-only Android one has no console panel. Requiring both
   would fail two legitimate production configurations. */
static char s_dir[512] = "";
static S32 s_lossEach = 0;
static S32 s_modeWalk = 0;
static U32 s_modeIndex = 0;
static S32 s_lossPending = 0;
static U32 s_lossCycles = 0;

static U32 *s_gpuBase = NULL;
static U32 *s_gpuComposite = NULL;
static U32 *s_cpuScratch = NULL;
static U32 s_bufW = 0;
static U32 s_bufH = 0;

/* --- §8's twelve modes, literal ------------------------------------------
 * Fixed by the contract so the acceptance number is reproducible across
 * machines, and repeated here rather than derived because "derived" is how a
 * matrix quietly stops covering the corner cases it was chosen for. Kept in the
 * same order and with the same reasons as the contract's table. */
typedef struct {
    U32 w;
    U32 h;
} T_Mode;

static const T_Mode kModes[12] = {
    {640, 480},   /* curated / 4:3 */
    {848, 480},   /* curated / 16:9-ish */
    {960, 540},   /* curated / 16:9 */
    {1280, 720},  /* curated / 16:9 */
    {1920, 1080}, /* curated / max width */
    {320, 200},   /* minimum width, minimum height */
    {1920, 200},  /* max width, min height (extreme aspect) */
    {320, 1080},  /* min width, max height (extreme aspect) */
    {1280, 800},  /* 16:10 */
    {1920, 816},  /* ultrawide-ish (2.35:1) */
    {1288, 724},  /* width /8 but not /16; non-standard height */
    {1176, 664},  /* second odd/derived mode */
};

static void FreeBuffers(void) {
    free(s_gpuBase);
    free(s_gpuComposite);
    free(s_cpuScratch);
    s_gpuBase = NULL;
    s_gpuComposite = NULL;
    s_cpuScratch = NULL;
    s_bufW = 0;
    s_bufH = 0;
}

static S32 EnsureBuffers(U32 w, U32 h) {
    if (s_gpuBase != NULL && s_bufW == w && s_bufH == h)
        return 1;
    FreeBuffers();
    s_gpuBase = (U32 *)malloc((size_t)w * h * sizeof(U32));
    s_gpuComposite = (U32 *)malloc((size_t)w * h * sizeof(U32));
    s_cpuScratch = (U32 *)malloc((size_t)w * h * sizeof(U32));
    if (s_gpuBase == NULL || s_gpuComposite == NULL || s_cpuScratch == NULL) {
        FreeBuffers();
        return 0;
    }
    s_bufW = w;
    s_bufH = h;
    return 1;
}

static void WritePpm(const char *path, const U32 *argb, U32 w, U32 h) {
    FILE *f = fopen(path, "wb");
    U32 y;
    U32 x;
    if (f == NULL)
        return;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            const U32 p = argb[(size_t)y * w + x];
            fputc((int)((p >> 16) & 0xFF), f);
            fputc((int)((p >> 8) & 0xFF), f);
            fputc((int)(p & 0xFF), f);
        }
    }
    fclose(f);
}

/* Where and by how much two images disagree. The first differing pixel is more
   useful than the count on its own: an off-by-one in the palette lookup shows
   up everywhere, a wrong overlay chain shows up only under a button. */
static U32 DiffImages(const U32 *a, const U32 *b, U32 w, U32 h, U32 *firstX, U32 *firstY,
                      U32 *maxChannelDelta) {
    U32 differing = 0;
    U32 i;
    const U32 total = w * h;
    *firstX = 0;
    *firstY = 0;
    *maxChannelDelta = 0;
    for (i = 0; i < total; i++) {
        if ((a[i] & 0x00FFFFFFu) == (b[i] & 0x00FFFFFFu))
            continue;
        if (differing == 0) {
            *firstX = i % w;
            *firstY = i / w;
        }
        differing++;
        {
            int c;
            for (c = 0; c < 3; c++) {
                const int shift = c * 8;
                const int va = (int)((a[i] >> shift) & 0xFF);
                const int vb = (int)((b[i] >> shift) & 0xFF);
                const U32 d = (U32)((va > vb) ? (va - vb) : (vb - va));
                if (d > *maxChannelDelta)
                    *maxChannelDelta = d;
            }
        }
    }
    return differing;
}

/* The CPU side of both gates: the software presenter's own arithmetic, on the
   same frame. Deliberately the production functions -- Console_ComposeOnly and
   TouchOverlay_Render are what the software path runs -- rather than a
   reimplementation, because a reimplementation would be a third thing that
   could be wrong. */
static void CpuResolve(U32 *dst, U32 w, U32 h, const U32 *paletteLut) {
    const U8 *logMem = (const U8 *)Log;
    U32 y;
    U32 x;
    for (y = 0; y < h; y++) {
        const U8 *srcRow = logMem + (size_t)y * w;
        U32 *dstRow = dst + (size_t)y * w;
        for (x = 0; x < w; x++)
            dstRow[x] = paletteLut[srcRow[x]];
    }
}

static void CpuOverlays(U32 *dst, U32 w, U32 h, const U32 *paletteLut) {
    U8 paletteRgb[256 * 3];
    int i;
    for (i = 0; i < 256; i++) {
        const U32 c = paletteLut[i];
        paletteRgb[i * 3 + 0] = (U8)((c >> 16) & 0xFF);
        paletteRgb[i * 3 + 1] = (U8)((c >> 8) & 0xFF);
        paletteRgb[i * 3 + 2] = (U8)(c & 0xFF);
    }
    Console_ComposeOnly(dst, w * (U32)sizeof(U32), w, h, paletteRgb);
    TouchOverlay_Render(dst, w * (U32)sizeof(U32), w, h, paletteRgb);
}

/* A cheap fingerprint of the live palette, printed with every verified frame.
   §11.6 asks for Gate 1a "at >= 3 points through a FadePal sequence", and a
   fade is exactly a palette that changes while the frame does not -- so the
   evidence a run produces has to show which palette each comparison was made
   against. Without it a report of ten passes could be ten passes on one
   palette. */
static U32 PaletteFingerprint(const U32 *lut) {
    U32 h = 2166136261u;
    int i;
    for (i = 0; i < 256; i++) {
        h ^= lut[i];
        h *= 16777619u;
    }
    return h;
}

static void Report(const char *fmt, ...) {
    char line[512];
    char path[600];
    FILE *f;
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);

    Log_Info("%s", line);
    snprintf(path, sizeof(path), "%s/gpu-verify.txt", s_dir);
    f = fopen(path, "a");
    if (f != NULL) {
        fprintf(f, "%s\n", line);
        fclose(f);
    }
}

S32 GpuVerify_Arm(const char *dir, U32 count, U32 stride, S32 mode) {
    char path[600];
    FILE *probe;

    if (dir == NULL || dir[0] == '\0' || count == 0)
        return 0;
    /* §11.8 asks for ">= 10 cycles [...] Gate 1 re-run after each". One cycle
       runs after each verified frame, so ten cycles need eleven verified
       frames: the one before the first cycle and one after each. Refusing a
       smaller request here means the number cannot be quietly lowered by
       whoever invokes it. */
    if (mode == 1 && count < 11) {
        Log_Warn("gpu verify: the context-loss mode needs at least 11 frames to run the ten "
                 "cycles the contract asks for; %u requested.",
                 (unsigned)count);
        return 0;
    }
    /* The toon filter puts a stylisation pass between the composite and the
       window, so CheckWindowMatchesComposite would report a screen mismatch --
       correctly, and uselessly: what the gate exists to catch is an error in the
       delivery path, and it cannot see one through a filter that is SUPPOSED to
       change every pixel. Refusing to arm says so once, instead of producing a
       failure report that has to be explained away every time. */
    if (GpuPresent_ToonFilterEnabled()) {
        Log_Warn("gpu verify: the toon filter is on, so the window no longer shows the composite "
                 "and Gate 1's on-screen check cannot mean anything. Turn it off (`toon off`) and "
                 "verify again.");
        return 0;
    }

    snprintf(s_dir, sizeof(s_dir), "%s", dir);
    snprintf(path, sizeof(path), "%s/gpu-verify.txt", s_dir);
    /* Append, not truncate. Arming happens more than once in a route -- the
       rollback check arms a follow-up verification of its own -- and truncating
       would delete the findings that led to it. */
    probe = fopen(path, "a");
    if (probe == NULL) {
        s_dir[0] = '\0';
        return 0;
    }
    fclose(probe);

    s_armed = 1;
    s_lossEach = (mode == 1) ? 1 : 0;
    s_modeWalk = (mode == 2) ? 1 : 0;
    s_modeIndex = 0;
    s_lossPending = 0;
    s_lossCycles = 0;
    s_remaining = count;
    s_stride = (stride == 0) ? 1 : stride;
    s_sinceLast = s_stride; /* verify the very next frame */
    s_compared = 0;
    s_failed = 0;
    s_frameIndex = 0;
    Video_GetSoftwarePresentCounters(&s_prevCpuResolves, &s_prevCpuCallbacks);
    s_prevGpuFrames = GpuPresent_GpuFrameCount();
    s_prevPanelComposites = GpuPresent_GpuPanelCompositeCount();
    s_prevMaskComposites = GpuPresent_GpuMaskCompositeCount();
    /* So the FIRST verified frame has a window shot too. Without this the
       earliest comparison would silently skip the on-screen check, which is
       exactly the check that catches an orientation error. */
    GpuPresent_ArmWindowCapture();
    if (s_modeWalk && !Res_Switch(kModes[0].w, kModes[0].h))
        Report("gate1: could not start the mode walk at %ux%u", kModes[0].w, kModes[0].h);
    Report("gate1: armed for %u frame(s), stride %u, loss-cycle-each %d, mode-walk %d, into %s",
           (unsigned)count, (unsigned)s_stride, (int)s_lossEach, (int)s_modeWalk, s_dir);
    return 1;
}

/* Does the WINDOW show the composite, the right way up, in the right place?
 *
 * Byte-exactness of the composite target says the GPU produced the right image.
 * It says nothing about what happened between that target and the glass --
 * orientation, scale, sampling -- and the first version of this presenter drew
 * the picture upside down while every byte comparison passed. So the drawable
 * is read before the swap and compared against the composite.
 *
 * IN THE SCREEN'S DIRECTION, not the framebuffer's. For each sampled screen
 * pixel inside the picture, this computes the texel that NEAREST sampling picks
 * for it -- floor(u * width), the rule the GPU applied -- and compares exactly.
 * That works at any scale, magnified or shrunk, which is why there is no longer
 * a case where the check quietly declines to run. Going the other way (from a
 * framebuffer pixel to "its" screen pixel) is only well defined when the
 * picture is magnified, and the earlier version of this function passed
 * silently whenever it was not.
 *
 * WHAT IT PROVES AND WHAT IT DOES NOT. The expected on-screen position comes
 * from the same PresentRect_Letterbox the blit used, so a rectangle that
 * function computed wrongly would move both together. Placement is proved
 * instead by tests/present_rect, which pins that function to SDL's own geometry
 * bit for bit across the §8 matrix. What this adds is everything between the
 * composite and the glass, plus -- via the bar samples -- a picture drawn
 * outside its rectangle.
 *
 * Samples whose screen pixel centre lands within half a pixel of the quad's
 * edge are SKIPPED, not tolerated: whether the rasteriser covered them is
 * decided by its edge rule, which this check cannot know. Every sample that is
 * not skipped must match exactly.
 *
 * Returns 1 if the window matched, 0 if it did not. There is no third answer:
 * a capture that could not be taken is a failure, not an abstention. */
static S32 CheckWindowMatchesComposite(U32 w, U32 h) {
    U32 *shot = NULL;
    U32 shotW = 0;
    U32 shotH = 0;
    T_PresentRect rect;
    U32 sampled = 0;
    U32 wrong = 0;
    U32 iy;
    U32 ix;

    /* Ownership of the buffer transfers here, so every path below frees it. */
    if (!GpuPresent_TakeWindowCapture(&shot, &shotW, &shotH) || shot == NULL || shotW == 0 ||
        shotH == 0) {
        Report("gate1: frame %u SCREEN FAIL -- the drawable could not be read",
               (unsigned)s_frameIndex);
        free(shot);
        return 0;
    }
    if (!GpuPresent_GetPresentRect(shotW, shotH, &rect) || rect.w <= 0.0f || rect.h <= 0.0f) {
        Report("gate1: frame %u SCREEN FAIL -- no present rect for a %ux%u drawable",
               (unsigned)s_frameIndex, shotW, shotH);
        free(shot);
        return 0;
    }

    /* A grid over the picture's on-screen extent, deliberately including its
       corners: an inverted image agrees with itself along the middle row. */
    for (iy = 0; iy < 24; iy++) {
        for (ix = 0; ix < 24; ix++) {
            const float px = rect.x + (rect.w - 1.0f) * ((float)ix / 23.0f);
            const float py = rect.y + (rect.h - 1.0f) * ((float)iy / 23.0f);
            const S32 sxWin = (S32)px;
            const S32 syWin = (S32)py;
            const float cx = (float)sxWin + 0.5f;
            const float cy = (float)syWin + 0.5f;
            S32 tx;
            S32 ty;

            if (sxWin < 0 || syWin < 0 || (U32)sxWin >= shotW || (U32)syWin >= shotH)
                continue;

            /* Skip pixels whose centre sits within half a pixel of the quad's
               edge. Whether the rasteriser covered those is decided by its
               edge rule, not by anything this check can know, and guessing is
               what a tolerance would be hiding. Everything else is exact. */
            if (cx < rect.x + 0.5f || cx > rect.x + rect.w - 0.5f || cy < rect.y + 0.5f ||
                cy > rect.y + rect.h - 0.5f)
                continue;

            /* The texel NEAREST sampling reads for this screen pixel's centre:
               the same floor(u * size) the GPU performed. */
            tx = (S32)((cx - rect.x) * (float)w / rect.w);
            ty = (S32)((cy - rect.y) * (float)h / rect.h);
            if (tx < 0)
                tx = 0;
            else if ((U32)tx >= w)
                tx = (S32)w - 1;
            if (ty < 0)
                ty = 0;
            else if ((U32)ty >= h)
                ty = (S32)h - 1;

            sampled++;
            if ((shot[(size_t)syWin * shotW + (size_t)sxWin] & 0x00FFFFFFu) !=
                (s_gpuComposite[(size_t)ty * w + (size_t)tx] & 0x00FFFFFFu))
                wrong++;
        }
    }

    /* The letterbox bars must be the clear colour. This is the one thing about
       placement the check can establish without reusing the rect: a picture
       drawn larger than its rectangle spills into them. */
    if (rect.x >= 2.0f) {
        const size_t mid = (size_t)(shotH / 2) * shotW;
        if ((shot[mid] & 0x00FFFFFFu) != 0u || (shot[mid + (size_t)shotW - 1] & 0x00FFFFFFu) != 0u)
            wrong++;
    }
    if (rect.y >= 2.0f) {
        const size_t col = (size_t)(shotW / 2);
        if ((shot[col] & 0x00FFFFFFu) != 0u ||
            (shot[(size_t)(shotH - 1) * shotW + col] & 0x00FFFFFFu) != 0u)
            wrong++;
    }

    free(shot);

    if (sampled == 0) {
        Report("gate1: frame %u SCREEN FAIL -- the present rect covered no drawable pixel",
               (unsigned)s_frameIndex);
        return 0;
    }
    /* Every remaining sample, exactly. The undecidable ones were skipped
       above rather than absorbed by a tolerance, so a single disagreement here
       is a real one. */
    if (wrong != 0) {
        Report("gate1: frame %u SCREEN FAIL -- %u of %u sampled screen pixels do not match the "
               "composite (rect %.1f,%.1f %.1fx%.1f in %ux%u)",
               (unsigned)s_frameIndex, (unsigned)wrong, (unsigned)sampled, rect.x, rect.y, rect.w,
               rect.h, shotW, shotH);
        return 0;
    }
    return 1;
}

/* §9's "pre-overlay ARGB" product. On the software path Console_PrePresent
   writes it from the incoming frame; on the GPU path that function never runs,
   so the same image has to come from the base-resolve target instead. Silently
   emitting a different image -- the post-overlay one, say -- is what §9 calls
   out as not acceptable, so this uses the overlays-off capture and nothing
   else. */
static void ServicePendingPrePresentPpm(void) {
    const U32 w = ModeDesiredX;
    const U32 h = ModeDesiredY;
    U32 *image;

    if (!Console_HasPendingPpm())
        return;
    if (!GpuPresent_IsGpuPresenting(GpuPresent_Current()))
        return; /* the software path already wrote it */
    if (w == 0 || h == 0)
        return;

    image = (U32 *)malloc((size_t)w * h * sizeof(U32));
    if (image == NULL)
        return;
    if (GpuPresent_CaptureBaseResolve(image, w, h))
        Console_WritePpm(image, w * (U32)sizeof(U32), w, h);
    free(image);
}

void GpuVerify_OnPresent(void) {
    const U32 w = ModeDesiredX;
    const U32 h = ModeDesiredY;
    const U32 *paletteLut;
    U32 baseDiff;
    U32 compDiff;
    U32 fx;
    U32 fy;
    U32 delta;
    U32 baseFx;
    U32 baseFy;
    U32 baseDelta;
    S32 traceOk = 1;
    S32 screenOk = 1;
    const U32 gpuFramesBefore = s_prevGpuFrames;
    const U32 panelBefore = s_prevPanelComposites;
    const U32 maskBefore = s_prevMaskComposites;

    /* The once-per-session notice the owner chose (2026-08-03). The latch is in
       GPU_PRESENT_STATE, which raises it on the crossing into fallback and only
       the first time; consuming it here means a flapping driver produces one
       message rather than a loop, while a silent degradation still becomes
       visible to the player. */
    if (GpuPresent_ConsumeFallbackNotice()) {
        Log_Warn("The graphics chip could not keep presenting this session; the game has "
                 "switched to the processor. It will keep playing, possibly more slowly.");
        Console_Print("Graphics: switched to software presentation for this session.");
    }

    if (!s_armed)
        return;

    /* §11.8's cycle, taken between frames: everything the presenter owns is
       destroyed and rebuilt, and the NEXT frame -- which re-uploads the frame,
       the palette, the tables and the overlay descriptions from scratch -- is
       the one Gate 1 is re-run on. Verifying the frame in which the resources
       were destroyed would prove nothing about the recreation. */
    if (s_lossPending) {
        char why[256];
        const U32 before = GpuPresent_LiveObjectCount();
        s_lossPending = 0;
        GpuPresent_Apply(GPU_EV_CONTEXT_LOST);
        if (!GpuPresent_TestCycleContextLoss(ModeDesiredX, ModeDesiredY, why, sizeof(why))) {
            GpuPresent_Apply(GPU_EV_RECOVERY_EXHAUSTED);
            Report("gate1: context-loss cycle %u FAILED: %s", (unsigned)s_lossCycles, why);
            s_failed++;
            s_armed = 0;
            return;
        }
        GpuPresent_Apply(GPU_EV_RECOVERED);
        Report("gate1: context-loss cycle %u ok, gl objects %u -> %u", (unsigned)s_lossCycles,
               (unsigned)before, (unsigned)GpuPresent_LiveObjectCount());
        return;
    }

    /* Every frame while armed, so the shot the next comparison uses is the
       present that just happened rather than some earlier one. Reading the
       drawable has to happen INSIDE the present -- after the swap its contents
       are undefined -- so it cannot be arranged from here for this frame. */
    GpuPresent_ArmWindowCapture();

    s_frameIndex++;

    /* Only frames the GPU actually presented are evidence about the GPU. A
       software frame here would compare the CPU against itself and pass, which
       is precisely the kind of vacuous green §11.10 was written to prevent. */
    if (!GpuPresent_IsGpuPresenting(GpuPresent_Current())) {
        ServicePendingPrePresentPpm();
        return;
    }

    if (++s_sinceLast < s_stride) {
        ServicePendingPrePresentPpm();
        return;
    }
    s_sinceLast = 0;

    if (w == 0 || h == 0 || Log == NULL) {
        ServicePendingPrePresentPpm();
        return;
    }
    if (!EnsureBuffers(w, h)) {
        Report("gate1: out of memory for %ux%u buffers; disarming", w, h);
        s_armed = 0;
        return;
    }

    paletteLut = Video_GetPaletteLut();
    if (paletteLut == NULL)
        return;

    /* Composite FIRST: it reads the target as the window pass left it, which is
       the frame the player just saw. The base-resolve capture re-renders and
       would overwrite it. */
    if (!GpuPresent_CaptureComposite(s_gpuComposite, w, h)) {
        Report("gate1: frame %u -- composite capture failed", (unsigned)s_frameIndex);
        s_failed++;
        goto consume;
    }
    if (!GpuPresent_CaptureBaseResolve(s_gpuBase, w, h)) {
        Report("gate1: frame %u -- base-resolve capture failed", (unsigned)s_frameIndex);
        s_failed++;
        goto consume;
    }

    /* Gate 1a. */
    CpuResolve(s_cpuScratch, w, h, paletteLut);
    baseDiff = DiffImages(s_gpuBase, s_cpuScratch, w, h, &baseFx, &baseFy, &baseDelta);

    /* Gate 1b, on top of the same resolve -- which is also what the software
       presenter does, so the two paths differ in exactly one thing. */
    CpuOverlays(s_cpuScratch, w, h, paletteLut);
    compDiff = DiffImages(s_gpuComposite, s_cpuScratch, w, h, &fx, &fy, &delta);

    /* §11.10's supporting trace check. The pixel comparison above says the GPU
       produced the right image; this says the CPU did not produce it instead.
       Both are needed: an implementation that quietly fell back would pass the
       first and fail this. */
    {
        U32 resolves = 0;
        U32 callbacks = 0;
        Video_GetSoftwarePresentCounters(&resolves, &callbacks);
        if (resolves != s_prevCpuResolves || callbacks != s_prevCpuCallbacks) {
            Report("gate1: frame %u TRACE FAIL -- the CPU path ran since the last measured "
                   "frame (%u resolves, %u callbacks)",
                   (unsigned)s_frameIndex, (unsigned)(resolves - s_prevCpuResolves),
                   (unsigned)(callbacks - s_prevCpuCallbacks));
            traceOk = 0;
        }
        s_prevCpuResolves = resolves;
        s_prevCpuCallbacks = callbacks;
    }

    /* And the other half of §11.10's trace: "GPU resolve and GPU overlay
       composition executed". Checking only that the CPU did NOT run leaves room
       for a frame in which neither did and the target still held something that
       compared equal. */
    {
        const U32 gpuFrames = GpuPresent_GpuFrameCount();
        const U32 panels = GpuPresent_GpuPanelCompositeCount();
        const U32 masks = GpuPresent_GpuMaskCompositeCount();
        if (gpuFrames <= gpuFramesBefore) {
            Report("gate1: frame %u TRACE FAIL -- no GPU frame was composited since the last "
                   "measured frame",
                   (unsigned)s_frameIndex);
            traceOk = 0;
        }
        if (Console_IsOpen() && panels <= panelBefore) {
            Report("gate1: frame %u TRACE FAIL -- the console is open but the GPU composited "
                   "no panel since the last measured frame",
                   (unsigned)s_frameIndex);
            traceOk = 0;
        }
        if (TouchOverlay_IsActive() && masks <= maskBefore) {
            Report("gate1: frame %u TRACE FAIL -- the touch overlay is active but the GPU "
                   "composited no mask since the last measured frame",
                   (unsigned)s_frameIndex);
            traceOk = 0;
        }
        s_prevGpuFrames = gpuFrames;
        s_prevPanelComposites = panels;
        s_prevMaskComposites = masks;
    }

    /* And what the WINDOW shows. The composite target is not the screen: the
       letterbox, the scale and the orientation all sit between them, and the
       first version of this presenter drew the picture upside down while every
       byte comparison of the target passed. */
    screenOk = CheckWindowMatchesComposite(w, h);

    s_compared++;
    if (baseDiff == 0 && compDiff == 0 && traceOk && screenOk) {
        Report("gate1: frame %u %ux%u palette %08X PASS (1a and 1b byte-exact, screen checked)",
               (unsigned)s_frameIndex, w, h, (unsigned)PaletteFingerprint(paletteLut));
    } else {
        char path[600];
        s_failed++;
        Report("gate1: frame %u %ux%u FAIL -- 1a %u px (first %u,%u, max delta %u), "
               "1b %u px (first %u,%u, max delta %u), trace %s, screen %s",
               (unsigned)s_frameIndex, w, h, (unsigned)baseDiff, (unsigned)baseFx,
               (unsigned)baseFy, (unsigned)baseDelta, (unsigned)compDiff, (unsigned)fx,
               (unsigned)fy, (unsigned)delta, traceOk ? "ok" : "FAILED",
               screenOk ? "ok" : "FAILED");
        snprintf(path, sizeof(path), "%s/frame%u-gpu-base.ppm", s_dir, (unsigned)s_frameIndex);
        WritePpm(path, s_gpuBase, w, h);
        snprintf(path, sizeof(path), "%s/frame%u-gpu-composite.ppm", s_dir,
                 (unsigned)s_frameIndex);
        WritePpm(path, s_gpuComposite, w, h);
        snprintf(path, sizeof(path), "%s/frame%u-cpu-composite.ppm", s_dir,
                 (unsigned)s_frameIndex);
        WritePpm(path, s_cpuScratch, w, h);
    }

    /* §9 requires the post-overlay native composite as a capture PRODUCT --
       "Gate 1b's subject and the only overlay evidence" -- and a product that
       exists only when something went wrong is not a product. Both GPU images
       are written for every measured frame, pass or fail. */
    {
        char path[600];
        snprintf(path, sizeof(path), "%s/frame%u-post-overlay.ppm", s_dir,
                 (unsigned)s_frameIndex);
        WritePpm(path, s_gpuComposite, w, h);
        snprintf(path, sizeof(path), "%s/frame%u-pre-overlay.ppm", s_dir, (unsigned)s_frameIndex);
        WritePpm(path, s_gpuBase, w, h);
    }

    if (s_lossEach) {
        s_lossCycles++;
        s_lossPending = 1;
    }

    /* §10's Gate 1 corpus requires the touch-active cases at every one of the
       §8 matrix's twelve modes, because the touch geometry is computed from
       normalised coordinates through truncating casts -- "a GPU mask generator
       can agree at 640x480 and differ by an edge pixel at 1288x724". Walking
       the modes between verified frames puts each comparison on a real frame at
       that mode rather than on a synthetic one. */
    if (s_modeWalk) {
        s_modeIndex++;
        if (s_modeIndex < 12) {
            if (!Res_Switch(kModes[s_modeIndex].w, kModes[s_modeIndex].h)) {
                Report("gate1: could not switch to mode %u (%ux%u)", (unsigned)s_modeIndex,
                       kModes[s_modeIndex].w, kModes[s_modeIndex].h);
                s_failed++;
            }
        }
    }

    /* AFTER the gate captures, deliberately. Servicing it first would re-render
       the target -- it takes a base-resolve capture -- and Gate 1b's whole
       claim is that it reads the pixels the window pass left behind. */
    ServicePendingPrePresentPpm();

consume:
    if (s_remaining > 0)
        s_remaining--;
    if (s_remaining == 0) {
        char line[384];
        s_armed = 0; /* before the summary, so it does not report itself armed */
        GpuVerify_Describe(line, sizeof(line));
        Report("gate1: done -- %s", line);
        FreeBuffers();
    }
}

/* A mode is "arrived at" only if the engine, the presenter and a real capture
   all agree on it. Checking Res_Switch's return value alone would pass on a
   presenter that had quietly stayed at the old size. */
static S32 ArrivedAt(U32 w, U32 h) {
    U32 *probe;
    S32 ok;

    if (ModeDesiredX != w || ModeDesiredY != h)
        return 0;
    probe = (U32 *)malloc((size_t)w * h * sizeof(U32));
    if (probe == NULL)
        return 0;
    ok = GpuPresent_CaptureBaseResolve(probe, w, h);
    free(probe);
    return ok;
}

U32 GpuVerify_ResizeMatrix(const char *dir) {
    const U32 startW = ModeDesiredX;
    const U32 startH = ModeDesiredY;
    U32 failures = 0;
    U32 pairs = 0;
    U32 i;
    U32 j;

    if (dir != NULL && dir[0] != '\0')
        snprintf(s_dir, sizeof(s_dir), "%s", dir);

    Report("resize: %d modes, %d ordered pairs", 12, 12 * 11);

    for (i = 0; i < 12; i++) {
        for (j = 0; j < 12; j++) {
            if (i == j)
                continue;
            pairs++;
            if (!Res_Switch(kModes[i].w, kModes[i].h) || !ArrivedAt(kModes[i].w, kModes[i].h)) {
                Report("resize: pair %u -- could not reach %ux%u (the FROM side)", (unsigned)pairs,
                       kModes[i].w, kModes[i].h);
                failures++;
                continue;
            }
            if (!Res_Switch(kModes[j].w, kModes[j].h) || !ArrivedAt(kModes[j].w, kModes[j].h)) {
                Report("resize: pair %u -- %ux%u -> %ux%u FAILED", (unsigned)pairs, kModes[i].w,
                       kModes[i].h, kModes[j].w, kModes[j].h);
                failures++;
            }
        }
    }

    /* Back to where the session was, so a run that exercises the matrix
       mid-route does not leave the player somewhere else. */
    if (startW != 0 && startH != 0)
        (void)Res_Switch(startW, startH);

    Report("resize: %u/%u ordered pairs ok (%u failed), back at %ux%u", pairs - failures, pairs,
           failures, ModeDesiredX, ModeDesiredY);
    return failures;
}

S32 GpuVerify_RollbackAt(const char *dir, const char *point) {
    const U32 oldW = ModeDesiredX;
    const U32 oldH = ModeDesiredY;
    /* Somewhere definitely different, so "unchanged" is unambiguous. */
    const U32 targetW = (oldW == 640) ? 1280u : 640u;
    const U32 targetH = (oldH == 480) ? 720u : 480u;
    S32 switched;
    S32 fired;
    S32 ok = 1;

    if (dir != NULL && dir[0] != '\0')
        snprintf(s_dir, sizeof(s_dir), "%s", dir);

    if (!GpuPresent_TestInjectFailure(point)) {
        Report("rollback: unknown injection point '%s'", point);
        return 0;
    }

    switched = Res_Switch(targetW, targetH) ? 1 : 0;
    fired = GpuPresent_TestInjectionFired();
    GpuPresent_TestClearInjection();

    /* §8: "The test must assert the named point was REACHED AND FAILED, then
       capture a correct frame AT THE OLD RESOLUTION -- that is what
       distinguishes rollback from mere survival." All three, in order. */
    if (!fired) {
        Report("rollback %s: the injection point was never reached", point);
        ok = 0;
    }
    if (switched) {
        Report("rollback %s: the switch to %ux%u reported success despite the injected failure",
               point, targetW, targetH);
        ok = 0;
    }
    if (ModeDesiredX != oldW || ModeDesiredY != oldH) {
        Report("rollback %s: left the engine at %ux%u, not the old %ux%u", point, ModeDesiredX,
               ModeDesiredY, oldW, oldH);
        ok = 0;
    } else if (!EnsureBuffers(oldW, oldH)) {
        Report("rollback %s: out of memory for the frame check", point);
        ok = 0;
    } else {
        const U32 *paletteLut = Video_GetPaletteLut();
        U32 fx;
        U32 fy;
        U32 delta;
        U32 diff;
        if (paletteLut == NULL || !GpuPresent_CaptureBaseResolve(s_gpuBase, oldW, oldH)) {
            Report("rollback %s: could not capture a frame at %ux%u", point, oldW, oldH);
            ok = 0;
        } else {
            CpuResolve(s_cpuScratch, oldW, oldH, paletteLut);
            diff = DiffImages(s_gpuBase, s_cpuScratch, oldW, oldH, &fx, &fy, &delta);
            if (diff != 0) {
                Report("rollback %s: the frame at %ux%u is wrong -- %u px differ (first %u,%u)",
                       point, oldW, oldH, (unsigned)diff, (unsigned)fx, (unsigned)fy);
                ok = 0;
            }
        }
    }

    Report("rollback %s: %s (fired=%d switch=%d mode=%ux%u state=%s)", point, ok ? "PASS" : "FAIL",
           (int)fired, (int)switched, ModeDesiredX, ModeDesiredY,
           GpuPresent_StateName(GpuPresent_Current()));

    /* The capture above is a frame rendered by the production shader from the
       production state, which is what §8 asks to be captured after a rollback.
       Arming a normal verification as well means the next frame the game
       actually PRESENTS at the old resolution goes through both gates and the
       on-screen check too -- so the rollback is followed by evidence about the
       window, not only about the target. */
    if (ok) {
        /* Accumulate, so five rollbacks in one batch leave five frames to be
           checked rather than one: arming resets the count. */
        const U32 pending = s_armed ? s_remaining : 0;
        (void)GpuVerify_Arm(s_dir, pending + 1, 1, 0);
    }
    return ok;
}

S32 GpuVerify_IsArmed(void) {
    return s_armed;
}
U32 GpuVerify_Compared(void) {
    return s_compared;
}
U32 GpuVerify_Failed(void) {
    return s_failed;
}

void GpuVerify_Describe(char *out, U32 outLen) {
    char status[320];
    if (out == NULL || outLen == 0)
        return;
    GpuPresent_DescribeStatus(status, sizeof(status));
    snprintf(out, outLen, "compared=%u failed=%u armed=%d | %s", (unsigned)s_compared,
             (unsigned)s_failed, (int)s_armed, status);
}

#ifdef __cplusplus
}
#endif
