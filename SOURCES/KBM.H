#ifndef KBM_H
#define KBM_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* P2 modern keyboard+mouse pack — common third-person adventure layout.
 *
 *   WASD     camera-relative move (via CamRel)
 *   Mouse    free look / orbit (Auto camera)
 *   Shift    run
 *   LMB/Alt  attack
 *   Space    jump / comportement action
 *   E        talk / search
 *   Tab / I  inventory
 *   H        holomap
 *
 * Off by default. `kbm 1` applies the pack (keys, camrel, intent, follow,
 * free mouse look, over-shoulder elevation). `kbm 0` restores classic
 * keyboard defaults and turns the pack off.
 */

extern S32 KbmPackEnabled;

/* Apply / restore the pack. Idempotent. */
void Kbm_Apply(void);
void Kbm_Restore(void);

/* After GetInput: LMB → attack while the pack is on. */
void Kbm_AugmentInput(void);

#ifdef __cplusplus
}
#endif

#endif /* KBM_H */
