#include "display.h"
#include "tables.h"

// Reaction's screen: one halftone of a Gray-Scott colony and nothing else. Each stab seeds spots
// where its chord tones fall on a circle; Tone sets the pattern's scale; Breath's living chord
// feeds or starves each tone's patch while held; Age posterises and blocks the dots. The field
// grows while notes sound (and 1.5 s after), then freezes; at most 16 dots redraw a frame.
namespace reaction {
namespace screen {
using opxy::i32;
using opxy::u32;
using opxy::draw::unit;

const u32 redraw_budget = 16;
const i32 pitch_q10 = 13653;                 // 480 / 36 px, Q10
const i32 left_q10 = 6827, top_q10 = 46 * 1024;
const u32 level_shade[6] = {0, 3, 5, 7, 8, 10};               // stock greys, palette 0..10
const i32 level_scale[6] = {unit, 512, 896, 1280, 1664, 2048};  // radius 3 x scale: 1.5 .. 6 px
const char* const chord_names[8] = {"m7", "m9", "m11", "4ths", "maj9", "organ", "min", "5th"};
const char* const voicing_names[4] = {"close", "drop2", "spread", "bass5"};
const char* const titles[8] = {"chord", "bite", "drift", "organ", "voicing", "tone", "age", "breath"};
// Age's posterising: a level 0..5 shown with 5, 4, 3 or 2 grey steps (no divide in the frame loop).
const opxy::u8 posterise[4][6] = {{0, 0, 0, 5, 5, 5}, {0, 0, 2, 3, 5, 5}, {0, 1, 2, 4, 4, 5}, {0, 1, 2, 3, 4, 5}};

inline u32 choice(i32 q31, u32 count) { return q31 < 0 ? 0 : ((static_cast<u32>(q31) >> 16) * count) >> 15; }
inline i32 amount15(i32 q31) { return q31 < 0 ? 0 : q31 >> 16; }
inline opxy::u16 step(opxy::u16 s) { return static_cast<opxy::u16>((s >> 1) ^ (-(s & 1u) & 0xb400u)); }
inline u32 interval(i32 semi) { u32 x = static_cast<u32>(semi + 24); while (x >= 12) x -= 12; return x; }
inline i32 clip15(i32 x) { return x < 0 ? 0 : x > 32767 ? 32767 : x; }

// Simulation size for a scale in quarters (4..8): 36z x 13z cells.
inline void resize(DisplayState& s, u32 zq) {
    const u32 nx = 9 * zq, ny = (13 * zq + 2) >> 2;
    if (s.nx) {  // nearest-cell resample: bilinear blurs the spots until they die
        opxy::i16* du = s.u[s.side ^ 1];
        opxy::i16* dv = s.v[s.side ^ 1];
        for (u32 y = 0; y < ny; ++y)
            for (u32 x = 0; x < nx; ++x) {
                const u32 from = (y * s.ny / ny) * s.nx + x * s.nx / nx;
                du[y * nx + x] = s.u[s.side][from];
                dv[y * nx + x] = s.v[s.side][from];
            }
        s.side ^= 1;
    } else {
        for (u32 c = 0; c < nx * ny; ++c) { s.u[s.side][c] = 32767; s.v[s.side][c] = 0; }
    }
    s.nx = nx; s.ny = ny; s.zq = zq;
    for (u32 i = 0; i <= dots_x; ++i) s.col0[i] = static_cast<opxy::u16>(i * nx / dots_x);
    for (u32 j = 0; j <= dots_y; ++j) s.row0[j] = static_cast<opxy::u16>(j * ny / dots_y);
    s.settled = 0;
}

// Adds `amount` (Q15, may be negative) in a disc at a dot position (Q8 dots), radius Q8 dots.
inline void seed(DisplayState& s, i32 dx, i32 dy, i32 radius, i32 amount) {
    const i32 z = static_cast<i32>(s.zq);  // cells per dot, in quarters
    const i32 cx = (dx * z) >> 2, cy = (dy * z) >> 2, r = (radius * z) >> 2;  // Q8 cells
    const i32 r2 = r > 205 ? r : 205;  // at least 0.8 cell
    opxy::i16* u = s.u[s.side];
    opxy::i16* v = s.v[s.side];
    for (i32 y = (cy - r2) >> 8; y <= (cy + r2) >> 8; ++y) {
        if (y < 0 || y >= static_cast<i32>(s.ny)) continue;
        for (i32 x = (cx - r2) >> 8; x <= (cx + r2) >> 8; ++x) {
            if (x < 0 || x >= static_cast<i32>(s.nx)) continue;
            const i32 ox = (x << 8) + 128 - cx, oy = (y << 8) + 128 - cy;
            if ((ox >> 4) * (ox >> 4) + (oy >> 4) * (oy >> 4) > (r2 >> 4) * (r2 >> 4)) continue;
            const u32 c = static_cast<u32>(y) * s.nx + static_cast<u32>(x);
            v[c] = static_cast<opxy::i16>(clip15(v[c] + amount));
            if (amount > 0) u[c] = static_cast<opxy::i16>(clip15(u[c] - (amount >> 1)));
        }
    }
    s.settled = 0;
}

// One Gray-Scott step, F .035 / k .062 / Du .2 / Dv .1, Neumann edges: spots that hold ~20-35%
// of the field, so stabs read as separate colonies instead of filling it (.04 carpeted it).
inline void grow(DisplayState& s) {
    const i32 F = 1147, Fk = 1147 + 2032, Du = 6554, Dv = 3277;
    const i32 nx = static_cast<i32>(s.nx), ny = static_cast<i32>(s.ny);
    const opxy::i16* u = s.u[s.side];
    const opxy::i16* v = s.v[s.side];
    opxy::i16* nu = s.u[s.side ^ 1];
    opxy::i16* nv = s.v[s.side ^ 1];
    for (i32 y = 0; y < ny; ++y) {
        const i32 up = y ? -nx : 0, down = y < ny - 1 ? nx : 0;
        for (i32 x = 0; x < nx; ++x) {
            const i32 c = y * nx + x, l = x ? -1 : 0, r = x < nx - 1 ? 1 : 0;
            const i32 cu = u[c], cv = v[c];
            const i32 uvv = (((cu * cv) >> 15) * cv) >> 15;
            const i32 lu = u[c + l] + u[c + r] + u[c + up] + u[c + down] - 4 * cu;
            const i32 lv = v[c + l] + v[c + r] + v[c + up] + v[c + down] - 4 * cv;
            nu[c] = static_cast<opxy::i16>(clip15(cu + ((Du * lu) >> 15) - uvv + ((F * (32768 - cu)) >> 15)));
            nv[c] = static_cast<opxy::i16>(clip15(cv + ((Dv * lv) >> 15) + uvv - ((Fk * cv) >> 15)));
        }
    }
    s.side ^= 1;
    s.settled = 0;
}

// Where a chord note seeds, Q8 dots: on a circle around the field's centre, stretched to its width.
inline void place_note(const DisplayState& s, i32 semi, u32 voicing, i32 scale_q10, i32& x, i32& y) {
    const i32 radius = (voicing == 0 ? 768 : voicing == 2 ? 1280 : 960) + (voicing == 2 && semi > 12 ? 384 : 0);
    i32 tenths = static_cast<i32>(interval(semi)) * 300 + 2700;  // the root at the top
    if (tenths >= 3600) tenths -= 3600;
    const i32 cosine_at = tenths + 900 >= 3600 ? tenths - 2700 : tenths + 900;
    const i32 r = (radius * scale_q10) >> 10;
    x = 18 * 256 + ((opxy::draw::sine(cosine_at) * r * 2) >> 10) + s.wander_x;
    y = 1664 + ((opxy::draw::sine(tenths) * r * 7) >> 13) + s.wander_y;
}

// The chord's seeds: a strike, or the rest shape when the chord or voicing changes.
inline void strike(DisplayState& s, const opxy::draw::Input& in, i32 strength) {
    const u32 shape = choice(in.slots[0], 8) * 4 + choice(in.slots[4], 4);
    const opxy::i16* semis = semis_flat + shape * 5;
    const i32 organ = amount15(in.slots[3]), breath = amount15(in.slots[7]);
    for (u32 n = 0; n < note_count[shape]; ++n) {
        i32 x, y;
        place_note(s, semis[n], shape & 3, unit, x, y);
        seed(s, x, y, semis[n] < 0 ? 384 : 256, strength);  // bass5's sub seeds the centre, larger
        if (organ > 1638) {
            place_note(s, semis[n], shape & 3, unit / 2, x, y);
            seed(s, x, y, 154, (organ * 4) / 5);
        }
    }
    for (i32 k = 0; k < (breath * 12) >> 15; ++k) {  // breath: speckle on each strike
        s.lfsr = step(s.lfsr);
        const i32 x = static_cast<i32>((static_cast<u32>(s.lfsr) * (dots_x * 256)) >> 16);
        s.lfsr = step(s.lfsr);
        seed(s, x, static_cast<i32>((static_cast<u32>(s.lfsr) * (dots_y * 256)) >> 16), 102, 16384);
    }
}

// The living chord, as the engine's ring (same model, its own random draws): each tone's level.
inline void breathe(DisplayState& s, const opxy::i16* semis, u32 count, i32 breath) {
    const i32 chance = 19 + ((76 * breath) >> 15);
    for (u32 n = 0; n < count; ++n) {
        s.lfsr = step(s.lfsr);
        if (s.lfsr >= chance) continue;
        const u32 c = interval(semis[n]) * 4;
        for (u32 j = c + 1; j < c + 3; ++j) { if (s.ring_v[j] < 26214) s.ring_v[j] = 26214; if (s.ring_u[j] > 13107) s.ring_u[j] = 13107; }
    }
    const i32 F = 1147, Fk = 1147 + 2032, Du = 6554, Dv = 3277;
    const i32 first_u = s.ring_u[0], first_v = s.ring_v[0];
    i32 left_u = s.ring_u[47], left_v = s.ring_v[47];
    for (u32 c = 0; c < 48; ++c) {
        const i32 cu = s.ring_u[c], cv = s.ring_v[c];
        const i32 ru = c < 47 ? s.ring_u[c + 1] : first_u, rv = c < 47 ? s.ring_v[c + 1] : first_v;
        const i32 uvv = (((cu * cv) >> 15) * cv) >> 15;
        s.ring_u[c] = static_cast<opxy::i16>(clip15(cu + ((Du * (left_u + ru - 2 * cu)) >> 15) - uvv + ((F * (32768 - cu)) >> 15)));
        s.ring_v[c] = static_cast<opxy::i16>(clip15(cv + ((Dv * (left_v + rv - 2 * cv)) >> 15) + uvv - ((Fk * cv) >> 15)));
        left_u = cu;
        left_v = cv;
    }
}

// A dot's level 0..5 from the field under it, the strike's flash and Age's posterising.
inline u32 target(const DisplayState& s, u32 i, u32 j, i32 flash, u32 steps) {
    const opxy::i16* v = s.v[s.side];
    // At most 2 x 2 cells sit under a dot (z <= 2), so the mean is a shift.
    i32 sum = 0, shift = 0;
    const u32 y1 = s.row0[j + 1] > s.row0[j] ? s.row0[j + 1] : s.row0[j] + 1;
    const u32 x1 = s.col0[i + 1] > s.col0[i] ? s.col0[i + 1] : s.col0[i] + 1;
    for (u32 y = s.row0[j]; y < y1 && y < s.row0[j] + 2u; ++y)
        for (u32 x = s.col0[i]; x < x1 && x < s.col0[i] + 2u; ++x) sum += v[y * s.nx + x];
    shift = (y1 - s.row0[j] > 1) + (x1 - s.col0[i] > 1);
    const i32 mean = sum >> shift;
    i32 c = mean * 3 + (mean >> 2);  // x3.25: a grown spot reads as full
    c += (c * flash) >> 15;                    // bite: the strike flashes brighter
    return posterise[steps - 2][(clip15(c) * 5 + 16384) >> 15];
}

inline void caption(char* out, u32 slot, i32 value) {
    using opxy::draw::copy;
    if (slot == 0) { copy(out, opxy::draw::header_capacity, chord_names[choice(value, 8)]); return; }
    if (slot == 4) { copy(out, opxy::draw::header_capacity, voicing_names[choice(value, 4)]); return; }
    if (slot == 5) {  // 200 Hz x 40^tone: 2^(5.32 tone) by octave and a linear mantissa
        const i32 oct_q12 = (amount15(value) * 21800) >> 15;
        const i32 f = oct_q12 & 4095;  // 2^f ~ 1 + f(0.6602 + 0.3398 f), within 0.3%
        const i32 hz = (200 << (oct_q12 >> 12)) * (4096 + ((f * (2704 + ((1392 * f) >> 12))) >> 12)) >> 12;
        char* p = out;
        if (hz < 1000) {
            if (hz >= 100) *p++ = static_cast<char>('0' + hz / 100);
            *p++ = static_cast<char>('0' + hz / 10 % 10); *p++ = static_cast<char>('0' + hz % 10); *p++ = 'h'; *p++ = 'z';
        } else {
            const i32 tenths = (hz + 50) / 100;
            *p++ = static_cast<char>('0' + tenths / 10); *p++ = '.'; *p++ = static_cast<char>('0' + tenths % 10); *p++ = 'k';
        }
        *p = 0;
        return;
    }
    opxy::draw::header_amount(out, opxy::draw::header_capacity, value);
}
}  // namespace screen

inline void display_reset(DisplayState& state) {
    state.header.reset();
    state.notes.reset();
    state.shape = 0;  // the next frame re-seeds and places every dot
}

inline void display(DisplayState& s, const opxy::draw::Input& in, Frame& frame) {
    using namespace screen;
    char values[8][opxy::draw::header_capacity];
    for (u32 i = 0; i < 8; ++i) caption(values[i], i, in.slots[i]);
    const opxy::u8 pages[2][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}};
    opxy::draw::page_header(s.header, in, frame, titles, values, 0, pages);

    const i32 elapsed = opxy::draw::clamp(in.elapsed, 0, 102);
    const u32 zq = 4 + ((static_cast<u32>(amount15(in.slots[5])) * 4 + 16384) >> 15);
    const u32 shape = choice(in.slots[0], 8) * 4 + choice(in.slots[4], 4) + 1;
    bool redraw_all = false;
    if (!s.shape) {  // first frame after reset: the rest shape, every dot placed
        if (!s.lfsr) s.lfsr = 0xace1u;
        s.nx = 0; s.side = 0;
        resize(s, zq);
        for (u32 c = 0; c < 48; ++c) { s.ring_u[c] = 32767; s.ring_v[c] = 0; }
        s.serial = in.note_on_serial;
        s.awake = 0; s.flash = 0; s.wander_x = s.wander_y = 0;
        redraw_all = true;
    }
    if (zq != s.zq) resize(s, zq);
    if (shape != s.shape) {  // a new chord or voicing: clear and show its seeds
        for (u32 c = 0; c < s.nx * s.ny; ++c) { s.u[s.side][c] = 32767; s.v[s.side][c] = 0; }
        s.shape = shape;
        strike(s, in, 22937);
    }

    s.notes.update(in);
    const bool held = in.held_notes > 0 && in.held_notes <= 128;
    if (in.note_on_serial != s.serial) {
        s.serial = in.note_on_serial;
        for (u32 c = 0; c < 48; ++c) { s.ring_u[c] = 32767; s.ring_v[c] = 0; }  // every tone present at the strike
        strike(s, in, 14746 + ((amount15(in.slots[1]) * 18021) >> 15));
        s.flash = in.reduced_motion ? 0 : amount15(in.slots[1]);
        s.awake = 1536;
    }
    if (held) s.awake = 1536;
    if (s.awake > 0) {
        // Drift: the seeds wander, up to about two dots at 100.
        const i32 drift = amount15(in.slots[2]);
        s.lfsr = step(s.lfsr);
        s.wander_x += ((static_cast<i32>(s.lfsr & 255) - 128) * drift >> 15) - (s.wander_x >> 5);
        s.lfsr = step(s.lfsr);
        s.wander_y += ((static_cast<i32>(s.lfsr & 255) - 128) * drift >> 16) - (s.wander_y >> 5);
        // Breath's living chord, while held: each tone's patch is fed or starved by its ring level.
        const opxy::i16* semis = semis_flat + (shape - 1) * 5;
        const u32 count = note_count[shape - 1];
        const i32 breath = amount15(in.slots[7]);
        for (i32 k = (elapsed * 344) >> 10; k > 0; --k) breathe(s, semis, count, breath);
        if (held && breath)
            for (u32 n = 0; n < count; ++n) {
                const u32 c = interval(semis[n]) * 4;
                const i32 level = 32768 - ((breath * (32768 - ((s.ring_u[c] + s.ring_u[c + 1] + s.ring_u[c + 2] + s.ring_u[c + 3]) >> 2))) >> 15);
                i32 x, y;
                place_note(s, semis[n], (shape - 1) & 3, unit, x, y);
                if (level < 16384) seed(s, x, y, 384, (level - 16384) >> 3);  // under half: the patch is eaten back
            }
        const i32 steps = opxy::draw::clamp((elapsed * 240) >> 10, 1, 8);
        for (i32 k = 0; k < (in.reduced_motion ? 2 : steps); ++k) grow(s);
        if (!held) s.awake -= elapsed;
    }
    if (s.flash) { s.flash -= (s.flash * elapsed * 9) >> 10; if (s.flash < 64) s.flash = 0; s.settled = 0; }

    // Age: fewer grey steps (5 -> 2), and past 50 the dots hold in 2 x 2 blocks.
    const i32 age = amount15(in.slots[6]);
    const u32 steps = 5 - static_cast<u32>((age * 3) >> 15);
    const bool blocks = age > 16384;
    if (s.settled && !redraw_all) return;
    u32 changed = 0, seen = 0;
    for (; seen < dot_count && (redraw_all || changed < redraw_budget); ++seen) {
        const u32 k = s.cursor, i = s.cursor_i, j = s.cursor_j;
        s.cursor = k + 1 == dot_count ? 0 : k + 1;
        if (++s.cursor_i == dots_x) { s.cursor_i = 0; s.cursor_j = s.cursor_j + 1 == dots_y ? 0 : s.cursor_j + 1; }
        const u32 level = target(s, blocks ? i & ~1u : i, blocks ? j & ~1u : j, s.flash, steps);
        if (!redraw_all && level == s.drawn[k]) continue;
        s.drawn[k] = static_cast<opxy::u8>(level);
        if (level) opxy::draw::place(frame, first_dot + k, left_q10 + static_cast<i32>(i) * pitch_q10, top_q10 + static_cast<i32>(j) * pitch_q10,
                                     level_scale[level], level_shade[level], opxy::draw::fill_and_stroke);
        else opxy::draw::hide(frame, first_dot + k);
        ++changed;
    }
    if (seen == dot_count && !changed && s.awake <= 0 && !s.flash) s.settled = 1;
}
}
