# reaction — synth specification (revision 10)

One key plays one voice: a detuned saw pair over a sine an octave below, through a low-pass "canopy"
whose cutoff a tiny Gray-Scott ring keeps opening and closing. Revision 10 (2026-11-05) dropped the
chord (Seed/Field voicings grown by reaction-diffusion, Breath's living chord) and Age for CPU: the
chord voice measured ~6.2% of the block per note on the device (rd-008), against stock synths' 1.6–2.7%.
The chord design is in git history (revision 9 and earlier).

## 1. Controls (four, the stock header)

| # | Control | id | Range / default | Does |
|---|---|---|---|---|
| 1 | **Canopy** | `canopy` | 200 Hz–8 kHz (exponential), 0.32 | The filter cutoff: how much light gets through. Each strike's bite (fixed, the old Bite 0.6) opens it and it closes over ~110 ms; 50% key tracking. |
| 2 | **Diffuse** | `diffuse` | 0–1, 0.35 | How far the saw pair spreads: detune 2 → 15 cents either side, plus a slow 0.7 Hz wander up to ±1.4 cents. |
| 3 | **Root** | `root` | 0–1, 0.2 | A sine an octave below the note: saws × (1 − 0.6·root), sine × root·(1.4 − 0.6·root). Off (and skipped) at 0. |
| 4 | **Feed** | `feed` | 0–1, 0.3 | Seeds the voice's living ring: spots grow, wander and die, opening the canopy by up to an octave × Feed. At 0 the ring is never seeded and the filter holds still. |

## 2. Voice (per block of 64)

- **Saw pair:** one phase accumulator; the second saw is the first plus an offset that grows by the
  detune each block. Plain ramps in `saw_pass` (a hardware loop), then polyBLEP replaces the few samples
  around each wrap (`wraps()` steps between them with an exact six-step shift-and-subtract divide).
- **Root:** `osc_sine` (parabola + one correction, 3rd harmonic ≈ −55 dB) at the note's increment / 2, in
  `sine_pass`. Level 0.84 · √3/3 against the pair (the revision 9 organ's loudness).
- **Living ring (Feed):** 16 cells (F .035, k .062, Du .2, Dv .1), stepped every 4th block. Each step
  seeds two cells (v .8, u ≤ .4) with chance Feed / 172 (≈ one spot a second at full). Activity = mean v
  of cells 0–7 × 3, glided 1/8 a step; the cutoff rises by Feed × activity octaves.
- **Canopy:** cutoff octaves = log2 200 + canopy·log2 40 + log2(1 + 6.5·0.6·env) + ½(log2 note − log2 C4)
  + Feed·activity, clamped, into the TPT SVF table (k = 1/1.4, 1/32-octave steps).
- **Output:** level 1/√3 (as loud as the old three-tone chord), SVF low-pass, ×3, cubic soft clip to
  exactly 0.25 FS (`outputPeakQ31`).
- **State:** `Voice` is 372 bytes (`voiceBytes`).

## 3. Screen

A halftone of a Gray-Scott colony (25 × 9 engraved 45° strokes, 16 sizes, greys 6–10) under the stock
four-control header. A strike seeds a spot at the centre and three satellites around it (Root adds an
inner ring, Feed thickens the speckle and spawns new spots while held); Canopy sets the pattern's scale;
Diffuse makes the seeds wander and jitters the feed. The colony grows while notes sound (and 1.5 s
after), dissolves back to its seeds over up to 4 s, then freezes. At most 16 strokes redraw a frame;
225 nodes, no text slots.

## 4. Tests (`tests/sound.cpp`, `tests/display.cpp`)

- Bounded: every corner of the four controls at 16 Hz, 220 Hz and 8 kHz, with restarts, stays within
  `outputPeakQ31` and sounds.
- Pitch: at Diffuse 0 the strongest peak near A3 is within 3 cents of 220 Hz, and the root within 3 cents
  of 110 Hz.
- Strike: the first 50 ms is brighter than 300 ms later (centroid ratio > 1.5).
- Feed: at 0 the ring never moves; at 1 it opens the canopy and closes it again within 12 s.
- Ratios: `mul_u32_q28` within 2^-20.
- Golden: five fixed patches' exact output hashes; re-record only for a deliberate sound change.
- Screen: valid frames, ≤ 16 strokes redrawn a frame, still at rest, dissolved 7 s after the last note.
