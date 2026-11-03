#pragma once
#include <opxy/page_header.hpp>

namespace reaction {
// The halftone: 25 x 9 dots on a 19.2 px grid under the two-page header (nodes 0-7). Every screen
// that draws on the device stays within 256 nodes; 476 drew nothing.
const opxy::u32 dots_x = 25, dots_y = 9, dot_count = dots_x * dots_y, first_dot = 8;
// Gray-Scott cells: 25z x 9z, z = 1.5..3 in quarter steps set by Tone (coarse dark, fine bright).
const opxy::u32 field_max = 75 * 27;

// Matches resources.display in definition.json: paths, points, nodes, texts, palette.
using Frame = opxy::draw::Frame<0, 0, first_dot + dot_count, 16, 11>;

struct DisplayState {
    opxy::draw::PageHeader header;
    opxy::draw::NoteTracker notes;
    opxy::u32 serial;               // last note-start serial seen
    opxy::u32 shape;                // chord * 4 + voicing + 1; 0 before the first frame
    opxy::u32 nx, ny, zq;           // simulation size; zq = scale in quarters, 4..8
    opxy::u32 side;                 // which buffer holds the field
    opxy::u32 cursor_i, cursor_j;   // where the redraw scan starts: column and row
    opxy::u32 settled;              // 1 once every dot shows its target and nothing moves
    opxy::u32 phase;                // 0 still, 1 growing (held, then 1.5 s), 2 dissolving
    opxy::i32 awake;                // Q10 seconds the field still grows after the last hold
    opxy::i32 fade;                 // Q10 seconds into the dissolve
    opxy::i32 flash;                // bite flash, Q15
    opxy::i32 wander_x, wander_y;   // drift, Q8 dots
    opxy::u16 lfsr;
    opxy::u16 col_q8[dots_x], row_q8[dots_y];       // each dot column's / row's centre, Q8 cells
    opxy::i16 ring_u[48], ring_v[48];               // living chord ring, as the engine's
    opxy::u8 drawn[dot_count];                      // level each dot shows now: 0 hidden .. 5
    opxy::i16 u[2][field_max], v[2][field_max];
};
}
