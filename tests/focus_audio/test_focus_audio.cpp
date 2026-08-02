// Host regression test for real SDL focus events through HandleEventsWindow.
// It constructs SDL_Event values directly: no SDL initialization, display, or
// visible window is needed. The callbacks stand in for the paired audio hooks.

#include <SYSTEM/WINDOW.H>

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
                         __LINE__, #cond);                              \
            std::abort();                                               \
        }                                                               \
    } while (0)

static int s_pauses = 0;
static int s_resumes = 0;
static int s_lifecycleSaves = 0;
static int s_lifecycleQuits = 0;

static void OnPause(void) { s_pauses++; }
static void OnResume(void) { s_resumes++; }
static void OnLifecycleSave(void) { s_lifecycleSaves++; }
static void OnLifecycleQuit(void) { s_lifecycleQuits++; }

static void SendFocusEvent(Uint32 type) {
    SDL_Event event;
    SDL_zero(event);
    event.type = type;
    HandleEventsWindow(&event);
}

int main() {
    Window_TestResetFocusState();
    Window_SetLifecycleHooks(OnLifecycleSave, NULL);
    Window_SetLifecycleQuitHook(OnLifecycleQuit);

    // An unregistered or incomplete pair is safe and cannot make a later
    // registration resume audio that it did not pause.
    SetAppFocusAudioHooks(NULL, NULL);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    SetAppFocusAudioHooks(OnPause, OnResume);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    CHECK(s_pauses == 0 && s_resumes == 0);

    SetAppFocusAudioHooks(OnPause, NULL);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    SetAppFocusAudioHooks(OnPause, OnResume);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    CHECK(s_pauses == 0 && s_resumes == 0);

    // The actual Window focus seam yields one pause on loss, ignores a
    // repeated loss, yields one matching resume on gain, then ignores a
    // repeated gain. A second cycle is balanced independently.
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    CHECK(AppActive == false);
    CHECK(s_pauses == 1 && s_resumes == 0);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    CHECK(s_pauses == 1 && s_resumes == 0);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    CHECK(AppActive == true);
    CHECK(s_pauses == 1 && s_resumes == 1);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    CHECK(s_pauses == 1 && s_resumes == 1);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    SendFocusEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    CHECK(s_pauses == 2 && s_resumes == 2);

    // Focus is main-thread event-edge policy only. It neither requests a
    // lifecycle save nor starts the common quit drain.
    CHECK(s_lifecycleSaves == 0);
    CHECK(s_lifecycleQuits == 0);
    CHECK(Window_QuitRequested() == false);

    std::printf("test_focus_audio: all checks passed\n");
    return 0;
}
