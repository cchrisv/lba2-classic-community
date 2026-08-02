// Host regression test for stable named gamepad presets and their config
// transaction. It uses synthetic config text only; no game assets or SDL video
// are needed.

#include <SYSTEM/ADELINE_TYPES.H>
#include <SYSTEM/DEFFILE.H>
#include <SYSTEM/FILES.H>
#include <SYSTEM/KEYBOARD_KEYS.H>

#include "GAMEPAD_PRESET.H"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
                         __LINE__, #cond);                              \
            std::abort();                                               \
        }                                                               \
    } while (0)

namespace {

const char *kConfigPath = "test_gamepad_preset.tmp.cfg";
const char *kTempPath = "test_gamepad_preset.tmp.cfg.saving";
enum { kGamepadBindingCount = sizeof(GamepadKeysDefault) / sizeof(GamepadKeysDefault[0]) };
int s_rebuilds = 0;
int s_writeCalls = 0;
int s_failAfterWrite = 0;

void RebuildSpy(void) {
    s_rebuilds++;
}

void WriteFile(const char *path, const std::string &contents) {
    FILE *f = std::fopen(path, "wb");
    CHECK(f != NULL);
    if (!contents.empty())
        CHECK(std::fwrite(contents.data(), 1, contents.size(), f) == contents.size());
    CHECK(std::fclose(f) == 0);
}

std::string ReadFile(const char *path) {
    FILE *f = std::fopen(path, "rb");
    CHECK(f != NULL);
    CHECK(std::fseek(f, 0, SEEK_END) == 0);
    long size = std::ftell(f);
    CHECK(size >= 0);
    CHECK(std::fseek(f, 0, SEEK_SET) == 0);
    std::string contents((size_t)size, '\0');
    if (size > 0)
        CHECK(std::fread(&contents[0], 1, (size_t)size, f) == (size_t)size);
    CHECK(std::fclose(f) == 0);
    return contents;
}

bool Exists(const char *path) {
    FILE *f = std::fopen(path, "rb");
    if (f == NULL)
        return false;
    std::fclose(f);
    return true;
}

void InitConfig(std::vector<char> *buffer, const std::string &contents) {
    WriteFile(kConfigPath, contents);
    buffer->assign(16384, 0);
    CHECK(DefFileBufferInit((char *)kConfigPath, &(*buffer)[0],
                            (S32)buffer->size()) == TRUE);
}

S32 FailMidWrite(S32 handle, const void *buffer, U32 size) {
    if (++s_writeCalls > s_failAfterWrite)
        return 0;
    return Write(handle, buffer, size);
}

S32 CloseThenFail(S32 handle) {
#ifdef _WIN32
    _close(handle);
#else
    close(handle);
#endif
    return FALSE;
}

S32 FailCommit(const char *tempPath, const char *finalPath) {
    (void)tempPath;
    (void)finalPath;
    return FALSE;
}

void ClearFaults(void) {
    DefFile_SetTestHooks(NULL);
    s_writeCalls = 0;
    s_failAfterWrite = 0;
}

void AssertDefaultTable(void) {
    const U32 expected[kGamepadBindingCount][2] = {
        {K_GAMEPAD_RTRIGGER, 0}, {K_GAMEPAD_LTRIGGER, 0},
        {K_GAMEPAD_LSTICK_LEFT, 0}, {K_GAMEPAD_LSTICK_RIGHT, 0},
        {K_GAMEPAD_RSHOULDER, 0}, {K_GAMEPAD_LSHOULDER, 0},
        {K_GAMEPAD_Y, 0}, {K_GAMEPAD_X, 0}, {K_GAMEPAD_A, 0},
        {K_GAMEPAD_B, 0}, {K_GAMEPAD_START, 0}, {K_GAMEPAD_BACK, 0},
        {0, 0}, {K_GAMEPAD_LSTICK_BTN, K_GAMEPAD_RSTICK_BTN},
        {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
        {0, 0}, {K_GAMEPAD_RSTICK_LEFT, K_GAMEPAD_RSTICK_RIGHT},
        {K_GAMEPAD_RSTICK_UP, 0}, {K_GAMEPAD_RSTICK_DOWN, 0},
        {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
        {K_GAMEPAD_DPAD_RIGHT, 0}, {K_GAMEPAD_DPAD_DOWN, 0},
        {K_GAMEPAD_DPAD_UP, 0}, {K_GAMEPAD_DPAD_LEFT, 0},
    };

    for (S32 n = 0; n < kGamepadBindingCount; n++) {
        if (GamepadKeysDefault[n].Key1 != expected[n][0]
            || GamepadKeysDefault[n].Key2 != expected[n][1]) {
            std::fprintf(stderr, "default slot %d was %u,%u expected %u,%u\n", n,
                         (unsigned)GamepadKeysDefault[n].Key1,
                         (unsigned)GamepadKeysDefault[n].Key2,
                         (unsigned)expected[n][0], (unsigned)expected[n][1]);
            std::abort();
        }
    }
}

void AssertBindingsEqual(const T_DEF_KEY *a, const T_DEF_KEY *b) {
    CHECK(!std::memcmp(a, b, sizeof(T_DEF_KEY) * kGamepadBindingCount));
}

} // namespace

int main() {
    std::remove(kConfigPath);
    std::remove(kTempPath);

    // The named built-in is exactly the former in-source 36 x 2 table.
    AssertDefaultTable();
    CHECK(!std::strcmp(GamepadPreset_DetectId(GamepadKeysDefault),
                       GAMEPAD_PRESET_BUILTIN_DEFAULT_V1));

    // Applying the recognized preset changes memory and rebuilds exactly once.
    {
        T_DEF_KEY bindings[kGamepadBindingCount];
        std::memset(bindings, 0, sizeof(bindings));
        s_rebuilds = 0;
        CHECK(GamepadPreset_ApplyBuiltin(GAMEPAD_PRESET_BUILTIN_DEFAULT_V1,
                                          bindings, RebuildSpy) == TRUE);
        AssertBindingsEqual(bindings, GamepadKeysDefault);
        CHECK(s_rebuilds == 1);

        T_DEF_KEY before[kGamepadBindingCount];
        std::memcpy(before, bindings, sizeof(before));
        s_rebuilds = 0;
        CHECK(GamepadPreset_ApplyBuiltin("unknown-preset", bindings,
                                          RebuildSpy) == FALSE);
        AssertBindingsEqual(bindings, before);
        CHECK(s_rebuilds == 0);

        bindings[0].Key1 = K_GAMEPAD_A;
        CHECK(!std::strcmp(GamepadPreset_DetectId(bindings), GAMEPAD_PRESET_CUSTOM_V1));
    }

    // Missing metadata follows legacy raw-key behavior: per-slot defaults with
    // explicit raw overrides, then derive custom from the effective table.
    {
        std::vector<char> buffer;
        T_DEF_KEY bindings[kGamepadBindingCount];
        InitConfig(&buffer, "Gamepad0: 1024\r\n");
        CHECK(GamepadPreset_ReadConfig(bindings) == TRUE);
        CHECK(bindings[0].Key1 == K_GAMEPAD_A);
        CHECK(bindings[1].Key1 == GamepadKeysDefault[1].Key1);
        CHECK(!std::strcmp(GamepadPreset_DetectId(bindings), GAMEPAD_PRESET_CUSTOM_V1));
    }

    // Metadata never overwrites valid raw bindings. Unknown/malformed metadata
    // also preserves raw bindings and derives its ID from the result.
    {
        std::vector<char> buffer;
        T_DEF_KEY bindings[kGamepadBindingCount];
        InitConfig(&buffer, "GamepadPreset: builtin-default-v1\r\nGamepad0: 1024\r\n");
        CHECK(GamepadPreset_ReadConfig(bindings) == TRUE);
        CHECK(bindings[0].Key1 == K_GAMEPAD_A);
        CHECK(!std::strcmp(GamepadPreset_DetectId(bindings), GAMEPAD_PRESET_CUSTOM_V1));

        InitConfig(&buffer, "GamepadPreset: malformed-id\r\nGamepad13_2: 1025\r\n");
        CHECK(GamepadPreset_ReadConfig(bindings) == TRUE);
        CHECK(bindings[13].Key2 == K_GAMEPAD_B);
        CHECK(!std::strcmp(GamepadPreset_DetectId(bindings), GAMEPAD_PRESET_CUSTOM_V1));
    }

    // Corrupt values recover their corresponding default; zero remains the
    // explicit unbound value even where the default is a valid gamepad key.
    {
        std::vector<char> buffer;
        T_DEF_KEY bindings[kGamepadBindingCount];
        InitConfig(&buffer, "Gamepad0: 999\r\nGamepad13_2: -1\r\nGamepad13: 0\r\n");
        CHECK(GamepadPreset_ReadConfig(bindings) == TRUE);
        CHECK(bindings[0].Key1 == GamepadKeysDefault[0].Key1);
        CHECK(bindings[13].Key2 == GamepadKeysDefault[13].Key2);
        CHECK(bindings[13].Key1 == 0);
    }

    // A successful transaction publishes metadata and all 36 x 2 raw keys as
    // one coherent file, while preserving unrelated configuration lines.
    T_DEF_KEY written[kGamepadBindingCount];
    std::memcpy(written, GamepadKeysDefault, sizeof(written));
    written[0].Key1 = K_GAMEPAD_A;
    written[13].Key2 = K_GAMEPAD_GUIDE;
    {
        std::vector<char> buffer;
        InitConfig(&buffer, "Keep: untouched\r\n");
        CHECK(DefFileBufferBeginBatch() == TRUE);
        CHECK(GamepadPreset_WriteConfig(written) == TRUE);
        CHECK(DefFileBufferEndBatch() == TRUE);
        const std::string after = ReadFile(kConfigPath);
        CHECK(after.find("GamepadPreset: custom-v1") != std::string::npos);
        CHECK(after.find("Gamepad0: 1024") != std::string::npos);
        CHECK(after.find("Gamepad35_2: 0") != std::string::npos);
        CHECK(after.find("Keep: untouched") != std::string::npos);
        CHECK(!Exists(kTempPath));

        CHECK(DefFileBufferInit((char *)kConfigPath, &buffer[0],
                                (S32)buffer.size()) == TRUE);
        T_DEF_KEY loaded[kGamepadBindingCount];
        CHECK(GamepadPreset_ReadConfig(loaded) == TRUE);
        AssertBindingsEqual(loaded, written);
    }

    // A failed write, close, or commit rejects the whole generation. Each
    // failure keeps the old byte-for-byte config; the next clean transaction
    // commits all preset metadata and bindings together.
    {
        const std::string oldContents = "Keep: exact-old-config\r\nOther: 7\r\n";
        std::vector<char> buffer;
        DefFileTestHooks hooks = {};

        InitConfig(&buffer, oldContents);
        s_failAfterWrite = 3;
        hooks.writeFn = FailMidWrite;
        DefFile_SetTestHooks(&hooks);
        CHECK(DefFileBufferBeginBatch() == TRUE);
        CHECK(GamepadPreset_WriteConfig(written) == FALSE);
        CHECK(DefFileBufferEndBatch() == FALSE);
        CHECK(ReadFile(kConfigPath) == oldContents);
        CHECK(!Exists(kTempPath));

        // A composite caller can fail before a raw write begins. Its narrow
        // batch latch must preserve the same old destination and reject the
        // otherwise valid buffered preset generation.
        ClearFaults();
        InitConfig(&buffer, oldContents);
        CHECK(DefFileBufferBeginBatch() == TRUE);
        CHECK(GamepadPreset_WriteConfig(written) == TRUE);
        DefFileBufferFailBatch();
        CHECK(DefFileBufferEndBatch() == FALSE);
        CHECK(ReadFile(kConfigPath) == oldContents);
        CHECK(!Exists(kTempPath));

        ClearFaults();
        InitConfig(&buffer, oldContents);
        hooks = {};
        hooks.closeFn = CloseThenFail;
        DefFile_SetTestHooks(&hooks);
        CHECK(DefFileBufferBeginBatch() == TRUE);
        CHECK(GamepadPreset_WriteConfig(written) == FALSE);
        CHECK(DefFileBufferEndBatch() == FALSE);
        CHECK(ReadFile(kConfigPath) == oldContents);
        CHECK(!Exists(kTempPath));

        ClearFaults();
        InitConfig(&buffer, oldContents);
        hooks = {};
        hooks.commitFn = FailCommit;
        DefFile_SetTestHooks(&hooks);
        CHECK(DefFileBufferBeginBatch() == TRUE);
        CHECK(GamepadPreset_WriteConfig(written) == TRUE);
        CHECK(DefFileBufferEndBatch() == FALSE);
        CHECK(ReadFile(kConfigPath) == oldContents);
        CHECK(!Exists(kTempPath));

        ClearFaults();
        InitConfig(&buffer, oldContents);
        CHECK(DefFileBufferBeginBatch() == TRUE);
        CHECK(GamepadPreset_WriteConfig(written) == TRUE);
        CHECK(DefFileBufferEndBatch() == TRUE);
        const std::string after = ReadFile(kConfigPath);
        CHECK(after.find("GamepadPreset: custom-v1") != std::string::npos);
        CHECK(after.find("Gamepad35_2: 0") != std::string::npos);
        CHECK(after.find("Keep: exact-old-config") != std::string::npos);
    }

    ClearFaults();
    std::remove(kConfigPath);
    std::remove(kTempPath);
    std::printf("test_gamepad_preset: all checks passed\n");
    return 0;
}
