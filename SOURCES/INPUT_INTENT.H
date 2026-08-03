#ifndef INPUT_INTENT_H
#define INPUT_INTENT_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* P2 input-intent layer — research/P2-behaviour-lease-design-v2.md.
 *
 * Retires the modal behaviour wheel from normal play by making the hero's
 * behaviour a CONSEQUENCE of what the player is doing rather than something
 * chosen from a menu (§6.1, owner 2026-08-03):
 *
 *     light stick   -> C_NORMAL        full stick    -> C_SPORTIF
 *     attack input  -> C_AGRESSIF      stealth input -> C_DISCRET
 *
 * Aggressive is auto-entered on attack and auto-returned afterwards.
 *
 * This does not replace the engine's behaviour state machine, which scripts read
 * (LF_COMPORTEMENT_HERO) and write (LM_COMPORTEMENT_HERO). It drives that state
 * machine through the same SetComportement the F1-F4 path has always used, so
 * scripted logic keeps seeing exactly what it saw before.
 */

/* Called once per gameplay tick from MainLoop, after input is read. Computes the
   intended behaviour and applies it when ownership and the safety predicate
   both permit. Cheap and side-effect-free when nothing should change. */
void Intent_Update(void);

/* Record that a script has taken ownership of the behaviour (GERELIFE's
   LM_COMPORTEMENT_HERO). Ownership is held until the script writes again --
   "accept the hold", owner 2026-08-03 (§6) -- so this has no matching release.
   That is deliberate, and §6.1 spells out the cost: while a script owns the
   mode, the player's movement intent is refused. */
void Intent_ScriptTookMode(void);

/* An explicit player behaviour binding (the shipping F5-F8 path) was pressed.
   That is an authoritative player claim and outranks any script claim still
   standing, so it clears ownership. This is not the "reclaim gesture" §6
   declined to add: those bindings already existed and were never removed. */
void Intent_PlayerTookMode(void);

/* Clear script ownership. The only AUTOMATIC caller is a new game, the single
   lifecycle where a previous script's claim is unambiguously meaningless; the
   `intent reset` console verb also calls it as an explicit diagnostic escape.
   NOT called on a cube change (§3's corpus evidence forbids releasing there)
   and NOT on load (§6.2: load is fail-open by omission, deliberately, because
   every attempt to hook it was either path-inconsistent or stranded pad-only
   players). Never a timed release, which the corpus evidence refutes. */
void Intent_ResetOwnership(void);

/* TRUE while a script owns the mode. Exposed for the HUD/instrumentation and
   for tests; callers must not use it to decide policy. */
S32 Intent_ScriptOwns(void);

/* Instrumentation, per §6's standing obligation: the hold was accepted on the
   understanding that it would be measured, because an intolerable hold reads to
   a player as unresponsive controls rather than as a design decision. Counts
   ticks on which the player expressed a movement intent that was refused. */
U32 Intent_RefusedCount(void);
/* Why the most recent refusal happened, for tuning. Static string. */
const char *Intent_LastRefusal(void);
void Intent_ResetStats(void);

/* Called on cube change. Resets the per-scene refusal count ONLY -- ownership
   deliberately survives, per §3. */
void Intent_SceneChanged(void);

/* Master switch. Off leaves the engine in its shipped behaviour exactly, which
   is what keeps Classic comparisons and the pixel-exactness gate meaningful
   while this is being tuned. */
extern S32 IntentLayerEnabled;

#ifdef __cplusplus
}
#endif

#endif /* INPUT_INTENT_H */
