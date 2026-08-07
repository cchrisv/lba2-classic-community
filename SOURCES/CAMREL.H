#ifndef CAMREL_H
#define CAMREL_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* P2 camera-relative locomotion (PORT_PLAN §5.2 v1).
 *
 * When enabled in an exterior scene, the left stick points the hero at a
 * screen-space direction relative to the current camera yaw and walks him
 * forward. Keyboard and D-pad stay body-relative (tank). Off by default so
 * AT-4 and Classic comparisons stay meaningful while this is tuned.
 *
 * Edge modes that release the stick back to the digitiser: interiors, cinema,
 * climbing, vehicles, equipment (jetpack/protopack/…), jetpack hover
 * (ARRIMAGE), skating/falling, master-rotation. Mid-jump does NOT release —
 * it keeps ownership and freezes turn so the digitiser cannot inject tank
 * LEFT/RIGHT under the hero in the air.
 */

/* Master switch. */
extern S32 CamRelEnabled;

/* TRUE when the left stick must NOT be digitised into I_UP/DOWN/LEFT/RIGHT
   this frame — JOYSTICK consults this before ApplyStickDirection. */
S32 CamRel_OwnsLeftStick(void);

/* Drive the hero from the left stick. Returns TRUE if this frame's MOVE_MANUAL
   joy block should be skipped (stick is active and owned). Always cheap when
   disabled or the stick is neutral. Takes a T_OBJET* but typed void* so this
   header does not need DEFINES.H (T_OBJET is a typedef, not a struct tag). */
S32 CamRel_TryDrive(void *ptrobj);

/* Pure helpers — host-tested. Angle units are the engine's 0..4095 circle. */

/* Screen-forward world heading from the current camera yaw. */
S32 CamRel_CameraForward(S32 betaCam);

/* Stick degrees (atan2 convention: 0=east, 90=north/screen-up) → offset from
   screen-north in engine units, wrapped to 0..4095. Sign matches
   ManualRealAngle: stick-left = +1024 (I_LEFT), stick-right = −1024 (I_RIGHT). */
S32 CamRel_StickDegreesToOffset(float deg);

/* Compose a target hero Beta from camera forward and stick degrees. */
S32 CamRel_TargetBeta(S32 camForward, float stickDeg);

/* One tick of the responsive rotational lerp (same shape as the ManualCamera
   orbit lerp on BetaCam). */
S32 CamRel_LerpBeta(S32 current, S32 target, S32 divisor, S32 minStep,
                    S32 threshold);

#ifdef __cplusplus
}
#endif

#endif /* CAMREL_H */
