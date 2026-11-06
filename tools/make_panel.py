#!/usr/bin/env python3
"""Writes panel.svg.fragment: the engraved 25 x 9 strokes (nodes 0-224) under the stock four-control
header, and the 11 stock greys. Run from the repo root:
python3 tools/make_panel.py > panel.svg.fragment
Grid and greys must match display.h (dots_x, dots_y, pitch) and display.cpp (level shades).
"""
DOTS_X, DOTS_Y, PITCH, TOP = 25, 9, 480 / 25, 49.2
STOCK = ['#000000', '#323232', '#4B4B4B', '#5A5A5A', '#646464', '#707070', '#7D7D7D', '#969696', '#AFAFAF', '#CBCBCB', '#CDCDCD']
out = ['<g id="reaction_panel">']
# Line engraving: one filled 14 x 1.2 px stroke per dot at 45 degrees ('/'), scaled by display.cpp;
# transform first, as the paths that draw on the device.
STROKE = 'M-4.5255,5.374 L5.374,-4.5255 L4.5255,-5.374 L-5.374,4.5255 Z'
out.append('<!-- engraved strokes -->')
for j in range(DOTS_Y):
    for i in range(DOTS_X):
        n = j * DOTS_X + i
        x, y = PITCH * (i + .5), TOP + PITCH * j
        out.append(f'  <path id="reaction_node_{n}" transform="matrix(1 0 0 1 {x:.1f} {y:.1f})" d="{STROKE}" fill="#5A5A5A" stroke="#5A5A5A" stroke-width="0.5"/>')
out += [f'  <circle id="reaction_palette_{i}" cx="640" cy="0" r="1" fill="{g}" stroke="{g}" stroke-width="1"/>' for i, g in enumerate(STOCK)]
out.append('</g>')
print('\n'.join(out))
