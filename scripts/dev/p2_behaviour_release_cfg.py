#!/usr/bin/env python3
"""Control-flow-following evidence for the P2 behaviour-lease release rule.

This closes the one item research/P2-script-release-evidence.md left explicitly
open. That pass walked the STRAIGHT LINE forward from each hero-behaviour write
and, when control left the line, stopped and reported `BRANCHES_AWAY` rather
than guessing -- 46 of 81 sites. The release rule (hold until an explicit
subsequent authoritative write) was therefore chosen against 35 decided sites,
with a standing caveat that following those branches could change the
distribution and force a revisit.

This follows them.

The successor model is deliberately NOT a new invention: it follows the audited
reachability walk in life_scene_audit.py (the block at :569-580) --

    terminal                      -> no successors
    branch_target is not None     -> queue the target
    branch_kind != "unconditional"-> also queue the fallthrough

with the live LM_SWITCH state propagated to both successors exactly as the audit
propagates `outgoing_switch`. So a path this reader explores is a path the
fail-closed scanner already agrees is reachable. Reusing it is the point: a
bespoke CFG here could reach code the audit says is unreachable, and then the two
documents would disagree about the same bytes.

Scope, stated because it bounds every claim made from the output: this follows
control flow WITHIN one Life invocation. It does not queue the entries that
LM_SET_COMPORTEMENT{,_OBJ} install as CFG successors, because those set an
OffsetLife governing a LATER invocation and treating them as successors would
fabricate paths no single tick takes. (They ARE seeded as roots when
reconstructing switch state -- see switch_states_scene -- which is a different
question.) So the output is an account of what a script does before it next
yields, not of whether it ever rewrites on some future tick.

Per site it collects the SET of outcomes reachable from the write, rather than a
single verdict, because that is the shape the design question actually has. The
release rule turns on one thing: can a script hand the mode back on its own? A
site self-releases only if EVERY path from the write rewrites the mode; if even
one path reaches a tick-end with the mode standing, an external rule is still
required for that site.

Outcomes, per path:

    REWRITES        another LM_COMPORTEMENT_HERO -- this path self-releases.
    TICK_ENDS       LM_RETURN / LM_END_COMPORTEMENT -- only this tick's
                    invocation ends; the script resumes next tick from its saved
                    offset, so the mode stands and nothing is yielded.
    SCRIPT_ENDS     LM_END / LM_END_LIFE class -- the mode is the script's final
                    word.
    CHANGES_CUBE    LM_CHANGE_CUBE -- the population a cube-change rule governs.
    LOOP_STANDS     a back edge -- control can circle indefinitely without
                    reaching any terminal, so the mode stands for as long as it
                    does. Never counted as a self-release.
    UNDECIDABLE     a CASE whose live switch state could not be established, or a
                    write whose starting state was never reconstructed. Reported,
                    never guessed: one undecidable path makes the whole site
                    undecidable, which is the fail-closed rule the audit already
                    holds itself to.
    RUNS_OFF        path leaves the script without a terminal.
    BUDGET          node budget exhausted (pathological CFG); reported, not
                    silently truncated.

Emits only structural metadata -- no game bytes.
"""
from __future__ import print_function

import argparse
import importlib.util
import os
import struct
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))


def load_audit_module():
    path = os.path.join(SCRIPT_DIR, "life_scene_audit.py")
    spec = importlib.util.spec_from_file_location("life_scene_audit", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


A = load_audit_module()

SCRIPT_END = {0, 41, 38, 97, 98, 105}
TICK_END = {11, 35}
LM_CHANGE_CUBE = 52
LOCOMOTION = {0, 1, 2, 3}
DEFAULT_BUDGET = 4000


def state_key(pc, switch):
    """Node identity: the program counter AND the live switch state.

    The pc alone is not the whole state. LM_CASE / LM_OR_CASE decode against the
    type of the live LM_SWITCH result, so the same offset reached with different
    switch state is genuinely a different node -- which is why the audit makes
    that state part of entry identity and rejects conflicts
    (life_scene_audit.py:470-476). Merging on pc alone would let one path's
    switch context silently decode another path's CASE.
    """
    if switch is None:
        return (pc, None)
    return (pc, switch["actor"], switch["offset"])


def switch_states_scene(by_actor, scene, budget):
    """Map (actor, offset) -> live LM_SWITCH state, for a whole scene.

    Scene-level rather than per-actor because `LM_SET_COMPORTEMENT_OBJ` installs
    an entry in ANOTHER actor's script (life_scene_audit.py:560). A per-actor
    replay cannot see those incoming cross-actor roots, so offsets only reachable
    that way would be missing from the map -- and a missing offset is exactly the
    erased-state bug this function exists to prevent.

    Returns (states, complete). `complete` is False if any budget exhaustion or
    decode failure truncated the reconstruction, so the caller can refuse to
    substitute a default for a state it never actually established.

    Needed because a behaviour write does NOT clear switch state: the audit
    carries `outgoing_switch = live_switch` through any instruction that is
    neither an LM_SWITCH nor a terminal (life_scene_audit.py:334, :364, :437).
    So a write reached with a switch already live, followed by an LM_CASE, is
    only decodable if the traversal STARTS from that live state. Beginning at
    None erases it and manufactures an undecidable site the audit can decide.

    Rebuilt by replaying the audit's own walk from the actor's entries, rather
    than read out of the audit, because it records only a state *key* per entry
    (`entry_state`), not the state object a decode needs. The audit rejects
    conflicting states at one boundary, so where it succeeds this map is
    well-defined.
    """
    states = {}
    colour = set()
    complete = True
    # The audit seeds every actor at offset 0 (life_scene_audit.py:536) and
    # queues LM_SET_COMPORTEMENT{,_OBJ} targets as fresh entries with no live
    # switch (:557, :560).
    stack = [(actor, 0, None) for actor in by_actor]

    while stack:
        actor, pc, switch = stack.pop()
        key = (actor,) + state_key(pc, switch)
        if key in colour:
            continue
        if len(colour) >= budget:
            complete = False
            break
        colour.add(key)

        data = by_actor.get(actor)
        if data is None or pc >= len(data):
            # A cross-entry naming an actor with no Life blob, or a target past
            # the end of one. The audit fails the SOURCE actor outright for both
            # (life_scene_audit.py:562, :470). This reader cannot fail an actor,
            # so it records that the reconstruction is not complete -- otherwise
            # a root lost here would leave holes that the caller's membership
            # check would attribute to unreachability instead of malformation.
            complete = False
            continue
        try:
            ins = A.decode_instruction(data, scene, actor, pc, switch)
        except A.ParseError:
            # The audit fails this actor outright; record that the map is not a
            # complete reconstruction rather than leaving a hole that reads as
            # "no switch was live here".
            complete = False
            continue
        states.setdefault((actor, pc), switch)

        if ins["local_entry"] is not None:
            stack.append((actor, ins["local_entry"]["target"], None))
        if ins["cross_entry"] is not None:
            entry = ins["cross_entry"]
            stack.append((entry["target_actor"], entry["target"], None))
        if ins["terminal"]:
            continue
        outgoing = ins["outgoing_switch"]
        if ins["branch_target"] is not None:
            stack.append((actor, ins["branch_target"], outgoing))
        if ins["branch_kind"] != "unconditional":
            stack.append((actor, ins["end"], outgoing))

    return (states, complete)


def explore(data, scene, actor, start_offset, budget, start_switch=None):
    """Collect the set of outcomes reachable from the write at start_offset.

    Depth-first with three-colour marking, so a back edge (a cycle) is
    distinguishable from a merge into already-finished ground. That distinction
    is load-bearing: dropping both silently would let a conditional loop whose
    only exit rewrites the mode report as "every path rewrites", when in fact one
    path loops indefinitely with the mode standing.

    Returns (outcomes, nodes_visited, notes).
    """
    try:
        first = A.decode_instruction(data, scene, actor, start_offset, start_switch)
    except A.ParseError as err:
        return ({"UNDECIDABLE"}, 0, [str(err).split(": ", 1)[-1]])

    outcomes = set()
    notes = []
    colour = {}
    nodes = 0

    # (pc, live_switch, phase). The "exit" marker pops after every successor of
    # that node has been explored, which is what turns grey into black.
    stack = [(first["end"], first["outgoing_switch"], "enter")]

    while stack:
        pc, switch, phase = stack.pop()
        key = state_key(pc, switch)

        if phase == "exit":
            colour[key] = "black"
            continue

        seen = colour.get(key)
        if seen == "grey":
            # Back edge: this node is still on the current path, so control can
            # circle here indefinitely without reaching any terminal. The mode
            # stands for as long as it does.
            outcomes.add("LOOP_STANDS")
            continue
        if seen == "black":
            # Merge into finished ground. Its outcomes are already in the set --
            # sound because `outcomes` is a union over the whole site, so a
            # suffix's outcomes do not depend on which prefix reached it.
            continue

        if nodes >= budget:
            outcomes.add("BUDGET")
            notes.append("node budget %d exhausted" % budget)
            break

        colour[key] = "grey"
        nodes += 1
        stack.append((pc, switch, "exit"))

        if pc >= len(data):
            outcomes.add("RUNS_OFF")
            continue

        try:
            ins = A.decode_instruction(data, scene, actor, pc, switch)
        except A.ParseError as err:
            outcomes.add("UNDECIDABLE")
            notes.append(str(err).split(": ", 1)[-1])
            continue

        op = ins["opcode"]

        if op == A.LM_COMPORTEMENT_HERO:
            outcomes.add("REWRITES")
            continue
        if op == LM_CHANGE_CUBE:
            outcomes.add("CHANGES_CUBE")
            continue
        if op in TICK_END:
            outcomes.add("TICK_ENDS")
            continue
        if op in SCRIPT_END or ins["terminal"]:
            outcomes.add("SCRIPT_ENDS")
            continue

        # Successor model, mirroring life_scene_audit.py:569-580, including the
        # switch state it propagates to both successors.
        #
        # local_entry / cross_entry (LM_SET_COMPORTEMENT{,_OBJ}) are deliberately
        # NOT queued. The audit queues them as fresh ENTRIES because they install
        # an OffsetLife that governs a LATER invocation -- they are not successors
        # inside this one, and treating them as such would fabricate paths. Their
        # exclusion is exactly why this reader's scope is "within the current Life
        # invocation" rather than an exhaustive temporal account; see the write-up.
        outgoing = ins["outgoing_switch"]
        if ins["branch_target"] is not None:
            stack.append((ins["branch_target"], outgoing, "enter"))
        if ins["branch_kind"] != "unconditional":
            stack.append((ins["end"], outgoing, "enter"))

    return (outcomes, nodes, notes)


def verdict(outcomes):
    """Reduce a site's outcome set to the answer the design question needs."""
    if not outcomes:
        return "NO_PATHS"
    # Fail closed: one undecidable path makes the site undecidable, regardless of
    # how tidy the other paths look.
    if "UNDECIDABLE" in outcomes:
        return "UNDECIDABLE"
    if "BUDGET" in outcomes:
        return "BUDGET"
    if outcomes == {"REWRITES"}:
        return "SELF_RELEASES"          # every path hands the mode back
    if "REWRITES" in outcomes:
        return "REWRITES_ON_SOME_PATHS"  # an external rule is still required
    if outcomes == {"LOOP_STANDS"}:
        return "LOOPS_MODE_STANDS"
    if outcomes <= {"TICK_ENDS", "LOOP_STANDS"}:
        return "MODE_STANDS_TICK_END"
    if outcomes <= {"TICK_ENDS", "SCRIPT_ENDS", "RUNS_OFF", "LOOP_STANDS"}:
        return "MODE_STANDS"
    if "CHANGES_CUBE" in outcomes:
        return "REACHES_CUBE_CHANGE"
    return "MIXED"


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("scene_hqr", help="path to SCENE.HQR")
    ap.add_argument("--budget", type=int, default=DEFAULT_BUDGET,
                    help="max CFG nodes per site (default %d)" % DEFAULT_BUDGET)
    args = ap.parse_args(argv[1:])

    hqr = A.import_hqr()
    entries, packed = hqr.entries(args.scene_hqr)

    rows = []
    skipped_scenes = 0
    truncated_scenes = []
    for scene in range(A.EXPECTED["scenes"]):
        entry = entries[scene + 1]
        if entry[2] is None:
            skipped_scenes += 1
            continue
        _, offset, size, csize, method = entry
        try:
            blob = hqr.decompress_entry(packed, offset, size, csize, method)
            scripts, _ = A.parse_scene(blob, scene)
        except (IndexError, A.ParseError, struct.error):
            skipped_scenes += 1
            continue
        by_actor = dict(scripts)
        scene_states, states_complete = switch_states_scene(by_actor, scene, args.budget)
        if not states_complete:
            truncated_scenes.append(scene)
        decoded, _gaps = A.decode_scene_lives(scene, scripts)
        for actor, value in decoded.items():
            for ev in value["events"]:
                if ev.get("kind") != "LM_COMPORTEMENT_HERO":
                    continue
                v = ev.get("value")
                if v not in LOCOMOTION:
                    continue
                data = by_actor.get(actor)
                if data is None:
                    continue
                off = ev.get("life_offset")
                if (actor, off) not in scene_states:
                    # The starting switch state was never established for this
                    # offset, so decoding from it would invent one. Fail closed
                    # instead: a substituted default is precisely the bug this
                    # reconstruction exists to prevent.
                    rows.append({"scene": scene, "actor": actor, "offset": off,
                                 "value": v, "outcomes": {"UNDECIDABLE"}, "nodes": 0,
                                 "verdict": "UNDECIDABLE",
                                 "note": "no reconstructed switch state at the write"
                                         + ("" if states_complete else "; reconstruction truncated")})
                    continue
                outcomes, nodes, notes = explore(data, scene, actor, off, args.budget,
                                                 scene_states[(actor, off)])
                rows.append({"scene": scene, "actor": actor, "offset": off,
                             "value": v, "outcomes": outcomes, "nodes": nodes,
                             "verdict": verdict(outcomes),
                             "note": notes[0] if notes else ""})

    print("# P2 — script behaviour-release evidence, following control flow")
    print()
    print("Locomotion-value (0..3) hero-behaviour writes, classified by the SET of outcomes")
    print("reachable from the write across ALL paths the audited reachability model admits.")
    print("This supersedes the straight-line pass's 46 undecided `BRANCHES_AWAY` sites.")
    print("Node budget per site: %d. Scenes not decodable here: %d." % (args.budget, skipped_scenes))
    print("Scenes whose switch-state reconstruction was truncated: %d%s."
          % (len(truncated_scenes),
             "" if not truncated_scenes else " (" + ", ".join(str(x) for x in truncated_scenes[:10]) + ")"))
    print()
    if not rows:
        print("No locomotion-value writes found.")
        return 0

    counts = {}
    for r in rows:
        counts[r["verdict"]] = counts.get(r["verdict"], 0) + 1
    print("| verdict | sites |")
    print("|---|---|")
    for k in sorted(counts, key=lambda k: -counts[k]):
        print("| %s | %d |" % (k, counts[k]))
    print()

    self_release = counts.get("SELF_RELEASES", 0)
    partial = counts.get("REWRITES_ON_SOME_PATHS", 0)
    print("**Sites that self-release on every path: %d.**" % self_release)
    print("**Sites that rewrite on some path but not all: %d.**" % partial)
    print("Any site not in those two rows needs an external release rule.")
    print()

    print("| scene | actor | offset | value | verdict | outcomes | nodes | note |")
    print("|---|---|---|---|---|---|---|---|")
    for r in sorted(rows, key=lambda r: (r["scene"], r["actor"], r["offset"])):
        print("| %d | %d | %s | %d | %s | %s | %d | %s |" %
              (r["scene"], r["actor"], r["offset"], r["value"], r["verdict"],
               " ".join(sorted(r["outcomes"])), r["nodes"], r["note"]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
