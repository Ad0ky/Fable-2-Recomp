//
// fable2-nx (2027-01-01, fable2_scene_twins, A/B 100101): a scene that is drawn for its depth first and then for its picture draws each thing twice.
// What passed no sample in the first is behind something, outside the view or discarded, and passes none in the second: the GPU leaves that draw
// out itself (conditional rendering on two counts of the samples passed). The places alone (plume_deko3d_scene_twins.inl uses them;
// tools/tests/scene_twins_test.cpp).
//
// A draw's tag: its scene (8 bits, 1 to 255, one on at each scene), kPicture for the second time, and its number in the scene from 1. The thread
// that draws the scene gives them; 0: no such draw.
//
// Counts lie one behind the other, 16 bytes each, and the condition compares one with the next: a draw's two counts must be neighbours. A count is
// shared by the draw it ends and the one it begins where nothing was drawn in between.
//
// Never a draw too few: a draw without two written counts of its own scene is drawn (a place the GPU has not written yet differs from its
// neighbour); one that was drawn in several parts too; one whose first time was not recorded too.
//
#pragma once

#include <cstdint>
#include <cstring>

namespace plume {

struct Deko3DSceneTwins {
    static constexpr uint32_t kMax = 4096;        // draws of a scene
    static constexpr uint32_t kCounts = 2 * kMax; // counts of a scene
    static constexpr uint32_t kScenes = 8;        // scenes until a place is used again (the GPU is three frames behind at most)
    static constexpr uint32_t kCountBytes = 16;
    static constexpr uint32_t kPicture = 1u << 15;
    static constexpr uint32_t kNumber = kPicture - 1;
    static constexpr uint16_t kNone = 0xFFFF, kParts = 0xFFFE;

    static constexpr uint32_t Tag(uint32_t scene, bool picture, uint32_t number) { return scene << 16 | (picture ? kPicture : 0u) | number; }
    static constexpr uint32_t SceneOf(uint32_t tag) { return tag >> 16; }

    uint32_t scene = 0;         // the tags' scene that is being counted; 0: none
    uint32_t row = 0;           // its counts' row
    uint32_t used[kScenes] = {};
    uint32_t at = 0;            // counts taken in it
    bool waited = false;        // the picture's draws have waited for the counts
    uint16_t first[kMax] = {};  // each draw's first count

    // A scene's first draw: its row, of which 'used' places are to be made unwritten again. True: a new one.
    bool begin(uint32_t tag) {
        if (SceneOf(tag) == scene)
            return false;
        scene = SceneOf(tag);
        row = (row + 1) % kScenes;
        at = 0;
        waited = false;
        std::memset(first, 0xFF, sizeof(first));
        return true;
    }
    uint32_t place(uint32_t count) const { return (row * kCounts + count) * kCountBytes; }

    // The draw 'tag', the first time. -1: not counted. Else its first count, to be taken now unless 'fresh' (nothing was drawn since the last one);
    // the next place is its second, to be taken behind it.
    int32_t depth(uint32_t tag, bool fresh, bool &take) {
        const uint32_t n = (tag & kNumber) - 1;
        if (n >= kMax)
            return -1;
        if (first[n] != kNone) {  // drawn in more than one part
            first[n] = kParts;
            return -1;
        }
        take = !fresh || !at;
        if (at + (take ? 2 : 1) > kCounts)
            return -1;
        const uint32_t mine = take ? at : at - 1;
        at = mine + 2;
        used[row] = at;
        first[n] = uint16_t(mine);
        return int32_t(mine);
    }
    // The second time: the count that the condition begins at, or -1: drawn whatever the counts say.
    int32_t picture(uint32_t tag) const {
        const uint32_t n = (tag & kNumber) - 1;
        if (SceneOf(tag) != scene || !scene || n >= kMax || first[n] >= kParts)
            return -1;
        return first[n];
    }
    // Places as before the GPU writes them: each differs from its neighbours.
    static void unwritten(volatile uint64_t *counts, uint32_t n) {
        for (uint32_t k = 0; k < n; k++)
            counts[2 * k] = k & 1 ? ~uint64_t(0) : ~uint64_t(1);
    }
};
static_assert(Deko3DSceneTwins::kCounts < Deko3DSceneTwins::kParts);

} // namespace plume
