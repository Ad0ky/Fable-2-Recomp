/**
 * @file    sdk/src/core/smaller_stack_rule.h
 * @brief   Port 2432 (fc4-nx, Steammaker212, 2026-12-30): the next smaller stack for a guest thread whose own cannot be had
 *          (threading_posix.cpp PosixCondition::Initialize). Pure; tested in tools/tests/smaller_stack_rule_test.cpp.
 *
 * A guest thread gets 16 MB of host stack by default (switch_guest_stack_mb), far more than most ever touch. When no block of that size is
 * left after every retry the thread was given up, and a game that waits for it stands still for good (fc4-nx: behind its first movie).
 */
#pragma once

#include <cstddef>

namespace rex::thread {

inline constexpr size_t kSmallestGuestStack = 0x100000;  // 1 MB: the least the guest's code is known to run on

// Half of `bytes`, whole 64 KB, not under 1 MB; 0: none smaller is worth a try.
constexpr size_t SmallerStack(size_t bytes) {
  if (bytes <= kSmallestGuestStack) return 0;
  const size_t half = (bytes / 2) & ~size_t(0xFFFF);
  return half < kSmallestGuestStack ? kSmallestGuestStack : half;
}

}  // namespace rex::thread
