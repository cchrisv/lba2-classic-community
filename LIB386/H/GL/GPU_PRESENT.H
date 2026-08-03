#ifndef GPU_PRESENT_H
#define GPU_PRESENT_H

#include <GL/GPU_OVERLAY.H>
#include <SYSTEM/ADELINE_TYPES.H>
#include <SYSTEM/GPU_PRESENT_STATE.H>
#include <SYSTEM/PRESENT_RECT.H>

#ifdef __cplusplus
extern "C" {
#endif

/* The GPU present path — research/P3-composition-contract-v6.md, design A.
 *
 * WHAT IT DOES. The engine keeps producing a complete 8-bit frame (`Log`) and a
 * 256-entry palette. This module uploads both, resolves the colour on the GPU,
 * composites the console and touch overlays there too, and presents. §2 is
 * explicit that resolving on the GPU and reading the frame back to run the
 * existing CPU overlay callbacks is NOT design A: a per-frame readback stalls,
 * and a candidate that does it has not exited P3.
 *
 * WHAT IT DOES NOT DO. No geometry, no depth, no post-processing (§3, §12).
 * Stage 1 only: the picture the software renderer already produced, delivered
 * differently.
 *
 * WHY IT IS EXACT. Nothing is computed. The palette is a texture lookup, and
 * every overlay blend is a row of a lookup table generated from the CPU's own
 * expressions (§10). The one thing the GPU must get right is ADDRESSING -- which
 * texel a fragment reads -- and that is why init requires highp in fragment
 * shaders: 1/1920 is finer than mediump's guaranteed relative precision, so a
 * mediump-only implementation could sample the neighbouring texel. Init refuses
 * the GPU path there rather than presenting a subtly wrong picture.
 *
 * ONE PRESENTER (§1). Every frame commit and every event repaint goes through
 * this module while it is active, including the unpaced repaints on resize and
 * fullscreen. The software path is not a second presenter: in GPU mode it
 * uploads its finished ARGB frame here too, so the coordinate transform, the
 * letterbox and the swap chain never change under the player mid-session.
 *
 * THREADING (§6). One context, main thread only. Nothing here is safe to call
 * from anywhere else.
 */

/* --- Boot configuration ---------------------------------------------------
 * Read before the window is created. GPU mode is ON by default (owner
 * decision, 2026-08-03); --gpu off, or Gpu=0 in lba2.cfg, turns it off. */
void GpuPresent_SetRequested(S32 requested);
S32 GpuPresent_IsRequested(void);

/* --- Resources ------------------------------------------------------------
 * All of these require a current GL context, which WINDOW.CPP owns.
 *
 * `why` (optional) receives a one-line reason on failure, for the caller's log:
 * this module links no logger, so that a host build can link it without one. */
S32 GpuPresent_InitResources(U32 fbW, U32 fbH, char *why, U32 whyLen);
void GpuPresent_DestroyResources(void);

/* Resize to a new framebuffer size. On failure the OLD resources are left
 * intact and usable and this returns 0 -- which is the clean-rollback case §7
 * requires to stay in gpu_active, rather than tearing down known-good resources
 * under transient memory pressure. Returns -1 if the rollback itself failed, in
 * which case the resources are gone and the caller must recover. */
S32 GpuPresent_Resize(U32 fbW, U32 fbH, char *why, U32 whyLen);

/* --- Overlays -------------------------------------------------------------
 * Registered by the game layer. `lut` is the table both compositors index; it
 * is uploaded once and re-uploaded after a context loss. */
void GpuPresent_SetOverlayProviders(GpuOverlayPanelFn panel, GpuOverlayMaskFn mask, const U8 *lut,
                                    U32 lutW, U32 lutH);

/* --- Per-frame ------------------------------------------------------------ */

/* Resolve + composite + present one frame. `log8` is fbW*fbH tightly packed
 * 8-bit indices; `paletteArgb` is the engine's 256-entry ARGB table, which this
 * module watches for changes rather than being told about them (§5: fades,
 * storms and the lightning flash all mutate it without announcing anything).
 *
 * Returns 1 on success. Returns 0 when the frame could not be presented on the
 * GPU -- the caller must then present it through the software path, in the SAME
 * present call, because §7 requires the software frame on the FIRST present
 * request after the failure, not after a recovery attempt. */
S32 GpuPresent_ComposeAndPresent(const void *log8, const U32 *paletteArgb, U32 fbW, U32 fbH,
                                 U32 outW, U32 outH, S32 paced);

/* Present an already-composited ARGB frame (the software path, in GPU mode).
 * `pitch` is in bytes. */
S32 GpuPresent_PresentSoftwareFrame(const void *argb, U32 pitch, U32 fbW, U32 fbH, U32 outW,
                                    U32 outH, S32 paced);

/* Drive one step of recovery. Called every frame while the state machine is in
 * gpu_recovering, from the present path -- so recovery is something the running
 * game does, not something a console verb does.
 *
 * §7's transitions out of gpu_recovering are "resources recreated" and
 * "recreation failure, retries exhausted", and both need a place to happen.
 * This is that place: it recreates the GL context and every resource, emits
 * GPU_EV_RECOVERED on success, and after a bounded number of attempts emits
 * GPU_EV_RECOVERY_EXHAUSTED, which is terminal for the session. Attempts are
 * spaced out over frames rather than retried in a tight loop, because the
 * software path is presenting perfectly good frames in the meantime and a
 * driver that has just lost a context rarely gives it back in the same
 * millisecond. */
void GpuPresent_ServiceRecovery(void);

/* Redraw the last presented picture at a new window size, without composing a
 * new frame. §1's event repaint; never paced. */
void GpuPresent_RepaintWindow(U32 outW, U32 outH);

/* Whether a frame has ever been composited into the target -- so a repaint
 * before the first frame clears rather than showing uninitialised memory. */
S32 GpuPresent_HasFrame(void);

/* --- Geometry ------------------------------------------------------------- */

/* The letterbox rect currently in use, for the input transform. Returns 0 if
 * the presenter is not up, in which case the caller must not use *out. */
S32 GpuPresent_GetPresentRect(U32 outW, U32 outH, T_PresentRect *out);

/* --- Capture (§9) ---------------------------------------------------------
 * The only readbacks the production build performs, and they happen only when
 * something has asked for one. Both render into the composite target with the
 * shader that produced the frame, so they are evidence about the real path
 * rather than about a test harness (§11.10).
 *
 * `outArgb` receives fbW*fbH ARGB pixels, top row first. */
S32 GpuPresent_CaptureBaseResolve(U32 *outArgb, U32 fbW, U32 fbH);
S32 GpuPresent_CaptureComposite(U32 *outArgb, U32 fbW, U32 fbH);

/* --- Instrumentation (§10 readback policy, §6 allocation accounting) ------ */

/* Readbacks performed outside the scoped capture/test/failure-snapshot modes.
 * §11.4 requires this to be zero over a full bench route. */
U32 GpuPresent_UnscopedReadbackCount(void);
U32 GpuPresent_ScopedReadbackCount(void);
/* Readbacks taken inside a failure_snapshot scope, which §7 bounds at one per
 * exit from gpu_active. */
U32 GpuPresent_FailureSnapshotCount(void);

/* Live GL objects. §6 requires this to return to its baseline after each
 * context-loss cycle; a leak shows up as a monotonic climb across ten of them. */
U32 GpuPresent_LiveObjectCount(void);

/* --- Test hooks (§6, §8) --------------------------------------------------
 * Compiled in unconditionally and reachable only through the `gpu` console
 * verb. §6 is explicit that background-kill-relaunch is NOT acceptable evidence
 * for context loss: the cycle has to happen with the process alive. */

/* Destroy the GL CONTEXT and every resource in it, then bring both back.
 *
 * Not merely a delete-and-recreate of object names inside a healthy context:
 * the context itself goes, so every name from it becomes meaningless and the
 * drawable has to be re-acquired -- which is the condition a real loss creates.
 * §6 forbids background-kill-relaunch as evidence and requires the cycle to
 * happen with the process alive, which is exactly what this does.
 *
 * After the teardown it also asks the driver, via glIs*, whether the objects
 * really are gone, rather than trusting this module's own counter. Returns 1
 * if the recreation succeeded. */
S32 GpuPresent_TestCycleContextLoss(U32 fbW, U32 fbH, char *why, U32 whyLen);

/* Capture what is ON THE WINDOW, before the swap, at drawable resolution.
 *
 * The composite target is not the screen: between them sit the letterbox, the
 * scale and the orientation, and an error in any of those is invisible to a
 * comparison of the target alone. (One was: the first version of the composite
 * pass presented the picture upside down and every byte-exact gate passed.)
 * Arm it, present a frame, then take it.
 *
 * §9 calls the final scaled presentation an optional product; it is not
 * optional as evidence. Counted as a scoped readback, never taken unarmed. */
void GpuPresent_ArmWindowCapture(void);
S32 GpuPresent_TakeWindowCapture(U32 **outArgb, U32 *outW, U32 *outH);

/* Arm a one-shot failure at a NAMED allocation point (§8 requires names, not
 * indices: allocation order shifts across backends and caching can skip a
 * numbered stage). Valid names: index_texture, composite_target, overlay_atlas,
 * staging_buffer, transform_state. Returns 0 for an unknown name. */
S32 GpuPresent_TestInjectFailure(const char *point);
/* Whether the armed point was reached and failed. §8: the test must assert
 * this, or it is measuring survival rather than rollback. */
S32 GpuPresent_TestInjectionFired(void);
void GpuPresent_TestClearInjection(void);

/* A one-line summary for the console verb and the bench trace. */
void GpuPresent_DescribeStatus(char *out, U32 outLen);

/* Per-frame trace fields §11.10 requires as the supporting check: for every
 * measured frame, the state, and whether the GPU resolve and GPU overlay
 * composition executed. Counters, so a route can assert the CPU path was not
 * silently doing the work. */
U32 GpuPresent_GpuFrameCount(void);
U32 GpuPresent_SoftwareFrameCount(void);
U32 GpuPresent_GpuPanelCompositeCount(void);
U32 GpuPresent_GpuMaskCompositeCount(void);
/* Recovery attempts made, so a route can show that recovery was exercised and
 * bounded rather than silently absent. */
U32 GpuPresent_RecoveryAttemptCount(void);
void GpuPresent_ResetCounters(void);

#ifdef __cplusplus
}
#endif

#endif /* GPU_PRESENT_H */
