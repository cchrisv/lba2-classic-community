#ifndef KBM_H
#define KBM_H

#include <SYSTEM/ADELINE_TYPES.H>
#include "INPUT.H"

#ifdef __cplusplus
extern "C" {
#endif

/* P2 modern keyboard+mouse pack — Mario-style third-person adventure layout.
 *
 *   WASD     camera-relative move; face move direction
 *   Q/E      strafe without turning
 *   Mouse    free look (independent orbit camera)
 *   Shift    hold to run (Sportif File3D sync)
 *   LMB/Alt  attack
 *   Space    jump (always)
 *   F        talk / search
 *   Tab / I  inventory
 *   H        holomap
 *
 * Off by default. `kbm 1` enables the MODERN control brain + camera and remaps
 * keys. `kbm 0` restores classic defaults. Session-only: cfg writes use the
 * pre-pack snapshot so bindings are not rewritten on exit.
 */

extern S32 KbmPackEnabled;

/* Apply / restore the pack. Idempotent. */
void Kbm_Apply(void);
void Kbm_Restore(void);

/* After GetInput: LMB → attack while the pack is on (gameplay only). */
void Kbm_AugmentInput(void);

/* Persist helpers — while the pack is on, cfg writes use the pre-pack
   snapshot so a session `kbm 1` cannot rewrite the player's bindings. */
const T_DEF_KEY *Kbm_KeysForPersist(void);
S32 Kbm_MouseDragForPersist(void);
S32 Kbm_HdPitchForPersist(void);

#ifdef __cplusplus
}
#endif

#endif /* KBM_H */
