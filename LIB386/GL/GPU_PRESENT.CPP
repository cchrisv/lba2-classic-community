#include <GL/GPU_PRESENT.H>

#if defined(__ANDROID__)
#include <GLES2/gl2.h>
#define LBA2_GLES2 1
#else
#define GL_GLEXT_PROTOTYPES
#include <SDL3/SDL_opengl.h>
#endif

#include <SYSTEM/WINDOW.H>

#include <SDL3/SDL.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ===========================================================================
 * Shaders
 * ===========================================================================
 *
 * Two programs. COMPOSITE turns the 8-bit frame plus the overlay descriptions
 * into the finished picture, at native framebuffer resolution, into an FBO.
 * BLIT scales that FBO onto the window inside the letterbox rect.
 *
 * PRECISION. The composite shader asks for highp and init refuses the GPU path
 * without it. This is not the float-arithmetic argument the contract deleted in
 * §10 -- no blend is evaluated here, every one is a table lookup. It is about
 * ADDRESSING: at 1920 wide, adjacent texels are 5.2e-4 apart in normalised
 * coordinates, and GLSL ES guarantees mediump only ~9.8e-4 of relative
 * precision, so a mediump implementation may legally sample the wrong texel.
 * highp's ~1.5e-5 leaves a factor of thirty. Every GLES2 implementation this
 * port targets has it; the gate exists so that one which does not degrades
 * visibly instead of drawing a subtly smeared picture.
 *
 * INDEX RECONSTRUCTION (§10 asks candidates to state their rule). The 8-bit
 * frame is a GL_LUMINANCE texture, so sampling index k returns k/255. The
 * palette is 256 texels wide, so texel k is addressed at (k + 0.5) / 256, which
 * is `k/255 * (255/256) + 0.5/256`. Nearest sampling then floors u*256, and the
 * accumulated relative error would have to exceed half a texel -- about 2e-3 --
 * to land on a neighbour. The same rule addresses the lookup tables, whose axis
 * is likewise a byte.
 */

#if defined(LBA2_GLES2)
#define GLSL_VERT_HEADER "#version 100\n"
#define GLSL_FRAG_HEADER                                                                           \
    "#version 100\n"                                                                               \
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"                                                          \
    "precision highp float;\n"                                                                     \
    "#else\n"                                                                                      \
    "precision mediump float;\n"                                                                   \
    "#endif\n"
#else
#define GLSL_VERT_HEADER "#version 110\n"
#define GLSL_FRAG_HEADER "#version 110\n"
#endif

static const char *s_vertSrc = GLSL_VERT_HEADER
    "attribute vec2 aPos;\n"
    "attribute vec2 aUv;\n"
    "varying vec2 vUv;\n"
    "void main() {\n"
    "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
    "    vUv = aUv;\n"
    "}\n";

static const char *s_compositeFragSrc = GLSL_FRAG_HEADER
    "uniform sampler2D uIndex;\n"   /* fbW x fbH   LUMINANCE8, the 8-bit frame */
    "uniform sampler2D uPalette;\n" /* 256 x 1     RGBA8 */
    "uniform sampler2D uLut;\n"     /* 256 x ROWS  LUMINANCE8, the blend tables */
    "uniform sampler2D uPanel;\n"   /* panel       RGBA8, A is the op code */
    "uniform sampler2D uMask;\n"    /* fbW x fbH   LUMINANCE_ALPHA: class, element */
    "uniform sampler2D uPressed;\n" /* 16 x 1      LUMINANCE8, 0 or 255 */
    "uniform float uPanelEnable;\n"
    "uniform vec2 uPanelScale;\n" /* framebuffer uv -> panel uv */
    "uniform float uMaskEnable;\n"
    "uniform float uLutRows;\n"
    "uniform float uPressedWidth;\n"
    "varying vec2 vUv;\n"
    /* One table lookup per channel. `row` is an integer-valued float. */
    "vec3 lutApply(float row, vec3 c) {\n"
    "    float v = (row + 0.5) / uLutRows;\n"
    "    return vec3(\n"
    "        texture2D(uLut, vec2(c.r * (255.0/256.0) + (0.5/256.0), v)).r,\n"
    "        texture2D(uLut, vec2(c.g * (255.0/256.0) + (0.5/256.0), v)).r,\n"
    "        texture2D(uLut, vec2(c.b * (255.0/256.0) + (0.5/256.0), v)).r);\n"
    "}\n"
    "void main() {\n"
    "    float idx = texture2D(uIndex, vUv).r;\n"
    "    vec3 rgb = texture2D(uPalette, vec2(idx * (255.0/256.0) + (0.5/256.0), 0.5)).rgb;\n"
    /* Console first, then touch -- the CPU's order (§10). */
    "    if (uPanelEnable > 0.5) {\n"
    "        vec2 puv = vUv * uPanelScale;\n"
    "        if (puv.x < 1.0 && puv.y < 1.0) {\n"
    "            vec4 op = texture2D(uPanel, puv);\n"
    "            float code = floor(op.a * 255.0 + 0.5);\n"
    "            if (code > 1.5) {\n"
    "                rgb = lutApply(code - 2.0, rgb);\n"
    "            } else if (code > 0.5) {\n"
    "                rgb = op.rgb;\n"
    "            }\n"
    "        }\n"
    "    }\n"
    "    if (uMaskEnable > 0.5) {\n"
    "        vec4 m = texture2D(uMask, vUv);\n"
    "        float cls = floor(m.r * 255.0 + 0.5);\n"
    "        if (cls > 0.5) {\n"
    "            float el = floor(m.a * 255.0 + 0.5);\n"
    "            float held = step(0.5,\n"
    "                texture2D(uPressed, vec2((el + 0.5) / uPressedWidth, 0.5)).r);\n"
    "            rgb = lutApply(cls - 1.0 + held, rgb);\n"
    "        }\n"
    "    }\n"
    "    gl_FragColor = vec4(rgb, 1.0);\n"
    "}\n";

/* The toon pass (opt-in; see the header). Reads the finished composite and
   writes the stylised picture into a target of its own.
 *
 * THRESHOLDS ARE CONSTANTS HERE, not uniforms, because they are properties of
 * the ENGINE's output rather than preferences. The colour threshold sits above
 * the luminance step a dithered Gouraud ramp produces between neighbouring
 * palette entries -- below it, the dither pattern itself reads as ink and the
 * whole frame turns into cross-hatching. The player-facing knobs are how STRONG
 * the ink is, how many bands the colour collapses to, and how saturated it gets.
 *
 * THE DEPTH TEST IS A SECOND DIFFERENCE (|zL + zR - 2*zC|), not a gradient. The
 * exteriors' ground is a large, smoothly sloped surface: its depth gradient is
 * big and uniform, so a Sobel over depth outlines every square inch of it,
 * while a second difference is ~0 across any uniform slope and spikes only where
 * the surface actually breaks. Dividing by the centre depth keeps distant
 * silhouettes detectable, with a floor on the divisor so geometry close to the
 * camera does not divide its way to infinity.
 *
 * uDepthWeights carries the two bytes of the engine's 16-bit Z back into one
 * number. GL_LUMINANCE_ALPHA delivers the first byte of each pair in r and the
 * second in a, and which of those is the high byte is the host's endianness --
 * so it is a dot product with a host-supplied weight pair rather than a
 * compile-time choice in the shader. */
static const char *s_toonFragSrc = GLSL_FRAG_HEADER
    "uniform sampler2D uColor;\n" /* fbW x fbH   RGBA8, the finished composite */
    "uniform sampler2D uDepth;\n" /* fbW x fbH   LUMINANCE_ALPHA, the 16-bit Z */
    "uniform vec2 uTexel;\n"      /* one sampling step, already scaled for line width */
    "uniform vec2 uDepthWeights;\n"
    "uniform float uDepthEnable;\n"
    "uniform float uEdge;\n"
    "uniform float uLevels;\n"
    "uniform float uSaturation;\n"
    "varying vec2 vUv;\n"
    "float Luma(vec3 c) {\n"
    "    return dot(c, vec3(0.299, 0.587, 0.114));\n"
    "}\n"
    "float LumaAt(vec2 o) {\n"
    "    return Luma(texture2D(uColor, vUv + o * uTexel).rgb);\n"
    "}\n"
    "float DepthAt(vec2 o) {\n"
    "    return dot(texture2D(uDepth, vUv + o * uTexel).ra, uDepthWeights);\n"
    "}\n"
    /* Collapse the luminance onto a band, carry the original hue across at the
       new brightness, then push the colour away from its own grey. */
    "vec3 Stylize(vec3 c) {\n"
    "    float l = Luma(c);\n"
    "    float q = floor(l * uLevels + 0.5) / uLevels;\n"
    "    vec3 banded = (l > 0.004) ? c * (q / l) : vec3(q);\n"
    "    return clamp(mix(vec3(q), banded, uSaturation), 0.0, 1.0);\n"
    "}\n"
    "void main() {\n"
    "    vec3 base = texture2D(uColor, vUv).rgb;\n"
    "    float tl = LumaAt(vec2(-1.0, -1.0));\n"
    "    float tm = LumaAt(vec2( 0.0, -1.0));\n"
    "    float tr = LumaAt(vec2( 1.0, -1.0));\n"
    "    float ml = LumaAt(vec2(-1.0,  0.0));\n"
    "    float mr = LumaAt(vec2( 1.0,  0.0));\n"
    "    float bl = LumaAt(vec2(-1.0,  1.0));\n"
    "    float bm = LumaAt(vec2( 0.0,  1.0));\n"
    "    float br = LumaAt(vec2( 1.0,  1.0));\n"
    "    float gx = (tl + 2.0 * ml + bl) - (tr + 2.0 * mr + br);\n"
    "    float gy = (tl + 2.0 * tm + tr) - (bl + 2.0 * bm + br);\n"
    "    float colorEdge = smoothstep(0.22, 0.42, sqrt(gx * gx + gy * gy));\n"
    "    float zc = DepthAt(vec2(0.0, 0.0));\n"
    "    float curv = abs(DepthAt(vec2(-1.0, 0.0)) + DepthAt(vec2(1.0, 0.0)) - 2.0 * zc) +\n"
    "                 abs(DepthAt(vec2(0.0, -1.0)) + DepthAt(vec2(0.0, 1.0)) - 2.0 * zc);\n"
    "    float depthEdge = smoothstep(0.02, 0.05, curv / max(zc, 0.125)) * uDepthEnable;\n"
    "    float ink = clamp(max(colorEdge, depthEdge) * uEdge, 0.0, 1.0);\n"
    "    gl_FragColor = vec4(mix(Stylize(base), vec3(0.0), ink), 1.0);\n"
    "}\n";

/* The window pass. uSwizzle selects between a texture whose channels are
   already R,G,B (the composite target) and one uploaded from the engine's
   host-order ARGB words, whose bytes reach GL as B,G,R,A. */
static const char *s_blitFragSrc = GLSL_FRAG_HEADER
    "uniform sampler2D uTex;\n"
    "uniform float uSwizzle;\n"
    "varying vec2 vUv;\n"
    "void main() {\n"
    "    vec4 c = texture2D(uTex, vUv);\n"
    "    gl_FragColor = (uSwizzle > 0.5) ? vec4(c.b, c.g, c.r, 1.0) : vec4(c.r, c.g, c.b, 1.0);\n"
    "}\n";

/* ===========================================================================
 * State
 * =========================================================================== */

#define GPU_MAX_ELEMENTS GPU_OVERLAY_MASK_MAX_ELEMENTS

typedef enum {
    SCOPE_NONE = 0, /* production: §11.4 requires zero readbacks here */
    SCOPE_CAPTURE,
    SCOPE_TEST,
    SCOPE_FAILURE_SNAPSHOT
} T_ReadbackScope;

static S32 s_requested = 1; /* GPU mode on by default (owner, 2026-08-03) */

static S32 s_up = 0;
static U32 s_fbW = 0;
static U32 s_fbH = 0;

static GLuint s_progComposite = 0;
static GLuint s_progBlit = 0;
static GLuint s_progToon = 0;
static GLuint s_vbo = 0;

static GLuint s_texIndex = 0;
static GLuint s_texPalette = 0;
static GLuint s_texLut = 0;
static GLuint s_texPanel = 0;
static GLuint s_texMask = 0;
static GLuint s_texPressed = 0;
static GLuint s_texComposite = 0;
static GLuint s_texSoftware = 0;
/* The toon pass's own target and its depth input. Both are zero unless the
   filter is on -- see GpuPresent_SetToonFilter. */
static GLuint s_texToon = 0;
static GLuint s_texDepth = 0;
/* A 1x1 texture bound to any sampler whose real texture does not exist yet --
   the panel's, before the console has ever opened. Sampling an unbound sampler
   is not an error in GL, but drivers rightly complain about it and the value it
   yields is unspecified; the shader ignores the result in that case anyway, so
   binding something well-defined costs four bytes and removes the doubt. */
static GLuint s_texDummy = 0;
static GLuint s_fbo = 0;
static GLuint s_fboToon = 0;

static U32 s_panelW = 0;
static U32 s_panelH = 0;
static U32 s_maskRevision = 0;
static S32 s_maskUploaded = 0;

/* Shadow of the engine's palette. §5: re-upload whenever it changes, WITHOUT
   the engine announcing it -- fades, storms and the lightning flash all mutate
   it in place. One kilobyte of memcmp per frame buys not having to trust every
   present and future writer to remember. */
static U32 s_paletteShadow[256];
static S32 s_paletteValid = 0;

static GpuOverlayPanelFn s_panelProvider = NULL;
static GpuOverlayMaskFn s_maskProvider = NULL;
static const U8 *s_lut = NULL;
static U32 s_lutW = 0;
static U32 s_lutH = 0;

static GpuDepthFn s_depthProvider = NULL;
static S32 s_toonOn = 0;
static S32 s_toonDepthActive = 0;
/* Defaults chosen on the game's own material: full-strength ink, six bands
   (enough to keep the palette's character while flattening the ramps), and a
   restrained saturation lift -- the look is inked, not neon. */
static float s_toonEdge = 1.0f;
static float s_toonLevels = 6.0f;
static float s_toonSaturation = 1.35f;

static S32 s_hasFrame = 0;
/* Which texture the window is currently showing. An event repaint has to
   redraw THAT, not "the composite" -- otherwise a resize right after a software
   fallback frame would replace what the player is looking at with the last GPU
   frame, or with black. §1's single presenter has to own the last frame too,
   not just the act of presenting it. */
static GLuint s_presented = 0;
static S32 s_presentedSwizzle = 0;
static T_PresentRect s_rect;

static T_ReadbackScope s_scope = SCOPE_NONE;
static U32 s_readbackUnscoped = 0;
static U32 s_readbackScoped = 0;
static U32 s_readbackFailureSnapshot = 0;
static U32 s_liveObjects = 0;

static U32 s_gpuFrames = 0;
static U32 s_softwareFrames = 0;
static U32 s_panelComposites = 0;
static U32 s_maskComposites = 0;
/* The overlay state the last PRODUCTION composite used. A capture that
   re-renders with the overlays off has to be able to put the target back, or
   the next event repaint would show the player a frame with no console on it. */
static S32 s_lastPanelOn = 0;
static float s_lastPanelScaleX = 1.0f;
static float s_lastPanelScaleY = 1.0f;
static S32 s_lastMaskOn = 0;

static U32 s_recoveryAttempts = 0;
static U32 s_recoveryBackoff = 0;
/* Bounded, per §7's "recreation failure, retries exhausted -> software_fallback".
   Three attempts, a few frames apart: enough for a driver that is coming back,
   short enough that a driver that is not does not keep the player in a state
   that presents through the slow path forever without saying so. */
#define GPU_RECOVERY_MAX_ATTEMPTS 3
#define GPU_RECOVERY_FRAMES_BETWEEN 10

/* Armed window capture (see the header): what is actually on screen. */
static S32 s_windowCaptureArmed = 0;
static U32 *s_windowCapture = NULL;
static U32 s_windowCaptureW = 0;
static U32 s_windowCaptureH = 0;

static char s_injectPoint[32] = "";
static S32 s_injectFired = 0;

/* SDL owns the swap; WINDOW.CPP hands us the window it created. */
extern SDL_Window *sdlWindow;

/* ===========================================================================
 * Small helpers
 * =========================================================================== */

static void Say(char *why, U32 whyLen, const char *fmt, ...) {
    va_list ap;
    if (why == NULL || whyLen == 0)
        return;
    va_start(ap, fmt);
    vsnprintf(why, whyLen, fmt, ap);
    va_end(ap);
}

/* Named failure injection (§8). Stable names rather than indices: allocation
   order shifts across backends, and a cache can skip a numbered stage. */
static S32 InjectHere(const char *point) {
    if (s_injectPoint[0] == '\0' || strcmp(s_injectPoint, point) != 0)
        return 0;
    s_injectFired = 1;
    s_injectPoint[0] = '\0'; /* one shot */
    return 1;
}

static GLuint MakeTexture(void) {
    GLuint t = 0;
    glGenTextures(1, &t);
    if (t != 0)
        s_liveObjects++;
    return t;
}

static void DropTexture(GLuint *t) {
    if (*t != 0) {
        glDeleteTextures(1, t);
        s_liveObjects--;
        *t = 0;
    }
}

/* GL keeps a QUEUE of errors, not one flag, so a single glGetError clears only
   the oldest. Draining is what makes a later "is the queue empty" check mean
   "this pass raised nothing" rather than "this pass raised at most one more
   than whatever was already there". */
static void DrainGlErrors(void) {
    int guard = 0;
    while (glGetError() != GL_NO_ERROR && ++guard < 64) {
    }
}

/* §10's Gate 1a lists the conditions under which byte equality is claimed: no
   fixed-function blending, nearest sampling, known linear/sRGB state, no
   post-processing. Setting them once at init makes them true until something
   else touches GL; asserting them at the top of every pass makes them true
   full stop. Dithering is in the list for the same reason blending is -- it is
   on by default and may legally perturb what is written to an 8-bit target.
   Scissor is here because a leftover scissor rect would preserve part of the
   previous frame, which is the kind of wrongness a byte comparison of the
   REGION THAT WAS DRAWN would not necessarily catch. */
static void EnforceDrawState(void) {
    glDisable(GL_BLEND);
    glDisable(GL_DITHER);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
#if !defined(LBA2_GLES2)
    glDisable(GL_FRAMEBUFFER_SRGB);
    DrainGlErrors(); /* the enum may not exist; that is not a failure */
#endif
}

static void ConfigureNearest(GLuint tex) {
    glBindTexture(GL_TEXTURE_2D, tex);
    /* NEAREST and CLAMP_TO_EDGE on every texture here. §10's Gate 1a requires
       nearest sampling and texel-centre addressing; CLAMP_TO_EDGE additionally
       makes the non-power-of-two sizes legal on GLES2. */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static S32 AllocTexture(GLuint *tex, GLenum format, U32 w, U32 h, const void *pixels) {
    if (*tex == 0) {
        *tex = MakeTexture();
        if (*tex == 0)
            return 0;
    }
    ConfigureNearest(*tex);
    DrainGlErrors(); /* so the check below reports THIS allocation */
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)format, (GLsizei)w, (GLsizei)h, 0, format,
                 GL_UNSIGNED_BYTE, pixels);
    if (glGetError() != GL_NO_ERROR) {
        /* Drop the name too. Leaving it behind would let a later
           InitResources see a non-zero handle, skip the allocation, and build
           on the object that just failed. */
        DropTexture(tex);
        return 0;
    }
    return 1;
}

static GLuint CompileShader(GLenum type, const char *src, char *why, U32 whyLen) {
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    if (sh == 0) {
        Say(why, whyLen, "glCreateShader failed");
        return 0;
    }
    s_liveObjects++;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        GLsizei len = 0;
        glGetShaderInfoLog(sh, (GLsizei)sizeof(log), &len, log);
        log[sizeof(log) - 1] = '\0';
        Say(why, whyLen, "shader compile failed: %s", log);
        glDeleteShader(sh);
        s_liveObjects--;
        return 0;
    }
    return sh;
}

static GLuint LinkProgram(const char *fragSrc, char *why, U32 whyLen) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, s_vertSrc, why, whyLen);
    GLuint fs;
    GLuint prog;
    GLint ok = 0;

    if (vs == 0)
        return 0;
    fs = CompileShader(GL_FRAGMENT_SHADER, fragSrc, why, whyLen);
    if (fs == 0) {
        glDeleteShader(vs);
        s_liveObjects--;
        return 0;
    }

    prog = glCreateProgram();
    if (prog == 0) {
        Say(why, whyLen, "glCreateProgram failed");
        glDeleteShader(vs);
        glDeleteShader(fs);
        s_liveObjects -= 2;
        return 0;
    }
    s_liveObjects++;
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUv");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);

    /* Detach and delete: the program keeps them alive until it is deleted, and
       leaving them attached would make the object counter (§6) report a leak
       that is not one. */
    glDetachShader(prog, vs);
    glDetachShader(prog, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    s_liveObjects -= 2;

    if (!ok) {
        char log[512];
        GLsizei len = 0;
        glGetProgramInfoLog(prog, (GLsizei)sizeof(log), &len, log);
        log[sizeof(log) - 1] = '\0';
        Say(why, whyLen, "program link failed: %s", log);
        glDeleteProgram(prog);
        s_liveObjects--;
        return 0;
    }
    return prog;
}

/* The single readback wrapper. Every glReadPixels in this file goes through it,
   and scripts/ci/check-readback-policy.sh forbids the call anywhere else -- §10
   asks for both the instrumentation and the source-policy check, because
   instrumentation alone can be bypassed by a new call site. */
static void ReadPixelsScoped(S32 x, S32 y, U32 w, U32 h, void *out) {
    switch (s_scope) {
    case SCOPE_NONE:
        s_readbackUnscoped++;
        break;
    case SCOPE_FAILURE_SNAPSHOT:
        s_readbackFailureSnapshot++;
        s_readbackScoped++;
        break;
    default:
        s_readbackScoped++;
        break;
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x, y, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

/* ===========================================================================
 * Capability gate
 * =========================================================================== */

static S32 CheckCapabilities(char *why, U32 whyLen) {
    GLint maxTex = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);

    /* §10: GLES2 guarantees only 64. A 256-wide lookup table is the whole
       exactness mechanism, so below 256 there is no GPU overlay composition to
       be had. No realistic target reports this, but the contract is explicit
       that it must not be assumed. */
    if (maxTex < 256) {
        Say(why, whyLen, "GL_MAX_TEXTURE_SIZE is %d; the 256-entry blend tables need 256",
            (int)maxTex);
        return 0;
    }
    /* And the frame itself has to fit. */
    if ((U32)maxTex < s_fbW || (U32)maxTex < s_fbH) {
        Say(why, whyLen, "GL_MAX_TEXTURE_SIZE is %d; the framebuffer is %ux%u", (int)maxTex, s_fbW,
            s_fbH);
        return 0;
    }

#if defined(LBA2_GLES2)
    {
        /* Addressing precision, not arithmetic precision -- see the shader
           note above. glGetShaderPrecisionFormat reports representation, which
           is exactly the question being asked here. */
        GLint range[2] = {0, 0};
        GLint precision = 0;
        glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, range, &precision);
        if (precision < 16) {
            Say(why, whyLen,
                "fragment highp float has %d bits of mantissa; addressing a %u-wide texture "
                "needs 16",
                (int)precision, s_fbW);
            return 0;
        }
    }
#endif
    return 1;
}

/* ===========================================================================
 * Resources
 * =========================================================================== */

static S32 CreateTargets(char *why, U32 whyLen) {
    GLenum status;

    if (InjectHere("index_texture")) {
        Say(why, whyLen, "injected failure at index_texture");
        return 0;
    }
    if (!AllocTexture(&s_texIndex, GL_LUMINANCE, s_fbW, s_fbH, NULL)) {
        Say(why, whyLen, "could not allocate the %ux%u index texture", s_fbW, s_fbH);
        return 0;
    }

    if (InjectHere("composite_target")) {
        Say(why, whyLen, "injected failure at composite_target");
        return 0;
    }
    if (!AllocTexture(&s_texComposite, GL_RGBA, s_fbW, s_fbH, NULL)) {
        Say(why, whyLen, "could not allocate the %ux%u composite target", s_fbW, s_fbH);
        return 0;
    }

    if (InjectHere("staging_buffer")) {
        Say(why, whyLen, "injected failure at staging_buffer");
        return 0;
    }
    if (!AllocTexture(&s_texSoftware, GL_RGBA, s_fbW, s_fbH, NULL)) {
        Say(why, whyLen, "could not allocate the %ux%u software upload texture", s_fbW, s_fbH);
        return 0;
    }

    if (s_fbo == 0) {
        glGenFramebuffers(1, &s_fbo);
        if (s_fbo == 0) {
            Say(why, whyLen, "glGenFramebuffers failed");
            return 0;
        }
        s_liveObjects++;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_texComposite, 0);
    status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        Say(why, whyLen, "framebuffer incomplete (0x%04X) at %ux%u", (unsigned)status, s_fbW,
            s_fbH);
        return 0;
    }
    return 1;
}

static S32 CreateOverlayTextures(char *why, U32 whyLen) {
    static const U8 kZeroPressed[GPU_MAX_ELEMENTS] = {0};
    static const U8 kDummyTexel[4] = {0, 0, 0, 0};

    if (InjectHere("overlay_atlas")) {
        Say(why, whyLen, "injected failure at overlay_atlas");
        return 0;
    }
    if (!AllocTexture(&s_texDummy, GL_RGBA, 1, 1, kDummyTexel)) {
        Say(why, whyLen, "could not allocate the placeholder texture");
        return 0;
    }
    if (!AllocTexture(&s_texPalette, GL_RGBA, 256, 1, NULL)) {
        Say(why, whyLen, "could not allocate the palette texture");
        return 0;
    }
    if (s_lut != NULL && !AllocTexture(&s_texLut, GL_LUMINANCE, s_lutW, s_lutH, s_lut)) {
        Say(why, whyLen, "could not allocate the %ux%u blend-table texture", s_lutW, s_lutH);
        return 0;
    }
    if (!AllocTexture(&s_texPressed, GL_LUMINANCE, GPU_MAX_ELEMENTS, 1, kZeroPressed)) {
        Say(why, whyLen, "could not allocate the pressed-state texture");
        return 0;
    }
    if (!AllocTexture(&s_texMask, GL_LUMINANCE_ALPHA, s_fbW, s_fbH, NULL)) {
        Say(why, whyLen, "could not allocate the %ux%u overlay mask texture", s_fbW, s_fbH);
        return 0;
    }
    s_maskUploaded = 0;
    s_maskRevision = 0;
    /* The panel texture is sized from the panel, which the provider decides;
       it is created lazily on the first frame that has one. */
    return 1;
}

/* The toon pass's resources, created on demand rather than at init: a session
   that never turns the filter on must pay nothing for it, in memory or in §6's
   allocation baseline. Everything here is sized from the CURRENT framebuffer, so
   a resize calls it again through the same build-alongside-then-swap path the
   other targets use. */
static S32 ToonCreateResources(char *why, U32 whyLen) {
    GLenum status;

    if (s_progToon == 0) {
        s_progToon = LinkProgram(s_toonFragSrc, why, whyLen);
        if (s_progToon == 0)
            return 0;
    }
    if (!AllocTexture(&s_texToon, GL_RGBA, s_fbW, s_fbH, NULL)) {
        Say(why, whyLen, "could not allocate the %ux%u toon target", s_fbW, s_fbH);
        return 0;
    }
    if (!AllocTexture(&s_texDepth, GL_LUMINANCE_ALPHA, s_fbW, s_fbH, NULL)) {
        Say(why, whyLen, "could not allocate the %ux%u depth texture", s_fbW, s_fbH);
        return 0;
    }

    if (s_fboToon == 0) {
        glGenFramebuffers(1, &s_fboToon);
        if (s_fboToon == 0) {
            Say(why, whyLen, "glGenFramebuffers failed for the toon target");
            return 0;
        }
        s_liveObjects++;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, s_fboToon);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_texToon, 0);
    status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        Say(why, whyLen, "toon framebuffer incomplete (0x%04X) at %ux%u", (unsigned)status, s_fbW,
            s_fbH);
        return 0;
    }
    return 1;
}

static void ToonDropResources(void) {
    DropTexture(&s_texToon);
    DropTexture(&s_texDepth);
    if (s_fboToon != 0) {
        glDeleteFramebuffers(1, &s_fboToon);
        s_liveObjects--;
        s_fboToon = 0;
    }
    if (s_progToon != 0) {
        glDeleteProgram(s_progToon);
        s_liveObjects--;
        s_progToon = 0;
    }
    s_toonDepthActive = 0;
}

static S32 CreateGeometry(char *why, U32 whyLen) {
    if (s_vbo == 0) {
        glGenBuffers(1, &s_vbo);
        if (s_vbo == 0) {
            Say(why, whyLen, "glGenBuffers failed");
            return 0;
        }
        s_liveObjects++;
    }
    /* Filled per draw: the window quad's corners change with the letterbox. */
    return 1;
}

S32 GpuPresent_InitResources(U32 fbW, U32 fbH, char *why, U32 whyLen) {
    if (fbW == 0 || fbH == 0) {
        Say(why, whyLen, "framebuffer is %ux%u", fbW, fbH);
        return 0;
    }
    s_fbW = fbW;
    s_fbH = fbH;

    if (!CheckCapabilities(why, whyLen))
        return 0;

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    /* §10 Gate 1a's stated conditions: no fixed-function blending, no
       post-processing, known colour state. Dithering matters as much as
       blending and is ON by default in GL -- with it enabled an 8-bit target
       may legally perturb the value written, which would break byte equality
       for reasons nothing in the shader could explain. */
    glDisable(GL_BLEND);
    glDisable(GL_DITHER);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
#if !defined(LBA2_GLES2)
    glDisable(GL_FRAMEBUFFER_SRGB);
    glGetError(); /* not an error if the enum is unsupported; clear and move on */
#endif

    if (s_progComposite == 0) {
        s_progComposite = LinkProgram(s_compositeFragSrc, why, whyLen);
        if (s_progComposite == 0)
            return 0;
    }
    if (s_progBlit == 0) {
        s_progBlit = LinkProgram(s_blitFragSrc, why, whyLen);
        if (s_progBlit == 0)
            return 0;
    }
    if (!CreateGeometry(why, whyLen))
        return 0;
    if (!CreateTargets(why, whyLen))
        return 0;
    if (!CreateOverlayTextures(why, whyLen))
        return 0;
    /* The filter survives a context loss as a SETTING, so its resources have to
       come back with everything else -- which is also what makes §6's baseline
       comparison across a loss cycle line up when it is on. A failure here
       switches it off for the session rather than failing the whole init: the
       player would rather have the game than the look. */
    if (s_toonOn && !ToonCreateResources(why, whyLen)) {
        ToonDropResources();
        s_toonOn = 0;
    }

    s_paletteValid = 0;
    s_hasFrame = 0;
    s_up = 1;
    return 1;
}

void GpuPresent_DestroyResources(void) {
    ToonDropResources();
    DropTexture(&s_texIndex);
    DropTexture(&s_texPalette);
    DropTexture(&s_texLut);
    DropTexture(&s_texPanel);
    DropTexture(&s_texMask);
    DropTexture(&s_texPressed);
    DropTexture(&s_texComposite);
    DropTexture(&s_texSoftware);
    DropTexture(&s_texDummy);
    s_presented = 0;
    if (s_fbo != 0) {
        glDeleteFramebuffers(1, &s_fbo);
        s_liveObjects--;
        s_fbo = 0;
    }
    if (s_vbo != 0) {
        glDeleteBuffers(1, &s_vbo);
        s_liveObjects--;
        s_vbo = 0;
    }
    if (s_progComposite != 0) {
        glDeleteProgram(s_progComposite);
        s_liveObjects--;
        s_progComposite = 0;
    }
    if (s_progBlit != 0) {
        glDeleteProgram(s_progBlit);
        s_liveObjects--;
        s_progBlit = 0;
    }
    s_panelW = 0;
    s_panelH = 0;
    s_maskUploaded = 0;
    s_paletteValid = 0;
    s_hasFrame = 0;
    s_up = 0;
}

S32 GpuPresent_Resize(U32 fbW, U32 fbH, char *why, U32 whyLen) {
    const U32 oldW = s_fbW;
    const U32 oldH = s_fbH;
    GLuint oldIndex = s_texIndex;
    GLuint oldComposite = s_texComposite;
    GLuint oldSoftware = s_texSoftware;
    GLuint oldMask = s_texMask;
    GLuint oldToon = s_texToon;
    GLuint oldDepth = s_texDepth;

    if (!s_up) {
        Say(why, whyLen, "presenter is not up");
        return -1;
    }
    if (fbW == 0 || fbH == 0) {
        Say(why, whyLen, "framebuffer is %ux%u", fbW, fbH);
        return 0;
    }
    if (fbW == oldW && fbH == oldH)
        return 1;

    /* Build the new set alongside the old one and only then let go, so a
       failure leaves the OLD resolution intact and presentable. §7 makes that
       the difference between staying in gpu_active and a teardown that opens a
       route to permanent software fallback under transient memory pressure. */
    s_texIndex = 0;
    s_texComposite = 0;
    s_texSoftware = 0;
    s_texMask = 0;
    /* Zeroed for the same reason as the others: AllocTexture reuses a non-zero
       name, so leaving these behind would re-specify the OLD toon target at the
       new size and there would be nothing to roll back to. */
    s_texToon = 0;
    s_texDepth = 0;
    s_fbW = fbW;
    s_fbH = fbH;

    if (InjectHere("transform_state")) {
        Say(why, whyLen, "injected failure at transform_state");
    } else if (CheckCapabilities(why, whyLen) && CreateTargets(why, whyLen) &&
               !InjectHere("overlay_atlas") &&
               AllocTexture(&s_texMask, GL_LUMINANCE_ALPHA, fbW, fbH, NULL) &&
               (!s_toonOn || ToonCreateResources(why, whyLen))) {
        /* The mask is the one overlay resource whose size follows the
           framebuffer, so `overlay_atlas` is reachable from a resize as well as
           from init -- which is what makes §8's rollback test able to name all
           five points and prove each was reached. */
        /* The new set is live; retire the old one. */
        DropTexture(&oldIndex);
        DropTexture(&oldComposite);
        DropTexture(&oldSoftware);
        DropTexture(&oldMask);
        DropTexture(&oldToon);
        DropTexture(&oldDepth);
        s_maskUploaded = 0;
        s_maskRevision = 0;
        s_hasFrame = 0;
        return 1;
    }

    /* Roll back. */
    DropTexture(&s_texIndex);
    DropTexture(&s_texComposite);
    DropTexture(&s_texSoftware);
    DropTexture(&s_texMask);
    DropTexture(&s_texToon);
    DropTexture(&s_texDepth);
    s_texIndex = oldIndex;
    s_texComposite = oldComposite;
    s_texSoftware = oldSoftware;
    s_texMask = oldMask;
    s_texToon = oldToon;
    s_texDepth = oldDepth;
    s_fbW = oldW;
    s_fbH = oldH;

    /* The FBO's colour attachment still points at whichever texture
       CreateTargets last bound; put it back on the old one, and treat a failure
       to do so as a dirty rollback rather than pretending it worked. */
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_texComposite, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        Say(why, whyLen, "rollback to %ux%u left the framebuffer incomplete", oldW, oldH);
        return -1;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    /* The toon target's attachment needs the same treatment: ToonCreateResources
       may have pointed it at a texture this rollback has just deleted, and a
       dangling attachment would fail the next frame rather than this call. */
    if (s_fboToon != 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, s_fboToon);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_texToon, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            Say(why, whyLen, "rollback to %ux%u left the toon framebuffer incomplete", oldW, oldH);
            return -1;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    /* §7: a clean rollback leaves the old resolution INTACT. The old composite
       texture still holds the last good frame and is attached again, so the
       frame the window is showing is still valid -- clearing s_hasFrame here
       would make the next event repaint blank a picture that was never lost. */
    return 0;
}

/* ===========================================================================
 * Overlay registration
 * =========================================================================== */

void GpuPresent_SetOverlayProviders(GpuOverlayPanelFn panel, GpuOverlayMaskFn mask, const U8 *lut,
                                    U32 lutW, U32 lutH) {
    s_panelProvider = panel;
    s_maskProvider = mask;
    s_lut = lut;
    s_lutW = lutW;
    s_lutH = lutH;
    if (s_up && lut != NULL)
        (void)AllocTexture(&s_texLut, GL_LUMINANCE, lutW, lutH, lut);
}

/* ===========================================================================
 * Toon filter control
 * =========================================================================== */

void GpuPresent_SetDepthProvider(GpuDepthFn depth) {
    s_depthProvider = depth;
}

S32 GpuPresent_SetToonFilter(S32 on, char *why, U32 whyLen) {
    on = on ? 1 : 0;

    if (on == s_toonOn)
        return s_toonOn;

    /* Before the presenter is up there is nothing to allocate, so the request is
       just remembered -- InitResources acts on it. This is the path a cfg key
       read at boot takes. */
    if (!s_up) {
        s_toonOn = on;
        return s_toonOn;
    }

    if (on) {
        if (!ToonCreateResources(why, whyLen)) {
            /* Half-created is not a state this offers. Everything goes back, and
               the answer is the honest "still off". */
            ToonDropResources();
            s_toonOn = 0;
            return 0;
        }
        s_toonOn = 1;
    } else {
        const GLuint wasToon = s_texToon;

        s_toonOn = 0;
        ToonDropResources();
        /* If the window is showing the last toon frame, its texture has just
           been deleted and an event repaint before the next composed frame
           would scale a dead name. Point it at the composite, which still holds
           the unfiltered version of that same frame. */
        if (wasToon != 0 && s_presented == wasToon) {
            s_presented = s_texComposite;
            s_presentedSwizzle = 0;
        }
    }
    return s_toonOn;
}

S32 GpuPresent_ToonFilterEnabled(void) {
    return s_toonOn;
}

void GpuPresent_SetToonParams(float edge, float levels, float saturation) {
    if (edge < 0.0f)
        edge = 0.0f;
    if (edge > 1.0f)
        edge = 1.0f;
    if (levels < 2.0f)
        levels = 2.0f;
    if (levels > 16.0f)
        levels = 16.0f;
    if (saturation < 0.0f)
        saturation = 0.0f;
    if (saturation > 2.0f)
        saturation = 2.0f;
    s_toonEdge = edge;
    s_toonLevels = levels;
    s_toonSaturation = saturation;
}

void GpuPresent_GetToonParams(float *edge, float *levels, float *saturation) {
    if (edge != NULL)
        *edge = s_toonEdge;
    if (levels != NULL)
        *levels = s_toonLevels;
    if (saturation != NULL)
        *saturation = s_toonSaturation;
}

S32 GpuPresent_ToonDepthActive(void) {
    return s_toonDepthActive;
}

/* ===========================================================================
 * Drawing
 * =========================================================================== */

/* WHICH WAY UP. GL's framebuffer origin is bottom-left and its texture origin
 * is the first row uploaded, so every image that crosses between the two picks
 * up a flip unless something cancels it. This module cancels it in exactly one
 * place -- the composite pass -- and the rule it enforces is:
 *
 *     the composite texture's row t holds the game's row t.
 *
 * That makes the composite target and the software upload texture the same way
 * up, so the window pass needs no orientation flag, and it makes a readback of
 * the composite come out of glReadPixels top row first, so the capture needs no
 * flip either. The cost is one inverted v in the composite pass; the benefit is
 * that there is only one place to get it wrong.
 *
 * A fragment at framebuffer row Y must therefore emit the game's row Y, so its
 * v must be (Y + 0.5)/h -- which means v = 1 at the clip-space TOP, since that
 * is where Y = h-1. Hence kUvFlipped below.
 *
 * This was got wrong first time round and neither the byte-exact gates nor the
 * host tests could see it: the capture flipped in the opposite direction, so
 * the comparison agreed while the window was upside down. That is the failure
 * mode DESIGN.md §10 exists for, and it is why the presented WINDOW is now
 * sampled and checked (GpuPresent_CaptureWindow) rather than only the target. */
static const float kUvTopDown[8] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
static const float kUvFlipped[8] = {0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f};

static void DrawQuad(GLuint prog, const float *quad8, const float *uv8) {
    /* Interleaved: clip-space xy, then uv. */
    float verts[16];
    int i;
    for (i = 0; i < 4; i++) {
        verts[i * 4 + 0] = quad8[i * 2 + 0];
        verts[i * 4 + 1] = quad8[i * 2 + 1];
        verts[i * 4 + 2] = uv8[i * 2 + 0];
        verts[i * 4 + 3] = uv8[i * 2 + 1];
    }

    glUseProgram(prog);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(verts), verts, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float),
                          (const void *)(2 * sizeof(float)));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

/* The composite target is drawn to with a full-target quad. */
static const float kFullQuad[8] = {-1.0f, 1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, -1.0f};

static void BindSampler(GLuint prog, const char *name, GLint unit, GLuint tex) {
    glActiveTexture((GLenum)(GL_TEXTURE0 + unit));
    glBindTexture(GL_TEXTURE_2D, (tex != 0) ? tex : s_texDummy);
    glUniform1i(glGetUniformLocation(prog, name), unit);
}

static void UploadPaletteIfChanged(const U32 *paletteArgb) {
    U8 rgba[256 * 4];
    int i;

    if (s_paletteValid && memcmp(s_paletteShadow, paletteArgb, sizeof(s_paletteShadow)) == 0)
        return;

    for (i = 0; i < 256; i++) {
        const U32 c = paletteArgb[i];
        rgba[i * 4 + 0] = (U8)((c >> 16) & 0xFF);
        rgba[i * 4 + 1] = (U8)((c >> 8) & 0xFF);
        rgba[i * 4 + 2] = (U8)(c & 0xFF);
        /* §5: index 0 is opaque, and so is every other entry -- the engine's
           table sets alpha 0xFF unconditionally. Transparency in this engine is
           overlay-specific, never a palette property, so the alpha channel is
           written as opaque rather than copied. */
        rgba[i * 4 + 3] = 0xFF;
    }
    glBindTexture(GL_TEXTURE_2D, s_texPalette);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);

    memcpy(s_paletteShadow, paletteArgb, sizeof(s_paletteShadow));
    s_paletteValid = 1;
}

/* Returns 1 to composite the panel, 0 to skip, -1 if the caller must fall back
   to the software present entirely (see GL/GPU_OVERLAY.H). */
static S32 PreparePanel(const U8 *paletteRgb, float *outScaleX, float *outScaleY) {
    T_GpuOverlayPanel panel;
    S32 answer;

    if (s_panelProvider == NULL)
        return 0;
    memset(&panel, 0, sizeof(panel));
    answer = s_panelProvider(s_fbW, s_fbH, paletteRgb, &panel);
    if (answer <= 0)
        return answer;
    if (panel.rgba == NULL || panel.w == 0 || panel.h == 0)
        return 0;
    if (panel.w > s_fbW || panel.h > s_fbH)
        return -1; /* a panel bigger than the frame is not describable here */

    if (s_texPanel == 0 || panel.w != s_panelW || panel.h != s_panelH) {
        if (!AllocTexture(&s_texPanel, GL_RGBA, panel.w, panel.h, panel.rgba))
            return -1;
        s_panelW = panel.w;
        s_panelH = panel.h;
    } else {
        glBindTexture(GL_TEXTURE_2D, s_texPanel);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)panel.w, (GLsizei)panel.h, GL_RGBA,
                        GL_UNSIGNED_BYTE, panel.rgba);
    }

    *outScaleX = (float)s_fbW / (float)panel.w;
    *outScaleY = (float)s_fbH / (float)panel.h;
    return 1;
}

static S32 PrepareMask(void) {
    T_GpuOverlayMask mask;
    S32 answer;

    if (s_maskProvider == NULL)
        return 0;
    memset(&mask, 0, sizeof(mask));
    answer = s_maskProvider(s_fbW, s_fbH, &mask);
    if (answer <= 0)
        return answer;
    if (mask.classAndElement == NULL || mask.pressed == NULL)
        return 0;
    if (mask.w != s_fbW || mask.h != s_fbH)
        return -1;
    if (mask.elementCount > GPU_MAX_ELEMENTS)
        return -1;

    /* The classification changes only on a resize, so it is uploaded on a
       revision bump rather than every frame -- which is what keeps a button
       press from re-uploading four megabytes. */
    if (!s_maskUploaded || mask.revision != s_maskRevision) {
        glBindTexture(GL_TEXTURE_2D, s_texMask);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)mask.w, (GLsizei)mask.h,
                        GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, mask.classAndElement);
        s_maskRevision = mask.revision;
        s_maskUploaded = 1;
    }

    {
        /* Which elements are held: sixteen bytes, every frame. */
        U8 held[GPU_MAX_ELEMENTS];
        U32 i;
        memset(held, 0, sizeof(held));
        for (i = 0; i < mask.elementCount; i++)
            held[i] = mask.pressed[i] ? 0xFF : 0x00;
        glBindTexture(GL_TEXTURE_2D, s_texPressed);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GPU_MAX_ELEMENTS, 1, GL_LUMINANCE,
                        GL_UNSIGNED_BYTE, held);
    }
    return 1;
}

/* Upload this frame's Z-buffer for the toon pass. Returns 1 when the shader has
   real depth to read, 0 when it must work from colour alone -- which is the
   normal answer in the isometric interiors, where nothing fills a Z-buffer. */
static S32 PrepareDepth(void) {
    T_GpuDepthFrame frame;

    if (s_depthProvider == NULL || s_texDepth == 0)
        return 0;
    memset(&frame, 0, sizeof(frame));
    if (s_depthProvider(s_fbW, s_fbH, &frame) <= 0)
        return 0;
    /* A mismatch is the provider and the presenter disagreeing about the frame
       size, which is exactly when reading fbW*fbH*2 bytes would run off the end
       of the engine's buffer. Colour edges for this frame instead. */
    if (frame.z == NULL || frame.w != s_fbW || frame.h != s_fbH)
        return 0;

    glBindTexture(GL_TEXTURE_2D, s_texDepth);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)s_fbW, (GLsizei)s_fbH, GL_LUMINANCE_ALPHA,
                    GL_UNSIGNED_BYTE, frame.z);
    return 1;
}

/* The stylisation pass: composite in, toon target out. Same orientation rule as
   the composite pass (the target's row t holds the game's row t), so it samples
   with the same flipped v -- see the note at DrawQuad. */
static void RenderToon(S32 depthOn) {
    /* Line width in TEXELS, derived from the framebuffer height so the ink reads
       the same thickness at 480 and at 1080 rather than thinning to a hairline
       as the resolution climbs. */
    float step = (float)s_fbH / 540.0f;

    if (step < 1.0f)
        step = 1.0f;

    EnforceDrawState();
    glBindFramebuffer(GL_FRAMEBUFFER, s_fboToon);
    glViewport(0, 0, (GLsizei)s_fbW, (GLsizei)s_fbH);
    glUseProgram(s_progToon);

    BindSampler(s_progToon, "uColor", 0, s_texComposite);
    BindSampler(s_progToon, "uDepth", 1, depthOn ? s_texDepth : 0);

    glUniform2f(glGetUniformLocation(s_progToon, "uTexel"), step / (float)s_fbW,
                step / (float)s_fbH);
    /* GL_LUMINANCE_ALPHA puts each pair's first byte in r and its second in a,
       and which one is the U16's high byte is the host's business, not the
       shader's. */
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
    glUniform2f(glGetUniformLocation(s_progToon, "uDepthWeights"), 1.0f, 1.0f / 255.0f);
#else
    glUniform2f(glGetUniformLocation(s_progToon, "uDepthWeights"), 1.0f / 255.0f, 1.0f);
#endif
    glUniform1f(glGetUniformLocation(s_progToon, "uDepthEnable"), depthOn ? 1.0f : 0.0f);
    glUniform1f(glGetUniformLocation(s_progToon, "uEdge"), s_toonEdge);
    glUniform1f(glGetUniformLocation(s_progToon, "uLevels"), s_toonLevels);
    glUniform1f(glGetUniformLocation(s_progToon, "uSaturation"), s_toonSaturation);

    DrawQuad(s_progToon, kFullQuad, kUvFlipped);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* Render the composite (or, with overlays off, the bare palette resolve) into
   the FBO. This is the ONE path: the capture products and the presented frame
   come from the same call with the same shader, which is what §11.10 means by
   evidence from the production route rather than from an oracle harness. */
static void RenderComposite(S32 panelOn, float panelScaleX, float panelScaleY, S32 maskOn) {
    EnforceDrawState();
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glViewport(0, 0, (GLsizei)s_fbW, (GLsizei)s_fbH);
    glUseProgram(s_progComposite);

    BindSampler(s_progComposite, "uIndex", 0, s_texIndex);
    BindSampler(s_progComposite, "uPalette", 1, s_texPalette);
    BindSampler(s_progComposite, "uLut", 2, s_texLut);
    BindSampler(s_progComposite, "uPanel", 3, s_texPanel);
    BindSampler(s_progComposite, "uMask", 4, s_texMask);
    BindSampler(s_progComposite, "uPressed", 5, s_texPressed);

    glUniform1f(glGetUniformLocation(s_progComposite, "uPanelEnable"), panelOn ? 1.0f : 0.0f);
    glUniform2f(glGetUniformLocation(s_progComposite, "uPanelScale"), panelScaleX, panelScaleY);
    glUniform1f(glGetUniformLocation(s_progComposite, "uMaskEnable"), maskOn ? 1.0f : 0.0f);
    glUniform1f(glGetUniformLocation(s_progComposite, "uLutRows"), (float)s_lutH);
    glUniform1f(glGetUniformLocation(s_progComposite, "uPressedWidth"), (float)GPU_MAX_ELEMENTS);

    DrawQuad(s_progComposite, kFullQuad, kUvFlipped);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    /* Only production composites are counted. A capture re-renders through this
       same function, and counting those would let the evidence manufacture the
       activity it is supposed to be evidence of. */
    if (s_scope == SCOPE_NONE) {
        if (panelOn)
            s_panelComposites++;
        if (maskOn)
            s_maskComposites++;
        s_lastPanelOn = panelOn;
        s_lastPanelScaleX = panelScaleX;
        s_lastPanelScaleY = panelScaleY;
        s_lastMaskOn = maskOn;
    }
}

static void PresentTexture(GLuint tex, S32 swizzle, U32 outW, U32 outH) {
    float quad[8];

    EnforceDrawState();

    PresentRect_Letterbox(s_fbW, s_fbH, outW, outH, &s_rect);
    PresentRect_NdcQuad(&s_rect, outW, outH, quad);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    /* Full drawable, so the letterbox bars are cleared and the picture's
       extent comes from the quad rather than from a rounded viewport. */
    glViewport(0, 0, (GLsizei)outW, (GLsizei)outH);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(s_progBlit);
    BindSampler(s_progBlit, "uTex", 0, tex);
    glUniform1f(glGetUniformLocation(s_progBlit, "uSwizzle"), swizzle ? 1.0f : 0.0f);
    DrawQuad(s_progBlit, quad, kUvTopDown);

    s_presented = tex;
    s_presentedSwizzle = swizzle;
}

/* Read the drawable, before the swap makes its contents undefined. The default
   framebuffer really is bottom-up -- unlike the composite target, whose
   orientation the composite pass chose -- so this one does flip. */
static void ServiceWindowCapture(U32 outW, U32 outH) {
    U8 *scratch;
    U32 y;
    U32 x;

    if (!s_windowCaptureArmed || outW == 0 || outH == 0)
        return;
    s_windowCaptureArmed = 0;

    free(s_windowCapture); /* only ever an unconsumed shot from a previous frame */
    s_windowCapture = (U32 *)malloc((size_t)outW * outH * sizeof(U32));
    scratch = (U8 *)malloc((size_t)outW * outH * 4u);
    if (s_windowCapture == NULL || scratch == NULL) {
        free(scratch);
        free(s_windowCapture);
        s_windowCapture = NULL;
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    DrainGlErrors();
    s_scope = SCOPE_TEST;
    ReadPixelsScoped(0, 0, outW, outH, scratch);
    s_scope = SCOPE_NONE;
    if (glGetError() != GL_NO_ERROR) {
        /* A failed read leaves the scratch uninitialised, and uninitialised
           memory presented as a photograph of the screen is worse than no
           photograph. */
        free(scratch);
        free(s_windowCapture);
        s_windowCapture = NULL;
        return;
    }

    for (y = 0; y < outH; y++) {
        const U8 *src = scratch + (size_t)(outH - 1 - y) * (size_t)outW * 4u;
        U32 *dst = s_windowCapture + (size_t)y * (size_t)outW;
        for (x = 0; x < outW; x++)
            dst[x] = ((U32)0xFF << 24) | ((U32)src[x * 4 + 0] << 16) |
                     ((U32)src[x * 4 + 1] << 8) | (U32)src[x * 4 + 2];
    }
    s_windowCaptureW = outW;
    s_windowCaptureH = outH;
    free(scratch);
}

void GpuPresent_ArmWindowCapture(void) {
    s_windowCaptureArmed = 1;
}

S32 GpuPresent_TakeWindowCapture(U32 **outArgb, U32 *outW, U32 *outH) {
    if (outArgb == NULL || outW == NULL || outH == NULL || s_windowCapture == NULL)
        return 0;
    *outArgb = s_windowCapture;
    *outW = s_windowCaptureW;
    *outH = s_windowCaptureH;
    /* Consumed. A caller that asks again gets nothing rather than a shot of
       some earlier frame, which would compare a window against a composite that
       was never on it. */
    s_windowCapture = NULL;
    s_windowCaptureW = 0;
    s_windowCaptureH = 0;
    return 1;
}

/* ===========================================================================
 * Public per-frame entry points
 * =========================================================================== */

S32 GpuPresent_ComposeAndPresent(const void *log8, const U32 *paletteArgb, U32 fbW, U32 fbH,
                                 U32 outW, U32 outH, S32 paced) {
    U8 paletteRgb[256 * 3];
    float panelScaleX = 1.0f;
    float panelScaleY = 1.0f;
    S32 panelOn;
    S32 maskOn;
    int i;

    if (!s_up || log8 == NULL || paletteArgb == NULL)
        return 0;
    if (fbW != s_fbW || fbH != s_fbH)
        return 0; /* the caller resized without telling us; do not guess */

    DrainGlErrors(); /* so the check below means "this frame raised nothing" */

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, s_texIndex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)fbW, (GLsizei)fbH, GL_LUMINANCE,
                    GL_UNSIGNED_BYTE, log8);

    UploadPaletteIfChanged(paletteArgb);

    for (i = 0; i < 256; i++) {
        const U32 c = paletteArgb[i];
        paletteRgb[i * 3 + 0] = (U8)((c >> 16) & 0xFF);
        paletteRgb[i * 3 + 1] = (U8)((c >> 8) & 0xFF);
        paletteRgb[i * 3 + 2] = (U8)(c & 0xFF);
    }

    panelOn = PreparePanel(paletteRgb, &panelScaleX, &panelScaleY);
    maskOn = PrepareMask();
    if (panelOn < 0 || maskOn < 0)
        return 0; /* a visible overlay we cannot describe: software, not skip */

    RenderComposite(panelOn, panelScaleX, panelScaleY, maskOn);
    s_hasFrame = 1;

    /* The composite target keeps the unfiltered frame either way -- it is what
       both capture products read -- so the filter only ever changes WHICH
       texture the window pass scales. */
    if (s_toonOn && s_progToon != 0 && s_texToon != 0) {
        s_toonDepthActive = PrepareDepth();
        RenderToon(s_toonDepthActive);
        PresentTexture(s_texToon, 0, outW, outH);
    } else {
        s_toonDepthActive = 0;
        PresentTexture(s_texComposite, 0, outW, outH);
    }

    if (glGetError() != GL_NO_ERROR) {
        s_hasFrame = 0;
        return 0;
    }

    ServiceWindowCapture(outW, outH);
    Window_GlPaceAndSwap(paced);
    s_gpuFrames++;
    return 1;
}

S32 GpuPresent_PresentSoftwareFrame(const void *argb, U32 pitch, U32 fbW, U32 fbH, U32 outW,
                                    U32 outH, S32 paced) {
    if (!s_up || argb == NULL)
        return 0;
    if (fbW != s_fbW || fbH != s_fbH)
        return 0;
    /* GLES2 has no GL_UNPACK_ROW_LENGTH, so a padded upload would have to be
       repacked row by row. The software path in GPU mode always stages into a
       tightly packed buffer, so this is a guard, not a code path. */
    if (pitch != fbW * 4u)
        return 0;

    DrainGlErrors();
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, s_texSoftware);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)fbW, (GLsizei)fbH, GL_RGBA, GL_UNSIGNED_BYTE,
                    argb);

    /* The engine's ARGB words reach GL as bytes in host order; on the
       little-endian targets this port builds for that is B,G,R,A. */
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
    PresentTexture(s_texSoftware, 0, outW, outH);
#else
    PresentTexture(s_texSoftware, 1, outW, outH);
#endif

    if (glGetError() != GL_NO_ERROR)
        return 0;

    /* A software frame is still a frame on screen; a repaint must redraw it
       rather than fall back to black or to a stale composite. */
    s_hasFrame = 1;
    ServiceWindowCapture(outW, outH);

    Window_GlPaceAndSwap(paced);
    s_softwareFrames++;
    return 1;
}

void GpuPresent_ServiceRecovery(void) {
    static S32 s_inRecovery = 0;
    char why[256];

    if (GpuPresent_Current() != GPU_PRESENT_RECOVERING)
        return;
    /* Recovery tears the context down and builds it back up, and the calls it
       makes to do that can reach code that presents. Re-entering here would
       destroy resources a nested caller is in the middle of using. §6 says one
       context on the main thread; this says once at a time as well. */
    if (s_inRecovery)
        return;
    s_inRecovery = 1;

    if (s_recoveryBackoff > 0) {
        s_recoveryBackoff--;
        s_inRecovery = 0;
        return;
    }
    s_recoveryBackoff = GPU_RECOVERY_FRAMES_BETWEEN;
    s_recoveryAttempts++;

    why[0] = '\0';

    /* Cheapest first: the resources, on the context we already have. Corrupted
       or half-created resources are the common case, and rebuilding them does
       not disturb a context that is working.

       DestroyResources first, because InitResources only creates objects whose
       names are zero -- without this it would keep the very object that failed
       and report a recovery that had not happened, and the next present would
       fail again, forever. */
    if (Window_GlHasContext()) {
        GpuPresent_DestroyResources();
        if (GpuPresent_InitResources(s_fbW, s_fbH, why, sizeof(why))) {
            GpuPresent_Apply(GPU_EV_RECOVERED);
            s_recoveryAttempts = 0;
            s_recoveryBackoff = 0;
            s_inRecovery = 0;
            return;
        }
    }

    /* Then the context itself, which is what a real loss takes away. */
    if (Window_GlRecreateContext() && GpuPresent_InitResources(s_fbW, s_fbH, why, sizeof(why))) {
        GpuPresent_Apply(GPU_EV_RECOVERED);
        s_recoveryAttempts = 0;
        s_recoveryBackoff = 0;
        s_inRecovery = 0;
        return;
    }

    /* Terminal for the session (§7), and terminal IMMEDIATELY if the window
       will not give us a context at all: retrying then would leave the game
       with no presenter for as long as the retries last, and §7 does not allow
       a state that presents nothing. The player is told once; the latch that
       guarantees "once" lives in GPU_PRESENT_STATE. */
    if (!Window_GlHasContext() || s_recoveryAttempts >= GPU_RECOVERY_MAX_ATTEMPTS) {
        GpuPresent_Apply(GPU_EV_RECOVERY_EXHAUSTED);
        s_recoveryAttempts = 0;
        s_recoveryBackoff = 0;
        Window_FallBackToSoftwarePresenter();
    }
    s_inRecovery = 0;
}

U32 GpuPresent_RecoveryAttemptCount(void) {
    return s_recoveryAttempts;
}

void GpuPresent_RepaintWindow(U32 outW, U32 outH) {
    if (!s_up)
        return;
    if (!s_hasFrame || s_presented == 0) {
        /* Nothing presented yet: clear rather than scale uninitialised texture
           memory onto the screen. */
        EnforceDrawState();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, (GLsizei)outW, (GLsizei)outH);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    } else {
        /* Whatever the player is actually looking at -- which after a software
           fallback frame is the software texture, not the composite. */
        PresentTexture(s_presented, s_presentedSwizzle, outW, outH);
    }
    Window_GlPaceAndSwap(0); /* event repaint: never paced (§1) */
}

S32 GpuPresent_HasFrame(void) {
    return s_hasFrame;
}

S32 GpuPresent_GetPresentRect(U32 outW, U32 outH, T_PresentRect *out) {
    if (!s_up || out == NULL || s_fbW == 0 || s_fbH == 0)
        return 0;
    PresentRect_Letterbox(s_fbW, s_fbH, outW, outH, &s_rect);
    *out = s_rect;
    return 1;
}

/* ===========================================================================
 * Capture
 * =========================================================================== */

/* glReadPixels hands back rows starting at framebuffer row 0. Because the
   composite pass stores the game's row t at framebuffer row t (see the note at
   DrawQuad), that is already the game's top row first -- so this packs and does
   NOT flip. If the composite pass's orientation ever changes, this has to
   change with it, which is why the two are documented as one rule. */
static void PackRgba(const U8 *rgba, U32 *outArgb, U32 w, U32 h) {
    U32 y;
    U32 x;
    for (y = 0; y < h; y++) {
        const U8 *src = rgba + (size_t)y * (size_t)w * 4u;
        U32 *dst = outArgb + (size_t)y * (size_t)w;
        for (x = 0; x < w; x++) {
            dst[x] = ((U32)0xFF << 24) | ((U32)src[x * 4 + 0] << 16) |
                     ((U32)src[x * 4 + 1] << 8) | (U32)src[x * 4 + 2];
        }
    }
}

/* Read the composite target as it stands. */
static S32 ReadTarget(U32 *outArgb, U32 fbW, U32 fbH) {
    U8 *scratch;

    if (!s_up || outArgb == NULL || fbW != s_fbW || fbH != s_fbH)
        return 0;

    scratch = (U8 *)malloc((size_t)fbW * (size_t)fbH * 4u);
    if (scratch == NULL)
        return 0;

    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    ReadPixelsScoped(0, 0, fbW, fbH, scratch); /* the caller owns the scope */
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    PackRgba(scratch, outArgb, fbW, fbH);
    free(scratch);
    return 1;
}

S32 GpuPresent_CaptureComposite(U32 *outArgb, U32 fbW, U32 fbH) {
    S32 ok;
    /* Gate 1b's subject, and deliberately NOT a re-render: the target still
       holds the very pixels the window pass just scaled onto the screen, so
       this is the frame the player saw rather than a second composite that
       merely ought to match it. §11.10 is about measuring the production route,
       and re-rendering would put a step between the two.
       Take this BEFORE CaptureBaseResolve, which overwrites the target. */
    if (!s_hasFrame)
        return 0;
    s_scope = SCOPE_CAPTURE;
    ok = ReadTarget(outArgb, fbW, fbH);
    s_scope = SCOPE_NONE;
    return ok;
}

S32 GpuPresent_CaptureBaseResolve(U32 *outArgb, U32 fbW, U32 fbH) {
    /* Gate 1a's subject: the post-pass-0 target -- the same shader, the same
       textures, with the overlay stages switched off. That cannot be read out
       of the presented frame, because the presented frame has the overlays in
       it, so this one does re-render.
       It therefore leaves the target holding the base image, and puts the
       production composite back afterwards: otherwise an event repaint between
       here and the next frame would show the player a console-less picture. */
    S32 ok;

    if (!s_up)
        return 0;

    /* The scope covers the RENDERS as well as the read. Setting it only around
       the read left the restore render looking like a production composite to
       the counters -- the evidence manufacturing the activity it is evidence
       of, which is the defect this scoping was introduced to prevent. */
    s_scope = SCOPE_CAPTURE;
    RenderComposite(0, 1.0f, 1.0f, 0);
    ok = ReadTarget(outArgb, fbW, fbH);
    if (s_hasFrame)
        RenderComposite(s_lastPanelOn, s_lastPanelScaleX, s_lastPanelScaleY, s_lastMaskOn);
    s_scope = SCOPE_NONE;
    return ok;
}

/* ===========================================================================
 * Instrumentation and test hooks
 * =========================================================================== */

U32 GpuPresent_UnscopedReadbackCount(void) {
    return s_readbackUnscoped;
}
U32 GpuPresent_ScopedReadbackCount(void) {
    return s_readbackScoped;
}
U32 GpuPresent_FailureSnapshotCount(void) {
    return s_readbackFailureSnapshot;
}
U32 GpuPresent_LiveObjectCount(void) {
    return s_liveObjects;
}
U32 GpuPresent_GpuFrameCount(void) {
    return s_gpuFrames;
}
U32 GpuPresent_SoftwareFrameCount(void) {
    return s_softwareFrames;
}
U32 GpuPresent_GpuPanelCompositeCount(void) {
    return s_panelComposites;
}
U32 GpuPresent_GpuMaskCompositeCount(void) {
    return s_maskComposites;
}
void GpuPresent_ResetCounters(void) {
    s_gpuFrames = 0;
    s_softwareFrames = 0;
    s_panelComposites = 0;
    s_maskComposites = 0;
    s_readbackUnscoped = 0;
    s_readbackScoped = 0;
    s_readbackFailureSnapshot = 0;
}

void GpuPresent_SetRequested(S32 requested) {
    s_requested = requested ? 1 : 0;
}
S32 GpuPresent_IsRequested(void) {
    return s_requested;
}

S32 GpuPresent_TestCycleContextLoss(U32 fbW, U32 fbH, char *why, U32 whyLen) {
    GLuint names[11];
    GLuint fbo;
    GLuint fboToon;
    GLuint vbo;
    GLuint progA;
    GLuint progB;
    GLuint progC;
    U32 baseline;
    S32 hadPanel;
    U8 panelPalette[256 * 3];
    U32 i;
    U32 survivors = 0;

    /* Keep the names so the driver, not this module's counter, can be asked
       whether they are gone. §6 wants the allocation counter back at baseline;
       a counter that decrements on every delete call would report that even if
       the deletes had failed. */
    names[0] = s_texIndex;
    names[1] = s_texPalette;
    names[2] = s_texLut;
    names[3] = s_texPanel;
    names[4] = s_texMask;
    names[5] = s_texPressed;
    names[6] = s_texComposite;
    names[7] = s_texSoftware;
    names[8] = s_texDummy;
    /* Zero unless the toon filter is on, and glIsTexture(0) is false, so the
       survivor scan below covers them without needing to know that. */
    names[9] = s_texToon;
    names[10] = s_texDepth;
    fbo = s_fbo;
    fboToon = s_fboToon;
    vbo = s_vbo;
    progA = s_progComposite;
    progB = s_progBlit;
    progC = s_progToon;
    /* The panel texture is created lazily, on the first frame that has a panel,
       so the count depends on whether the console is open. Rather than delete
       it to make the two sides match -- which would change the system under
       test and leave a real allocation outside the check -- it is recreated
       eagerly after the cycle, below. */
    hadPanel = (s_texPanel != 0 && s_paletteValid) ? 1 : 0;
    if (hadPanel) {
        /* Snapshot the palette NOW: InitResources clears the shadow, and the
           panel's own colours come from it. */
        int p;
        for (p = 0; p < 256; p++) {
            const U32 c = s_paletteShadow[p];
            panelPalette[p * 3 + 0] = (U8)((c >> 16) & 0xFF);
            panelPalette[p * 3 + 1] = (U8)((c >> 8) & 0xFF);
            panelPalette[p * 3 + 2] = (U8)(c & 0xFF);
        }
    }
    baseline = s_liveObjects;

    /* The CONTEXT goes, not just its contents. That is what a real loss does,
       and it is the difference between exercising the recreation path and
       exercising an orderly teardown that happens to look like it. */
    if (!Window_GlRecreateContext()) {
        Say(why, whyLen, "the GL context could not be recreated");
        return 0;
    }

    if (GpuPresent_LiveObjectCount() != 0) {
        Say(why, whyLen, "%u GL object(s) survived the teardown",
            (unsigned)GpuPresent_LiveObjectCount());
        return 0;
    }
    /* Ask the DRIVER, for every kind of object, not just textures -- and note
       what this can and cannot show. In a replaced context these names have no
       meaning, so a "no" here is expected rather than impressive; what would be
       informative is a "yes", which would mean something outlived the context
       it belonged to. It is a cheap check for a real mistake, not a proof of
       absence, and §6's allocation accounting is the counter below. */
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (names[i] != 0 && glIsTexture(names[i]))
            survivors++;
    }
    if (fbo != 0 && glIsFramebuffer(fbo))
        survivors++;
    if (fboToon != 0 && glIsFramebuffer(fboToon))
        survivors++;
    if (vbo != 0 && glIsBuffer(vbo))
        survivors++;
    if (progA != 0 && glIsProgram(progA))
        survivors++;
    if (progB != 0 && glIsProgram(progB))
        survivors++;
    if (progC != 0 && glIsProgram(progC))
        survivors++;
    if (survivors != 0) {
        Say(why, whyLen, "%u GL object(s) are still live after the context went",
            (unsigned)survivors);
        return 0;
    }

    if (!GpuPresent_InitResources(fbW, fbH, why, whyLen))
        return 0;

    /* Put the lazy panel back before counting, so the comparison is between two
       identical resource shapes and covers the panel's allocation as well. */
    if (hadPanel) {
        float psx = 1.0f;
        float psy = 1.0f;
        if (PreparePanel(panelPalette, &psx, &psy) < 0) {
            Say(why, whyLen, "the overlay panel could not be recreated after the cycle");
            return 0;
        }
    }

    /* §11.8: "allocation counter returns to baseline". Asserted here rather
       than left for a human to read off two numbers in a log. The panel texture
       is created lazily on the first frame that has a panel, so a baseline
       taken with the console open is one higher than one taken without; the
       comparison allows for exactly that and nothing else. */
    if (s_liveObjects != baseline) {
        Say(why, whyLen, "GL object count is %u after the cycle, was %u before",
            (unsigned)s_liveObjects, (unsigned)baseline);
        return 0;
    }
    return 1;
}

S32 GpuPresent_TestInjectFailure(const char *point) {
    static const char *kPoints[] = {"index_texture", "composite_target", "overlay_atlas",
                                    "staging_buffer", "transform_state"};
    U32 i;
    if (point == NULL)
        return 0;
    for (i = 0; i < sizeof(kPoints) / sizeof(kPoints[0]); i++) {
        if (strcmp(point, kPoints[i]) == 0) {
            snprintf(s_injectPoint, sizeof(s_injectPoint), "%s", point);
            s_injectFired = 0;
            return 1;
        }
    }
    return 0;
}

S32 GpuPresent_TestInjectionFired(void) {
    return s_injectFired;
}

void GpuPresent_TestClearInjection(void) {
    s_injectPoint[0] = '\0';
    s_injectFired = 0;
}

void GpuPresent_DescribeStatus(char *out, U32 outLen) {
    if (out == NULL || outLen == 0)
        return;
    snprintf(out, outLen,
             "state=%s up=%d fb=%ux%u gpu_frames=%u sw_frames=%u panel=%u mask=%u "
             "readback(unscoped=%u scoped=%u snapshot=%u) gl_objects=%u toon=%s",
             GpuPresent_StateName(GpuPresent_Current()), (int)s_up, s_fbW, s_fbH,
             (unsigned)s_gpuFrames, (unsigned)s_softwareFrames, (unsigned)s_panelComposites,
             (unsigned)s_maskComposites, (unsigned)s_readbackUnscoped, (unsigned)s_readbackScoped,
             (unsigned)s_readbackFailureSnapshot, (unsigned)s_liveObjects,
             s_toonOn ? (s_toonDepthActive ? "on+depth" : "on") : "off");
}

#ifdef __cplusplus
}
#endif
