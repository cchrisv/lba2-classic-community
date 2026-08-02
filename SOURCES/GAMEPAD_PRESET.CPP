#include <SYSTEM/KEYBOARD_KEYS.H>

#include "GAMEPAD_PRESET.H"

#include <SYSTEM/DEFFILE.H>
#include <SYSTEM/LOG.H>

#include <stdio.h>
#include <string.h>

const T_DEF_KEY GamepadKeysDefault[GAMEPAD_PRESET_BINDING_COUNT] = {
    {K_GAMEPAD_RTRIGGER, 0},                         // 0  I_UP
    {K_GAMEPAD_LTRIGGER, 0},                         // 1  I_DOWN
    {K_GAMEPAD_LSTICK_LEFT, 0},                      // 2  I_LEFT
    {K_GAMEPAD_LSTICK_RIGHT, 0},                     // 3  I_RIGHT
    {K_GAMEPAD_RSHOULDER, 0},                        // 4  I_THROW
    {K_GAMEPAD_LSHOULDER, 0},                        // 5  I_COMPORTEMENT
    {K_GAMEPAD_Y, 0},                                // 6  I_INVENTORY
    {K_GAMEPAD_X, 0},                                // 7  I_ACTION_M
    {K_GAMEPAD_A, 0},                                // 8  I_ACTION_ALWAYS
    {K_GAMEPAD_B, 0},                                // 9  I_RETURN
    {K_GAMEPAD_START, 0},                            // 10 I_MENUS
    {K_GAMEPAD_BACK, 0},                             // 11 I_HOLOMAP
    {0, 0},                                          // 12 I_PAUSE (unbound; Start opens the in-game menu)
    {K_GAMEPAD_LSTICK_BTN, K_GAMEPAD_RSTICK_BTN},    // 13 I_ESQUIVE
    {0, 0},                                          // 14 I_NORMAL
    {0, 0},                                          // 15 I_SPORTIF
    {0, 0},                                          // 16 I_AGRESSIF
    {0, 0},                                          // 17 I_DISCRET
    {0, 0},                                          // 18 I_HELP
    {0, 0},                                          // 19 I_SAVE
    {0, 0},                                          // 20 I_LOAD
    {0, 0},                                          // 21 I_OPTIONS
    {K_GAMEPAD_RSTICK_LEFT, K_GAMEPAD_RSTICK_RIGHT}, // 22 I_CAMERA (classic-mode turn; analog orbit owns Auto camera)
    {K_GAMEPAD_RSTICK_UP, 0},                        // 23 I_CAMERA_LEVEL_PLUS
    {K_GAMEPAD_RSTICK_DOWN, 0},                      // 24 I_CAMERA_LEVEL_MOINS
    {0, 0},                                          // 25 I_WEAPON_1
    {0, 0},                                          // 26
    {0, 0},                                          // 27
    {0, 0},                                          // 28
    {0, 0},                                          // 29
    {0, 0},                                          // 30
    {0, 0},                                          // 31
    {K_GAMEPAD_DPAD_RIGHT, 0},                       // 32 I_PINGOUIN
    {K_GAMEPAD_DPAD_DOWN, 0},                        // 33 I_JETPACK
    {K_GAMEPAD_DPAD_UP, 0},                          // 34 I_PROTECTION
    {K_GAMEPAD_DPAD_LEFT, 0},                        // 35 I_FOUDRE
};

static S32 IsKnownPresetId(const char *id) {
    return id != NULL && (!strcmp(id, GAMEPAD_PRESET_BUILTIN_DEFAULT_V1)
                          || !strcmp(id, GAMEPAD_PRESET_CUSTOM_V1));
}

const char *GamepadPreset_DetectId(const T_DEF_KEY *bindings) {
    if (bindings != NULL && !memcmp(bindings, GamepadKeysDefault,
                                    sizeof(GamepadKeysDefault))) {
        return GAMEPAD_PRESET_BUILTIN_DEFAULT_V1;
    }
    return GAMEPAD_PRESET_CUSTOM_V1;
}

S32 GamepadPreset_ApplyBuiltin(const char *id, T_DEF_KEY *bindings,
                               GamepadPresetRebuildFn rebuild) {
    if (bindings == NULL || id == NULL || strcmp(id, GAMEPAD_PRESET_BUILTIN_DEFAULT_V1)) {
        return FALSE;
    }

    memcpy(bindings, GamepadKeysDefault, sizeof(GamepadKeysDefault));
    if (rebuild != NULL)
        rebuild();
    return TRUE;
}

U32 GamepadPreset_SanitizeValue(S32 persistedValue, U32 defaultValue) {
    if (persistedValue == 0) {
        return 0;
    }
    if (persistedValue >= K_GAMEPAD_BASE
        && persistedValue < K_GAMEPAD_BASE + K_GAMEPAD_COUNT) {
        return (U32)persistedValue;
    }
    return defaultValue;
}

S32 GamepadPreset_ReadConfig(T_DEF_KEY *bindings) {
    char id[32];
    const char *metadata;

    if (bindings == NULL) {
        return FALSE;
    }

    metadata = DefFileBufferReadString("GamepadPreset");
    if (metadata != NULL && !IsKnownPresetId(metadata)) {
        Log_Warn("Ignoring unknown GamepadPreset '%s'; raw bindings remain authoritative.",
                 metadata);
    }

    for (S32 n = 0; n < GAMEPAD_PRESET_BINDING_COUNT; n++) {
        snprintf(id, sizeof(id), "Gamepad%d", n);
        bindings[n].Key1 = GamepadPreset_SanitizeValue(
            DefFileBufferReadValueDefault(id, (S32)GamepadKeysDefault[n].Key1),
            GamepadKeysDefault[n].Key1);
        snprintf(id, sizeof(id), "Gamepad%d_2", n);
        bindings[n].Key2 = GamepadPreset_SanitizeValue(
            DefFileBufferReadValueDefault(id, (S32)GamepadKeysDefault[n].Key2),
            GamepadKeysDefault[n].Key2);
    }
    return TRUE;
}

S32 GamepadPreset_WriteConfig(const T_DEF_KEY *bindings) {
    char id[32];

    if (bindings == NULL
        || !DefFileBufferWriteString("GamepadPreset", GamepadPreset_DetectId(bindings))) {
        Log_Warn("Gamepad preset metadata write failed.");
        return FALSE;
    }

    for (S32 n = 0; n < GAMEPAD_PRESET_BINDING_COUNT; n++) {
        snprintf(id, sizeof(id), "Gamepad%d", n);
        if (!DefFileBufferWriteValue(id, bindings[n].Key1)) {
            Log_Warn("Gamepad preset binding %d write failed.", n);
            return FALSE;
        }
        snprintf(id, sizeof(id), "Gamepad%d_2", n);
        if (!DefFileBufferWriteValue(id, bindings[n].Key2)) {
            Log_Warn("Gamepad preset binding %d alternate write failed.", n);
            return FALSE;
        }
    }
    return TRUE;
}
