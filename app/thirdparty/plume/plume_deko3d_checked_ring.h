// banjo-nx (2026-12-30, banjo_gpu2_water_patches_verify): draws the GPU counts the triangles of, those left after clipping; their answers.
// (tools/tests/water_patches_test.py runs this file.) A ring of its own beside Deko3DCheckedDraw's, which the view cull's check has: that one
// reads a place when it comes round again, 4,096 draws later. Here an answer is read as soon as it is there.
//
// A place holds two reports of the GPU, 16 bytes each: the count and the time, before the draw and behind it. Both times are set to 0 before
// the list is recorded, so a time that is not 0 says that the GPU has written its report; besides, a place is looked at only when kSettled
// newer draws have been recorded. The places are read in order. One that has no answer when the ring comes round (a list never submitted) is
// given up, and counted as such.
#pragma once

#include <atomic>
#include <cstdint>

namespace plume {
    struct Deko3DCheckedCounts {
        // Of the draws of what was left out: answered so far; their instances; how many had triangles left; the triangles left.
        uint64_t draws = 0, instances = 0, wrong = 0, triangles = 0;
        // Of the draws of what was not left out, counted beside them (a counter that counts nothing would call everything right).
        uint64_t otherDraws = 0, otherTriangles = 0;
        uint64_t lost = 0;
    };

    struct Deko3DCheckedRing {
        static constexpr uint32_t kSlots = 256, kSettled = 8, kWords = 4;
        std::atomic<uint64_t> draws{0}, instances{0}, wrong{0}, triangles{0}, otherDraws{0}, otherTriangles{0}, lost{0};
        uint32_t begun = 0, read = 0;
        uint32_t slotInstances[kSlots] = {};
        bool slotOther[kSlots] = {};

        // (One thread records, another may read the numbers.)
        static void add(std::atomic<uint64_t> &to, uint64_t n) { to.store(to.load(std::memory_order_relaxed) + n, std::memory_order_relaxed); }

        void settle(const volatile uint64_t *reports) {
            for (; begun - read > kSettled; ++read) {
                const uint32_t slot = read % kSlots;
                const volatile uint64_t *const v = reports + slot * kWords;
                if (!v[1] || !v[3])
                    return;
                std::atomic_thread_fence(std::memory_order_acquire);
                const uint64_t left = v[2] - v[0];
                if (slotOther[slot]) {
                    add(otherDraws, 1);
                    add(otherTriangles, left);
                    continue;
                }
                add(draws, 1);
                add(instances, slotInstances[slot]);
                add(wrong, left != 0);
                add(triangles, left);
            }
        }
        // The place of the next draw, its reports not written yet. 'other': of what is not left out.
        uint32_t begin(volatile uint64_t *reports, uint32_t instanceCount, bool other) {
            settle(reports);
            if (begun - read == kSlots) {
                add(lost, 1);
                ++read;
            }
            const uint32_t slot = begun++ % kSlots;
            volatile uint64_t *const v = reports + slot * kWords;
            v[1] = 0;
            v[3] = 0;
            slotInstances[slot] = instanceCount;
            slotOther[slot] = other;
            return slot;
        }
        void counts(Deko3DCheckedCounts &to) const {
            const auto get = [](const std::atomic<uint64_t> &n) { return n.load(std::memory_order_relaxed); };
            to = {get(draws), get(instances), get(wrong), get(triangles), get(otherDraws), get(otherTriangles), get(lost)};
        }
    };
}
