#ifndef MODERN_H
#define MODERN_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Mario-style modern control brain + free-look camera (P2).
 *
 * Owns player input→state→anim→facing when enabled. Does NOT reuse FollowCam's
 * behind-hero AddBetaCam model, CamRel, Intent, or the Comportement wheel for
 * locomotion. Engine keeps DoAnim / collision / gravity.
 *
 *   WASD / left stick  camera-relative move; face move direction
 *   Q / E              strafe without changing facing
 *   Mouse / right stick  free look
 *   Shift              hold to run (Sportif File3D sync for scripts)
 *   Space              jump (always)
 *
 * Off by default. `kbm 1` turns this on.
 */

extern S32 ModernEnabled;

/* TRUE when the modern path should run this frame (enabled + not cinema/etc.). */
S32 Modern_Active(void);

/* Left stick must not be digitised into tank I_JOY while modern loco owns it. */
S32 Modern_OwnsLeftStick(void);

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

/* Dial/WhoSpeak just started — release mouse grab and eat the Space jump
   edge so skip-dialogue doesn't InitAnim(SAUTE) on modal exit. */
void Modern_OnDialogueBegin(void);

/* Full player brain for MOVE_MANUAL. Returns TRUE when modern owns this tick
   (caller must skip classic jump/tank/CamRel). Always TRUE while driveable so
   idle/jump/run never fall through to the old path. */
S32 Modern_UpdatePlayer(void *ptrobj);

#ifdef __cplusplus
}
#endif

#endif /* MODERN_H */
