# reaction — synth specification

One key plays a whole dub-techno chord: detuned band-limited saws plus a sub-octave organ sine, through a
biting resonant low-pass, with drift and early-90s PCM grit. Mono output. The OP-XY's stock amp
envelope, track filter, LFO, sends and mixer follow the engine, so the engine makes only the raw stab.

Target sound: `../reference/reaction_render.py` renders the Reaction multisample this engine replaces.
Use it for A/B listening and as the numeric reference for every value marked *(ref)*.

SDK: `staging`, `machine.json` `"sdk": "1.8"`. Read `open-xy/docs/api.md`, `display.md` and `ux.md`.

## 1. Controls (final — already in `definition.json`)

Eight controls, two pages (`"press": "page"`; any encoder press switches all four).
Header titles are lowercase.

| Slot | Page / pos | id | Mapping | Default | Engine meaning |
|---|---|---|---|---|---|
| 0 | 1 / 1 | seed | enum 1..64 | 9 | voicing start (§3) |
| 1 | 1 / 2 | bite | 0..1 | 0.60 | filter-envelope depth (§6) |
| 2 | 1 / 3 | drift | 0..1 | 0.35 | detune + wander (§4) |
| 3 | 1 / 4 | organ | 0..1 | 0.20 | saw ↔ sub-octave organ sine (§5) |
| 4 | 2 / 1 | field | enum clstr min3 maj3 4ths 5ths 6ths oct spars | maj3 | voicing spacing (§3) |
| 5 | 2 / 2 | tone | exp 200..8000 Hz | 0.32 (≈650 Hz) | filter base cutoff (§6) |
| 6 | 2 / 3 | age | 0..1 | 0.30 | decimation + bit loss (§7) |
| 7 | 2 / 4 | breath | 0..1 | 0.25 | attack noise burst (§5) |

Enum decode: match the SDK's Q31→Q15 enum quantisation (see how `macroosc/engine.cpp` reads its enum).
Smooth every continuous control with a one-pole toward its target each sample or block (as fm2op does).

## 2. Data formats and helpers

- Audio inside the voice: Q31, nominal ≤ ±0.25 FS before the final gain. Final output must never exceed
  the declared `outputPeakQ31`. Set `outputPeakQ31` to `536870912` (0.25 FS) and make the final stage a
  soft clip at that level. Update `tests/sound.cpp`'s bound to the same number.
- Multiplies: `opxy::q31::multiply` and friends from `<opxy/q31.hpp>`. No 64-bit arithmetic, no float,
  no division in the sample loop (one divide per block is acceptable).
- Interval ratios: unsigned Q28 (`round(2^(s/12) * 2^28)`, s ∈ −12..+35 so ratios 0.5..7.6).
- `mul_u32_q28(inc, ratio)`: 32×32→high bits via 16-bit halves. Unit-test it against `double` for
  every ratio and 20 increments from 20 Hz to 5 kHz: error ≤ 1 part in 2^20.

## 3. Seed and field: voicings grown by reaction-diffusion (per block)

Read `pitch[0]` once per block (bends at 1.45 ms granularity are fine). Play at most **4** notes
(2026-11-03: was 5; a voice costs about 0.8% of the block budget per tone).

The chord is not a hand table: `tools/rd_voicings.py` grows each voicing on a 1-D Gray-Scott line
(F .04, k .06, Du .1, Dv .05, no-flux ends, 4000 steps) around the played note, and its settled spots
are the chord tones.

- **Field** (8) sets the regime: how many cells make one semitone (wavelength 9.46 cells ÷ the target
  gap), so spots settle about that many semitones apart: `clstr` 2, `min3` 3, `maj3` 4, `4ths` 5,
  `5ths` 7, `6ths` 9, `oct` 12; `spars` uses kill .0625, so only a few irregular spots survive.
- **Seed** (64) sets the start: a seed at the root cell plus 1–4 random ones, a lumpy feed landscape
  (three smooth sine waves) that spaces spots unevenly, and a ±12% detune of the semitone lattice.
- **Tones:** the spot nearest the root cell is the root (0). Then the nearest others, above the root
  preferred (a note below costs three times its distance), up to four, inside −12..+35. A lone root
  gets its octave.

64 × 8 = 512 voicings (384 distinct), from familiar m7-like stacks to experimental clusters and
sparse dyads. The generator measures the mean gap per field and checks every voicing (root
present, 2–4 distinct tones, in range). Precompute `semis_flat[512 × 4]` + `note_count[512]` (index
seed × 8 + field) and a const `ratio_q28[48]` (index s+12).
Per block: `inc[n] = mul_u32_q28(pitch[0], ratio_q28[semis+12])`.

## 4. Oscillators

**As built (2026-11-03), superseding the table plan below:** one phase accumulator per note and
polyBLEP saws. The second saw is the first read at a phase offset that grows each block by the detune's
block of phase, `inc × (det_b − det_a) × 64`: the same beating as a detuned pair, from one accumulator. A
branch-free pass adds the plain ramps; a fix-up visits only the samples within one increment of a wrap and
swaps in the polyBLEP-corrected value (exact, since the mix only adds).

- Per note two saws, detuned by ±`d` cents, `d = 2 + 13 × drift` *(ref 7 c at default)*. Precompute the
  two detune ratios in Q28 per block (table over d in 0.25-cent steps or a short polynomial).
- **Band-limited saw tables**: 11 octave tables × 512 points + 1 guard, int16, additive saw with
  harmonics up to 0.45 × 44100 Hz for the highest fundamental each table serves (~11 KiB const).
  Table index from the increment's leading zeros (`__builtin_clz` works with clang for both targets;
  if not, a 32-entry branch-free compare chain). Linear interpolation on the top bits of the phase.
- **Drift wander**: per-voice 16-bit Galois LFSR stepped once per block drives a one-pole random walk
  (≈0.7 Hz corner) scaled to ±1.4 c × drift, added to both detune ratios *(ref 0.08 % wobble)*.
- Generate `tables.h` with `tools/gen_tables.py` (repo `tools/` is excluded from machine sources).
  Commit the generated header; never generate at build time.

## 5. Organ layer and breath

- Organ (revision 9, 2026-11-05): **one** sine an octave below the played note (its own phase, `organ_phase`),
  at the root tone's level (Breath included), computed (`osc_sine`: parabola + one correction, 3rd harmonic
  about −55 dB). Saws × (1 − 0.6·organ); the sine × organ·(1.4 − 0.6·organ) × count × 0.485, so it is as loud
  at every chord size as the old per-tone octave-up sines were on three tones: silent and skipped at 0.
  It was an octave-up sine per tone read from a 4096-entry table; the table sat in the module's DDR and
  missed the cache on nearly every read, ~2.2% of the block on the device (rd-008-cpu-run-1).
- The saw pair's and the organ's 64-sample passes are their own functions (`saw_pass`, `sine_pass`), so
  GCC makes them zero-overhead hardware loops; the polyBLEP wrap search divides by six shift-and-subtract
  steps instead of `___udivsi3` (exact).
- Sum notes and scale by `1/count` (table of five reciprocals).
- Breath: LFSR white noise × envelope starting at `0.5 × breath` on `start()`, decaying with τ = 12 ms
  (per-sample Q31 coefficient 0.998112) *(ref 0.25, 12 ms)*.
- **Living chord** (Breath also sets this): a 48-cell Gray-Scott ring in the voice, four cells per
  interval above the root (the screen's pitch-class circle). Each chord tone re-seeds its cells
  `(0.1 + 0.4 × breath)` times a second; a spot eats that interval's substrate `u`, so the tone's
  level `1 − breath × (1 − mean u)` fades until the spot dies, and spots spreading to a neighbour
  interval fade both. Q15, F .035, k .062, Du .2, Dv .1, stepped every other block: at Breath 1 a
  tone dips to about 13% and is present about 70–90% of the time; at Breath 0 nothing moves. A new
  note starts with every tone present. Test 7 reads the applied levels (the detuned pair's beating
  hides them in a spectrum).

## 6. Bite filter

TPT state-variable low-pass (Zavalishin/Simper form), resonance Q = 1.4 (k = 0.714).

- Envelope `benv`: set to 1.0 on `start()`, multiply by a per-sample coefficient for τ = 110 ms.
- Cutoff per block: `fc = tone_hz × (1 + 6.5 × bite × benv) × 2^((note − 60)/24)` (50 % key tracking),
  clamped to 20 Hz..0.45·fs *(ref 650 + 4200·e^(−t/0.11))*. Use the root's increment for key tracking:
  a log2 table on the increment avoids MIDI-note bookkeeping.
- Coefficients per block: `g = tan(π fc / fs)` from a 256-entry log-frequency table (Q28), then
  `a1 = 1/(1 + g(g + k))` (the block's one divide, or a reciprocal table), `a2 = g·a1`, `a3 = g·a2`.
  Interpolate g linearly across the block if zipper is audible at Bite = 1.
- Per sample: `v3 = x − ic2; v1 = a1·ic1 + a2·v3; v2 = ic2 + a2·ic1 + a3·v3; ic1 = 2v1 − ic1;
  ic2 = 2v2 − ic2; y = v2`. Keep integrators in Q31 with the ±0.25 FS headroom from §2.

## 7. Age

- Hold: repeat each output sample `1 + floor(3 × age)` times (sample-and-hold decimation).
- Bits: on the Q15 view, clear the low `floor(6 × age)` bits (16 → 10 bits), then blend 30 % crushed /
  70 % clean at age ≤ 0.5, rising to 100 % crushed at age = 1 *(ref 12-bit 30 % blend)*.

## 8. Voice state and resources

```cpp
struct Voice {
    u32 phase_a[5], phase_b[5];   // detuned saw pair per note
    u32 inc_a[5], inc_b[5];        // per block
    i32 ic1, ic2;                  // SVF
    i32 benv, breath;              // envelopes, Q31
    i32 walk;                      // drift random walk
    i32 held;                      // last held output sample for Age
    i32 smooth[6];                 // bite tone drift organ age breath
    u16 lfsr, hold_count;
    u8  notes, initialized;
};
struct Shared {};
```

Update `voiceBytes` to `sizeof(Voice)` (the SDK checks it), `voiceAlignment` 4, `voiceCapacity` 8,
`sharedBytes` 0. `start()` resets phases to staggered values (not all zero, to avoid a click of 10
aligned saws), `benv = 1`, `breath`, `hold_count`, filter state. `initialize()` calls `start()`.
`destroy()` does nothing.

## 9. Display

Designed with operator-design (`Code/operator-design/screens/reaction/`): subject pass 01 picked v5
(P15 cell field, halftone), frames pass 02 picked v3, with every diagram removed at the owner's call.
The halftone alone carries the machine.

**Revision 2026-11-03 (operator-design passes 03–04):** the filled white halftone read as the stock punch-in
fx, so each dot is now a line-engraving stroke (pass 04 h5): a filled 14 × 1.2 px path at 45° ('/'),
scaled 0.3 + 1.65c (up to the 27 px diagonal pitch, so dense colony joins into unbroken lines), greys 6–10
(`level_scale` / `level_shade`). Field, grid, node count and redraw budget are unchanged; "dot" below means
one stroke.

- **One halftone:** 25 × 9 filled-circle dots on a 19.2 px grid under the SDK two-page header (nodes
  0–7, texts 0–15). Dots are nodes 8–232 (every working device screen stays within 256 nodes; 476
  drew nothing); circles carry `cx="0" cy="0"` after the transform; panel from `tools/make_panel.py`.
  Dot level 0–15, as the concept page: radius `1 + 4.8c` px (2.6 px across at level 1, under the
  3 px legibility floor at the owner's call), onto the 11 stock greys; level 0 hides the dot. Each
  dot samples the field bilinearly at its centre, so tone falls off softly.
- **Maze revision (2026-11-03):** growth kill .060 (was .062), so spots split and join into labyrinths; each
  tone seeds a satellite spot too, every stab speckles 6 spots (Breath adds up to 40 more), and the field
  draws at ×2 (was ×3.25) so spot cores read full and the channels between stay dark. Release still ramps
  the kill to .074.
- **The field:** Gray-Scott in Q15, F .035 (Drift jitters it ±.002) / k .062 / Du .2 / Dv .1, at 25z × 9z cells,
  z = 1–2 in quarter steps from Tone (coarse blobs dark, fine grain bright). A Tone change resamples
  by nearest cell, because bilinear blurs the spots away.
- **Controls in the field:**
  - Seed and Field: where each stab seeds, a circle of spots by interval, stretched to the
    width; Field widens the circle (clusters tight, octaves wide), notes past the octave ring outside. A change re-seeds, so it reads even at rest.
  - Bite: seed strength and a 110 ms brightness flash.
  - Drift: the seeds wander.
  - Organ: an inner ring of smaller seeds.
  - Breath: speckle on each strike, plus the living chord. While held, a tone whose ring level
    falls under half has its patch eaten back. The screen runs the same ring model as the voice,
    with its own random draws. Each strike speckles up to 40 spots × Breath.
  - Age: as the concept, 16 − 13·age levels (12 at the default), and past 50 the dots hold in
    2 × 2 blocks.
- **Release:** the field grows while notes are held and for 1.5 s after (k .062), then dissolves
  as the concept did. k ramps .062 → .074 over 2.5 s; a fixed rate either holds or collapses in
  under 0.5 s. When it's gone (about 2.7 s), the field returns to the chord's seed spots and
  freezes.
- **Budget:** about 240 steps a second. At most 16 dots redraw a frame, largest change first, so the
  halftone "develops". At rest nothing changes. `tests/display.cpp` checks valid frames, still at rest, ≤ 16 a
  frame at default and heaviest settings, and dissolved 7 s after the last note.
- **Rest frame:** the chord's seed spots, its shape before it grows.

## 10. Sound tests (`tests/sound.cpp`)

1. **Bounded** — all 512 voicings × eight control corners each (all 64 across voicings) × restarts: output within `outputPeakQ31`.
2. **Pitch** — the default voicing (seed 9, maj3), A3 root: the table's tones between 100 and 400 Hz are
   as many largest peaks there, each within ±3 cents (use a 16384-point window after 0.5 s).
3. **Bite** — Bite = 1: spectral centroid of 0–50 ms > 2 × centroid of 300–400 ms. Bite = 0: ratio < 1.3.
4. **Voicing table** — every voicing has its root and 2–4 distinct tones inside −12..+35.
   **Golden** — seven fixed patches' exact output hashes; CPU refactors must keep them (regenerated
   2026-11-03 for the four-tone, one-accumulator voice).
5. **Silence** — Breath = 0, start then render with organ = 0 and Tone at minimum after 4 s: RMS below
   −70 dBFS (no DC, no denormal-like hiss from the LFSR path).
6. **Ratios** — `mul_u32_q28` accuracy test from §2.
7. **CPU** — the estimate printed by `sdk.py test` ≤ 15,000 instructions/voice block at the heaviest
   setting (five tones, organ 1, age 1). If above: share one table read between a note's two saws
   by using a fixed phase offset instead of a second detuned phase, then re-measure.
