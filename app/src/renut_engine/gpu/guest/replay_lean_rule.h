// banjo-nx (2026-12-29, banjo_renut_replay_lean): what a recorded op brings to the replay's device image and tables, written for the
// usual op: a few chunks, a few constant groups, a few slots. The same results as command_buffers.cpp's ApplyState, ApplyExtents and
// ApplyResources (banjo_renut_replay_lean_verify compares in the game, tools/tests/replay_lean_test.py on random ops).
// No other header of the project, so that the test compiles this file as it is.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace renut::gpu::replay_lean {

constexpr uint32_t kChunk = 64, kGroup = 64;

// Where the device's chunks are: kFetchChunks from kFetchBegin on, the others from kTailBegin on; the last one of kChunks has kLastBytes.
template <uint32_t FetchChunks, uint32_t FetchBegin, uint32_t TailBegin, uint32_t Chunks, uint32_t LastBytes>
struct Places {
  static constexpr uint32_t kFetchChunks = FetchChunks, kFetchBegin = FetchBegin, kTailBegin = TailBegin, kChunks = Chunks,
                            kLastBytes = LastBytes;
  static_assert(Chunks > FetchChunks && Chunks <= 64 && LastBytes > 0 && LastBytes <= kChunk && TailBegin >= FetchBegin);
  // (arithmetic, no table: a line of its own that each draw's code would push out of the cache again)
  static constexpr uint32_t At(uint32_t i) {
    return i * kChunk + (i < kFetchChunks ? kFetchBegin : kTailBegin - kFetchChunks * kChunk);
  }
};

// (GCC works out where a pointer stepped in a loop over bits ends by counting the bits, four trips to the vector registers an op; the
// pointer is at hand.)
template <class T>
[[gnu::always_inline]] inline void Stepped(T *&p) {
#if defined(__GNUC__) && defined(__aarch64__)
  __asm__("" : "+r"(p));
#else
  (void)p;
#endif
}

// The lines of an op's state asked for ahead (a byte in the op, so that the replay counts no bits): at most 'most'.
constexpr uint8_t StateLines(uint64_t plain, uint64_t vs, uint64_t ps, uint32_t most) {
  const uint32_t n = uint32_t(std::popcount(plain) + std::popcount(vs) + std::popcount(ps));
  return uint8_t(n < most ? n : most);
}

// The chunks of 'dirty' into the image, in order. Returns where the op's constant groups begin.
template <class P>
[[gnu::always_inline]] inline const uint8_t *ApplyChunks(uint8_t *state, const uint8_t *from, uint64_t dirty) {
  constexpr uint64_t kLast = uint64_t(1) << (P::kChunks - 1);
  for (uint64_t m = dirty & (kLast - 1); m; m &= m - 1) {
    std::memcpy(state + P::At(uint32_t(std::countr_zero(m))), from, kChunk);
    from += kChunk;
    Stepped(from);
  }
  if (dirty & kLast) {
    std::memcpy(state + P::At(P::kChunks - 1), from, P::kLastBytes);
    from += P::kLastBytes;
  }
  return from;
}

// banjo-nx (2026-12-30, banjo_renut_record_words): an op's changed words in place of its whole chunks. A usual op changes about four
// chunks, but few words of each, and the replay waited for the four lines its chunks lay on (each written on another core a frame ago).
// In blocks of four 8-byte words: where the four go in the image, 16 bits each, then the four; the last block is filled up with its
// last word again, so that there is one loop and no rest.
constexpr uint32_t kBlockWords = 4, kBlockBytes = kBlockWords * 2 + kBlockWords * 8;
constexpr uint32_t BlocksOf(uint32_t words) { return (words + kBlockWords - 1) / kBlockWords; }
// The lines of an op's record from 'begin' to 'end' in its arena, at most 'most' (half a line more: it begins anywhere in one).
constexpr uint8_t RecordLines(size_t begin, size_t end, uint32_t most) {
  const size_t n = (end - begin + 95) / 64;
  return uint8_t(n < most ? n : most);
}
inline void WriteBlocks(uint8_t *to, const uint8_t *image, const uint16_t *places, uint32_t words) {
  for (uint32_t i = 0; i < words; i += kBlockWords) {
    for (uint32_t k = 0; k < kBlockWords; ++k) {
      const uint16_t at = places[i + k < words ? i + k : words - 1];
      std::memcpy(to + k * 2, &at, 2);
      std::memcpy(to + kBlockWords * 2 + k * 8, image + at, 8);
    }
    to += kBlockBytes;
  }
}
[[gnu::always_inline]] inline void ApplyBlocks(uint8_t *state, const uint8_t *from, uint32_t blocks) {
  for (; blocks; --blocks) {
    uint64_t at, a, b, c, d;  // (by name and not in an array: GCC takes that over the stack)
    std::memcpy(&at, from, 8);
    std::memcpy(&a, from + 8, 8);
    std::memcpy(&b, from + 16, 8);
    std::memcpy(&c, from + 24, 8);
    std::memcpy(&d, from + 32, 8);
    from += kBlockBytes;
    Stepped(from);
    std::memcpy(state + uint16_t(at), &a, 8);
    std::memcpy(state + uint16_t(at >> 16), &b, 8);
    std::memcpy(state + uint16_t(at >> 32), &c, 8);
    std::memcpy(state + (at >> 48), &d, 8);
  }
}

// The groups of 'mask' (bit 63 - group) lie one after another from 'from' on: where each is. Returns the end.
[[gnu::always_inline]] inline const uint8_t *PointGroups(const uint8_t **groups, const uint8_t *from, uint64_t mask) {
  while (mask) {
    const uint32_t g = uint32_t(std::countl_zero(mask));
    groups[g] = from;
    from += kGroup;
    mask &= ~((uint64_t(1) << 63) >> g);
  }
  return from;
}

// A record of slot extents: the changed slots, those of them with one, those far from every export (they have none), and the extents.
template <class Table>
[[gnu::always_inline]] inline void ApplyExtents(Table &table, const uint8_t *record) {
  uint32_t changed, slots, clear;
  std::memcpy(&changed, record, 4);
  std::memcpy(&slots, record + 4, 4);
  std::memcpy(&clear, record + 8, 4);
  table.mask = (table.mask & ~changed) | slots;
  table.clear = (table.clear & ~changed) | clear;
  record += 12;
  for (; slots; slots &= slots - 1) {
    std::memcpy(&table.slot[std::countr_zero(slots)], record, sizeof(table.slot[0]));
    record += sizeof(table.slot[0]);
  }
}

// A draw's record of resources (command_buffers.cpp FinishResources wrote it): the changed slots' textures, and its own index buffer,
// vertex buffers' words and geometry. ask(object, index buffer): the lines the draw reads of an object, a hint.
template <class Head, class Table, class Ask>
[[gnu::always_inline]] inline void ApplyDrawResources(Table &table, const uint8_t *record, Ask &&ask) {
  const Head &head = *reinterpret_cast<const Head *>(record);  // (written as one, on 8 bytes)
  const uint32_t slots = head.slots, flags = head.flags, buffers = head.vb_mask;
  table.ib_valid = (flags & 1) != 0;
  if (flags & 1)
    std::memcpy(table.ib, head.ib, sizeof(table.ib));
  record += sizeof(Head);
  uint32_t known = 0;
  for (uint32_t m = slots; m; m &= m - 1) {
    const uint32_t r = uint32_t(std::countr_zero(m));
    std::remove_reference_t<decltype(table.slot[0])> o;
    std::memcpy(&o, record, sizeof(o));
    table.slot[r] = o;
    known |= uint32_t(o != nullptr) << r;
    record += sizeof(o);
    Stepped(record);
  }
  table.mask = (table.mask & ~slots) | known;
  table.stood &= ~slots;
  table.vb_mask = buffers;
  for (uint32_t m = buffers; m; m &= m - 1) {
    std::memcpy(table.vb[std::countr_zero(m)], record, 8);
    record += 8;
    Stepped(record);
  }
  uint32_t objects = 0;
  if (flags & 2) {
    std::memcpy(&objects, record, 4);
    record += 8;
    for (uint32_t m = objects; m; m &= m - 1) {
      std::remove_reference_t<decltype(table.streams[0])> o;
      std::memcpy(&o, record, sizeof(o));
      table.streams[std::countr_zero(m)] = o;
      ask(o, false);
      record += sizeof(o);
      Stepped(record);
    }
  }
  table.obj_mask = objects;
  std::remove_reference_t<decltype(table.index_obj)> index = nullptr;
  if (flags & 4) {
    std::memcpy(&index, record, sizeof(index));
    ask(index, true);
  }
  table.index_obj = index;
}

} // namespace renut::gpu::replay_lean
