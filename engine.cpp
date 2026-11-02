#include "core.h"
#include "tables.h"
#include <opxy/q31.hpp>

namespace reaction {
using opxy::i16;
using opxy::i32;
using opxy::u16;
using opxy::u32;
using opxy::q31::multiply;

// Highest set bit; Blackfin links no libgcc, so no __builtin_clz.
inline u32 top_bit(u32 v) {
    u32 b = 0;
    if (v >> 16) { v >>= 16; b += 16; }
    if (v >> 8) { v >>= 8; b += 8; }
    if (v >> 4) { v >>= 4; b += 4; }
    if (v >> 2) { v >>= 2; b += 2; }
    if (v >> 1) b += 1;
    return b;
}

// inc × ratio / 2^28 from 16-bit halves (no 64-bit arithmetic), held below Nyquist.
inline u32 mul_u32_q28(u32 inc, u32 ratio) {
    const u32 ih = inc >> 16, il = inc & 0xffffu, rh = ratio >> 16, rl = ratio & 0xffffu;
    const u32 hi = ih * rh;
    if (hi >= (1u << 27)) return 0x7fffffffu;
    const u32 mid = ((ih * rl) >> 4) + ((il * rh) >> 4) + ((il * rl) >> 20);
    const u32 out = (hi << 4) + ((mid + 128) >> 8);
    return out > 0x7fffffffu ? 0x7fffffffu : out;
}

// log2(v) in Q16 octaves, v > 0.
inline i32 log2_q16(u32 v) {
    const u32 b = top_bit(v);
    const u32 x = v << (31 - b);
    const u32 i = (x >> 26) & 31u;
    const i32 f = static_cast<i32>((x >> 11) & 0x7fffu);
    return static_cast<i32>(b << 16) + log2_table[i] + (((log2_table[i + 1] - log2_table[i]) * f) >> 15);
}

// 1 + cents·ln2/1200 in Q28 from Q8 cents; first order, 0.07 cent error at 16 cents.
inline u32 cents_ratio_q28(i32 cents_q8) {
    return static_cast<u32>((1 << 28) + ((cents_q8 * 155054) >> 8));
}

inline u32 enum_index(i32 q31, u32 count) {
    return q31 < 0 ? 0 : ((static_cast<u32>(q31) >> 16) * count) >> 15;
}

// Reciprocal for polyBLEP: ((p >> 8) * r) >> 16 = p / inc in Q15.
inline u32 blep_reciprocal(u32 inc) { return inc >> 8 ? 0x7fffffffu / (inc >> 8) : 0; }

// Rising saw in Q15 with a polyBLEP step correction (as the reference render).
inline i32 saw(u32 p, u32 inc, u32 r) {
    i32 s = static_cast<i32>(p >> 16) - 32768;
    if (p < inc) {
        const i32 one = 32768 - static_cast<i32>(((p >> 8) * r) >> 16);
        s += (one * one) >> 15;
    } else if (0u - p < inc) {
        const i32 one = 32768 - static_cast<i32>((((0u - p) >> 8) * r) >> 16);
        s -= (one * one) >> 15;
    }
    return s;
}

inline u16 step(u16 s) { return static_cast<u16>((s >> 1) ^ (-(s & 1u) & 0xb400u)); }

inline i32 clamp(i32 x, i32 limit) { return x > limit ? limit : x < -limit ? -limit : x; }

// Callbacks run serially per voice; owner is a stable nonzero voice ID.
inline void start(Voice& v, Shared&, u32 owner) {
    // Staggered phases: ten aligned saws would click.
    for (unsigned n = 0; n < max_notes; ++n) {
        v.phase_a[n] = n * 0x33333333u + 0x10000000u;
        v.phase_b[n] = (n + 1) * 0x9e3779b9u;
    }
    v.ic1 = v.ic2 = v.held = 0;
    v.hold_count = 0;
    v.benv = v.breath = opxy::q31::maximum;
    if (!v.lfsr) v.lfsr = static_cast<u16>((0xace1u ^ owner) | 1u);
}

inline void initialize(Voice& v, Shared& shared, u32 owner) {
    v.walk = 0;
    v.primed = 0;
    v.lfsr = 0;
    start(v, shared, owner);
}

inline void destroy(Voice&, Shared&, u32) {}

inline void render(Voice& v, Shared&, u32, opxy::Output output, opxy::Parameters parameters,
                   opxy::Pitch pitch) {
    const i32 targets[smoothed_count] = {parameters[1], parameters[5], parameters[2],
                                         parameters[3], parameters[6], parameters[7]};
    for (unsigned k = 0; k < smoothed_count; ++k) {
        const i32 t = targets[k] < 0 ? 0 : targets[k];
        v.smooth[k] = v.primed ? v.smooth[k] + ((t - v.smooth[k]) >> 2) : t;
    }
    v.primed = 1;

    const u32 shape = enum_index(parameters[0], 8) * 4 + enum_index(parameters[4], 4);
    const u32 count = note_count[shape];
    const i16* semis = semis_flat + shape * max_notes;

    // Drift: a detune spread plus a slow wander shared by every saw.
    v.lfsr = step(v.lfsr);
    v.walk += multiply(static_cast<i32>(static_cast<i16>(v.lfsr)) * 32768 - v.walk, walk_coef);
    const i32 drift = v.smooth[s_drift];
    const i32 wander = clamp(v.walk, 1 << 26) * 32;
    const i32 spread_q8 = 512 + multiply(drift, 13 * 256);
    const i32 wobble_q8 = multiply(multiply(wander, drift), 358);  // ±1.4 cents
    const u32 det_a = cents_ratio_q28(wobble_q8 - spread_q8);
    const u32 det_b = cents_ratio_q28(wobble_q8 + spread_q8);

    const u32 root = pitch[0];
    for (u32 n = 0; n < count; ++n) {
        const u32 base = mul_u32_q28(root, ratio_q28[semis[n] + 12]);
        v.inc_a[n] = mul_u32_q28(base, det_a);
        v.inc_b[n] = mul_u32_q28(base, det_b);
    }

    // Saw pair × (1 − 0.6·organ) + octave sine × 0.35·(0.3 + 2·organ).
    const i32 organ = v.smooth[s_organ];
    const i32 saw_gain_q14 = (opxy::q31::maximum - multiply(organ, 0x4ccccccd)) >> 17;
    const i32 organ_gain_q15 = (0x0d70a3d7 + multiply(organ, 0x5999999a)) >> 16;
    for (unsigned i = 0; i < opxy::block_frames; ++i) v.mix[i] = 0;
    for (u32 n = 0; n < count; ++n) {
        // Separate short passes keep Blackfin's registers from spilling.
        u32 pa = v.phase_a[n], pb = v.phase_b[n];
        const u32 ia = v.inc_a[n], ib = v.inc_b[n];
        const u32 ra = blep_reciprocal(ia), rb = blep_reciprocal(ib);
        for (unsigned i = 0; i < opxy::block_frames; ++i) {
            v.mix[i] += ((saw(pa, ia, ra) + saw(pb, ib, rb)) * saw_gain_q14) >> 15;
            pa += ia;
            pb += ib;
        }
        u32 po = v.phase_a[n] << 1;
        const u32 io = ia << 1;
        for (unsigned i = 0; i < opxy::block_frames; ++i) {
            v.mix[i] += (sine[po >> 20] * organ_gain_q15) >> 15;
            po += io;
        }
        v.phase_a[n] = pa;
        v.phase_b[n] = pb;
    }

    // Bite filter cutoff in Q16 octaves: tone × (1 + 6.5·bite·env) × 50% key tracking.
    const i32 bite_amount = multiply(v.smooth[s_bite], v.benv);
    i32 octaves = log2_200_q16 + multiply(v.smooth[s_tone], log2_40_q16)
                + log2_q16(65536u + static_cast<u32>(multiply(bite_amount, 425984))) - (16 << 16)
                + ((log2_q16(root ? root : 1u) + log2_fs_minus_32_q16 - log2_middle_c_q16) >> 1);
    octaves = octaves < svf_l0_q16 ? svf_l0_q16 : octaves >= svf_l1_q16 ? svf_l1_q16 - 1 : octaves;
    const u32 at = static_cast<u32>(octaves - svf_l0_q16);
    const i32* c = svf_q31 + (at >> 11) * 3;
    const i32 frac = static_cast<i32>((at & 0x7ffu) << 20);
    const i32 a1 = c[0] + multiply(c[3] - c[0], frac);
    const i32 a2 = c[1] + multiply(c[4] - c[1], frac);
    const i32 a3 = c[2] + multiply(c[5] - c[2], frac);
    v.benv = multiply(v.benv, bite_decay);

    // Age: sample-and-hold 1..3, low-bit loss blended 30% → 100%.
    const i32 age = v.smooth[s_age];
    const u16 hold = static_cast<u16>(1 + ((static_cast<u32>(age >> 16) * 3) >> 15));
    const u32 bits = (static_cast<u32>(age >> 16) * 6) >> 15;
    const i32 mask = static_cast<i32>(~((1u << (16 + bits)) - 1u));
    const i32 blend = 0x26666666 + (age > 0x40000000 ? multiply(age - 0x40000000, 0x5999999a) * 2 : 0);

    const i32 recip = reciprocal_q15[count];
    const i32 breath_amount = v.smooth[s_breath] >> 1;
    i32 ic1 = v.ic1, ic2 = v.ic2;
    for (unsigned i = 0; i < opxy::block_frames; ++i) {
        // Voice sum at 1.0 = 2^27, leaving the resonant integrators headroom.
        v.lfsr = step(v.lfsr);
        const i32 noise = multiply(v.breath, multiply(breath_amount, static_cast<i32>(static_cast<i16>(v.lfsr)) * 65536)) >> 4;
        v.breath = multiply(v.breath, breath_decay);
        const i32 x = ((v.mix[i] * recip) >> 3) + noise;

        const i32 v3 = x - ic2;
        const i32 v1 = multiply(a1, ic1) + multiply(a2, v3);
        const i32 v2 = ic2 + multiply(a2, ic1) + multiply(a3, v3);
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;

        if (v.hold_count == 0) { v.held = v2 * 6; v.hold_count = hold; }  // ×3 make-up gain into the soft clip
        --v.hold_count;
        i32 s = v.held;
        s += multiply((s & mask) - s, blend);

        // Cubic soft clip: unity for small signals, peak exactly 0.25 FS (outputPeakQ31).
        const i32 cl = clamp(s, 0x2fffffff);
        const i32 u = cl * 2 + multiply(cl, 0x55555555);
        output[i] = multiply(u - multiply(multiply(u, u), multiply(u, 0x2aaaaaab)), 0x30000000);
    }
    v.ic1 = ic1;
    v.ic2 = ic2;
}
}
