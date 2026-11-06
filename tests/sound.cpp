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
enum { canopy, diffuse, root, feed };
int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}

opxy::i32 q31(double x) { return x >= 1 ? 0x7fffffff : static_cast<opxy::i32>(std::lround(x * 2147483647.0)); }
opxy::u32 increment(double hz) { return static_cast<opxy::u32>(std::llround(hz / fs * 4294967296.0)); }

struct Patch {
    opxy::i32 p[8];
    Patch() {
        p[canopy] = q31(0.32); p[diffuse] = q31(0.35); p[root] = q31(0.2); p[feed] = q31(0.3);
        for (unsigned k = 4; k < 8; ++k) p[k] = 0;  // undeclared words read zero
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
    for (unsigned corner = 0; corner < 16; ++corner)  // every corner of the four controls, at three pitches
        for (unsigned h = 0; h < 3; ++h) {
            Patch patch;
            for (unsigned k = 0; k < 4; ++k) patch.p[k] = corner & (1u << k) ? 0x7fffffff : 0;
            const opxy::u32 inc = increment(pitches[h]);
            for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = inc;
            initialize(voice, shared, 7);
            for (unsigned block = 0; block < 2000; ++block) {
                if (block % 500 == 0) start(voice, shared, 7);  // restarts mid-note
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

// The note's pitch: at Diffuse 0 the pair sits 2 cents either side of the note, so the strongest peak
// near A3 is within 3 cents of 220 Hz; with Root up, the sine an octave below is there too.
double strongest(const std::vector<double>& x, double from_hz, double to_hz) {
    double best = 0, at = 0;
    for (double hz = from_hz; hz < to_hz; hz += 0.05) {
        const double m = magnitude(x, 22050, 32768, hz);
        if (m > best) { best = m; at = hz; }
    }
    return at;
}
void test_pitch() {
    Patch patch;
    patch.p[diffuse] = 0;
    patch.p[root] = q31(0.6);
    patch.p[canopy] = 0x7fffffff;
    patch.p[feed] = 0;
    const std::vector<double> x = play(patch, 220.0, 22050 + 32768);
    const double note = strongest(x, 210, 230), sub = strongest(x, 105, 115);
    std::printf("  pitch: note peak %.2f Hz, root peak %.2f Hz\n", note, sub);
    check(std::fabs(1200 * std::log2(note / 220.0)) <= 3, "2 pitch: the saw pair is off its note");
    check(std::fabs(1200 * std::log2(sub / 110.0)) <= 3, "2 pitch: the root is not an octave below");
}

// The strike: the bite envelope opens the canopy at the start of a note and closes over ~110 ms.
void test_strike() {
    Patch patch;
    patch.p[feed] = 0;
    const std::vector<double> x = play(patch, 261.63, 17640);
    const double ratio = centroid(x, 0, 2205) / centroid(x, 13230, 4410);
    std::printf("  strike centroid ratio: %.2f\n", ratio);
    check(ratio > 1.5, "3 strike: the bite does not open the canopy");
}

void test_ratios() {
    double worst = 0;
    for (int cents = -1600; cents <= 1600; cents += 100)
        for (unsigned k = 0; k < 20; ++k) {
            const opxy::u32 inc = increment(20.0 * std::pow(250.0, k / 19.0)), ratio = cents_ratio_q28(cents * 256 / 100);
            const double exact = static_cast<double>(inc) * ratio / 268435456.0;
            if (exact >= 2147483647.0) continue;  // clamped at Nyquist
            const double error = std::fabs(mul_u32_q28(inc, ratio) - exact) / exact;
            worst = error > worst ? error : worst;
        }
    std::printf("  mul_u32_q28 worst relative error %.3g\n", worst);
    check(worst <= 1.0 / 1048576, "6 ratios");
}

// Feed: at 0 the living ring is never seeded and the canopy stays put; at full, spots grow and open
// it, by at most an octave. Reads the ring's glided activity per block over 12 s.
void test_feed() {
    for (int f = 0; f < 2; ++f) {
        static Voice voice;
        static Shared shared;
        Patch patch;
        patch.p[feed] = f ? 0x7fffffff : 0;
        opxy::u32 pitch[opxy::block_frames];
        for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = increment(130.81);
        opxy::i32 out[opxy::block_frames];
        initialize(voice, shared, 3);
        start(voice, shared, 3);
        int lowest = 32767, highest = 0;
        unsigned open = 0, blocks = 0;
        for (unsigned block = 0; block < 44100 * 12 / 64; ++block) {
            render(voice, shared, 3, out, patch.p, pitch);
            lowest = voice.living < lowest ? voice.living : lowest;
            highest = voice.living > highest ? voice.living : highest;
            open += voice.living > 8192;
            ++blocks;
        }
        std::printf("  feed %d: living activity %.2f..%.2f, open %.0f%% of the time\n", f, lowest / 32768.0, highest / 32768.0, 100.0 * open / blocks);
        if (f) { check(highest > 16384, "7 feed: the canopy never opens at feed 1"); check(open < blocks, "7 feed: the canopy never closes"); }
        else check(highest == 0, "7 feed: the canopy moves at feed 0");
    }
}

// Golden output: exact samples of fixed patches, hashed (FNV-1a over the Q31 words), so a CPU refactor
// that must not change the sound proves it. Regenerate only for a deliberate sound change.
// Revision 10: one voice and four controls (Canopy, Diffuse, Root, Feed); all re-recorded.
struct Golden { const char* name; double canopy, diffuse, root, feed, hz; unsigned restart; opxy::u32 hash; };
void test_golden() {
    static const Golden cases[] = {
        {"default A3", .32, .35, .2, .3, 220, 0, 0x4ce8eaa1},
        {"root 1, A1", .32, .35, 1, .3, 55, 0, 0xbb051fe6},
        {"feed 1", .32, .35, .2, 1, 220, 0, 0x6610d6be},
        {"canopy 0, diffuse 1", 0, 1, .2, .3, 330, 0, 0x5c1056ba},
        {"high, restarts", .8, .35, .5, .5, 2093, 23, 0x10607447},
    };
    static Voice voice;
    static Shared shared;
    bool ok = true;
    for (const Golden& g : cases) {
        Patch patch;
        patch.p[canopy] = q31(g.canopy); patch.p[diffuse] = q31(g.diffuse); patch.p[root] = q31(g.root); patch.p[feed] = q31(g.feed);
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
}

int main() {
    test_ratios();
    test_bounded();
    test_pitch();
    test_strike();
    test_feed();
    test_golden();
    if (!failures) std::puts("PASS reaction sound tests");
    return failures ? 1 : 0;
}
