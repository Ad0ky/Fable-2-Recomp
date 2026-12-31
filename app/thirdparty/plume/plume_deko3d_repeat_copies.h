//
// banjo-nx (2026-12-30, the GPU round: banjo_gpu2_repeat_resolves, A/B 4331): a copy of a target made a second time, left out by the GPU
// itself when none of the draws in between passed a sample. The rules alone (plume_deko3d.h Deko3DRepeatCopyNext uses them;
// tools/tests/repeat_copies_test.py).
//
// Nuts & Bolts resolves its scene's colour and depth, draws its water, and resolves both again into the same two textures. With the water
// behind a hill nothing was written, and the second pair writes the first one's texels once more: 0.7 ms. Whether the water is seen only the
// GPU knows, so the GPU decides: it counts the samples that passed before the first draw behind a copy and before the next copy, and makes the
// next one only if the two counts differ (conditional rendering, SET_RENDER_ENABLE with "not equal").
//
// Exact, because a copy is a function of its source's texels and of its own state (Way), and
// - Same: a copy is only ever held against one with the same source, the same target and the same Way, drawn before in this list.
// - The source: written by draws only, and a draw writes colour or depth only where a sample passes. (The stencil is written where one fails as
//   well: a copy that reads it is not given here.) Any other write (a clear, a copy into it) is told by Written: the copy is made.
// - The counts are asked for before the first draw that can write the source (the first bind of it as a target behind the copy) and behind the
//   last one: a bind of the source once the second count is taken ends the window. Draws into other targets in between, or copies that
//   are not of the window, count as well: a copy too many, never one too few.
// - The target: bound for another draw, or written by anything else, it is forgotten.
// - The CPU's side sees a copy that was made: the barriers, the layouts and every note of the textures are the same, and the target holds
//   the same texels as if it had been.
//
// A window's two counts lie side by side (the condition compares the 8 bytes at an address with those 16 further on). Both places are set to
// different values before the list is recorded: a count the GPU has not written yet makes the copy, too.
//
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace plume {

struct Deko3DRepeatCopies {
    static constexpr uint32_t kMax = 4;    // copies kept at once
    static constexpr uint32_t kEach = 3;   // copies of one window that may be left out
    static constexpr uint32_t kReports = 2 + 2 * kEach;  // a window's reports: its two counts, and one on each side of each such copy
    static constexpr uint32_t kReportBytes = 16;         // the count, then the time

    // All that the copy's draw is made of, but for the texels.
    struct Way {
        uint64_t pipeline = 0;
        uint64_t layout = 0;
        uint32_t draw[5] = {};      // the primitive, the vertices, the instances, the first of each
        uint32_t scissor[4] = {};
        uint32_t viewport[6] = {};  // (its floats' bits)
        uint32_t flipped = 0;
        uint32_t push[16] = {};
        bool operator==(const Way &o) const { return !std::memcmp(this, &o, sizeof(*this)); }
    };
    static_assert(sizeof(Way) == 16 + 4 * 32);  // (no hole in it)

    // Textures by a number no other one ever has (Deko3DTexture::serial); 0: none.
    struct Copy {
        uint32_t from = 0, to = 0;
        Way way;
    };
    struct List {
        Copy copies[kMax];
        uint32_t count = 0;
        const Copy *find(uint32_t from, uint32_t to) const {
            for (uint32_t i = 0; i < count; i++)
                if (copies[i].from == from && copies[i].to == to)
                    return &copies[i];
            return nullptr;
        }
        bool hasFrom(uint32_t id) const {
            for (uint32_t i = 0; i < count; i++)
                if (copies[i].from == id)
                    return true;
            return false;
        }
        void drop(uint32_t id, bool sources) {
            for (uint32_t i = 0; i < count;)
                if (copies[i].to == id || (sources && copies[i].from == id))
                    copies[i] = copies[--count];
                else
                    i++;
        }
    };
    List made;    // since a source was last bound as a target
    List before;  // the window's: made before it began
    bool counted = false;  // the window's second count is taken
    uint32_t from = 0, to = 0;  // the copy that comes next

    bool any() const { return (made.count | before.count | to) != 0; }
    void clear() {
        made.count = before.count = 0;
        counted = false;
        from = to = 0;
    }

    // The next draw copies 'f' to 't', if nothing else is said before it. True: the window's second count is to be taken now.
    bool next(uint32_t f, uint32_t t) {
        from = f;
        to = t;
        if (counted || !before.find(f, t))
            return false;
        counted = true;
        return true;
    }
    // Not after all.
    void none() { from = to = 0; }

    // Whether that copy, drawn this way, only repeats one made before the window: the two counts decide.
    bool same(const Way &way) const {
        const Copy *const c = counted ? before.find(from, to) : nullptr;
        return c && c->way == way;
    }
    // It is drawn (or left to the counts, which comes to the same).
    void drawn(const Way &way) {
        made.drop(to, false);
        before.drop(to, false);
        if (made.count < kMax) {
            Copy &c = made.copies[made.count++];
            c.from = from;
            c.to = to;
            c.way = way;
        }
        none();
    }

    // Targets are bound (the copy's own, too). True: a window begins: its first count is to be taken now, in a new place.
    bool targets(const uint32_t *ids, uint32_t count) {
        bool source = false, again = false;
        for (uint32_t i = 0; i < count; i++) {
            if (ids[i] != to) {
                made.drop(ids[i], false);
                before.drop(ids[i], false);
            }
            source |= made.hasFrom(ids[i]);
            again |= before.hasFrom(ids[i]);
        }
        if (source) {
            before = made;
            made.count = 0;
            counted = false;
            return true;
        }
        if (again && counted)  // drawn into behind the second count, and no copy was made in between
            before.count = 0;
        return false;
    }

    // 't' is written by something that is no draw.
    void written(uint32_t t) {
        made.drop(t, true);
        before.drop(t, true);
    }
};

// A window's reports as the GPU left them (its count and its time, eight times), once the list has run.
struct Deko3DRepeatResult {
    bool nothing = false;     // no sample passed between the two counts
    uint32_t leftOut = 0;     // copies the GPU left out
    uint32_t wrong = 0;       // of them: although samples passed (never)
};
inline Deko3DRepeatResult Deko3DReadRepeats(const volatile uint64_t *reports, uint32_t copies) {
    Deko3DRepeatResult r;
    r.nothing = reports[0] == reports[2];
    for (uint32_t k = 0; k < copies; k++) {
        const uint64_t passed = reports[2 * (3 + 2 * k)] - reports[2 * (2 + 2 * k)];
        r.leftOut += passed == 0;
        r.wrong += passed == 0 && !r.nothing;
    }
    return r;
}
inline void Deko3DResetRepeats(volatile uint64_t *reports) {
    for (uint32_t k = 0; k < Deko3DRepeatCopies::kReports; k++)
        reports[2 * k] = k & 1 ? ~uint64_t(0) : 0;
}

} // namespace plume
