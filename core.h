#pragma once
#include <opxy/audio.hpp>

namespace reaction {
const unsigned max_notes = 5;
// Smoothed controls, in this order.
enum Smoothed { s_bite, s_tone, s_drift, s_organ, s_age, s_breath, smoothed_count };

struct Voice {
    opxy::u32 phase_a[max_notes], phase_b[max_notes];  // detuned saw pair per note
    opxy::u32 inc_a[max_notes], inc_b[max_notes];      // per block
    opxy::i32 ic1, ic2;                                // SVF integrators
    opxy::i32 benv, breath;                            // bite and breath envelopes, Q31
    opxy::i32 walk;                                    // drift random walk, Q31
    opxy::i32 held;                                    // last held sample for Age
    opxy::i32 smooth[smoothed_count];                  // Q31
    opxy::i32 mix[opxy::block_frames];                 // block scratch: the audio stack is tight
    opxy::u16 lfsr, hold_count;
    opxy::u8 primed, pad[3];
};
// State shared by every voice; empty when voices share nothing.
struct Shared {};
}
