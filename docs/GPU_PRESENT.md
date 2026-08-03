# The GPU present path (P3)

What it is, how to drive it, and what its evidence does and does not say.
The binding design is [research/P3-composition-contract-v6.md](../../research/P3-composition-contract-v6.md);
this describes what was built to it.

## What moved

The engine still produces a complete 8-bit frame (`Log`) and a 256-entry
palette every frame. What changed is everything after that:

| | before | now, in GPU mode |
|---|---|---|
| 8-bit → ARGB | CPU loop over every pixel | one texture lookup in a shader |
| console panel | CPU blend into the ARGB buffer | an op image uploaded as a texture, applied on the GPU |
| touch overlay | CPU per-button rasterisation | a pixel classification uploaded once per resolution, applied on the GPU |
| present | SDL streaming texture | a framebuffer object at native size, blitted into the letterbox rect |

The 3D world is unchanged. This is stage 1 only — the picture the software
renderer already produced, delivered differently. Geometry is P5.

## Turning it on and off

GPU mode is **on by default** (owner decision, 2026-08-03).

```bash
lba2cc --gpu off     # the software presenter, and the reference everything is measured against
```

`Gpu=0` in `lba2.cfg` does the same. It is read before the window is created,
because `SDL_WINDOW_OPENGL` cannot be added to an existing window.

At runtime, `gpu off` in the console hands the session over to the software
presenter permanently. There is no way back without a restart, deliberately:
retrying a path that has already failed hard, mid-session, risks oscillating
between renderers while the player is trying to play.

## Why it is exact

Nothing is computed on the GPU that could be wrong by a rounding.

* The palette is a lookup: index k reaches texel k, by the rule documented at
  the top of `LIB386/GL/GPU_PRESENT.CPP`.
* Every overlay blend is a **row of a lookup table** generated from the CPU's
  own expressions (`SOURCES/GPU_OVERLAY_BLEND.CPP`). The console's darken is
  `floor(base * 3 / 5)`; each touch operation has a compile-time constant source
  and alpha. All are functions of the destination byte alone, so each collapses
  to 256 entries and the GPU indexes the answer instead of evaluating it. No
  GLES2 precision guarantee is involved, because no arithmetic is performed.
* Per-button sequences compose into single rows, so the CPU's ordering — fill,
  then a second complete filled rounded rect, then the label, per button — is
  preserved without three passes.

The one thing the GPU must get right is **addressing**: which texel a fragment
reads. At 1920 wide, adjacent texels are 5.2e-4 apart in normalised
coordinates, and GLSL ES guarantees `mediump` only about 9.8e-4 of relative
precision. Init therefore requires `highp` in fragment shaders and refuses the
GPU path without it, rather than drawing a subtly smeared picture.

## Failure

`LIB386/SYSTEM/GPU_PRESENT_STATE.CPP` holds the contract's §7 table as a pure
function. The rules that are easy to get wrong:

* A present failure puts the software frame out **in the same present call**,
  not after a recovery attempt.
* A resize that **rolls back cleanly stays in `gpu_active`**. Tearing down
  known-good resources under transient memory pressure is how a session ends up
  permanently in software.
* `software_fallback` is terminal for the session, and handing over is
  transactional: the SDL renderer is created *before* the GL context is
  destroyed, so a window that will not give us a renderer keeps the context it
  has.
* The fallback is announced to the player **once per session** — a flapping
  driver produces one message, not a loop, while a silent degradation still
  becomes visible.

## The `gpu` console verb

```
gpu                                  status
gpu off                              hand over to software, for the session
gpu overlays [0|1]                   open the console and activate the touch layer
gpu verify <dir> [count] [stride] [mode]
                                     run Gate 1a/1b + the on-screen and trace
                                     checks on real presented frames.
                                     mode 1 = a context-loss cycle after each
                                     measured frame (needs count >= 11);
                                     mode 2 = walk the §8 matrix's twelve modes
gpu resizematrix [dir]               all 132 ordered pairs of the twelve modes
gpu rollback <point> [dir]           arm a failure at a named allocation point,
                                     attempt a resize, and prove the rollback
gpu losscontext [n]                  destroy and recreate the context n times
gpu failat <point> | fired | clearfail | reset
```

Named failure points: `index_texture`, `composite_target`, `overlay_atlas`,
`staging_buffer`, `transform_state`. Names rather than indices because
allocation order shifts across backends and caching can skip a numbered stage.

## Running the gates

```bash
bash bench/p3-gates.sh --out evidence/
```

One command, the shipping binary, ordinary console verbs. It runs Gate 1a/1b
plus the on-screen and trace checks on the ordinary gameplay route and at all
twelve §8 modes, a palette fade, ten context-loss cycles, the 132 resize pairs,
the five named rollback points, the readback policy (runtime counter and the
source check), the terminal fallback, AT-4, AT-6 and the host tests.

```bash
bash bench/p3-perf.sh --serial emulator-5554 --apk <apk> --runs 5
```

The performance comparison. **This is the one gate that does not pass** — see
below.

## What the evidence says, and what it does not

**Byte-exactness is measured, not argued.** Gate 1a compares the GPU's base
palette resolve against the CPU's; Gate 1b compares the full composite. Both
run on frames the game actually presented, in the shipping binary, with the
console open and the touch layer active — because a test-only compositor emits
perfect traces while drawing nothing, which is why the contract forbids an
oracle harness.

**The screen is looked at.** The composite target is not the screen: the
letterbox, the scale and the orientation sit between them. The first version of
this presenter drew the picture **upside down** and every byte-exact gate passed,
because the capture flipped the other way. The drawable is now read before the
swap and compared against the composite, sampling in the screen's direction so
the check works at any scale.

**Placement is proved elsewhere.** The on-screen check uses the same letterbox
rect the blit used, so it cannot catch a rect that function computed wrongly.
`tests/present_rect` pins that function to SDL's own geometry bit for bit across
the twelve modes, which is what makes the mouse and the picture agree — and what
lets the presenter change hands mid-session without either moving.

**Performance does not pass.** On the emulator, over one row, five measured runs
per arm, the GPU path's p95 frame time is +7.8% (inside the contract's 10%
budget) but its count of frames over 33 ms rises from a median of 0 to 5, where
the budget is +1. The long frames are spread through the run, not clustered at
startup, so this is steady-state and not a warm-up artefact.

The emulator is ANGLE/SwiftShader on an M-series Mac: a software rasteriser
pretending to be a GPU, so the composite and blit passes are pure added CPU work
there. It is reasonable to expect this to reverse on a real GPU — and that
expectation is **unverified**, because physical hardware is out of scope
(PORT_PLAN §3). The contract is explicit that this gate "cannot detect a subtly
wrong driver, only a slower one". On the only measurement available, it is
slower on that sub-criterion. That is the state; it is a decision for the owner,
not something to be explained away.

Also outstanding: the run above covers **one row**. The full P0 scene/UI corpus
is 45 rows and takes hours; `bench/p3-perf.sh --rows` takes a file of them.
