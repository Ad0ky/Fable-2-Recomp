// Port 2430 (fc4-nx, Steammaker212, 2026-12-30): where a shader program goes behind the one before it in a code block.
//
// The GPU reads instructions ahead: up to 1 KiB past a program's end (deko3d.h's DK_SHADER_CODE_UNUSABLE_SIZE says so of a block's
// end). Programs lay one after the other, so when one ran, the lines behind it were in the GPU's L2 cache as they were then: empty.
// A program written there later, while the game draws, could be run from those lines: a command list drops the shader cache
// before its next draw after a load, not the L2. FC4-NX's GPU faults in scenes that compile much stopped with the gap (its console,
// 2026-11-18; its claim).
//
// Here the gap is left only behind code the GPU may have run: programs loaded one after the other with no submission between them (the
// caches read at start-up) lie as close as before. No deko3d here: tools/tests/deko3d_code_gap_test.cpp runs it on the PC.
#pragma once

#include <cstdint>

namespace plume {
    struct Deko3DCodeGap {
        static constexpr uint32_t Align = 0x100;     // DK_SHADER_CODE_ALIGNMENT
        static constexpr uint32_t ReadAhead = 0x400; // DK_SHADER_CODE_UNUSABLE_SIZE
        static constexpr uint32_t Most = ReadAhead + 2 * Align; // the most bytes between two programs

        uint32_t seenEnd = 0;    // the end of the code of this block that a submission may have run; 0: none
        uint64_t submits = 0;    // the submissions begun when that was last asked

        static constexpr uint32_t alignUp(uint32_t v) {
            return (v + (Align - 1)) & ~(Align - 1);
        }
        // A new block: nothing in it has run.
        void newBlock(uint64_t submitsNow) {
            seenEnd = 0;
            submits = submitsNow;
        }
        // Where the next program starts in a block of which 'used' bytes are taken. submitsNow: the submissions begun by now, counted
        // before the first of their commands goes to the queue.
        uint32_t place(uint32_t used, uint64_t submitsNow, bool on) {
            if (submitsNow != submits) {
                submits = submitsNow;
                seenEnd = used;
            }
            const uint32_t close = alignUp(used);
            if (!on || seenEnd == 0)
                return close;
            const uint32_t past = alignUp(seenEnd + ReadAhead + Align); // (one line more than it reads)
            return close > past ? close : past;
        }
        // After the program is written at 'at': whether a submission began meanwhile that may have read the lines it lies on. It is then
        // placed once more; one placed behind the gap never needs it.
        bool again(uint32_t used, uint32_t at, uint64_t submitsNow, bool on) const {
            return on && submitsNow != submits && used != 0 && at < alignUp(used + ReadAhead + Align);
        }
    };
}
