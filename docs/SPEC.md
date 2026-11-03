# reaction — synth specification

One key plays a whole dub-techno chord: detuned band-limited saws plus an organ partial, through a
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
| 0 | 1 / 1 | chord | enum m7 m9 m11 4ths maj9 organ min 5th | m9 | chord table (§3) |
| 1 | 1 / 2 | bite | 0..1 | 0.60 | filter-envelope depth (§6) |
| 2 | 1 / 3 | drift | 0..1 | 0.35 | detune + wander (§4) |
| 3 | 1 / 4 | organ | 0..1 | 0.20 | saw ↔ organ partial (§5) |
| 4 | 2 / 1 | voicing | enum close drop2 spread bass5 | close | §3 |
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

## 3. Chord and voicing (per block)

Read `pitch[0]` once per block (bends at 1.45 ms granularity are fine). Build at most **5** notes.

| chord | semitones |
|---|---|
| m7 | 0 3 7 10 |
| m9 | 0 3 7 10 14 |
| m11 | 0 3 7 10 17 |
| 4ths | 0 5 10 15 20 |
| maj9 | 0 4 7 11 14 |
| organ | 0 7 12 16 19 |
| min | 0 3 7 |
| 5th | 0 7 12 |

| voicing | rule (applied to the list above) |
|---|---|
| close | as listed |
| drop2 | second-highest note −12 |
| spread | notes at even index ≥ 2 get +12 |
| bass5 | prepend root −12, then keep the lowest 5 |

Precompute a const table `semis[8][4][5]` + `count[8][4]` and a const `ratio_q28[48]` (index s+12).
Per block: `inc[n] = mul_u32_q28(pitch[0], ratio_q28[semis+12])`.

## 4. Oscillators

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

- Organ: `sine(phase_a[n] << 1)` — an octave-up sine read from the first saw's phase, so no extra state.
  Mix per note: `saw × (1 − 0.6·organ) + organ_sine × 0.35·(0.3 + 2·organ)`, clamp gains ≤ 1 *(ref 0.35)*.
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
    u8  notes, chord, voicing, initialized;
};
struct Shared {};
```

Update `voiceBytes` to `sizeof(Voice)` (the SDK checks it), `voiceAlignment` 4, `voiceCapacity` 8,
`sharedBytes` 0. `start()` resets phases to staggered values (not all zero, to avoid a click of 10
aligned saws), `benv = 1`, `breath`, `hold_count`, filter state. `initialize()` calls `start()`.
`destroy()` does nothing.

## 9. Display (milestone 3)

Target artwork: `../design/panel.target.svg.fragment` (generate with
`python design/make_panel.py reaction/panel.svg.fragment`). Copy it over `panel.svg.fragment` and set
`resources.display` to paths 2, points 64, nodes 32, texts 17, palette 16 and
`using Frame = opxy::draw::Frame<2, 64, 32, 17, 16>;`. Size `stateBytes` to `DisplayState`.

| Binding | Element | Behaviour |
|---|---|---|
| nodes 2–9, texts 0–15 | SDK page header | `page_header(state.header, input, frame, titles, values, 2, pages)` with pages `{{0,1,2,3},{4,5,6,7}}` |
| node 0 | waveform ribbon, 64 pts | top 32 points: sum of the current chord's saws over two root cycles, smoothed more as Bite falls; bottom 32: same at 0.55 × and offset. New `key` whenever the points change |
| node 1 | bite envelope ribbon | top: `min(t/0.04,1)·(0.25+0.75·e^(−t/τ))·bite`; bottom: flat baseline |
| nodes 10–21 | 12 echo rings | on each note start (`NoteTracker`, `note_on_serial`) a brightness wave travels outward ≈ 60 ms per ring (palette 15 → 3); while held, a slow fade; idle shimmer amplitude ∝ drift. `reduced_motion`: no travelling wave, a single shade step |
| nodes 22–26 | chord-tone dots | pitch-class clock, radius 34 around (118, 136): angle = semitone × 30° − 90°; root palette 15, others 12; unused dots `hide` |
| nodes 27–30 | Age staircase | bar *j* lit (palette 12) when age > j/4, else palette 5 |
| node 31 | Drift needle | `sweep(drift, 300)`; jitters ±2° while notes are held |
| text 16 | chord name | "m9", "4ths" … centred in the rings |

Header captions in real units: chord and voicing names, percentages for bite/drift/organ/age/breath,
tone as `650hz` / `1.2k`. All artwork stays below y = 38.

## 10. Sound tests (`tests/sound.cpp`)

1. **Bounded** — every enum value × control corners × restarts: output within `outputPeakQ31`.
2. **Pitch** — `min` chord, close voicing, A3 root: DFT bins at 220.0, 261.6, 329.6 Hz are the three
   largest peaks below 400 Hz, each within ±3 cents (use a 16384-point window after 0.5 s).
3. **Bite** — Bite = 1: spectral centroid of 0–50 ms > 2 × centroid of 300–400 ms. Bite = 0: ratio < 1.3.
4. **Voicing** — `bass5` produces energy at root/2; `close` does not (> 20 dB difference).
5. **Silence** — Breath = 0, start then render with organ = 0 and Tone at minimum after 4 s: RMS below
   −70 dBFS (no DC, no denormal-like hiss from the LFSR path).
6. **Ratios** — `mul_u32_q28` accuracy test from §2.
7. **CPU** — the estimate printed by `sdk.py test` ≤ 15,000 instructions/voice block at the heaviest
   setting (m9 or 4ths, spread, organ 1, age 1). If above: share one table read between a note's two saws
   by using a fixed phase offset instead of a second detuned phase, then re-measure.
