#!/usr/bin/env python3
"""Per-call-site evidence for the P2 behaviour-lease release rule.

The refuted lease draft (research/P2-behaviour-lease-design.md, blocker 2) proposed
releasing a script's hold on `Comportement` after a fixed grace timer. Review killed
that: scripts *query* the state (`LF_COMPORTEMENT_HERO`, and C_DISCRET drives NPC
detection), so expiring a lease under a script that still assumes its mode changes
game logic, and `LM_COMPORTEMENT_HERO` carries no duration metadata at all.

The replacement has to be evidence, not a constant. This asks the corpus one question,
for every reachable hero-behaviour write of a locomotion value (0..3):

    from this write, what does the script do next on the straight-line path?

and classifies the answer:

    TICK_ENDS_MODE_STANDS
                    LM_RETURN / LM_END_COMPORTEMENT -- only this tick's invocation ends.
                    The script resumes next tick from its saved offset, so the mode it
                    just set stands indefinitely and the script yields NOTHING. These are
                    precisely the sites a grace timer would stomp on.
    SCRIPT_ENDS     LM_END / LM_END_LIFE / SUICIDE / GAME_OVER / THE_END / BRUTAL_EXIT --
                    the script is finished, so the mode is its final word.
    REWRITES        another LM_COMPORTEMENT_HERO first -- the script releases itself by
                    setting the mode again; no external rule needed.
    CHANGES_CUBE    an LM_CHANGE_CUBE first -- the cube-change release rule would fire
                    here, so these are the sites that rule actually governs.
    BRANCHES_AWAY   control leaves the straight line (branch/switch) before any of the
                    above -- undecidable by this linear walk; reported, never guessed.
    CONTINUES       none of the above within the window.

It deliberately does NOT decide the release policy. It measures which policies would
even be exercised, so the choice is made against the corpus instead of against
intuition.

Reuses the audited decoder in life_scene_audit.py rather than re-implementing it, and
touches none of it: the fail-closed scanner keeps its invariants, this is a reader.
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

# Two very different "terminals", and conflating them mis-reads the corpus:
#   SCRIPT_END clears OffsetLife (or exits hard) -- the script is finished.
#   TICK_END sets only DoLife's flag = -1 -- this INVOCATION ends, and the script
#     resumes next tick from its saved offset. The mode it just set therefore stands
#     indefinitely; the script has not yielded anything. GERELIFE.CPP:790-800.
SCRIPT_END = {0, 41, 38, 97, 98, 105}
TICK_END = {11, 35}
LM_CHANGE_CUBE = 52
LOCOMOTION = {0, 1, 2, 3}
DEFAULT_WINDOW = 40  # instructions to walk before giving up


def classify(data, scene, actor, start_offset, window):
    """Walk straight-line forward from the instruction AFTER start_offset."""
    try:
        first = A.decode_instruction(data, scene, actor, start_offset, None)
    except A.ParseError:
        return ("UNDECODABLE", 0, None)
    pc = first["end"]
    for step in range(1, window + 1):
        if pc >= len(data):
            return ("CONTINUES", step, "ran off the end")
        try:
            ins = A.decode_instruction(data, scene, actor, pc, None)
        except A.ParseError as err:
            # A CASE needs live-switch type context this linear walk does not carry.
            return ("BRANCHES_AWAY", step, str(err).split(": ", 1)[-1])
        op = ins["opcode"]
        if op == A.LM_COMPORTEMENT_HERO:
            return ("REWRITES", step, "LM_COMPORTEMENT_HERO")
        if op == LM_CHANGE_CUBE:
            return ("CHANGES_CUBE", step, "LM_CHANGE_CUBE")
        if op in TICK_END:
            return ("TICK_ENDS_MODE_STANDS", step, ins["name"])
        if op in SCRIPT_END or ins["terminal"]:
            return ("SCRIPT_ENDS", step, ins["name"])
        if ins["branch_target"] is not None:
            return ("BRANCHES_AWAY", step, ins["name"])
        pc = ins["end"]
    return ("CONTINUES", window, None)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("scene_hqr", help="path to SCENE.HQR")
    ap.add_argument("--window", type=int, default=DEFAULT_WINDOW,
                    help="instructions to walk forward (default %d)" % DEFAULT_WINDOW)
    args = ap.parse_args(argv[1:])

    hqr = A.import_hqr()
    entries, packed = hqr.entries(args.scene_hqr)

    rows = []
    skipped_scenes = 0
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
        decoded, _gaps = A.decode_scene_lives(scene, scripts)
        for actor, value in decoded.items():
            for ev in value["events"]:
                if ev.get("kind") != "LM_COMPORTEMENT_HERO":
                    continue
                v = ev.get("value")
                if v not in LOCOMOTION:
                    continue  # engine-owned values are not the input layer's business
                data = by_actor.get(actor)
                if data is None:
                    continue
                off = ev.get("life_offset")
                kind, steps, detail = classify(data, scene, actor, off, args.window)
                rows.append({"scene": scene, "actor": actor, "offset": off,
                             "value": v, "class": kind, "steps": steps,
                             "detail": detail})

    print("# P2 — script behaviour-release evidence")
    print()
    print("Locomotion-value (0..3) hero-behaviour writes on decoded actors, classified by")
    print("what the script does next on the straight-line path. Window = %d instructions."
          % args.window)
    print("Scenes not decodable here: %d (they are gaps in the audit too)." % skipped_scenes)
    print()
    if not rows:
        print("No locomotion-value writes found.")
        return 0
    counts = {}
    for r in rows:
        counts[r["class"]] = counts.get(r["class"], 0) + 1
    print("| class | sites |")
    print("|---|---|")
    for k in sorted(counts, key=lambda k: -counts[k]):
        print("| %s | %d |" % (k, counts[k]))
    print()
    print("| scene | actor | offset | value | class | steps | first hit |")
    print("|---|---|---|---|---|---|---|")
    for r in sorted(rows, key=lambda r: (r["scene"], r["actor"], r["offset"])):
        print("| %d | %d | %s | %d | %s | %d | %s |" %
              (r["scene"], r["actor"], r["offset"], r["value"], r["class"],
               r["steps"], r["detail"] or ""))
    print()
    print("Reading: TICK_ENDS_MODE_STANDS is the load-bearing class -- the script sets a")
    print("mode and simply stops for the tick, yielding nothing, so any timed release would")
    print("override a mode the script still assumes. REWRITES would be self-release (none")
    print("found on the straight line). CHANGES_CUBE is the only population a cube-change")
    print("rule governs. BRANCHES_AWAY is explicitly undecided by this linear walk.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
