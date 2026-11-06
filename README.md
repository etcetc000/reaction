# Reaction

A living synth voice for the OP-XY, an [Open-XY](https://github.com/etcetc000/open-xy)
machine (ID `reaction`). Each key plays a detuned saw pair over a sine an octave
below, through a low-pass "canopy". A tiny Gray-Scott reaction-diffusion ring in
every voice grows, wanders and dies, and where its spots are, the canopy opens.
The screen is a halftone of the same kind of colony, engraved in 45° strokes: each
note seeds it and it grows into a maze while you play, then dissolves back to its
seeds.

Its send-effect partner is [Diffusion](https://github.com/frankoooooooo/diffusion).

## Controls

| Control | Shows | Default | What it does |
| --- | --- | --- | --- |
| Canopy | 0 to 100 (200 Hz to 8 kHz) | 32 | The filter cutoff. Every note opens it briefly with a bite on the attack, closing over ~110 ms; 50% key tracking. On screen: the pattern's scale |
| Diffuse | 0 to 100 | 35 | How far the two saws spread apart: 2 to 15 cents, plus a slow wander. On screen: the seeds wander |
| Root | 0 to 100 | 20 | A sine an octave below the note, from saws only to a sub-heavy organ. 0 switches it off. On screen: an inner ring of seeds |
| Feed | 0 to 100 | 30 | Feeds the voice's living ring: spots seed (up to about one a second), grow and die, opening the canopy by up to an octave. 0 holds the filter still. On screen: new spots while you hold a note |

The amp envelope is the track's own.

## Presets

`reaction`, `basalt`, `moss-organ`, `mist`, `haze` and `tape-ghost`, in
`presets/` (written from `definition.json` by `tools/make_presets.py`).

## Develop

Keep the [SDK](https://github.com/etcetc000/open-xy) beside this repository as
`../open-xy`.

```sh
python ../open-xy/sdk.py test --machine .
python ../open-xy/sdk.py preview --machine . --out ../previews/reaction-001
python ../open-xy/tools/serve_harness.py --preview ../previews/reaction-001
```

Generated files; edit the scripts and run them again:

- `tools/gen_tables.py` writes `tables.h` (filter coefficients, log2, decays).
- `tools/make_panel.py` writes `panel.svg.fragment` (225 engraved strokes and the greys).
- `tools/make_presets.py` writes `presets/` from a build's generated `default.json`.

`tests/sound.cpp` checks the headroom at every corner of the controls at extreme
pitches with restarts, the pitch of the saws and the root, the strike, the living
ring, and golden output hashes. `tests/display.cpp` checks that every frame is
valid, that at most 16 strokes redraw a frame and that the screen is still at
rest. [docs/SPEC.md](docs/SPEC.md) describes the design.

Revision 10 dropped an earlier chord engine (a whole chord per key, voiced by
reaction-diffusion) for CPU: it cost ~6% of the audio block per note on the
device. One voice now costs about as much as a stock synth's; the catalog entry
holds the measured record.

## Licence

MIT (see [LICENSE](LICENSE)).
