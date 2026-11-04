#!/usr/bin/env python3
"""Reaction's voicings, grown by reaction-diffusion (SPEC section 3). Imported by gen_tables.py.

Each voicing is a settled 1-D Gray-Scott line around the played note: its spots are the chord tones.
- Field picks the regime: how many simulation cells make one semitone, so the spots settle a
  target number of semitones apart (clusters .. octaves), or a higher kill that leaves sparse spots.
- Seed picks the start: where the first spots are, a lumpy feed landscape that spaces them
  unevenly, and a slight (+-12%) detune of the semitone lattice.
Tones: the spot nearest the root cell is the root (0); then the nearest others, above the root
preferred (a note below counts three times its distance), up to four (CPU: a voice costs ~0.8% a tone), inside -12..+35.
python3 tools/rd_voicings.py prints a summary per field (about a minute).
"""
import math
import random

F, KILL, DU, DV = .04, .06, .1, .05
WAVELENGTH = 9.46  # mean spot spacing in cells at these rates, measured
FIELDS = [('clstr', 2, .06), ('min3', 3, .06), ('maj3', 4, .06), ('4ths', 5, .06),
          ('5ths', 7, .06), ('6ths', 9, .06), ('oct', 12, .06), ('spars', 4, .0625)]
SEEDS = 64


def grow(n, seed, root, kill, steps=4000, lumps=.6):
    rnd = random.Random(seed)
    u, v = [1.0] * n, [0.0] * n
    waves = [(rnd.uniform(1, 4), rnd.uniform(0, 6.283), rnd.uniform(-1, 1)) for _ in range(3)]
    feed = [F * (1 + lumps * sum(a * math.sin(w * 6.283 * i / n + p) for w, p, a in waves) / 2) for i in range(n)]
    for c in [root] + [rnd.randrange(n) for _ in range(rnd.randint(1, 4))]:
        for d in (-1, 0, 1):
            if 0 <= c + d < n:
                u[c + d], v[c + d] = .5, .25 + rnd.random() * .25
    inner = range(1, n - 1)
    for _ in range(steps):  # no-flux ends
        lu = [u[1] - u[0]] + [u[i - 1] + u[i + 1] - 2 * u[i] for i in inner] + [u[n - 2] - u[n - 1]]
        lv = [v[1] - v[0]] + [v[i - 1] + v[i + 1] - 2 * v[i] for i in inner] + [v[n - 2] - v[n - 1]]
        for i in range(n):
            uvv = u[i] * v[i] * v[i]
            u[i] += DU * lu[i] - uvv + feed[i] * (1 - u[i])
            v[i] += DV * lv[i] + uvv - (feed[i] + kill) * v[i]
    return [i for i in range(n) if v[i] > .1 and (i == 0 or v[i] >= v[i - 1]) and (i == n - 1 or v[i] > v[i + 1])]


def voicing(seed, field):
    _, gap, kill = FIELDS[field]
    cells = WAVELENGTH / gap * random.Random(1000 + seed * 8 + field).uniform(.88, 1.12)
    n, root = round(48 * cells), round(12 * cells)
    spots = grow(n, seed * 8 + field, root, kill)
    if not spots:
        return [0, 12]
    near = min(spots, key=lambda p: abs(p - root))
    semis = {round((p - near) / cells) for p in spots}
    pick = sorted((s for s in semis if -12 <= s <= 35), key=lambda s: s if s >= 0 else -3 * s)[:4]
    if len(pick) < 2:
        pick.append(12)
    return sorted(pick)


def table():
    """voicings[seed][field], each 2..4 semitones including 0, checked."""
    t = [[voicing(s, f) for f in range(len(FIELDS))] for s in range(SEEDS)]
    for row in t:
        for c in row:
            assert 0 in c and 2 <= len(c) <= 4 and len(set(c)) == len(c) and all(-12 <= s <= 35 for s in c), c
    return t


if __name__ == '__main__':
    t = table()
    for f, (label, gap, _) in enumerate(FIELDS):
        cs = [t[s][f] for s in range(SEEDS)]
        gaps = [b - a for c in cs for a, b in zip(c, c[1:])]
        print(f'{label:6} target {gap:2}: mean gap {sum(gaps) / len(gaps):5.2f}, '
              f'distinct {len({tuple(c) for c in cs})}/{SEEDS}, seeds 1-3 {cs[0]} {cs[1]} {cs[2]}')
    print('distinct overall', len({tuple(c) for row in t for c in row}), '/', SEEDS * len(FIELDS))
