/**
 * @file    rex/system/entry_frame.h
 * @brief   Port 2391 (legomovie-nx, 16bryxn, 2026-12-22; lego-lord-of-the-rings-nx, g-brrzzn, 2026-12-16; hobbit-nx,
 *          LaLemniscata: each found it on its own): the frame a guest thread's first function finds above its own. On the
 *          console the kernel leaves one there, with 0 for its caller's: the end of the back chain. Here r1 began at the
 *          stack's top itself, so the first function's back chain led to the first word of the guard page over the stack,
 *          and a game that walks its own back chain (TT Games' engine at its start) read it and stopped; so did anything a
 *          first function stores in its caller's frame (the ABI's homes for r3 to r10, r1 + 16 on).
 *          The dispatcher's calls (64 + 112 bytes) and the fibers (0x50) had theirs. Tested by tools/tests/entry_frame_test.cpp.
 */
#pragma once

#include <cstdint>

namespace rex::system {

// As the dispatcher's: a frame's 112 bytes and 64 over it. Inside the 240 the KTHREAD's stack_kernel keeps free at the top.
constexpr uint32_t kEntryFrameBytes = 64 + 112;

// The r1 a thread starts with, or 0 where it stays as it is: not at its stack's top (a restored thread, or one an APC left
// elsewhere), or a stack that is none.
constexpr uint32_t EntryFrame(uint32_t r1, uint32_t stack_base, uint32_t stack_limit) {
  if (r1 != stack_base || !stack_limit || stack_base <= stack_limit || (stack_base & 15)) return 0;
  return stack_base - stack_limit >= 0x1000 ? stack_base - kEntryFrameBytes : 0;
}

}  // namespace rex::system
