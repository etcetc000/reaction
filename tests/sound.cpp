// Reaction's sound checks (SPEC section 10), compiled for the host and run by
// python sdk.py test --machine <folder>.
#include "../engine.cpp"
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
using namespace reaction;
const double fs = 44100.0, pi = 3.14159265358979323846;
const opxy::i32 peak = 536870912;  // definition.json outputPeakQ31
enum { seed, bite, drift, organ, field, tone, age, breath };
int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}

opxy::i32 q31(double x) { return x >= 1 ? 0x7fffffff : static_cast<opxy::i32>(std::lround(x * 2147483647.0)); }
opxy::i32 choice(unsigned index, unsigned count) { return q31((index + 0.5) / count); }
opxy::u32 increment(double hz) { return static_cast<opxy::u32>(std::llround(hz / fs * 4294967296.0)); }

struct Patch {
    opxy::i32 p[8];
    Patch() {
        p[seed] = choice(8, 64); p[bite] = q31(0.6); p[drift] = q31(0.35); p[organ] = q31(0.2);
        p[field] = choice(2, 8); p[tone] = q31(0.32); p[age] = q31(0.3); p[breath] = q31(0.25);
    }
};

// Renders `frames` samples of one note into doubles (1.0 = full scale).
std::vector<double> play(const Patch& patch, double hz, unsigned frames) {
    static Voice voice;
    static Shared shared;
    initialize(voice, shared, 1);
    start(voice, shared, 1);
    opxy::u32 pitch[opxy::block_frames];
    for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = increment(hz);
    opxy::i32 out[opxy::block_frames];
    std::vector<double> samples;
    while (samples.size() < frames) {
        render(voice, shared, 1, out, patch.p, pitch);
        for (unsigned i = 0; i < opxy::block_frames; ++i) samples.push_back(out[i] / 2147483648.0);
    }
    samples.resize(frames);
    return samples;
}

// Hann-windowed DFT magnitude at an arbitrary frequency.
double magnitude(const std::vector<double>& x, unsigned from, unsigned n, double hz) {
    double re = 0, im = 0;
    for (unsigned i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * pi * i / n), a = 2 * pi * hz * i / fs;
        re += x[from + i] * w * std::cos(a);
        im -= x[from + i] * w * std::sin(a);
    }
    return std::sqrt(re * re + im * im);
}

double centroid(const std::vector<double>& x, unsigned from, unsigned n) {
    double weighted = 0, total = 0;
    for (double hz = 50; hz < 15000; hz += 25) {
        const double m = magnitude(x, from, n, hz);
        weighted += m * hz;
        total += m;
    }
    return weighted / total;
}

void test_bounded() {
    static Voice voice;
    static Shared shared;
    const double pitches[3] = {16.0, 220.0, 8000.0};
    opxy::i32 out[opxy::block_frames];
    opxy::u32 pitch[opxy::block_frames];
    bool bounded = true, sounding = false;
    for (unsigned shape = 0; shape < 512; ++shape)
        for (unsigned c = 0; c < 8; ++c) {  // every voicing, eight corners each, all 64 across shapes
            const unsigned corner = (c * 8 + shape) & 63;
            Patch patch;
            patch.p[seed] = choice(shape / 8, 64);
            patch.p[field] = choice(shape % 8, 8);
            const unsigned continuous[6] = {bite, drift, organ, tone, age, breath};
            for (unsigned k = 0; k < 6; ++k) patch.p[continuous[k]] = corner & (1u << k) ? 0x7fffffff : 0;
            const opxy::u32 inc = increment(pitches[(shape + corner) % 3]);
            for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = inc;
            initialize(voice, shared, 7);
            for (unsigned block = 0; block < 48; ++block) {
                if (block % 16 == 0) start(voice, shared, 7);  // restarts mid-note
                render(voice, shared, 7, out, patch.p, pitch);
                for (unsigned i = 0; i < opxy::block_frames; ++i) {
                    bounded = bounded && out[i] >= -peak && out[i] <= peak;
                    sounding = sounding || out[i] != 0;
                }
            }
        }
    check(bounded, "1 bounded: output above outputPeakQ31");
    check(sounding, "1 bounded: silent");
}

void test_pitch() {
    Patch patch;
    patch.p[seed] = choice(8, 64);  // the default voicing, seed 9 maj3: its tones under 400 Hz at A3
    patch.p[field] = choice(2, 8);
    patch.p[drift] = 0;
    patch.p[organ] = 0;
    patch.p[bite] = 0;
    patch.p[tone] = 0x7fffffff;
    patch.p[age] = 0;
    patch.p[breath] = 0;
    const std::vector<double> x = play(patch, 220.0, 22050 + 16384);
    // The table's tones between 100 and 400 Hz, and as many largest local maxima there on a 0.25 Hz
    // grid, refined to 0.01 Hz.
    const unsigned shape = 8 * 8 + 2;
    double expected[5];
    unsigned want = 0;
    for (unsigned n = 0; n < note_count[shape]; ++n) {
        const double hz = 220.0 * std::pow(2.0, semis_flat[shape * voicing_stride + n] / 12.0);
        if (hz >= 100 && hz < 400) expected[want++] = hz;
    }
    check(want >= 3, "2 pitch: the default voicing has under three tones at A3");
    double best[5] = {0, 0, 0, 0, 0}, at[5] = {0, 0, 0, 0, 0};
    double previous = 0, current = magnitude(x, 22050, 16384, 100);
    for (double hz = 100.25; hz < 400; hz += 0.25) {
        const double next = magnitude(x, 22050, 16384, hz);
        if (current > previous && current >= next) {
            double peak_hz = hz - 0.25, peak_m = current;
            for (double f = hz - 0.5; f <= hz; f += 0.01) {
                const double m = magnitude(x, 22050, 16384, f);
                if (m > peak_m) { peak_m = m; peak_hz = f; }
            }
            for (unsigned k = 0; k < want; ++k)
                if (peak_m > best[k]) {
                    for (unsigned j = want - 1; j > k; --j) { best[j] = best[j - 1]; at[j] = at[j - 1]; }
                    best[k] = peak_m; at[k] = peak_hz;
                    break;
                }
        }
        previous = current;
        current = next;
    }
    for (unsigned e = 0; e < want; ++e) {
        bool found = false;
        for (unsigned k = 0; k < want; ++k) found = found || std::fabs(1200 * std::log2(at[k] / expected[e])) <= 3;
        if (!found) std::printf("  pitch: no peak within 3 cents of %.1f Hz (peaks %.2f %.2f %.2f)\n",
                                expected[e], at[0], at[1], at[2]);
        check(found, "2 pitch");
    }
}

// The grown voicings: each has the root, 2..5 distinct tones inside the ratio table (-12..+35).
void test_table() {
    bool ok = true;
    for (unsigned shape = 0; shape < 512; ++shape) {
        const unsigned count = note_count[shape];
        bool root = false;
        ok = ok && count >= 2 && count <= 4;
        for (unsigned n = 0; n < count && n < 4; ++n) {
            const int semi = semis_flat[shape * voicing_stride + n];
            root = root || semi == 0;
            ok = ok && semi >= -12 && semi <= 35;
            for (unsigned m = 0; m < n; ++m) ok = ok && semis_flat[shape * voicing_stride + m] != semi;
        }
        ok = ok && root;
    }
    check(ok, "voicing table: a voicing without its root, out of range or repeating a tone");
}

// Golden output: exact samples of fixed patches, hashed (FNV-1a over the Q31 words), so a CPU refactor
// that must not change the sound proves it. Regenerate only for a deliberate sound change.
// Revision 9: the Organ became one computed sine an octave below the root; cases with Organ > 0 re-recorded.
struct Golden { const char* name; double seed, field, organ, breath, drift, age, hz; unsigned restart; opxy::u32 hash; };
void test_golden() {
    static const Golden cases[] = {
        {"default A3", 8, 2, .2, .25, .35, .3, 220, 0, 0xe317eb94},
        {"6ths C6 restarts", 45, 5, .2, .25, .35, .3, 1046.5, 37, 0x9653e4d9},
        {"spars", 41, 7, .2, .25, .35, .3, 220, 0, 0xda64f57d},
        {"organ 0, clstr", 3, 0, 0, .25, .35, .3, 330, 0, 0x317d9351},
        {"organ 1, oct", 20, 6, 1, .25, .35, .3, 110, 0, 0x6f9dc3b4},
        {"breath+drift 1", 8, 2, .2, 1, 1, .3, 440, 0, 0x64a866bb},
        {"age 1, high", 30, 4, .5, .25, .35, 1, 2093, 23, 0x8487f423},
    };
    static Voice voice;
    static Shared shared;
    bool ok = true;
    for (const Golden& g : cases) {
        Patch patch;
        patch.p[seed] = choice(static_cast<unsigned>(g.seed), 64);
        patch.p[field] = choice(static_cast<unsigned>(g.field), 8);
        patch.p[organ] = q31(g.organ); patch.p[breath] = q31(g.breath); patch.p[drift] = q31(g.drift); patch.p[age] = q31(g.age);
        initialize(voice, shared, 3);
        start(voice, shared, 3);
        opxy::u32 pitch[opxy::block_frames];
        for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = increment(g.hz);
        opxy::i32 out[opxy::block_frames];
        opxy::u32 h = 2166136261u;
        for (unsigned block = 0; block < 1400; ++block) {
            if (g.restart && block % g.restart == g.restart - 1) start(voice, shared, 3);
            render(voice, shared, 3, out, patch.p, pitch);
            for (unsigned i = 0; i < opxy::block_frames; ++i)
                for (int b = 0; b < 4; ++b) { h ^= (static_cast<opxy::u32>(out[i]) >> (8 * b)) & 255u; h *= 16777619u; }
        }
        if (h != g.hash) { std::printf("  golden: %s hash 0x%08x, expected 0x%08x\n", g.name, h, g.hash); ok = false; }
    }
    check(ok, "golden: the output changed");
}

void test_bite() {
    Patch patch;
    patch.p[age] = 0;
    patch.p[breath] = 0;
    patch.p[bite] = 0x7fffffff;
    std::vector<double> x = play(patch, 261.63, 17640);
    const double hard = centroid(x, 0, 2205) / centroid(x, 13230, 4410);
    patch.p[bite] = 0;
    x = play(patch, 261.63, 17640);
    const double soft = centroid(x, 0, 2205) / centroid(x, 13230, 4410);
    std::printf("  bite centroid ratio: %.2f at bite 1, %.2f at bite 0\n", hard, soft);
    check(hard > 2.0, "3 bite: bite 1 does not close");
    check(soft < 1.3, "3 bite: bite 0 moves");
}

void test_ratios() {
    double worst = 0;
    for (unsigned r = 0; r < 48; ++r)
        for (unsigned k = 0; k < 20; ++k) {
            const opxy::u32 inc = increment(20.0 * std::pow(250.0, k / 19.0));
            const double exact = static_cast<double>(inc) * ratio_q28[r] / 268435456.0;
            if (exact >= 2147483647.0) continue;  // clamped at Nyquist
            const double error = std::fabs(mul_u32_q28(inc, ratio_q28[r]) - exact) / exact;
            worst = error > worst ? error : worst;
        }
    std::printf("  mul_u32_q28 worst relative error %.3g\n", worst);
    check(worst <= 1.0 / 1048576, "6 ratios");
}

// Breath: held, the chord's tones fade in and out on their own; at 0 they hold still. Reads each
// tone's applied level per block (the detuned saw pair's beating hides it in a spectrum).
void test_living() {
    const opxy::i16 m9[5] = {0, 3, 7, 10, 14};
    for (int b = 0; b < 2; ++b) {
        static Voice voice;
        static Shared shared;
        Patch patch;
        patch.p[breath] = b ? 0x7fffffff : 0;
        opxy::u32 pitch[opxy::block_frames];
        for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = increment(261.6256);
        opxy::i32 out[opxy::block_frames];
        initialize(voice, shared, 3);
        start(voice, shared, 3);
        double deepest = 1, least_present = 1;
        unsigned present[5] = {0, 0, 0, 0, 0}, blocks = 0;
        for (unsigned block = 0; block < 44100 * 12 / 64; ++block) {
            render(voice, shared, 3, out, patch.p, pitch);
            if (block < 689) continue;  // the first second: the strike, before any breath
            ++blocks;
            for (unsigned t = 0; t < 5; ++t) {
                const double level = tone_level(voice, m9[t], voice.smooth[s_breath] >> 16) / 32768.0;
                deepest = std::fmin(deepest, level);
                present[t] += level > .5;
            }
        }
        for (unsigned t = 0; t < 5; ++t) least_present = std::fmin(least_present, double(present[t]) / blocks);
        std::printf("  living chord, breath %d: deepest dip %.2f, least-present tone %.0f%% of the time\n", b, deepest, 100 * least_present);
        if (b) { check(deepest < .5, "7 living: no tone breathes out at breath 1"); check(least_present > .6, "7 living: a tone is mostly gone"); }
        else check(deepest == 1, "7 living: tones move at breath 0");
    }
}
}

int main() {
    test_ratios();
    test_table();
    test_bounded();
    test_pitch();
    test_bite();
    test_living();
    test_golden();
    if (!failures) std::puts("PASS reaction sound tests");
    return failures ? 1 : 0;
}
