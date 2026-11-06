#include "core.h"
#include "tables.h"
#include <opxy/q31.hpp>

static_assert(reaction::max_notes == reaction::voicing_stride, "voice arrays fit the voicing table");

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

// The plain ramp, saw() without its polyBLEP step.
inline i32 ramp(u32 p) { return static_cast<i32>(p >> 16) - 32768; }

// sin(2π·p) for a 32-bit phase, Q15, from arithmetic alone: the parabola 4u(1 − |u|), then
// + 0.225·(y|y| − y), which takes its 3rd harmonic from −30 to about −55 dB. No table: a table in the
// module's DDR missed the cache on almost every read (Organ cost ~2.2% of the block on the device).
inline i32 osc_sine(u32 p) {
    const i32 x = static_cast<i32>(p) >> 16;
    const i32 a = x < 0 ? -x : x;
    const i32 y = (x * (32768 - a)) >> 13;
    const i32 ya = y < 0 ? -y : y;
    return y + (((((y * ya) >> 15) - y) * 7373) >> 15);
}

// Where saw() differs from ramp(): the samples of a block whose phase is within one increment after a
// wrap (p < inc) or before one (−p < inc). Calls fix(i) for each, in order, stepping from one to the
// next with a divide instead of testing every sample.
template <class Fix>
inline void wraps(u32 p, u32 inc, Fix fix) {
    if (!inc) return;
    for (u32 i = 0; i < opxy::block_frames;) {
        if (p < inc || 0u - p < inc) fix(i);
        const u32 d = 0u - p;  // distance to the next wrap; 0 at p = 0
        if (d > inc && ((d - 1) >> 6) >= inc) return;  // (d − 1) / inc >= 64: no more wraps this block
        // k = (d − 1) / inc, now under 64: six shift-and-subtract steps, exact, no library divide.
        u32 k = 1;
        if (d > inc) {
            u32 r = d - 1;
            k = 0;
            for (int b = 5; b >= 0; --b)
                if ((r >> b) >= inc) { r -= inc << b; k |= 1u << b; }
        }  // lands where −p is in [1, inc]: the pre-wrap sample or the one before p = 0
        i += k;
        p += k * inc;
    }
}

// The two per-sample passes as their own functions: inlined into render()'s tone loop, GCC kept them as
// branch loops (about 4 cycles of taken-branch a sample); alone they become zero-overhead hardware loops.
__attribute__((noinline)) void saw_pass(i32* mix, u32 pa, u32 off, u32 ia, i32 gain) {
    for (unsigned i = 0; i < opxy::block_frames; ++i) {
        mix[i] += ((ramp(pa) + ramp(pa + off)) * gain) >> 15;
        pa += ia;
    }
}
__attribute__((noinline)) void sine_pass(i32* mix, u32 p, u32 inc, i32 gain) {
    for (unsigned i = 0; i < opxy::block_frames; ++i) {
        mix[i] += (osc_sine(p) * gain) >> 15;
        p += inc;
    }
}

inline u16 step(u16 s) { return static_cast<u16>((s >> 1) ^ (-(s & 1u) & 0xb400u)); }

inline i32 clamp(i32 x, i32 limit) { return x > limit ? limit : x < -limit ? -limit : x; }

// Callbacks run serially per voice; owner is a stable nonzero voice ID.
inline void start(Voice& v, Shared&, u32 owner) {
    // Staggered phases: ten aligned saws would click.
    for (unsigned n = 0; n < max_notes; ++n) {
        v.phase_a[n] = n * 0x33333333u + 0x10000000u;
        v.offset[n] = (n + 1) * 0x9e3779b9u;
    }
    v.ic1 = v.ic2 = v.held = 0;
    v.hold_count = 0;
    v.benv = v.breath = opxy::q31::maximum;
    for (unsigned c = 0; c < ring_cells; ++c) { v.ring_u[c] = 32767; v.ring_v[c] = 0; }  // every tone present at the strike
    v.ring_tick = 0;
    if (!v.lfsr) v.lfsr = static_cast<u16>((0xace1u ^ owner) | 1u);
}

// The interval of a chord note above the root, 0..11 (semis span -12..35; no divide).
inline u32 interval(i32 semi) {
    u32 x = static_cast<u32>(semi + 24);
    while (x >= 12) x -= 12;
    return x;
}

// Living chord (Breath): a 48-cell Gray-Scott ring, four cells per interval above the root.
// Chord tones re-seed now and then; a spot eats its cells' substrate u, and that tone fades
// until the spot dies. F .035, k .062, Du .2, Dv .1, stepped every other block: each tone is
// present ~85-95% of the time and breathes out ~0.3 times a second (numpy prototype).
inline void breathe(Voice& v, const i16* semis, u32 count, i32 breath) {
    if (++v.ring_tick & 1) return;
    // Re-seed each chord tone at (0.1 + 0.4·breath) a second: 65536 × rate × 2 / 689 per step.
    const i32 chance = 19 + ((76 * (breath >> 16)) >> 15);
    for (u32 n = 0; n < count; ++n) {
        v.lfsr = step(v.lfsr);
        if (v.lfsr >= chance) continue;
        const u32 c = interval(semis[n]) * 4;
        for (u32 j = c + 1; j < c + 3; ++j) {
            if (v.ring_v[j] < 26214) v.ring_v[j] = 26214;
            if (v.ring_u[j] > 13107) v.ring_u[j] = 13107;
        }
    }
    // One Euler step in place around the ring, keeping each cell's old value for its neighbour.
    const i32 F = 1147, Fk = 1147 + 2032, Du = 6554, Dv = 3277;
    const i32 first_u = v.ring_u[0], first_v = v.ring_v[0];
    i32 left_u = v.ring_u[ring_cells - 1], left_v = v.ring_v[ring_cells - 1];
    for (u32 c = 0; c < ring_cells; ++c) {
        const i32 cu = v.ring_u[c], cv = v.ring_v[c];
        const i32 ru = c + 1 < ring_cells ? v.ring_u[c + 1] : first_u;
        const i32 rv = c + 1 < ring_cells ? v.ring_v[c + 1] : first_v;
        const i32 uvv = (((cu * cv) >> 15) * cv) >> 15;
        const i32 nu = cu + ((Du * (left_u + ru - 2 * cu)) >> 15) - uvv + ((F * (32768 - cu)) >> 15);
        const i32 nv = cv + ((Dv * (left_v + rv - 2 * cv)) >> 15) + uvv - ((Fk * cv) >> 15);
        v.ring_u[c] = static_cast<i16>(nu < 0 ? 0 : nu > 32767 ? 32767 : nu);
        v.ring_v[c] = static_cast<i16>(nv < 0 ? 0 : nv > 32767 ? 32767 : nv);
        left_u = cu;
        left_v = cv;
    }
}

// A note's level, Q15 (32768 = full): its cells' substrate, as deep as Breath asks.
inline i32 tone_level(const Voice& v, i32 semi, i32 breath_q15) {
    const u32 c = interval(semi) * 4;
    const i32 u = (v.ring_u[c] + v.ring_u[c + 1] + v.ring_u[c + 2] + v.ring_u[c + 3]) >> 2;
    return 32768 - ((breath_q15 * (32768 - u)) >> 15);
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

    const u32 shape = enum_index(parameters[0], 64) * 8 + enum_index(parameters[4], 8);  // seed * 8 + field
    const u32 count = note_count[shape];
    const i16* semis = semis_flat + shape * voicing_stride;

    // Drift: a detune spread plus a slow wander shared by every saw.
    v.lfsr = step(v.lfsr);
    v.walk += multiply(static_cast<i32>(static_cast<i16>(v.lfsr)) * 32768 - v.walk, walk_coef);
    const i32 drift = v.smooth[s_drift];
    const i32 wander = clamp(v.walk, (1 << 26) - 1) * 32;
    const i32 spread_q8 = 512 + multiply(drift, 13 * 256);
    const i32 wobble_q8 = multiply(multiply(wander, drift), 358);  // ±1.4 cents
    const u32 det_a = cents_ratio_q28(wobble_q8 - spread_q8);
    const u32 det_b = cents_ratio_q28(wobble_q8 + spread_q8);

    const u32 root = pitch[0];
    for (u32 n = 0; n < count; ++n) {
        const u32 base = mul_u32_q28(root, ratio_q28[semis[n] + 12]);
        v.inc_a[n] = mul_u32_q28(base, det_a);
        // The second saw is the first one, offset: the offset grows by the detune's whole block of
        // phase each block, so the pair beats as a detuned pair from one accumulator.
        v.offset[n] += (mul_u32_q28(base, det_b) - v.inc_a[n]) * opxy::block_frames;
    }

    // Saw pair × (1 − 0.6·organ); one sine an octave below the played note × organ·(1.4 − 0.6·organ):
    // silent (and skipped) at 0, 0.26 at the default 0.2, 0.8 at full.
    const i32 organ = v.smooth[s_organ];
    const i32 saw_gain_q14 = (opxy::q31::maximum - multiply(organ, 0x4ccccccd)) >> 17;
    const i32 organ_gain_q15 = multiply(organ, 0x5999999a - multiply(organ, 0x26666666)) >> 15;
    breathe(v, semis, count, v.smooth[s_breath]);
    const i32 breath_q15 = v.smooth[s_breath] >> 16;
    for (unsigned i = 0; i < opxy::block_frames; ++i) v.mix[i] = 0;
    for (u32 n = 0; n < count; ++n) {
        const i32 level = tone_level(v, semis[n], breath_q15);
        const i32 saw_gain = (saw_gain_q14 * level) >> 15;
        u32 pa = v.phase_a[n];
        const u32 off = v.offset[n], ia = v.inc_a[n];
        const u32 ra = blep_reciprocal(ia);
        // The plain ramps, branch-free; then the few samples around each wrap get their polyBLEP:
        // the mix only adds, so replacing a sample's plain sum with saw()'s is exact.
        i32* const mix = v.mix;
        saw_pass(mix, pa, off, ia, saw_gain);
        pa += ia * opxy::block_frames;
        const u32 pa0 = v.phase_a[n], pb0 = pa0 + off;
        const auto fix = [&](u32 i) {
            const u32 a = pa0 + i * ia, b = pb0 + i * ia;
            mix[i] += (((saw(a, ia, ra) + saw(b, ia, ra)) * saw_gain) >> 15) - (((ramp(a) + ramp(b)) * saw_gain) >> 15);
        };
        wraps(pa0, ia, fix);
        wraps(pb0, ia, [&](u32 i) {
            const u32 a = pa0 + i * ia;
            if (!(a < ia || 0u - a < ia)) fix(i);  // saw a's own pass already fixed it
        });
        v.phase_a[n] = pa;
    }
    // The organ: one sine an octave below the played note, at the root's level (Breath included).
    // × count × 0.485 cancels the mix's 1/count: as loud at every chord size as the old per-tone
    // octave sines were on three tones (0.84 · √3/3).
    if (organ_gain_q15) {
        const i32 g = (((organ_gain_q15 * tone_level(v, 0, breath_q15)) >> 15) * static_cast<i32>(count) * 15892) >> 15;
        const u32 io = mul_u32_q28(root, det_a) >> 1;
        sine_pass(v.mix, v.organ_phase, io, g);
        v.organ_phase += io * opxy::block_frames;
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
    // Voice fields in locals for the loop: written through `v` they'd be reloaded and stored every
    // sample (the compiler can't prove `output` doesn't alias the voice).
    i32 ic1 = v.ic1, ic2 = v.ic2, breath = v.breath, held = v.held;
    u16 lfsr = v.lfsr, hold_count = v.hold_count;
    const i32* const mix = v.mix;
    for (unsigned i = 0; i < opxy::block_frames; ++i) {
        // Voice sum at 1.0 = 2^27, leaving the resonant integrators headroom.
        lfsr = step(lfsr);
        const i32 noise = multiply(breath, multiply(breath_amount, static_cast<i32>(static_cast<i16>(lfsr)) * 65536)) >> 4;
        breath = multiply(breath, breath_decay);
        const i32 x = ((mix[i] * recip) >> 3) + noise;

        const i32 v3 = x - ic2;
        const i32 v1 = multiply(a1, ic1) + multiply(a2, v3);
        const i32 v2 = ic2 + multiply(a2, ic1) + multiply(a3, v3);
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;

        if (hold_count == 0) { held = v2 * 6; hold_count = hold; }  // ×3 make-up gain into the soft clip
        --hold_count;
        i32 s = held;
        s += multiply((s & mask) - s, blend);

        // Cubic soft clip: unity for small signals, peak exactly 0.25 FS (outputPeakQ31).
        const i32 cl = clamp(s, 0x2fffffff);
        const i32 u = cl * 2 + multiply(cl, 0x55555555);
        output[i] = multiply(u - multiply(multiply(u, u), multiply(u, 0x2aaaaaab)), 0x30000000);
    }
    v.ic1 = ic1;
    v.ic2 = ic2;
    v.breath = breath;
    v.held = held;
    v.lfsr = lfsr;
    v.hold_count = hold_count;
}
}
