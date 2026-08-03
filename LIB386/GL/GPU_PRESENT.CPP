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
static GLuint s_vbo = 0;

static GLuint s_texIndex = 0;
static GLuint s_texPalette = 0;
static GLuint s_texLut = 0;
static GLuint s_texPanel = 0;
static GLuint s_texMask = 0;
static GLuint s_texPressed = 0;
static GLuint s_texComposite = 0;
static GLuint s_texSoftware = 0;
/* A 1x1 texture bound to any sampler whose real texture does not exist yet --
   the panel's, before the console has ever opened. Sampling an unbound sampler
   is not an error in GL, but drivers rightly complain about it and the value it
   yields is unspecified; the shader ignores the result in that case anyway, so
   binding something well-defined costs four bytes and removes the doubt. */
static GLuint s_texDummy = 0;
static GLuint s_fbo = 0;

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

static S32 s_hasFrame = 0;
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
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)format, (GLsizei)w, (GLsizei)h, 0, format,
                 GL_UNSIGNED_BYTE, pixels);
    return (glGetError() == GL_NO_ERROR) ? 1 : 0;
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

    s_paletteValid = 0;
    s_hasFrame = 0;
    s_up = 1;
    return 1;
}

void GpuPresent_DestroyResources(void) {
    DropTexture(&s_texIndex);
    DropTexture(&s_texPalette);
    DropTexture(&s_texLut);
    DropTexture(&s_texPanel);
    DropTexture(&s_texMask);
    DropTexture(&s_texPressed);
    DropTexture(&s_texComposite);
    DropTexture(&s_texSoftware);
    DropTexture(&s_texDummy);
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
    s_fbW = fbW;
    s_fbH = fbH;

    if (InjectHere("transform_state")) {
        Say(why, whyLen, "injected failure at transform_state");
    } else if (CheckCapabilities(why, whyLen) && CreateTargets(why, whyLen) &&
               !InjectHere("overlay_atlas") &&
               AllocTexture(&s_texMask, GL_LUMINANCE_ALPHA, fbW, fbH, NULL)) {
        /* The mask is the one overlay resource whose size follows the
           framebuffer, so `overlay_atlas` is reachable from a resize as well as
           from init -- which is what makes §8's rollback test able to name all
           five points and prove each was reached. */
        /* The new set is live; retire the old one. */
        DropTexture(&oldIndex);
        DropTexture(&oldComposite);
        DropTexture(&oldSoftware);
        DropTexture(&oldMask);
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
    s_texIndex = oldIndex;
    s_texComposite = oldComposite;
    s_texSoftware = oldSoftware;
    s_texMask = oldMask;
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
    s_hasFrame = 0;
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
 * Drawing
 * =========================================================================== */

static void DrawQuad(GLuint prog, const float *quad8) {
    /* Interleaved: clip-space xy, then uv. The uv corners are fixed -- the
       picture always maps the whole source -- so only the positions move. */
    float verts[16];
    static const float kUv[8] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
    int i;
    for (i = 0; i < 4; i++) {
        verts[i * 4 + 0] = quad8[i * 2 + 0];
        verts[i * 4 + 1] = quad8[i * 2 + 1];
        verts[i * 4 + 2] = kUv[i * 2 + 0];
        verts[i * 4 + 3] = kUv[i * 2 + 1];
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

/* Render the composite (or, with overlays off, the bare palette resolve) into
   the FBO. This is the ONE path: the capture products and the presented frame
   come from the same call with the same shader, which is what §11.10 means by
   evidence from the production route rather than from an oracle harness. */
static void RenderComposite(S32 panelOn, float panelScaleX, float panelScaleY, S32 maskOn) {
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

    DrawQuad(s_progComposite, kFullQuad);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (panelOn)
        s_panelComposites++;
    if (maskOn)
        s_maskComposites++;
}

static void PresentTexture(GLuint tex, S32 swizzle, U32 outW, U32 outH) {
    float quad[8];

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
    DrawQuad(s_progBlit, quad);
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

    glGetError(); /* start from a clean slate so the check below means something */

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

    PresentTexture(s_texComposite, 0, outW, outH);

    if (glGetError() != GL_NO_ERROR) {
        s_hasFrame = 0;
        return 0;
    }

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

    glGetError();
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

    Window_GlPaceAndSwap(paced);
    s_softwareFrames++;
    return 1;
}

void GpuPresent_RepaintWindow(U32 outW, U32 outH) {
    if (!s_up)
        return;
    if (!s_hasFrame) {
        /* Nothing composited yet: clear rather than scale uninitialised
           texture memory onto the screen. */
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, (GLsizei)outW, (GLsizei)outH);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    } else {
        PresentTexture(s_texComposite, 0, outW, outH);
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

/* glReadPixels hands back rows bottom-to-top; the engine's images are
   top-to-bottom, and the CPU reference it is compared against is too. */
static void FlipAndPack(const U8 *rgbaBottomUp, U32 *outArgb, U32 w, U32 h) {
    U32 y;
    U32 x;
    for (y = 0; y < h; y++) {
        const U8 *src = rgbaBottomUp + (size_t)(h - 1 - y) * (size_t)w * 4u;
        U32 *dst = outArgb + (size_t)y * (size_t)w;
        for (x = 0; x < w; x++) {
            dst[x] = ((U32)0xFF << 24) | ((U32)src[x * 4 + 0] << 16) |
                     ((U32)src[x * 4 + 1] << 8) | (U32)src[x * 4 + 2];
        }
    }
}

static S32 CaptureTarget(U32 *outArgb, U32 fbW, U32 fbH, S32 panelOn, float psx, float psy,
                         S32 maskOn) {
    U8 *scratch;

    if (!s_up || outArgb == NULL || fbW != s_fbW || fbH != s_fbH)
        return 0;

    scratch = (U8 *)malloc((size_t)fbW * (size_t)fbH * 4u);
    if (scratch == NULL)
        return 0;

    RenderComposite(panelOn, psx, psy, maskOn);
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    s_scope = SCOPE_CAPTURE;
    ReadPixelsScoped(0, 0, fbW, fbH, scratch);
    s_scope = SCOPE_NONE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    FlipAndPack(scratch, outArgb, fbW, fbH);
    free(scratch);
    return 1;
}

S32 GpuPresent_CaptureBaseResolve(U32 *outArgb, U32 fbW, U32 fbH) {
    /* Gate 1a's subject: the post-pass-0 target, overlays off, same shader. */
    return CaptureTarget(outArgb, fbW, fbH, 0, 1.0f, 1.0f, 0);
}

S32 GpuPresent_CaptureComposite(U32 *outArgb, U32 fbW, U32 fbH) {
    /* Gate 1b's subject. The overlays are re-prepared so the capture reflects
       the same frame's console text and pressed state. */
    U8 paletteRgb[256 * 3];
    float psx = 1.0f;
    float psy = 1.0f;
    S32 panelOn;
    S32 maskOn;
    int i;

    if (!s_up || !s_paletteValid)
        return 0;

    for (i = 0; i < 256; i++) {
        const U32 c = s_paletteShadow[i];
        paletteRgb[i * 3 + 0] = (U8)((c >> 16) & 0xFF);
        paletteRgb[i * 3 + 1] = (U8)((c >> 8) & 0xFF);
        paletteRgb[i * 3 + 2] = (U8)(c & 0xFF);
    }
    panelOn = PreparePanel(paletteRgb, &psx, &psy);
    maskOn = PrepareMask();
    if (panelOn < 0 || maskOn < 0)
        return 0;

    return CaptureTarget(outArgb, fbW, fbH, panelOn, psx, psy, maskOn);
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
    /* §6 requires the cycle to happen WITH THE PROCESS ALIVE, and forbids
       background-kill-relaunch as evidence. Destroying and recreating every GL
       object is the strongest thing that can be done without a driver that
       will actually drop the context on demand: it exercises exactly the
       recreation path a real loss takes, and the object counter proves nothing
       was left behind. It does not exercise the driver's own loss handling,
       which is stated here rather than implied. */
    GpuPresent_DestroyResources();
    if (GpuPresent_LiveObjectCount() != 0) {
        Say(why, whyLen, "%u GL object(s) survived the teardown",
            (unsigned)GpuPresent_LiveObjectCount());
        return 0;
    }
    return GpuPresent_InitResources(fbW, fbH, why, whyLen);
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
             "readback(unscoped=%u scoped=%u snapshot=%u) gl_objects=%u",
             GpuPresent_StateName(GpuPresent_Current()), (int)s_up, s_fbW, s_fbH,
             (unsigned)s_gpuFrames, (unsigned)s_softwareFrames, (unsigned)s_panelComposites,
             (unsigned)s_maskComposites, (unsigned)s_readbackUnscoped, (unsigned)s_readbackScoped,
             (unsigned)s_readbackFailureSnapshot, (unsigned)s_liveObjects);
}

#ifdef __cplusplus
}
#endif
