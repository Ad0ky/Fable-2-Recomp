#pragma once
// Port 2173 (Deko3DOptions::prePass, renut_pre_pass): a few large opaque draws of a view are drawn into the depth first, in front of
// the view, so that what they hide is not shaded. Which draws may do that, where such a group of draws has to end so that the picture is
// the same bit for bit, and which of them are worth it. Without deko3d: tools/tests/pre_pass_rules_test.cpp runs the rules over random
// draws in a small depth buffer, with and without the draws in front.
//
// Why it is exact, for one sample of a group: let Z be the nearest of the depth before the group and of all joined draws there. Every
// depth write of the group goes one way, so the depth with the pre-pass is the nearer of Z and the depth without it. Take the first draw
// at which that is no longer another depth: a joined one at Z (an equal depth passes), or an earlier writer nearer than Z. It passes both
// ways, it is opaque, and it writes every channel that any draw of the group wrote before it. So from there on both the depth and all
// colours are the same, whatever was drawn or left out before, and of equal depths the last one wins as ever.
#include <cstdint>

namespace plume {

struct Deko3DPrePassGroup {
    enum Fact : uint32_t {
        kWrites = 1,         // the depth test is on and writes
        kGreater = 2,        // GREATER or GEQUAL
        kLess = 4,           // LESS or LEQUAL
        kEqualPasses = 8,    // (of these) an equal depth passes too
        kEqualOnly = 16,     // EQUAL: what it writes is there already
        kNotOpaque = 32,     // blends, or has a logic operation
        kKills = 64,         // by the program, its sample mask, the alpha test or alpha to coverage
        kEarlyTests = 128,   // the tests come before the program: what that kills has written its depth
        kStencilWrites = 256,
        kStores = 512,       // a program that writes memory: drawn once, and as often as today
        kNoJoin = 1024,      // stencil test, depth output, geometry program, a vertex program that reads textures: stays where it is
    };

    uint32_t written = 0;  // colour channels (four a target, those the targets have) that a draw of the group wrote
    uint32_t way = 0;      // kGreater or kLess, by the first depth write

    // A draw that belongs to no group: what is open ends before it, the next one begins behind it.
    static bool Outside(uint32_t facts) {
        return (facts & (kStencilWrites | kStores)) || ((facts & kWrites) && !(facts & (kGreater | kLess | kEqualOnly)));
    }
    // A draw that ends the group and begins the next one: it moves the depth, and could leave a colour of what was drawn before.
    // 'covers': the channels it writes for certain (mask and program).
    bool Breaks(uint32_t facts, uint32_t covers) const {
        if (!(facts & kWrites) || (facts & kEqualOnly))
            return false;
        if (way && !(facts & way))
            return true;  // (the picture would be right even so; what renut_pre_pass_check counts would not)
        const bool leaves = (facts & kNotOpaque) || (facts & (kKills | kEarlyTests)) == (kKills | kEarlyTests) || (written & ~covers);
        return written && leaves;
    }
    // (asked behind the two above)
    bool MayJoin(uint32_t facts, uint32_t covers) const {
        return (facts & (kWrites | kEqualPasses | kNotOpaque | kKills | kNoJoin)) == (kWrites | kEqualPasses) && covers && !(written & ~covers);
    }
    void Add(uint32_t facts, uint32_t mask) {
        written |= mask;
        if (!way && (facts & kWrites))
            way = facts & (kGreater | kLess);
    }
};

// Which draws are worth being drawn twice, from the samples the GPU counted for them. A draw is known over the frames by a name (its
// programs, its indices, the targets' size) and by the how-manieth of that name it is in the frame.
struct Deko3DPrePassChoice {
    static constexpr uint32_t kSets = 2048, kWays = 4;
    enum : uint8_t { kKnown = 1, kIn = 2, kLarge = 4, kAsked = 8 };
    struct Entry {
        uint32_t tag = 0;
        uint32_t samples = 0;  // passed when last counted
        uint32_t hides = 0;    // at most: also no more than what was drawn before it in its group
        uint16_t frame = 0;
        uint8_t times = 0;     // of that name in this frame
        uint8_t flags = 0;
    };
    Entry at[kSets][kWays];

    static uint64_t Mix(uint64_t h) {
        h = (h ^ h >> 32) * 0x9E3779B97F4A7C15ull;
        return h ^ h >> 29;
    }
    Entry &Find(uint64_t name, uint32_t frame) {
        Entry &first = Slot(name, frame);
        if (first.frame != uint16_t(frame)) {
            first.frame = uint16_t(frame);
            first.times = 0;
            return first;
        }
        if (first.times < 255)
            first.times++;
        Entry &other = Slot(Mix(name + first.times), frame);
        other.frame = uint16_t(frame);
        return other;
    }
    // Counted at once while nothing is known, then in one frame of 32: another part of the draws in each.
    bool Due(const Entry &e, uint32_t frame) const {
        return !(e.flags & kAsked) && (!(e.flags & kKnown) || ((frame + uint32_t(&e - at[0])) & 31) == 0);
    }
    static float Bar(float least, uint32_t vertices) { return least * (float(vertices) + 150.0f); }
    // 'own': samples it passed, 'before': those passed before it in its group, 'bar': what its vertices cost.
    static void Learn(Entry &e, uint64_t own, uint64_t before, float bar) {
        const auto held = [](uint64_t v) { return v < 0xFFFFFFFFull ? uint32_t(v) : 0xFFFFFFFFu; };
        e.samples = held(own);
        e.hides = held(own < before ? own : before);
        // (One that is in is counted behind the others' depth: what is left of it is what it hides. Half is enough to stay.)
        const bool in = e.flags & kIn ? float(e.samples) * 2.0f >= bar : float(e.hides) >= bar;
        e.flags = uint8_t(kKnown | (in ? kIn : 0) | (float(e.samples) >= bar ? kLarge : 0));
    }

private:
    Entry &Slot(uint64_t name, uint32_t frame) {
        const uint64_t h = Mix(name);
        const uint32_t tag = uint32_t(h >> 32) | 1u;
        Entry *const set = at[h % kSets];
        Entry *oldest = set;
        uint32_t age = 0;
        for (uint32_t i = 0; i < kWays; i++) {
            if (set[i].tag == tag)
                return set[i];
            const uint32_t a = set[i].tag ? uint16_t(frame - set[i].frame) : 0x10000u;
            if (a > age)
                oldest = &set[i], age = a;
        }
        *oldest = Entry{tag};
        oldest->frame = uint16_t(frame - 1);  // (not drawn yet in this one)
        return *oldest;
    }
};

}  // namespace plume
