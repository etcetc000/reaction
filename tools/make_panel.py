#!/usr/bin/env python3
"""Writes panel.svg.fragment: the SDK two-page header (nodes 0-7, texts 0-15), the engraved
25 x 9 strokes (nodes 8-232) and the 11 stock greys. Run from the repo root:
python3 tools/make_panel.py > panel.svg.fragment
Grid and greys must match display.h (dots_x, dots_y, pitch) and display.cpp (level shades).
"""
DOTS_X, DOTS_Y, PITCH, TOP = 25, 9, 480 / 25, 49.2
STOCK = ['#000000', '#323232', '#4B4B4B', '#5A5A5A', '#646464', '#707070', '#7D7D7D', '#969696', '#AFAFAF', '#CBCBCB', '#CDCDCD']
BARS = ['#000000', '#323232', '#4B4B4B', '#646464', '#7D7D7D', '#969696', '#AFAFAF', '#CDCDCD']
TEXTS = [(5, 10, '#CBCBCB', 10), (125, 10, '#CBCBCB', 10), (245, 10, '#000000', 10), (365, 10, '#000000', 10),
         (65, 17.4, '#CBCBCB', 20), (185, 17.4, '#CBCBCB', 20), (305, 17.4, '#000000', 20), (425, 17.4, '#000000', 20),
         (5, 33, '#5A5A5A', 10), (125, 33, '#5A5A5A', 10), (245, 33, '#5A5A5A', 10), (365, 33, '#5A5A5A', 10),
         (65, 33, '#707070', 13), (185, 33, '#707070', 13), (305, 33, '#707070', 13), (425, 33, '#707070', 13)]

out = ['<g id="reaction_panel">',
       '<!-- SDK two-page header: keep this block before machine artwork below y=38. -->',
       '<path d="M0,0 L480,0 L480,38 L0,38 Z" fill="#000000" stroke="#000000" stroke-width="0.5"/>']
out += [f'<path id="reaction_node_{i}" transform="matrix(1 0 0 1 {60 * i} 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="{c}" stroke="{c}" stroke-width="0.5"/>'
        for i, c in enumerate(BARS)]
out += [f'<text id="reaction_text_{i}" transform="matrix(1 0 0 1 {x} {y})" fill="{c}" font-family="UniversNextPro-Light" font-size="{s}px">-</text>'
        for i, (x, y, c, s) in enumerate(TEXTS)]
# Line engraving: one filled 14 x 1.2 px stroke per dot at 45 degrees ('/'), scaled by display.cpp;
# transform first, as the header's paths that draw on the device.
STROKE = 'M-4.5255,5.374 L5.374,-4.5255 L4.5255,-5.374 L-5.374,4.5255 Z'
out.append('<!-- engraved strokes -->')
for j in range(DOTS_Y):
    for i in range(DOTS_X):
        n = 8 + j * DOTS_X + i
        x, y = PITCH * (i + .5), TOP + PITCH * j
        out.append(f'  <path id="reaction_node_{n}" transform="matrix(1 0 0 1 {x:.1f} {y:.1f})" d="{STROKE}" fill="#5A5A5A" stroke="#5A5A5A" stroke-width="0.5"/>')
out += [f'  <circle id="reaction_palette_{i}" cx="640" cy="0" r="1" fill="{g}" stroke="{g}" stroke-width="1"/>' for i, g in enumerate(STOCK)]
out.append('</g>')
print('\n'.join(out))
