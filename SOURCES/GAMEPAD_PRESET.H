#ifndef GAMEPAD_PRESET_H
#define GAMEPAD_PRESET_H

#include <SYSTEM/ADELINE_TYPES.H>

#include "INPUT.H"

#ifdef __cplusplus
extern "C" {
#endif

#define GAMEPAD_PRESET_BUILTIN_DEFAULT_V1 "builtin-default-v1"
#define GAMEPAD_PRESET_CUSTOM_V1 "custom-v1"
#define GAMEPAD_PRESET_BINDING_COUNT 36

typedef void (*GamepadPresetRebuildFn)(void);

/* Derive a stable machine ID from the effective binding table. */
const char *GamepadPreset_DetectId(const T_DEF_KEY *bindings);

/* Apply a recognized built-in preset to an in-memory table, then invoke the
   caller's input-table rebuild exactly once. Unknown IDs leave both unchanged. */
S32 GamepadPreset_ApplyBuiltin(const char *id, T_DEF_KEY *bindings,
                               GamepadPresetRebuildFn rebuild);

/* 0 is an intentional unbound slot. All other values must be a gamepad virtual
   scancode; invalid persisted values recover only the corresponding default. */
U32 GamepadPreset_SanitizeValue(S32 persistedValue, U32 defaultValue);

/* Raw bindings remain authoritative. Metadata is used only for validation and
   diagnostics; the active ID is always derived from the loaded effective table. */
S32 GamepadPreset_ReadConfig(T_DEF_KEY *bindings);
S32 GamepadPreset_WriteConfig(const T_DEF_KEY *bindings);

#ifdef __cplusplus
}
#endif

#endif /* GAMEPAD_PRESET_H */
