#pragma once
#include <opxy/page_header.hpp>

namespace reaction {
// The halftone: 36 x 13 dots on a 13.3 px grid under the two-page header (nodes 0-7).
const opxy::u32 dots_x = 36, dots_y = 13, dot_count = dots_x * dots_y, first_dot = 8;
// Gray-Scott cells: 36z x 13z, z = 1..2 in quarter steps set by Tone (coarse dark, fine bright).
const opxy::u32 field_max = 72 * 26;

// Matches resources.display in definition.json: paths, points, nodes, texts, palette.
using Frame = opxy::draw::Frame<0, 0, first_dot + dot_count, 16, 11>;

struct DisplayState {
    opxy::draw::PageHeader header;
    opxy::draw::NoteTracker notes;
    opxy::u32 serial;               // last note-start serial seen
    opxy::u32 shape;                // chord * 4 + voicing + 1; 0 before the first frame
    opxy::u32 nx, ny, zq;           // simulation size; zq = scale in quarters, 4..8
    opxy::u32 side;                 // which buffer holds the field
    opxy::u32 cursor, cursor_i, cursor_j;  // where the redraw scan resumes: dot, its column and row
    opxy::u32 settled;              // 1 once every dot shows its target and nothing moves
    opxy::i32 awake;                // Q10 seconds the field still grows after the last hold
    opxy::i32 flash;                // bite flash, Q15
    opxy::i32 wander_x, wander_y;   // drift, Q8 dots
    opxy::u16 lfsr;
    opxy::u16 col0[dots_x + 1], row0[dots_y + 1];  // first simulation cell under each dot column/row
    opxy::i16 ring_u[48], ring_v[48];               // living chord ring, as the engine's
    opxy::u8 drawn[dot_count];                      // level each dot shows now: 0 hidden .. 5
    opxy::i16 u[2][field_max], v[2][field_max];
};
}
