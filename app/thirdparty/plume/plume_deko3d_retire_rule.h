// Port 2449 (fc4-nx, Steammaker212, 2026-12-30; its hw29a): when the memory of a destroyed texture or buffer may be used again.
//
// It waited for "the next submission". With the kick submits the next submission is the list ended at the kick before, while the list
// still being recorded, which may use the object, goes out a kick later: the memory was given to something else, or taken from the GPU's
// address space, before that list ran. FC4-NX saw black frames, then the GPU's channel failed and deko3d ended the program (its console,
// 2026-11-13; no crash since, its claim). Renut's own objects wait for their frame (Video::RetireLocked); the textures of the FSR 1, FXAA
// and SMAA passes, made again at another size, go at once.
//
// Here lists are numbered as they begin, and what goes while lists are open waits for the submission after which none begun before it
// is left. No deko3d here: tools/tests/deko3d_retire_test.cpp runs it on the PC. All of it under the device's retireMutex.
#pragma once

#include <cstdint>

namespace plume {
    struct Deko3DRetireRule {
        static constexpr uint64_t Waits = ~uint64_t(0);  // the serial of what waits for a list: later than any submission
        static constexpr uint32_t MostOpen = 16;
        static constexpr uint64_t Abandoned = 512;       // submissions after which a list never submitted is no longer waited for
        struct Open {
            uint64_t list = 0, since = 0;
        };
        Open open[MostOpen];  // the oldest first
        uint32_t openCount = 0;
        uint64_t begun = 0;      // the number of the list begun last
        uint32_t abandoned = 0;  // lists no longer waited for

        void closed(uint64_t list) {
            for (uint32_t i = 0; list && i < openCount; i++) {
                if (open[i].list == list) {
                    drop(i);
                    return;
                }
            }
        }
        // 'list': the number this list had (0: none), then its new one.
        void begins(uint64_t &list, uint64_t serial) {
            closed(list);  // begun again without a submission
            if (openCount == MostOpen)
                abandoned++, drop(0);
            list = ++begun;
            open[openCount++] = {list, serial};
        }
        // The serial for what is destroyed now, 'serial' being the next submission's.
        uint64_t stamp(uint64_t serial) const { return openCount ? Waits : serial; }
        // At submission 'serial', its lists closed: whether what was destroyed when list 'after' was the last one begun has waited enough.
        bool passed(uint64_t after) const { return !openCount || after < open[0].list; }
        void submits(uint64_t serial) {
            while (openCount && serial - open[0].since > Abandoned)
                abandoned++, drop(0);
        }

    private:
        void drop(uint32_t at) {
            openCount--;
            for (uint32_t i = at; i < openCount; i++)
                open[i] = open[i + 1];
        }
    };
}
