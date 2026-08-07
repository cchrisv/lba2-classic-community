#ifndef MODERN_H
#define MODERN_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Modern third-person controls + camera (P2).
 *
 * Completely owns look and locomotion when enabled — does NOT reuse FollowCam's
 * behind-hero AddBetaCam model or CamRel's BetaCam patching. Independent yaw
 * (world look direction) and pitch drive SetFollowCamera; WASD/stick move in
 * that camera's ground plane.
 *
 *   Exteriors: free-look orbit + camera-relative walk/backpedal
 *   Interiors: iso screen-relative walk only (classic iso pan kept)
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

/* Drive hero from WASD / left stick in camera space. Returns TRUE if the
   tank/CamRel MOVE_MANUAL block should be skipped. */
S32 Modern_TryDrive(void *ptrobj);

#ifdef __cplusplus
}
#endif

#endif /* MODERN_H */
