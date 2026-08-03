#!/usr/bin/env bash
# The source half of the contract's readback policy.
#
# research/P3-composition-contract-v6.md §10 asks for two things, not one:
#
#   "all renderer readback operations are instrumented in production builds and
#    asserted zero outside the explicitly scoped capture, test, and
#    failure_snapshot modes, over a full bench route [...] plus a source-policy
#    check forbidding direct readback API calls outside approved files."
#
# The runtime counter is GpuPresent_UnscopedReadbackCount, reported by the `gpu
# status` verb and asserted by bench/p3-gates.sh. It can only count calls that
# go through the wrapper. This script is the other half: it makes a NEW,
# unwrapped call site a build-time failure rather than a silently uncounted
# stall. v3's "exactly one caller" rule was rejected as brittle and weak; this
# pair is what replaced it.
#
# Exit: 0 = policy holds, 1 = an unapproved call site, 2 = setup error.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"

# The only file permitted to call a readback API, and the only function in it
# that may: ReadPixelsScoped, which tags every call with a scope and counts it.
APPROVED_FILE="LIB386/GL/GPU_PRESENT.CPP"

# Readback entry points. glReadPixels is the GLES2 one; the others are the
# desktop and ES3 routes that would bypass it just as effectively, and are
# listed so that reaching for one later is a decision rather than an accident.
PATTERN='glReadPixels|glGetTexImage|glReadnPixels|glMapBufferRange|SDL_RenderReadPixels'

status=0
found=0

# Search the engine's own sources only. Vendored trees (out/, engine-457's
# candidate) are not this build's code and are not this policy's business.
while IFS= read -r hit; do
    file="${hit%%:*}"
    if [ "$file" = "$APPROVED_FILE" ]; then
        continue
    fi
    if [ "$found" -eq 0 ]; then
        echo "readback-policy FAIL: readback API called outside $APPROVED_FILE" >&2
        found=1
        status=1
    fi
    echo "  $hit" >&2
done < <(grep -rnE "$PATTERN" LIB386 SOURCES tools 2>/dev/null \
             --include='*.CPP' --include='*.H' --include='*.C' --include='*.cpp' --include='*.h' \
         | grep -v '^\S*:[0-9]*: *\*' || true)

# And inside the approved file, every call must be the wrapper's own. A second
# call there would be counted by nothing.
calls=$(grep -cE '(^|[^_[:alnum:]])glReadPixels\(' "$APPROVED_FILE" || true)
if [ "$calls" -ne 1 ]; then
    echo "readback-policy FAIL: $APPROVED_FILE has $calls glReadPixels call(s); expected exactly 1 (the scoped wrapper)" >&2
    status=1
fi
if ! grep -q 'static void ReadPixelsScoped' "$APPROVED_FILE"; then
    echo "readback-policy FAIL: the scoped wrapper ReadPixelsScoped is gone from $APPROVED_FILE" >&2
    status=1
fi

if [ "$status" -eq 0 ]; then
    echo "readback-policy PASS: the only readback is $APPROVED_FILE's scoped wrapper"
fi
exit "$status"
