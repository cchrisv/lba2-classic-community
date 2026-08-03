#!/usr/bin/env python3
"""Decide P2's open question: can the input layer run inside a behaviour transition?

research/P2-behaviour-lease-design-v2.md §2 lists six setter-then-fixup windows --
places where `SetComportement` lands before the transition it belongs to has
finished, so the global briefly describes a state the hero is not yet in. Whether
any of them needs a transaction bracket turns on one question, and the document
is explicit that it is unanswered:

    is input sampled, or the input layer invoked, between the setter and the
    fixup?

If not, the transition completes atomically with respect to the player and a
bracket is cost without safety. An earlier version of that document asserted
LeaveBuggy was observable via MenuComportement; review showed the modal samples
input inside a loop that has already exited by the time LeaveBuggy is called, and
the claim was withdrawn. This answers the question by construction instead of by
argument.

WHAT THIS ACTUALLY DECIDES, stated before the method because it bounds every
result below. The tool detects whether input is **sampled** inside a window. That
is a NECESSARY condition for the input layer to observe the window, not a
sufficient one: sampling refreshes the `Input` bitmask, whereas the layer writing
`Comportement` additionally requires the layer's own code to run, which happens
from MainLoop rather than from inside these transitions.

So the result splits the windows, it does not close the question:

  * **no sampling in the window** -> the layer cannot observe it by any path this
    analysis can see, so no bracket is needed there;
  * **sampling in the window** -> the necessary condition holds and the window
    needs the runtime probe (acceptance test 3) to say whether the layer can
    actually write.

METHOD. Build a call graph over the engine sources, mark every function that
transitively reaches an input sample, then ask -- for each window -- whether any
call in the span between setter and fixup is such a function.

Note that `InitWaitNoInput` is a MACRO expanding to `GetInput(inputs)`
(`SOURCES/INPUT.H:75`), so a window calling it really does sample input even
though the name suggests it merely arms a flag. That is why it is seeded.

The pump set bottoms out at SDL:

    SDL_PumpEvents / SDL_PollEvent / SDL_WaitEvent   (LIB386/SYSTEM/EVENTS.CPP,
                                                      LIB386/SYSTEM/KEYBOARD.CPP)

plus the engine-level samplers that reach them (MyGetInput, GetInput, GetJoys,
KeyDown, ReadKeyboard). Seeding both levels means a window is flagged whether it
pumps SDL directly or goes through the engine's own input layer.

FAIL-CLOSED, deliberately. The parser is a brace matcher over C++ text, not a
compiler:

  * a call it cannot resolve to a known definition is reported as UNRESOLVED
    rather than assumed safe -- an unresolved call could be the one that pumps;
  * indirect calls through function pointers are invisible to it, and that limit
    is reported rather than glossed;
  * so a window is only declared CLEAN when every call in it resolves AND none
    reaches a pump.

A CLEAN result is therefore evidence that no bracket is needed for that window;
an UNRESOLVED or REACHES result names exactly what to look at next. Neither is a
licence to skip the runtime probe in that document's acceptance test 3 -- static
reachability cannot see a call made through a pointer.

Emits only structural metadata -- no game bytes.
"""
from __future__ import print_function

import os
import re
import sys

ENGINE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# Seeds: SDL primitives plus the engine samplers that reach them.
PUMPS = {
    "SDL_PumpEvents", "SDL_PollEvent", "SDL_WaitEvent",
    "MyGetInput", "GetInput", "GetJoys", "KeyDown", "ReadKeyboard",
    "WaitNoInput", "WaitInput", "InitWaitNoInput", "InitWaitNoKey",
}

# The windows from P2-behaviour-lease-design-v2.md §2. `end` is the last line of
# the transition; where the document says only "setup continues after", the end
# is the closing line of the enclosing function.
WINDOWS = [
    ("LeaveBuggy",        "SOURCES/BUGGY.CPP",   203, 222),
    ("TakeBuggy",         "SOURCES/BUGGY.CPP",   135, 172),
    ("LM_RESTORE_HERO",   "SOURCES/GERELIFE.CPP", 2287, 2292),
    ("RestartPerso",      "SOURCES/OBJECT.CPP",   940, 1000),
    ("ChangeCube",        "SOURCES/OBJECT.CPP",  1412, 1424),
    ("Inventory 1547",    "SOURCES/PERSO.CPP",   1547, 1552),
    ("Inventory 1555",    "SOURCES/PERSO.CPP",   1555, 1562),
    ("Inventory 1607",    "SOURCES/PERSO.CPP",   1607, 1613),
    ("Inventory 1660",    "SOURCES/PERSO.CPP",   1660, 1665),
    ("Inventory 1672",    "SOURCES/PERSO.CPP",   1672, 1677),
    ("Inventory 1684",    "SOURCES/PERSO.CPP",   1684, 1689),
    ("Inventory 1707",    "SOURCES/PERSO.CPP",   1707, 1712),
    ("Inventory 1719",    "SOURCES/PERSO.CPP",   1719, 1724),
    ("Inventory 1734",    "SOURCES/PERSO.CPP",   1734, 1743),
    ("Inventory 1799",    "SOURCES/PERSO.CPP",   1799, 1805),
]

DEF_START_RE = re.compile(r'^[A-Za-z_][\w\s\*&:<>,]*?\b(\w+)\s*\(')
MACRO_RE = re.compile(r'^\s*#\s*define\s+(\w+)\s*\(([^)]*)\)\s*(.*)$')
CALL_RE = re.compile(r'\b([A-Za-z_]\w*)\s*\(')

KEYWORDS = {
    "if", "for", "while", "switch", "return", "sizeof", "do", "else", "case",
    "catch", "throw", "new", "delete", "AND", "OR", "NOT", "defined",
}

# Symbols with no in-tree definition that are nonetheless known not to sample
# input. Listed explicitly, with the reason, rather than silently dropped: an
# unresolved symbol is the one thing that could hide a pump, so each exemption
# should be arguable.
BENIGN = {
    # C library: pure memory/string/arithmetic, no I/O of any kind.
    "memset", "memcpy", "memmove", "memcmp", "strlen", "strcpy", "strncpy",
    "strcmp", "strcat", "sprintf", "snprintf", "abs", "labs", "atoi", "rand",
    "malloc", "free", "qsort", "sqrt", "floor", "ceil",
    # NUM_SAMPLE(bank, id) computes a sample identifier for the audio mixer. It
    # has no definition in this tree (generated header), but every use is an
    # integer assigned to a sample id -- see BUGGY.CPP:146 -- so it cannot pump.
    "NUM_SAMPLE",
}


def source_files():
    out = []
    for base in ("SOURCES", "LIB386"):
        for dirpath, _dirs, names in os.walk(os.path.join(ENGINE, base)):
            for n in names:
                if n.endswith((".CPP", ".cpp", ".H", ".h")):
                    out.append(os.path.join(dirpath, n))
    return out


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    text = re.sub(r'//[^\n]*', '', text)
    return text


def index_functions(paths):
    """name -> body text. Handles multi-line signatures and function macros.

    An earlier version matched only single-line signatures, so every definition
    written as `void InitBody(U8 gennewbody,` + continuation was invisible and
    its callers came back UNRESOLVED. Function-like macros are indexed too: they
    expand to calls the caller really makes, and INPUT.H:75's InitWaitNoInput ->
    GetInput is exactly such a case.
    """
    defs = {}
    bodies = {}
    for path in paths:
        try:
            raw = open(path, errors="replace").read()
        except OSError:
            continue
        lines = strip_comments(raw).split("\n")
        i = 0
        while i < len(lines):
            line = lines[i]

            m = MACRO_RE.match(line)
            if m and m.group(1) not in KEYWORDS:
                text = m.group(3)
                j = i
                while text.rstrip().endswith("\\") and j + 1 < len(lines):
                    j += 1
                    text += "\n" + lines[j]
                defs.setdefault(m.group(1), []).append((path, i + 1, j + 1))
                bodies.setdefault(m.group(1), []).append(text)
                i = j + 1
                continue

            m = DEF_START_RE.match(line)
            if m and m.group(1) not in KEYWORDS and not line.rstrip().endswith(";"):
                # Accumulate until the signature's parens balance, then require {
                depth = line.count("(") - line.count(")")
                j = i
                sig = line
                while depth > 0 and j + 1 < len(lines) and j - i < 12:
                    j += 1
                    sig += " " + lines[j]
                    depth += lines[j].count("(") - lines[j].count(")")
                tail = sig.split(")")[-1]
                # The brace may sit on the following line (`void\tClearExtra()`
                # then `{`), which an earlier version required to be inline and
                # so failed to index.
                if depth == 0 and "{" not in tail and ";" not in tail.strip() \
                        and j + 1 < len(lines) and lines[j + 1].strip() == "{":
                    j += 1
                    sig += " {"
                    tail = "{"
                if depth == 0 and "{" in tail and ";" not in tail:
                    brace = sig.count("{") - sig.count("}")
                    k = j
                    while brace > 0 and k + 1 < len(lines):
                        k += 1
                        brace += lines[k].count("{") - lines[k].count("}")
                    defs.setdefault(m.group(1), []).append((path, i + 1, k + 1))
                    bodies.setdefault(m.group(1), []).append("\n".join(lines[i:k + 1]))
                    i = k + 1
                    continue
            i += 1
    return defs, bodies


def calls_in(text):
    return {c for c in CALL_RE.findall(text) if c not in KEYWORDS}


def main():
    paths = source_files()
    defs, bodies = index_functions(paths)

    # Transitive closure: which functions reach a pump?
    reaches = set(n for n in PUMPS if n in defs) | (PUMPS & set(defs))
    reaches |= {p for p in PUMPS}
    changed = True
    while changed:
        changed = False
        for name, texts in bodies.items():
            if name in reaches:
                continue
            for t in texts:
                if calls_in(t) & reaches:
                    reaches.add(name)
                    changed = True
                    break

    print("# P2 — transition-window observability")
    print()
    print("Can the input layer run between a behaviour setter and its fixup?")
    print("Functions indexed: %d. Functions reaching an input pump: %d."
          % (len(defs), len(reaches & set(defs))))
    print()
    print("| window | file:lines | verdict | calls sampling input | unresolved |")
    print("|---|---|---|---|---|")

    clean = flagged = unresolved_total = 0
    for label, rel, start, end in WINDOWS:
        path = os.path.join(ENGINE, rel)
        try:
            lines = strip_comments(open(path, errors="replace").read()).split("\n")
        except OSError:
            print("| %s | %s:%d-%d | FILE MISSING | | |" % (label, rel, start, end))
            continue
        span = "\n".join(lines[start:end])   # strictly AFTER the setter line
        called = calls_in(span)
        hits = sorted(c for c in called if c in reaches)
        unknown = sorted(c for c in called
                         if c not in defs and c not in reaches and c not in BENIGN)
        if hits:
            verdict = "**SAMPLES INPUT**"
            flagged += 1
        elif unknown:
            verdict = "UNRESOLVED"
        else:
            verdict = "CLEAN"
            clean += 1
        unresolved_total += len(unknown)
        print("| %s | `%s:%d-%d` | %s | %s | %s |"
              % (label, os.path.basename(rel), start, end, verdict,
                 ", ".join(hits) if hits else "—",
                 ", ".join(unknown[:6]) + ("…" if len(unknown) > 6 else "") if unknown else "—"))

    print()
    print("NO SAMPLING: %d   SAMPLES INPUT: %d   (of %d windows)" % (clean, flagged, len(WINDOWS)))
    print()
    print("CLEAN = every call resolved and none samples input, so the input layer cannot")
    print("observe that window by any path visible here and needs no bracket. SAMPLES INPUT")
    print("means only the NECESSARY condition holds -- the window still needs acceptance")
    print("test 3's runtime probe to say whether the layer can actually write. UNRESOLVED")
    print("names calls this parser could not tie to a definition, reported rather than")
    print("assumed safe. Indirect calls through function pointers are invisible throughout.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
