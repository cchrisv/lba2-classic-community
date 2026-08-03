#ifndef GPU_VERIFY_H
#define GPU_VERIFY_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Gate 1a and Gate 1b, run on the real frames of a real session.
 *
 * research/P3-composition-contract-v6.md §11.10 is the reason this lives in the
 * engine rather than in a test binary, and it is worth quoting: an earlier
 * draft accepted trace assertions, and review killed it because "gameplay could
 * call empty 'resolve' and 'overlay' passes that emit the right trace fields
 * while the real output is wrong". The gates must therefore run
 *
 *   "on captures produced by the ordinary production gameplay route, with
 *    console and touch active, in the same binary and configuration used for
 *    the trace -- not by a separate oracle harness."
 *
 * So: this is armed by a console verb, it observes frames the game presented
 * while playing, and it compares
 *
 *   GATE 1a  the GPU's base palette resolve, read back from the composite
 *            target with the overlays switched off in the SAME shader,
 *            against the CPU's resolve of the same `Log` and `paletteLUT`.
 *   GATE 1b  the GPU's full composite against the CPU's, with the console and
 *            touch overlays composited by the very functions the software
 *            presenter uses.
 *
 * Byte equality, not a tolerance. The whole design of the lookup tables exists
 * so that "close enough" never has to be defined.
 *
 * The readbacks happen inside the presenter's capture scope, which §10's
 * readback policy allows and counts; a run that never arms this performs none.
 */

/* Arm verification for the next `count` frames that are presented while GPU
 * mode is active, sampling one frame every `stride`. `dir` receives a summary
 * and, for any frame that fails, the two images that disagreed.
 *
 * `mode` selects what happens between verified frames:
 *   0  nothing.
 *   1  destroy and recreate every GL resource, so the next verification lands
 *      on freshly created ones -- §11.8's "Gate 1 re-run after each"
 *      context-loss cycle, in the ordinary frame loop rather than a harness.
 *   2  advance through the §8 matrix's twelve modes, so §10's Gate 1 corpus
 *      runs its touch-active cases at every one of them. Use count 12.
 *
 * Returns 0 if the directory cannot be written to. */
S32 GpuVerify_Arm(const char *dir, U32 count, U32 stride, S32 mode);

/* §11.7: every ordered pair of the §8 matrix's twelve modes -- 132 directed
 * switches -- exercised once, each ending in a renderable target at the new
 * size. Runs synchronously and restores the mode it started in. Returns the
 * number of pairs that failed. */
U32 GpuVerify_ResizeMatrix(const char *dir);

/* §8's rollback test. Arms a one-shot failure at a NAMED allocation point,
 * attempts a resolution change, and then asserts the three things that
 * distinguish a rollback from mere survival: the point was reached AND failed,
 * the old resolution is still in force, and a frame at that old resolution is
 * still byte-correct. Returns 1 on success. */
S32 GpuVerify_RollbackAt(const char *dir, const char *point);

/* Called once per presented frame. Cheap and a no-op unless armed. */
void GpuVerify_OnPresent(void);

S32 GpuVerify_IsArmed(void);

/* Frames compared, and frames where the two disagreed. */
U32 GpuVerify_Compared(void);
U32 GpuVerify_Failed(void);

/* One line for the console and for the evidence file. */
void GpuVerify_Describe(char *out, U32 outLen);

#ifdef __cplusplus
}
#endif

#endif /* GPU_VERIFY_H */
