// Port 2431 (fc4-nx, 2026-12-30): the smaller pieces a commit of guest memory takes when the heap is in pieces
// (sdk/src/core/commit_fallback.h), against a made-up heap: whatever is free, every asked page is backed or the commit fails, no page
// twice, and it fails only when not even 256 KB are to be had in one piece.
//   clang++ -std=c++20 -O1 -I sdk/src/core tools/tests/commit_fallback_test.cpp
#include <cstdio>
#include <random>
#include <vector>

#include "commit_fallback.h"

using namespace rex::gm;
constexpr size_t kBlock = 0x200000, kPage = 0x1000;
using Next = CommitNext (*)(CommitPiece&, size_t, size_t, size_t, size_t);

struct Heap {  // free pieces: address and size
  std::vector<std::pair<size_t, size_t>> pieces;
  bool Take(size_t align, size_t size) {
    for (auto& [at, room] : pieces) {
      const size_t start = (at + align - 1) & ~(align - 1);
      if (start - at + size <= room) {
        room -= start - at + size;
        at = start + size;
        return true;
      }
    }
    return false;
  }
  size_t Largest() const {
    size_t most = 0;
    for (const auto& [at, room] : pieces) most = std::max(most, room);
    return most;
  }
};

// CommitLocked's loop over an empty mapping. -1: a rule broken, 0: failed, 1: backed.
static int Commit(Next next_piece, Heap& heap, size_t begin, size_t end, size_t lo, size_t hi, std::vector<char>& backed, int& asks) {
  size_t cur = begin;
  while (cur < end) {
    if (backed[cur / kPage]) { cur += kPage; continue; }
    size_t gap = cur;
    while (gap < end && !backed[gap / kPage]) gap += kPage;
    CommitPiece p{cur, gap, gap - cur >= kBlock && cur % kBlock == 0 ? kBlock : kPage};
    CommitNext n = CommitNext::kTry;
    bool got = heap.Take(p.align, p.hi - p.lo);
    for (int i = 0; !got && (n = next_piece(p, lo, hi, kBlock, kPage)) == CommitNext::kTry; ++i, ++asks) {
      if (i > 40 || p.lo < cur || p.hi > gap || p.lo >= p.hi || p.lo % kPage || p.hi % kPage) return -1;
      got = heap.Take(p.align, p.hi - p.lo);
    }
    if (!got && n == CommitNext::kSkip) {
      for (size_t at = p.lo; at < p.hi; at += kPage)
        if (at >= lo && at < hi) return -1;  // an asked page left out
      cur = p.hi;
      continue;
    }
    if (!got) return 0;
    for (size_t at = p.lo; at < p.hi; at += kPage) {
      if (backed[at / kPage]) return -1;
      backed[at / kPage] = 1;
    }
    cur = p.hi;
  }
  for (size_t at = lo; at < hi; at += kPage)
    if (!backed[at / kPage]) return -1;
  return 1;
}

struct Sum { int wrong = 0, had = 0, failed = 0, vain = 0, asks = 0; };
static Sum Run(Next next) {
  Sum sum;
  std::mt19937 rng(5);
  for (int round = 0; round < 4000; ++round) {
    Heap heap;
    size_t at = 0x10000000;
    for (int i = 0; i < 24; ++i) {
      const size_t size = (rng() % (round % 4 == 0 ? 60 : round % 4 == 1 ? 700 : 1500) + 1) * kPage;
      heap.pieces.push_back({at, size});
      at += size + (rng() % 9 + 1) * kPage;
    }
    std::vector<char> backed(16 * kBlock / kPage, 0);
    for (int commits = 0; commits < 6; ++commits) {
      const size_t lo = rng() % (8 * 512) * kPage, hi = lo + (rng() % (rng() % 3 ? 32 : 1600) + 1) * kPage;
      const size_t most = heap.Largest();
      const int r = Commit(next, heap, lo & ~(kBlock - 1), (hi + kBlock - 1) & ~(kBlock - 1), lo, hi, backed, sum.asks);
      sum.wrong += r < 0;
      sum.had += r > 0;
      sum.failed += r == 0;
      sum.vain += r == 0 && most >= 24 * 512 * kPage;
      if (r == 0 && heap.Largest() > kCommitSmallest + kPage) ++sum.vain;  // there was a piece it could have taken
    }
  }
  return sum;
}

static CommitNext NoSmaller(CommitPiece&, size_t, size_t, size_t, size_t) { return CommitNext::kFail; }  // before the port
static CommitNext SkipsAsked(CommitPiece& p, size_t lo, size_t hi, size_t block, size_t page) {          // planted: an empty overlap by one page
  return NextCommitPiece(p, lo + page, hi, block, page);
}
static CommitNext NeverHalves(CommitPiece& p, size_t lo, size_t hi, size_t block, size_t page) {  // planted
  const CommitPiece before = p;
  const CommitNext n = NextCommitPiece(p, lo, hi, block, page);
  if (n == CommitNext::kTry && p.lo == before.lo && p.align == before.align && p.align == page && p.lo >= lo && before.hi <= hi) return CommitNext::kFail;
  return n;
}

int main() {
  int bad = 0;
  const auto check = [&](bool ok, const char* what) { if (!ok) std::printf("WRONG: %s\n", what), ++bad; };
  const Sum now = Run(NextCommitPiece), before = Run(NoSmaller);
  std::printf("backed %d (before: %d), refused %d (before: %d), %d smaller pieces asked for\n", now.had, before.had, now.failed, before.failed, now.asks);
  check(now.wrong == 0, "an asked page without backing, a page twice, or a piece outside the gap");
  check(now.vain == 0, "refused with a piece of 256 KB free");
  check(now.had > before.had && now.failed > 0, "more commits had than before, and some with nothing left");
  check(Run(SkipsAsked).wrong > 0, "planted: an asked page skipped");
  check(Run(NeverHalves).vain > 0, "planted: never halved");
  check(CommitTries(false, 0) == kCommitTries && CommitTries(true, 1) == 1 && CommitTries(true, 10'000'000'000ull) == kCommitTries, "the waits");
  std::printf(bad ? "%d checks FAILED\n" : "ALL OK\n", bad);
  return bad != 0;
}
