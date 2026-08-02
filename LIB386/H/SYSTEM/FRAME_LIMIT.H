#ifndef SYSTEM_FRAME_LIMIT_H
#define SYSTEM_FRAME_LIMIT_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure deadline scheduler for the present-side frame limiter (no SDL, no
   clock: the caller supplies "now" and performs the wait), so the state
   machine is host-testable on its own.

   Contract, per presented frame, called BEFORE the present:
   - periodNs == 0 (limiter off): returns 0 and resets *deadlineNs to 0, so
     re-enabling re-anchors cleanly.
   - *deadlineNs == 0 (fresh/re-enabled): present immediately; the next
     deadline is one period from now.
   - Early (now < deadline): wait until the deadline, then advance it by
     exactly one period -- drift-free pacing (deadlines form an arithmetic
     sequence, unaffected by scheduler wake-up slack).
   - Late by at most FRAME_LIMIT_REANCHOR_PERIODS periods: present
     immediately and advance the deadline by one period, letting the
     sequence absorb small overruns without oscillating.
   - Late by more than that (scene hitch, window drag, suspend): re-anchor
     one period from now instead of sprinting through the backlog. Because
     the wait runs before the present, the frame after a re-anchor is still
     paced -- a stall can never produce a burst pair on screen.

   Returns the nanoseconds the caller must wait before presenting. */

#define FRAME_LIMIT_REANCHOR_PERIODS 2

U64 FrameLimit_PlanWait(U64 nowNs, U64 periodNs, U64 *deadlineNs);

#ifdef __cplusplus
}
#endif

#endif /* SYSTEM_FRAME_LIMIT_H */
