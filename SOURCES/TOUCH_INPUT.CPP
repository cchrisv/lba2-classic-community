#include "TOUCH_INPUT.H"

#include "JOYSTICK.H"
#include "TOUCH_OVERLAY_DRAW.H"

#include <GL/GPU_OVERLAY.H>

#include <SYSTEM/ANDROID.H>
#include <SYSTEM/KEYBOARD.H>
#include <SYSTEM/KEYBOARD_KEYS.H>
#include <SYSTEM/LOGPRINT.H>
#include <SVGA/VIDEO.H>
#include <SYSTEM/WINDOW.H>

#include <SDL3/SDL.h>
#include <SDL3/SDL_events.h>

#include <SVGA/SCREEN.H>

#include <stdlib.h>
#include <string.h>
#include <math.h>

/* Embedded 8x8 bitmap font from SVGA module — used to draw button labels. */
extern U8 Font8x8[];
extern U32 SizeChar;

#ifdef __cplusplus
extern "C" {
#endif

/* The SDL window handle, defined in LIB386/SYSTEM/WINDOW.CPP under C linkage. */
extern SDL_Window *sdlWindow;

/* Last-input device flag (C linkage, defined in LIB386/SYSTEM/KEYBOARD.CPP).
 * A touch tap is not a physical keyboard, so clear it: the save menu then uses
 * the auto-name (controller) flow instead of a keyboard prompt we cannot fill. */
extern S32 LastInputWasKeyboard;

/* ---------------------------------------------------------------------------
 * Constants
 * ---------------------------------------------------------------------------
 * Layout lives in TOUCH_OVERLAY_DRAW.CPP, with the table it describes.
 */

/* Layout, blend operations and rasterisation live in TOUCH_OVERLAY_DRAW.CPP:
 * the GPU present path (research/P3-composition-contract-v6.md §2) needs the
 * same description of where a button's pixels are, and two copies of it would
 * be two chances to disagree. This file keeps the event and input half. */
#define NUM_TOUCH_BUTTONS TOUCH_OVERLAY_BUTTON_COUNT

/* Maximum simultaneous touch points we track. */
#define MAX_FINGERS 8
#define BTN_HIDE TOUCH_BTN_HIDE

typedef T_TouchButton TouchButton;
#define kButtons (TouchDraw_Buttons())

/* ---------------------------------------------------------------------------
 * State
 * --------------------------------------------------------------------------- */

static S32 s_active = 0; /* set to 1 on Android; also toggle-able */
static S32 s_pressed[NUM_TOUCH_BUTTONS];
/* The same thing as one byte per button. Both compositors want a compact
   vector -- the GPU one uploads it as a texture every frame -- and widening
   s_pressed's users to accept S32 would push the S32-to-byte conversion into
   the shader upload path, where a stale copy would be harder to notice. */
static U8 s_pressedBytes[NUM_TOUCH_BUTTONS];

static void SyncPressedBytes(void) {
    S32 i;
    for (i = 0; i < NUM_TOUCH_BUTTONS; i++)
        s_pressedBytes[i] = (U8)(s_pressed[i] ? 1 : 0);
}
static U8 s_virtual_keys[256]; /* virtual key states in 0x80-bit format */

/* Per-finger tracking: which button (or -1) each finger is on. */
static struct {
    S32 buttonIndex; /* -1 = not touching any button */
    S32 touchId;     /* SDL finger ID */
    S32 active;      /* 1 = slot in use */
} s_fingers[MAX_FINGERS];

/* ---------------------------------------------------------------------------
 * Internal helpers
 * --------------------------------------------------------------------------- */

static S32 FindFreeFingerSlot(void) {
    for (S32 i = 0; i < MAX_FINGERS; i++) {
        if (!s_fingers[i].active)
            return i;
    }
    return -1;
}

static S32 FindFingerByTouchId(S32 touchId) {
    for (S32 i = 0; i < MAX_FINGERS; i++) {
        if (s_fingers[i].active && s_fingers[i].touchId == touchId)
            return i;
    }
    return -1;
}

/* Map a touch coordinate from display-normalised space (0..1 of the full
 * screen) to game-area-normalised space (0..1 of the letterboxed 4:3
 * region). This is the inverse of ComputePresentationRect. */
static void MapToGameCoords(float *nx, float *ny) {
    if (ModeResX == 0 || ModeResY == 0)
        return;

    if (sdlWindow == NULL)
        return;

    int winW, winH;
    SDL_GetWindowSize(sdlWindow, &winW, &winH);
    if (winW <= 0 || winH <= 0)
        return;

    float pixelX = *nx * (float)winW;
    float pixelY = *ny * (float)winH;

    S32 surfX, surfY;
    WindowToSurfaceCoords((S32)pixelX, (S32)pixelY, &surfX, &surfY);

    /* Clamp to valid surface area */
    if (surfX < 0)
        surfX = 0;
    if (surfY < 0)
        surfY = 0;
    if (surfX >= (S32)ModeResX)
        surfX = (S32)ModeResX - 1;
    if (surfY >= (S32)ModeResY)
        surfY = (S32)ModeResY - 1;

    *nx = (float)surfX / (float)ModeResX;
    *ny = (float)surfY / (float)ModeResY;
}

static S32 HitTest(float nx, float ny) {
    for (S32 i = 0; i < NUM_TOUCH_BUTTONS; i++) {
        float dx = (nx - kButtons[i].cx) / kButtons[i].rx;
        float dy = (ny - kButtons[i].cy) / kButtons[i].ry;
        if (dx * dx + dy * dy <= 1.0f)
            return i;
    }
    return -1;
}

static void SetButtonState(S32 idx, S32 pressed) {
    if (idx < 0 || idx >= NUM_TOUCH_BUTTONS)
        return;
    if (s_pressed[idx] == pressed)
        return;
    s_pressed[idx] = pressed;
    if (pressed) {
        // A touch tap is not a physical keyboard; keep the save menu on the
        // auto-name (controller) flow.
        LastInputWasKeyboard = 0;
    }
    U32 sc = kButtons[idx].scanCode;
    if (sc < 256) {
        if (pressed) {
            TabKeys[sc] |= 0x80;
            s_virtual_keys[sc] = 0x80;
        } else {
            TabKeys[sc] &= ~0x80;
            s_virtual_keys[sc] = 0;
        }
    }
}

/* TV detection is a JNI round-trip (object + method + string work), far too
   expensive per frame; it cannot change during a run, so it is sampled once in
   TouchOverlay_Init. */
static S32 s_isTvDevice = 0;

/* Re-apply virtual key states after UpdateKeyboardState clears TabKeys[0..255].
   Called from the weak hook in KEYBOARD.CPP:UpdateKeyboardState. */
void ApplyVirtualKeys(void) {
    for (S32 i = 0; i < NUM_TOUCH_BUTTONS; i++) {
        U32 sc = kButtons[i].scanCode;
        if (sc < 256 && s_virtual_keys[sc])
            TabKeys[sc] |= 0x80;
    }
}

/* ---------------------------------------------------------------------------
 * Public API
 * --------------------------------------------------------------------------- */

void TouchOverlay_Init(void) {
#ifdef __ANDROID__
    s_isTvDevice = IsAndroidTVDevice() ? 1 : 0;
    if (s_isTvDevice) {
        LogPrintf("TouchOverlay: Android TV detected, overlay disabled "
                  "(use gamepad/remote)\n");
        s_active = 0;
    } else {
        s_active = 1;
        LogPrintf("TouchOverlay: initialised for Android (%d buttons)\n",
                  NUM_TOUCH_BUTTONS);
    }
#else
    s_active = 0;
#endif
    memset(s_pressed, 0, sizeof(s_pressed));
    memset(s_virtual_keys, 0, sizeof(s_virtual_keys));
    memset(s_fingers, 0, sizeof(s_fingers));
}

void TouchOverlay_Shutdown(void) {
    TouchOverlay_FreeMask();
    for (S32 i = 0; i < NUM_TOUCH_BUTTONS; i++) {
        if (s_pressed[i])
            SetButtonState(i, 0);
    }
    s_active = 0;
}

S32 TouchOverlay_IsActive(void) {
    return s_active;
}

/* Gamepad-driven auto-hide. A handheld with physical controls (or any pad
   plugged into a phone) has no use for the on-screen overlay, and it covers
   the game. The overlay follows pad presence unless the player has taken
   manual control of it this session -- an explicit HIDE/show tap wins, on the
   principle that a deliberate choice outranks a heuristic.

   Called once per frame; cheap (a pointer test inside JoystickIsPresent). */
static S32 s_manualOverride = 0;

void TouchOverlay_NoteManualToggle(void) {
    s_manualOverride = 1;
}

void TouchOverlay_UpdateForGamepad(void) {
#ifdef __ANDROID__
    if (s_manualOverride)
        return;
    if (s_isTvDevice)
        return; /* already disabled at init; nothing to follow */

    const S32 wantActive = JoystickIsPresent() ? 0 : 1;
    if (wantActive != s_active) {
        TouchOverlay_SetActive(wantActive);
        LogPrintf("TouchOverlay: %s (gamepad %s)\n",
                  wantActive ? "shown" : "hidden",
                  wantActive ? "disconnected" : "connected");
    }
#endif
}

void TouchOverlay_SetActive(S32 active) {
    if (active == s_active)
        return;
    if (!active) {
        for (S32 i = 0; i < NUM_TOUCH_BUTTONS; i++) {
            if (s_pressed[i])
                SetButtonState(i, 0);
        }
        memset(s_fingers, 0, sizeof(s_fingers));
    }
    s_active = active;
}

S32 TouchOverlay_HandleEvent(const void *sdlEvent) {
#ifdef __ANDROID__
    if (sdlEvent == NULL)
        return 0;

    const SDL_Event *ev = (const SDL_Event *)sdlEvent;
    S32 consumed = 0;

    switch (ev->type) {
    case SDL_EVENT_FINGER_DOWN: {
        S32 slot = FindFreeFingerSlot();
        if (slot < 0)
            return 1;
        float nx = ev->tfinger.x;
        float ny = ev->tfinger.y;
        MapToGameCoords(&nx, &ny);
        S32 idx = HitTest(nx, ny);
        s_fingers[slot].active = 1;
        s_fingers[slot].touchId = (S32)ev->tfinger.fingerID;
        s_fingers[slot].buttonIndex = idx;
        if (idx >= 0) {
            /* HIDE button toggles visibility — always responsive */
            if (kButtons[idx].id == BTN_HIDE) {
                /* Deliberate player choice outranks the gamepad heuristic for
                   the rest of the session. */
                TouchOverlay_NoteManualToggle();
                TouchOverlay_SetActive(!s_active);
                consumed = 1;
            } else if (s_active) {
                SetButtonState(idx, 1);
                consumed = 1;
            }
        }
        break;
    }
    case SDL_EVENT_FINGER_UP: {
        S32 slot = FindFingerByTouchId((S32)ev->tfinger.fingerID);
        if (slot < 0)
            break;
        S32 idx = s_fingers[slot].buttonIndex;
        if (idx >= 0 && kButtons[idx].id != BTN_HIDE)
            SetButtonState(idx, 0);
        s_fingers[slot].active = 0;
        consumed = 1;
        break;
    }
    case SDL_EVENT_FINGER_MOTION: {
        S32 slot = FindFingerByTouchId((S32)ev->tfinger.fingerID);
        if (slot < 0)
            break;
        float nx = ev->tfinger.x;
        float ny = ev->tfinger.y;
        MapToGameCoords(&nx, &ny);
        S32 newIdx = HitTest(nx, ny);
        S32 oldIdx = s_fingers[slot].buttonIndex;
        if (newIdx != oldIdx) {
            if (oldIdx >= 0 && kButtons[oldIdx].id != BTN_HIDE)
                SetButtonState(oldIdx, 0);
            if (newIdx >= 0 && kButtons[newIdx].id != BTN_HIDE && s_active)
                SetButtonState(newIdx, 1);
            s_fingers[slot].buttonIndex = newIdx;
        }
        consumed = 1;
        break;
    }
    default:
        break;
    }
    return consumed;
#else
    (void)sdlEvent;
    return 0;
#endif
}

/* ---------------------------------------------------------------------------
 * Overlay rendering
 * ---------------------------------------------------------------------------
 * The buttons composite onto the ARGB framebuffer just before present, after
 * the 8-bit -> ARGB resolve, so the blend sees the final pixel values.
 *
 * The rasterisation itself moved to TOUCH_OVERLAY_DRAW.CPP. What is left here
 * is the CACHE: the pixel classification depends only on the framebuffer size,
 * so it is rebuilt on a resolution change rather than per frame, and the GPU
 * compositor uploads the very same bytes as a texture instead of running its
 * own geometry (research/P3-composition-contract-v6.md §10 -- a GPU mask
 * generator that agreed at 640x480 and differed by an edge pixel at 1288x724
 * is precisely the failure this avoids).
 */

static U8 *s_mask = NULL;
static U32 s_maskW = 0;
static U32 s_maskH = 0;
static U32 s_maskRevision = 0;
static S32 s_maskUsable = 0; /* 0 when the layout overlaps itself: see below */

/* Build (or rebuild) the classification for this framebuffer size. Returns 1
   when s_mask is usable. A build failure is not fatal: the direct rasteriser
   below still draws the overlay correctly, and the GPU path declines to
   composite it, which §10 permits as a runtime degradation. */
static S32 EnsureMask(U32 width, U32 height) {
    if (s_mask != NULL && s_maskW == width && s_maskH == height)
        return s_maskUsable;

    free(s_mask);
    s_mask = NULL;
    s_maskW = 0;
    s_maskH = 0;
    s_maskUsable = 0;

    if (width == 0 || height == 0)
        return 0;

    s_mask = (U8 *)malloc(TOUCH_MASK_BYTES(width, height));
    if (s_mask == NULL) {
        LogPrintf("TouchOverlay: no memory for the %ux%u overlay mask; "
                  "drawing directly\n",
                  width, height);
        return 0;
    }

    s_maskW = width;
    s_maskH = height;
    s_maskUsable = TouchDraw_BuildMask(s_mask, width, height);
    s_maskRevision++;

    if (!s_maskUsable) {
        LogPrintf("TouchOverlay: buttons overlap at %ux%u; GPU overlay "
                  "composition disabled for this mode\n",
                  width, height);
    }
    return s_maskUsable;
}

void TouchOverlay_FreeMask(void) {
    free(s_mask);
    s_mask = NULL;
    s_maskW = 0;
    s_maskH = 0;
    s_maskUsable = 0;
}

S32 TouchOverlay_GetGpuMask(U32 fbWidth, U32 fbHeight, T_GpuOverlayMask *out) {
    if (out == NULL || !s_active)
        return 0; /* hidden: nothing to composite, and that is correct */
    if (!EnsureMask(fbWidth, fbHeight))
        return -1; /* visible but not describable -- the caller must fall back,
                      never skip; see GL/GPU_OVERLAY.H */

    SyncPressedBytes();

    out->classAndElement = s_mask;
    out->w = s_maskW;
    out->h = s_maskH;
    out->revision = s_maskRevision;
    out->pressed = s_pressedBytes;
    out->elementCount = NUM_TOUCH_BUTTONS;
    return 1;
}

void TouchOverlay_Render(U32 *frameBuffer, U32 pitch, U32 width, U32 height,
                         const U8 *palette_rgb) {
    (void)palette_rgb;
    if (!s_active || frameBuffer == NULL || width == 0 || height == 0)
        return;

    SyncPressedBytes();

    if (EnsureMask(width, height))
        TouchDraw_ApplyMask(frameBuffer, pitch, width, height, s_mask, s_pressedBytes);
    else
        TouchDraw_RenderDirect(frameBuffer, pitch, width, height, s_pressedBytes);
}


/* ---------------------------------------------------------------------------
 * Event dispatch (strong override for the weak default in EVENTS.CPP)
 * --------------------------------------------------------------------------- */
S32 HandleEventsTouch(const void *event) {
    return TouchOverlay_HandleEvent(event);
}

#ifdef __cplusplus
}
#endif
