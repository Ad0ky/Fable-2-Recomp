/**
 * @file    sdk/src/core/commit_fallback.h
 * @brief   Port 2431 (fc4-nx, Steammaker212, 2026-12-30; reworked): what a commit of guest memory asks the heap for when it has no
 *          piece as large as the whole gap (guest_memory_switch.cpp CommitLocked). Pure; tested in
 *          tools/tests/commit_fallback_test.cpp. The caller holds the guest memory's lock.
 *
 * A commit is backed in whole 2 MB granules, 2 MB aligned: few chunks, few kernel blocks. A heap in pieces (fc4-nx: about 170 MB free,
 * no aligned 2 MB) refused that, the guest's allocation failed and the game's load stood still for good. The pages past the asked ones
 * are only ahead of time, so the next smaller piece will do: one granule, the same without the alignment, only the asked pages of it,
 * then half of those and so on down to 256 KB.
 */
#pragma once

#include <algorithm>
#include <cstddef>

namespace rex::gm {

struct CommitPiece {
  size_t lo = 0, hi = 0;  // [lo, hi), page aligned
  size_t align = 0;       // of its backing
};
enum class CommitNext { kTry, kSkip, kFail };

inline constexpr size_t kCommitSmallest = 0x40000;

// The piece to ask for after `p` was refused. kSkip: nothing between p.lo and p.hi was asked for, go on behind it without backing.
// 'asked_lo', 'asked_hi': the pages of the commit itself; 'block', 'page': the granule and the page (powers of two).
constexpr CommitNext NextCommitPiece(CommitPiece& p, size_t asked_lo, size_t asked_hi, size_t block, size_t page) {
  const size_t granule = std::min(p.hi, (p.lo & ~(block - 1)) + block);
  if (granule < p.hi) {
    p.hi = granule;
    p.align = (p.lo & (block - 1)) == 0 && p.hi - p.lo == block ? block : page;
    return CommitNext::kTry;
  }
  if (p.align > page) {
    p.align = page;
    return CommitNext::kTry;
  }
  const size_t lo = std::max(p.lo, asked_lo), hi = std::min(p.hi, asked_hi);
  if (lo >= hi) return CommitNext::kSkip;
  if (lo != p.lo || hi != p.hi) {
    p = {lo, hi, page};
    return CommitNext::kTry;
  }
  if (p.hi - p.lo <= kCommitSmallest) return CommitNext::kFail;
  p.hi = p.lo + ((std::max((p.hi - p.lo) / 2, kCommitSmallest) + page - 1) & ~(page - 1));
  return CommitNext::kTry;
}

// How often a commit that found nothing is tried again, 50 ms apart, after the renderer was told to give memory back: 3 s, and once
// only within 10 s of one that waited them in vain (a game that asks many times must not stand 3 s at each).
inline constexpr int kCommitTries = 60;
constexpr int CommitTries(bool failed_before, unsigned long long since_failure_ns) {
  return failed_before && since_failure_ns < 10'000'000'000ull ? 1 : kCommitTries;
}

}  // namespace rex::gm
