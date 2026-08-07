#ifndef MODERN_H
#define MODERN_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Odyssey-feel modern control brain + free-look camera (P2).
 *
 * Owns player input → velocity → anim → facing when enabled. Does NOT reuse
 * FollowCam's behind-hero AddBetaCam model, CamRel, Intent, or the
 * Comportement wheel for locomotion. Engine keeps collision / scripts;
 * modern feeds Nxw/Nyw/Nzw via Modern_ApplyMotion each tick.
 *
 *   WASD / left stick  camera-relative move; face move direction
 *   Q / E              strafe without changing facing
 *   Mouse / right stick  free look
 *   Shift              hold to run (Sportif File3D sync for scripts)
 *   Space              jump (classic SAUTE Y + grounded XZ momentum)
 *
 * Off by default. `kbm 1` turns this on.
 */

extern S32 ModernEnabled;

/* TRUE when the modern path should run this frame (enabled + not cinema/etc.). */
S32 Modern_Active(void);

/* Left stick must not be digitised into tank I_JOY while modern loco owns it. */
S32 Modern_OwnsLeftStick(void);

/* TRUE when the velocity layer should override hero Nxw/Nyw/Nzw this tick. */
S32 Modern_OwnsMotion(void);

/* TRUE when modern owns vertical. Currently always FALSE — classic SAUTE /
   FALLING own Y until custom air physics is re-tuned. */
S32 Modern_OwnsAir(void);

/* Playback rate for hero anim (256 = 1.0). 0 treated as 256 by callers. */
S32 Modern_AnimRate(void);

/* Replace proposed position with velocity integration. Called from DoAnim
   after GereObjAnim / FALLING. */
void Modern_ApplyMotion(S32 oldx, S32 oldy, S32 oldz,
                        S32 *nx, S32 *ny, S32 *nz);

/* After collision commits Obj position — clamp velocity on walls. */
void Modern_MotionResult(S32 dx, S32 dy, S32 dz);

/* Landing hook from ReceptionObj. Returns TRUE if modern handled the land
   anim (caller should skip its InitAnim). fallDist = StartYFalling - Nyw. */
S32 Modern_OnLand(S32 fallDist);

/* Display-only lean offsets (Alpha / Gamma). Safe around ObjectDisplay —
   must never persist into Obj across the Patch_Alpha check. */
S32 Modern_LeanAlpha(void);
S32 Modern_LeanGamma(void);

/* Footstep dust (called from FICHE F_LEFT/RIGHT_STEP for NUM_PERSO). */
void Modern_OnFootstep(S32 x, S32 y, S32 z);

/* Mouse / right-stick look. Call once per frame before Modern_ApplyCamera.
   No-op when inactive or indoors. */
void Modern_UpdateLook(void);

/* Push the modern camera into the renderer (SetFollowCamera). Replaces
   UpdateFollowCameraExt when active outdoors. */
void Modern_ApplyCamera(void);

/* Recenter yaw behind the hero (I_CAMERA / MMB). */
void Modern_Recenter(void);

/* Seed yaw/pitch/boom from the current hero + camera globals (on enable /
   cube change). */
void Modern_SyncFromWorld(void);

/* Call when a dialogue / WhoSpeak modal opens — releases mouse grab and
   clears jump edge so Space skip-lines can't fire a jump on modal exit. */
void Modern_OnDialogueBegin(void);

/* Full player brain for MOVE_MANUAL. Returns TRUE when modern owns this tick
   (caller must skip classic jump/tank/CamRel). Always TRUE while driveable so
   idle/jump/run never fall through to the old path. */
S32 Modern_UpdatePlayer(void *ptrobj);

#ifdef __cplusplus
}
#endif

#endif /* MODERN_H */
