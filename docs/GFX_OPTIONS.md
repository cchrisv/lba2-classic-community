# Graphical quality options

Variables and locations that can be changed or exposed as options to improve graphical quality, increase details and effects, etc.

- DetailLevel and Shadow are stored in lba2.cfg and exposed via the Options menu; see [CONFIG.md](CONFIG.md) for the full key list.

## Toon filter

A Borderlands-style look: colour collapsed onto a few bands, saturation lifted,
and black ink along the edges. On by default. Options → Display toggles it, the
console verb `toon` tunes it, and `ToonFilter` in lba2.cfg persists it — set
`ToonFilter=0`, or turn the menu row off, for the unstylised original picture.

It is a fullscreen pass at the end of the GPU present path
(`LIB386/GL/GPU_PRESENT.CPP`), which is what it can and cannot do:

- **Needs GPU mode.** With `Gpu=0`, or after a session falls back to the
  software presenter, the setting is remembered and saved but nothing draws. The
  menu row says so rather than reading "OFF".
- **Outlines come from two places.** A Sobel over the resolved image's luminance
  works everywhere; a second-difference test over the engine's own 16-bit
  Z-buffer adds geometric edges outdoors. `toon status` reports which fed the
  last frame.
- **The depth half sees the landscape only, not the characters.**
  `AffGrilleExt` draws the horizon, terrain and sky through the
  `FILL_POLY_FOG_ZBUFFER` filler bank, then switches back; `AffScene` then draws
  the sorted actors, sprites, extras and shadows through `FILL_POLY_FOG`, which
  writes no depth. So depth contributes cliff edges and the terrain/sky horizon,
  while every character outline comes from the colour detector. Interiors write
  no depth at all (and that same memory is aliased as `BufCube` / `BufferBrick`
  there, so the filter must not read it — see `SOURCES/TOON_FILTER.CPP`), which
  is why interior outlines are visibly softer.
- **One artifact follows from that.** Because actors do not write depth, the
  Z-buffer under an actor holds the terrain *behind* them, so a cliff edge
  passing behind a character can draw its ink line across the character's body.
  Lowering `toon edge` reduces it. Fixing it properly means giving actors depth,
  which is the GPU geometry renderer, not a filter change.
- **The whole frame is stylised, HUD and menus included**, because they live in
  the same 8-bit `Log` buffer the world does. Separating them needs the GPU
  geometry renderer (PORT_PLAN P5), not a better filter.
- **The colour edge threshold is deliberately high.** The engine shades with
  dithered Gouraud ramps, and a lower threshold reads that dither pattern as ink
  and cross-hatches the entire picture.
- **Verification interaction.** The capture gates read the composite target,
  which is always the unfiltered image, so they are unaffected. The on-screen
  half of Gate 1 compares the window against that composite, which the filter
  legitimately changes — so `gpu verify` refuses to arm while the filter is on
  rather than reporting a mismatch that means nothing. Since the filter is now on
  by default, verifying means `toon off; gpu verify ...`, which is what
  `bench/p3-gates.sh` does on every route it measures.

Costs nothing when off: the pass's target, depth texture and program are
allocated when it is switched on and released when it is switched off. The
default session therefore does carry them, and a session with the filter turned
off is back to the pre-filter allocation baseline exactly.
- `RAIN_RANGE` in `SOURCES/3DEXT/LINERAIN.ASM` controls how far the rain effect is drawn in the original ASM implementation.
- In the community build, the rain line routine is compiled from `SOURCES/3DEXT/LINERAIN.CPP` by default; the ASM file is kept for historical reference. If you want a user-facing option for rain draw distance in modern builds, consider wiring it through the C++ implementation rather than only tweaking the ASM constant.
