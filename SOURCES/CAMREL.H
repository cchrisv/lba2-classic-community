#ifndef CAMREL_H
#define CAMREL_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* P2 camera-relative locomotion (PORT_PLAN §5.2 v1).
 *
 * When enabled in an exterior scene, the left stick — and, when the stick is
 * neutral, keyboard/D-pad I_JOY bits — point the hero at a screen-space
 * direction relative to the current camera yaw and walk him forward. Pure
 * keyboard/D-pad S backpedals (face camera-forward + RECULE). Hero turns
 * compensate AddBetaCam so FollowCam's world yaw stays put (otherwise A/D
 * orbit the camera and screen-forward drifts — feels like tank controls).
 * Off by default so AT-4 and Classic comparisons stay meaningful while this
 * is tuned. The modern keyboard pack (`kbm 1`) turns this on with WASD.
 *
 * Edge modes that release the stick back to the digitiser: interiors (unless
 * KBM pack), cinema, climbing, vehicles, equipment (jetpack/protopack/…),
 * jetpack hover (ARRIMAGE), skating/falling, master-rotation. Mid-jump does
 * NOT release — it keeps ownership and freezes turn so the digitiser cannot
 * inject tank LEFT/RIGHT under the hero in the air.
 */

/* Master switch. */
extern S32 CamRelEnabled;

/* TRUE when the left stick must NOT be digitised into I_UP/DOWN/LEFT/RIGHT
   this frame — JOYSTICK consults this before ApplyStickDirection. */
S32 CamRel_OwnsLeftStick(void);

/* Drive the hero from the left stick, or from keyboard/D-pad I_JOY when the
   stick is neutral. Returns TRUE if this frame's MOVE_MANUAL joy block should
   be skipped. Takes a T_OBJET* but typed void* so this header does not need
   DEFINES.H (T_OBJET is a typedef, not a struct tag). */
S32 CamRel_TryDrive(void *ptrobj);

/* Pure helpers — host-tested. Angle units are the engine's 0..4095 circle. */

/* Map I_UP/DOWN/LEFT/RIGHT bits to atan2 degrees (0=east, 90=north), or -1
   when no direction / opposing keys cancel. */
S32 CamRel_KeyboardDegrees(U32 joyBits);

/* Screen-forward world heading from the current camera yaw (3D / exterior). */
S32 CamRel_CameraForward(S32 betaCam);

/* Iso interiors ignore BetaCam (SetAngleCamera zeroes it). Screen-up is the
   world (-X,-Z) diagonal — LongProjectPointIso: Yp grows with (X+Z). */
#define CAMREL_ISO_SCREEN_UP 2560

/* View-forward for locomotion: iso → CAMREL_ISO_SCREEN_UP; 3D → camera yaw.
   isIso non-zero selects the iso axis (host-tested). */
S32 CamRel_ViewForward(S32 betaCam, S32 isIso);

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
