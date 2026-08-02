/* Host-only lifecycle-save state-machine tests. No game data: the focused SDL
 * event-pump fixture drives the real quit seam and pins the main-thread
 * request/drain contract that follows it. */

#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstring>
#include <string>

#include <dirent.h>

#include "LIFECYCLE_SAVE.H"
#include <SYSTEM/EVENTS.H>
#include <SYSTEM/FILES.H>
#include <SYSTEM/LIMITS.H>
#include <SYSTEM/LOADSAVE.H>
#include <SYSTEM/WINDOW.H>

#include <SDL3/SDL.h>

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
                         __LINE__, #cond);                              \
            std::abort();                                               \
        }                                                               \
    } while (0)

namespace {

S32 g_safe = FALSE;
S32 g_busy = FALSE;
S32 g_commitResult = FALSE;
int g_commitCalls = 0;
bool g_requestDuringCommit = false;
bool g_reenterDuringCommit = false;
int g_quitObserverCalls = 0;
int g_quitTerminationCalls = 0;
S32 g_quitDrainResult = FALSE;

const char *kAtomicPath = "test_lifecycle_save.atomic.lba";
const char *kNestedPath = "test_lifecycle_save.nested.lba";
const char *kSaveTempPrefix = ".LBA.tmp.";
int g_shortWriteStage = 0;
int g_reentrantSaveResult = -1;

S32 TestSafe(void) {
    return g_safe;
}

S32 TestBusy(void) {
    return g_busy;
}

S32 TestCommit(void) {
    g_commitCalls++;
    if (g_requestDuringCommit)
        LifecycleSave_Request();
    if (g_reenterDuringCommit)
        LifecycleSave_Tick();
    return g_commitResult;
}

void Reset(S32 safe, S32 commitResult) {
    g_safe = safe;
    g_busy = FALSE;
    g_commitResult = commitResult;
    g_commitCalls = 0;
    g_requestDuringCommit = false;
    g_reenterDuringCommit = false;
    g_quitObserverCalls = 0;
    g_quitTerminationCalls = 0;
    g_quitDrainResult = FALSE;
    LifecycleSave_TestReset();
    LifecycleSave_TestSetHooks(TestSafe, TestCommit, TestBusy);
}

void TestWindowSaveRequest(void) {
    LifecycleSave_Request();
}

/* Production's registered hook cannot return because it calls TheEnd(). This
   test replacement records that normal termination would follow the one drain,
   allowing success and failure outcomes to be asserted in-process. */
void TestWindowQuitObserver(void) {
    g_quitObserverCalls++;
    g_quitDrainResult = LifecycleSave_DrainForQuit();
    g_quitTerminationCalls++;
}

void PushQuitEvent(void) {
    SDL_Event event = {};
    event.type = SDL_EVENT_QUIT;
    CHECK(SDL_PushEvent(&event));
}

void PushAppEvent(SDL_EventType type) {
    SDL_Event event = {};
    event.type = type;
    CHECK(SDL_PushEvent(&event));
}

void PushEscapeEvent(void) {
    SDL_Event event = {};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = SDL_SCANCODE_ESCAPE;
    CHECK(SDL_PushEvent(&event));
}

void WriteRaw(const char *path, const std::string &contents) {
    FILE *f = std::fopen(path, "wb");
    CHECK(f != NULL);
    if (!contents.empty())
        CHECK(std::fwrite(contents.data(), 1, contents.size(), f) == contents.size());
    CHECK(std::fclose(f) == 0);
}

std::string ReadRaw(const char *path) {
    FILE *f = std::fopen(path, "rb");
    CHECK(f != NULL);
    CHECK(std::fseek(f, 0, SEEK_END) == 0);
    long n = std::ftell(f);
    CHECK(n >= 0);
    CHECK(std::fseek(f, 0, SEEK_SET) == 0);
    std::string out((size_t)n, '\0');
    if (n > 0)
        CHECK(std::fread(&out[0], 1, (size_t)n, f) == (size_t)n);
    CHECK(std::fclose(f) == 0);
    return out;
}

bool FileExists(const char *path) {
    FILE *f = std::fopen(path, "rb");
    if (f == NULL)
        return false;
    std::fclose(f);
    return true;
}

int CountSaveTemps(void) {
    int count = 0;
    DIR *d = opendir(".");
    CHECK(d != NULL);
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
        if (std::strncmp(entry->d_name, kSaveTempPrefix,
                         std::strlen(kSaveTempPrefix)) == 0)
            ++count;
    }
    closedir(d);
    return count;
}

void CleanAtomicArtifacts(void) {
    std::remove(kAtomicPath);
    std::remove(kNestedPath);
}

S32 ShortWriteThenInterrupt(S32 handle, const void *buffer, U32 size) {
    if (g_shortWriteStage == 0) {
        const U32 shortSize = size > 7 ? 7 : size;
        g_shortWriteStage = 1;
        return Write(handle, buffer, shortSize);
    }
    if (g_shortWriteStage == 1) {
        g_shortWriteStage = 2;
        errno = EINTR;
        return -1;
    }
    return Write(handle, buffer, size);
}

S32 FailWriteWithZero(S32, const void *, U32) {
    return 0;
}

S32 FailFlush(S32) {
    return -1;
}

S32 FailClose(S32 handle) {
    (void)Close(handle);
    return -1;
}

S32 FailRename(const char *, const char *) {
    return -1;
}

S32 ReentrantSave(S32 handle, const void *buffer, U32 size) {
    if (g_reentrantSaveResult == -1) {
        const char nested[] = "nested";
        g_reentrantSaveResult = (int)Save((char *)kNestedPath, (void *)nested,
                                          (U32)(sizeof(nested) - 1));
    }
    return Write(handle, buffer, size);
}

void SetAtomicHooks(const AtomicWriteTestHooks *hooks) {
    AtomicWrite_SetTestHooks(hooks);
}

} // namespace

/* The focused target links the shared SDL event pump, but deliberately omits
   unrelated device subsystems. These no-op handlers prove the test traverses
   Events.cpp into the real WINDOW.CPP SDL_EVENT_QUIT case. */
extern "C" void HandleEventsTimer(const void *) {}
extern "C" void HandleEventsMouse(const void *) {}
extern "C" void HandleEventsKeyboard(const void *) {}
extern "C" void HandleEventsVideo(const void *) {}

int main() {
    CHECK(InitEvents());

    /* A lifecycle event raises a generation only; it never runs the save
       callback from the event path. */
    Reset(FALSE, FALSE);
    LifecycleSave_Request();
    CHECK(g_commitCalls == 0);
    CHECK(LifecycleSave_IsPending());
    CHECK(LifecycleSave_TestRequestedGeneration() == 1);
    CHECK(LifecycleSave_TestCommittedGeneration() == 0);

    /* Unsafe and busy ticks leave the request pending without I/O. */
    LifecycleSave_Tick();
    CHECK(g_commitCalls == 0);
    CHECK(LifecycleSave_IsPending());
    g_safe = TRUE;
    g_busy = TRUE;
    LifecycleSave_Tick();
    CHECK(g_commitCalls == 0);
    CHECK(LifecycleSave_IsPending());

    /* The injected callback stands in for CurrentSaveGame: a false result is
       observable to the lifecycle state machine and keeps the request. */
    g_busy = FALSE;
    LifecycleSave_Tick();
    CHECK(g_commitCalls == 1);
    CHECK(LifecycleSave_IsPending());
    CHECK(LifecycleSave_TestCommittedGeneration() == 0);

    /* A successful tick satisfies exactly its captured generation. */
    Reset(TRUE, TRUE);
    LifecycleSave_Request();
    LifecycleSave_Tick();
    CHECK(g_commitCalls == 1);
    CHECK(!LifecycleSave_IsPending());
    CHECK(LifecycleSave_TestCommittedGeneration() == 1);

    /* A request raised during the commit is not lost. The reentrant tick is
       deferred by the drain guard, so no second commit overlaps the first. */
    Reset(TRUE, TRUE);
    g_requestDuringCommit = true;
    g_reenterDuringCommit = true;
    LifecycleSave_Request();
    LifecycleSave_Tick();
    CHECK(g_commitCalls == 1);
    CHECK(LifecycleSave_TestRequestedGeneration() == 2);
    CHECK(LifecycleSave_TestCommittedGeneration() == 1);
    CHECK(LifecycleSave_IsPending());
    g_requestDuringCommit = false;
    g_reenterDuringCommit = false;
    LifecycleSave_Tick();
    CHECK(g_commitCalls == 2);
    CHECK(!LifecycleSave_IsPending());

    /* The generic-quit event seam raises this same request; its main-loop drain
       makes one bounded attempt and reports both outcomes. */
    Reset(TRUE, TRUE);
    LifecycleSave_Request();
    CHECK(LifecycleSave_DrainForQuit() == TRUE);
    CHECK(g_commitCalls == 1);
    CHECK(!LifecycleSave_IsPending());

    Reset(TRUE, FALSE);
    LifecycleSave_Request();
    CHECK(LifecycleSave_DrainForQuit() == FALSE);
    CHECK(g_commitCalls == 1);
    CHECK(LifecycleSave_IsPending());

    /* Push a real SDL quit through the shared event pump, without MainLoop.
       This simulates a menu/modal caller of ManageEvents and proves the
       post-dispatch observer performs exactly one bounded drain/termination
       handoff for both committed and unsatisfied saves. */
    Reset(TRUE, TRUE);
    Window_TestResetQuitState(TRUE);
    Window_SetLifecycleHooks(TestWindowSaveRequest, NULL);
    Window_SetLifecycleQuitHook(TestWindowQuitObserver);
    PushEscapeEvent();
    ManageEvents();
    CHECK(!Window_QuitRequested());
    CHECK(g_quitObserverCalls == 0);
    CHECK(g_commitCalls == 0);

    Reset(TRUE, TRUE);
    Window_TestResetQuitState(TRUE);
    Window_SetLifecycleHooks(TestWindowSaveRequest, NULL);
    Window_SetLifecycleQuitHook(TestWindowQuitObserver);
    PushQuitEvent();
    ManageEvents();
    CHECK(Window_QuitRequested());
    CHECK(g_quitObserverCalls == 1);
    CHECK(g_quitTerminationCalls == 1);
    CHECK(g_quitDrainResult == TRUE);
    CHECK(g_commitCalls == 1);
    CHECK(!LifecycleSave_IsPending());
    ManageEvents();
    CHECK(g_quitObserverCalls == 1);
    CHECK(g_commitCalls == 1);

    Reset(TRUE, FALSE);
    Window_TestResetQuitState(TRUE);
    Window_SetLifecycleHooks(TestWindowSaveRequest, NULL);
    Window_SetLifecycleQuitHook(TestWindowQuitObserver);
    PushQuitEvent();
    ManageEvents();
    CHECK(Window_QuitRequested());
    CHECK(g_quitObserverCalls == 1);
    CHECK(g_quitTerminationCalls == 1);
    CHECK(g_quitDrainResult == FALSE);
    CHECK(g_commitCalls == 1);
    CHECK(LifecycleSave_IsPending());
    ManageEvents();
    CHECK(g_quitObserverCalls == 1);
    CHECK(g_commitCalls == 1);
    Window_TestResetQuitState(FALSE);

    /* App-lifecycle seam. SDL_SendAppEvent hands SDL_EVENT_WILL_ENTER_BACKGROUND
       and friends straight to the event watches and never queues them, so the
       poll loop cannot see them on any platform; and on Android the next pump
       parks this thread until a resume that may never come. Both together mean
       the Resume slot has to be written from the watch, before ManageEvents runs
       again -- so that is what these cases assert. */
    Reset(TRUE, TRUE);
    Window_TestResetQuitState(TRUE);
    Window_SetLifecycleHooks(TestWindowSaveRequest, NULL);
    Window_SetLifecycleCommitHook(LifecycleSave_Tick);
    Window_TestInstallLifecycleWatch(TRUE);

    PushAppEvent(SDL_EVENT_WILL_ENTER_BACKGROUND);
    CHECK(g_commitCalls == 1);
    CHECK(!LifecycleSave_IsPending());
    /* Android raises DID immediately after WILL. The already-satisfied request
       must not be rewritten -- one background, one write. */
    PushAppEvent(SDL_EVENT_DID_ENTER_BACKGROUND);
    CHECK(g_commitCalls == 1);
    /* And draining the queue afterwards must contribute nothing: the poll-loop
       handler no longer carries these cases. */
    ManageEvents();
    CHECK(g_commitCalls == 1);
    CHECK(!LifecycleSave_IsPending());

    /* Declined at WILL because the engine is mid-transition: the request stays
       pending, and DID is a free retry rather than a second request. */
    Reset(FALSE, TRUE);
    PushAppEvent(SDL_EVENT_WILL_ENTER_BACKGROUND);
    CHECK(g_commitCalls == 0);
    CHECK(LifecycleSave_IsPending());
    CHECK(LifecycleSave_TestRequestedGeneration() == 1);
    g_safe = TRUE;
    PushAppEvent(SDL_EVENT_DID_ENTER_BACKGROUND);
    CHECK(g_commitCalls == 1);
    CHECK(LifecycleSave_TestRequestedGeneration() == 1);
    CHECK(!LifecycleSave_IsPending());

    /* Termination gets its own attempt: Android sends it from onDestroy, after
       flushing every queued event. */
    Reset(TRUE, TRUE);
    PushAppEvent(SDL_EVENT_TERMINATING);
    CHECK(g_commitCalls == 1);
    CHECK(!LifecycleSave_IsPending());

    /* Inert once the window layer has been torn down, so a terminate landing
       during shutdown cannot commit against dismantled state. */
    Reset(TRUE, TRUE);
    Window_TestResetQuitState(FALSE);
    Window_SetLifecycleHooks(TestWindowSaveRequest, NULL);
    Window_SetLifecycleCommitHook(LifecycleSave_Tick);
    PushAppEvent(SDL_EVENT_TERMINATING);
    CHECK(g_commitCalls == 0);
    CHECK(!LifecycleSave_IsPending());

    /* A backend that sends DID without a preceding WILL (SDL's GDK path does
       exactly this) must still write. Commit-only on DID would find nothing
       pending and silently reproduce the original data-loss bug. */
    Reset(TRUE, TRUE);
    Window_TestResetQuitState(TRUE);
    Window_SetLifecycleHooks(TestWindowSaveRequest, NULL);
    Window_SetLifecycleCommitHook(LifecycleSave_Tick);
    PushAppEvent(SDL_EVENT_DID_ENTER_BACKGROUND);
    CHECK(g_commitCalls == 1);
    CHECK(!LifecycleSave_IsPending());

    /* Returning to the foreground re-arms, so the next background writes again
       rather than being mistaken for the previous cycle's DID. */
    PushAppEvent(SDL_EVENT_WILL_ENTER_FOREGROUND);
    Reset(TRUE, TRUE);
    PushAppEvent(SDL_EVENT_WILL_ENTER_BACKGROUND);
    CHECK(g_commitCalls == 1);
    PushAppEvent(SDL_EVENT_DID_ENTER_BACKGROUND);
    CHECK(g_commitCalls == 1); /* still one write for the cycle */

    /* The commit-from-event entry point additionally requires MainLoop's own
       pump. A modal sub-loop pumps SDL events too, and the serializer borrows
       the scratch buffers a modal is using, so a background arriving there must
       stay pending instead of writing. */
    Reset(TRUE, TRUE);
    Window_SetLifecycleCommitHook(LifecycleSave_CommitFromEvent);
    PushAppEvent(SDL_EVENT_WILL_ENTER_BACKGROUND);
    CHECK(g_commitCalls == 0);      /* outside the main-loop pump: declined */
    CHECK(LifecycleSave_IsPending()); /* but not lost */
    LifecycleSave_BeginMainLoopPump();
    PushAppEvent(SDL_EVENT_TERMINATING);
    CHECK(g_commitCalls == 1); /* inside the main-loop pump: committed */
    LifecycleSave_EndMainLoopPump();
    CHECK(!LifecycleSave_IsPending());

    Window_TestInstallLifecycleWatch(FALSE);
    ManageEvents();
    Window_TestResetQuitState(FALSE);

    /* Save() uses a full-write/sync/close/rename atomic transaction. */
    CleanAtomicArtifacts();
    const int initialSaveTempCount = CountSaveTemps();
    {
        const std::string payload = "DURABLE-SAVE-PAYLOAD";
        WriteRaw(kAtomicPath, "OLD-SAVE");
        CHECK(Save((char *)kAtomicPath, (void *)payload.data(), (U32)payload.size()) == 1);
        CHECK(ReadRaw(kAtomicPath) == payload);
        CHECK(CountSaveTemps() == initialSaveTempCount);
    }

    /* A short write and retryable interruption still complete the whole save. */
    {
        const std::string payload = "SHORT-WRITE-RETRY-PAYLOAD";
        AtomicWriteTestHooks hooks = {};
        WriteRaw(kAtomicPath, "OLD-SHORT-WRITE");
        g_shortWriteStage = 0;
        hooks.writeFn = ShortWriteThenInterrupt;
        SetAtomicHooks(&hooks);
        CHECK(Save((char *)kAtomicPath, (void *)payload.data(), (U32)payload.size()) == 1);
        SetAtomicHooks(NULL);
        CHECK(ReadRaw(kAtomicPath) == payload);
        CHECK(CountSaveTemps() == initialSaveTempCount);
    }

    /* Any pre-commit failure reports false and preserves the old destination. */
    {
        const std::string payload = "NEW-SAVE";
        AtomicWriteTestHooks hooks = {};

        WriteRaw(kAtomicPath, "OLD-WRITE");
        hooks.writeFn = FailWriteWithZero;
        SetAtomicHooks(&hooks);
        CHECK(Save((char *)kAtomicPath, (void *)payload.data(), (U32)payload.size()) == 0);
        SetAtomicHooks(NULL);
        CHECK(ReadRaw(kAtomicPath) == "OLD-WRITE");

        hooks = AtomicWriteTestHooks{};
        hooks.flushFn = FailFlush;
        WriteRaw(kAtomicPath, "OLD-FLUSH");
        SetAtomicHooks(&hooks);
        CHECK(Save((char *)kAtomicPath, (void *)payload.data(), (U32)payload.size()) == 0);
        SetAtomicHooks(NULL);
        CHECK(ReadRaw(kAtomicPath) == "OLD-FLUSH");

        hooks = AtomicWriteTestHooks{};
        hooks.closeFn = FailClose;
        WriteRaw(kAtomicPath, "OLD-CLOSE");
        SetAtomicHooks(&hooks);
        CHECK(Save((char *)kAtomicPath, (void *)payload.data(), (U32)payload.size()) == 0);
        SetAtomicHooks(NULL);
        CHECK(ReadRaw(kAtomicPath) == "OLD-CLOSE");

        hooks = AtomicWriteTestHooks{};
        hooks.renameFn = FailRename;
        WriteRaw(kAtomicPath, "OLD-RENAME");
        SetAtomicHooks(&hooks);
        CHECK(Save((char *)kAtomicPath, (void *)payload.data(), (U32)payload.size()) == 0);
        SetAtomicHooks(NULL);
        CHECK(ReadRaw(kAtomicPath) == "OLD-RENAME");
        CHECK(CountSaveTemps() == initialSaveTempCount);
    }

#ifndef _WIN32
    /* A destination that fills the historical path budget still uses a short
       sibling temp leaf; a failed rename proves it never writes in place. */
    {
        const std::string payload = "LONG-PATH-SAVE";
        std::string longName(ADELINE_MAX_PATH - 1, 'p');
        AtomicWriteTestHooks hooks = {};

        WriteRaw(longName.c_str(), "OLD-LONG-SAVE");
        hooks.renameFn = FailRename;
        SetAtomicHooks(&hooks);
        CHECK(Save((char *)longName.c_str(), (void *)payload.data(), (U32)payload.size()) == 0);
        SetAtomicHooks(NULL);
        CHECK(ReadRaw(longName.c_str()) == "OLD-LONG-SAVE");
        CHECK(CountSaveTemps() == initialSaveTempCount);

        CHECK(Save((char *)longName.c_str(), (void *)payload.data(), (U32)payload.size()) == 1);
        CHECK(ReadRaw(longName.c_str()) == payload);
        CHECK(CountSaveTemps() == initialSaveTempCount);
        std::remove(longName.c_str());
    }
#endif

    /* An overlapping Save() from the write hook is explicitly rejected. */
    {
        const std::string payload = "OUTER-SAVE";
        AtomicWriteTestHooks hooks = {};
        g_reentrantSaveResult = -1;
        hooks.writeFn = ReentrantSave;
        SetAtomicHooks(&hooks);
        CHECK(Save((char *)kAtomicPath, (void *)payload.data(), (U32)payload.size()) == 1);
        SetAtomicHooks(NULL);
        CHECK(g_reentrantSaveResult == 0);
        CHECK(!FileExists(kNestedPath));
        CHECK(ReadRaw(kAtomicPath) == payload);
    }

    CleanAtomicArtifacts();
    EndEvents();

    std::printf("test_lifecycle_save: all checks passed\n");
    return 0;
}
